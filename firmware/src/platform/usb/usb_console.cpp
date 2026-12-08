#include "usb_console.h"

#include <string.h>

#include "FirmwareUpdate.h"
#include "TftDisplay.h"
#include "engine/common/CommonParam.h"
#include "fatfs.h"
#include "preenfm3.h"
#include "sd_profiler.h"
#include "stm32h7xx_hal.h"
#include "stream_stats.h"
#include "synth/DspTables.h"
#include "synth/Synth.h"
#include "synth/SynthEngineFactory.h"
#include "synth/SynthParamListener.h"
#include "synth/SynthState.h"
#include "synth/Timbre.h"
#include "synth/waves.h"
#include "tusb.h"
#include "usb_audio.h"
#include "usb_audio_input.h"
#include "usb_audio_tx.h"
#include "usb_glue.h"
#include "version.h"
extern Synth synth;
extern SynthState synthState;
extern float userWaveform[6][1024];
extern int ili9341NumberOfErrors;
extern uint16_t tftMemory[240 * 320];
extern DMA2D_HandleTypeDef hdma2d;

// Linker-provided symbols. The application is linked at kFirmwareBase and
// .data is the last section with a flash load address, so these give the
// exact size of the flashable image (see firmwareImageSize()).
extern "C" uint8_t _sidata[];
extern "C" uint8_t _sdata[];
extern "C" uint8_t _edata[];

namespace {

constexpr uint16_t kLineMax = 128;
constexpr uint32_t kShotPixels = (uint32_t)TFT_WIDTH * TFT_HEIGHT;
constexpr uint32_t kShotBytes = kShotPixels * 2;
// Idle timeout for every transfer direction: a pull/shot stalls when the host
// stops reading, a push stalls when the host stops sending.
constexpr uint32_t kIdleMs = 1000;
constexpr uint32_t kPendingMs = 500;
// After a cancelled push the RX FIFO may still hold payload bytes. Drop them
// until the line has been quiet for this long, then return to the parser.
constexpr uint32_t kDiscardQuietMs = 100;
// CAN and Ctrl-C: cancel byte for the device-to-host streams (pull/dump/ls/shot).
constexpr uint8_t kCancelByte = 0x18;
constexpr uint8_t kCancelByteAlt = 0x03;
// The application runs from flash at this address, right after the bootloader.
constexpr uint32_t kFirmwareBase = 0x08020000u;

constexpr uint16_t kMaxEngineParams = 256;
constexpr uint16_t kMaxCommonParams = 164;
constexpr uint16_t kMaxParamSlots = kMaxEngineParams + kMaxCommonParams;
constexpr uint16_t kMapWords = (NUMBER_OF_TIMBRES * kMaxParamSlots + 31) / 32;

const char kShotHeader[] = "SHOT 240 320 rgb565be 153600\n";
const char kShotRleHeader[] = "SHOT 240 320 rgb565rle\n";

enum OutState { OUT_IDLE, OUT_TEXT, OUT_SHOT_HEADER, OUT_SHOT_BODY, OUT_SHOT_RLE, OUT_RLE_TEXT, OUT_SHOT_OK };

enum DumpKind { DUMP_PARAM, DUMP_TEXT, DUMP_WAVE, DUMP_ENV, DUMP_BUILTIN, DUMP_FIRMWARE };
enum DumpStage : uint8_t {
    DUMP_STAGE_PARAMS,
    DUMP_STAGE_TEXT,
    DUMP_STAGE_USER_NAME,
    DUMP_STAGE_USER_BODY,
    DUMP_STAGE_ARP_HEADER,
    DUMP_STAGE_ARP_BODY,
    DUMP_STAGE_DONE
};

enum class DumpTargetParse : uint8_t { OK, RESERVED, INVALID };

struct DumpTarget {
    DumpKind kind;
    uint8_t target;
    uint8_t index;
};

__attribute__((unused)) const char kErrDumpTarget[] = "ERR dump target\n";
__attribute__((unused)) const char kErrReserved[] = "ERR reserved\n";
__attribute__((unused)) const char kErrPushTarget[] = "ERR push target\n";
__attribute__((unused)) const char kErrPushSize[] = "ERR push size\n";
__attribute__((unused)) const char kErrTarget[] = "ERR target\n";
__attribute__((unused)) const char kErrSd[] = "ERR sd\n";
__attribute__((unused)) const char kErrCannotSave[] = "ERR cannot save\n";
const char kErrCancelled[] = "ERR cancelled\n";

constexpr bool isBuiltinTarget(uint32_t t) {
    return t >= 41 && t <= 46;
}
constexpr int builtinCapacity(int index) {
    return index < 3 ? 2048 : 1024;
}
constexpr bool isPowerOfTwo(uint32_t n) {
    return n != 0 && (n & (n - 1)) == 0;
}

class Writer {
public:
    void reset() {
        len_ = 0;
    }
    void ch(char c) {
        if (len_ < sizeof(buf_) - 1) {
            buf_[len_++] = c;
        }
    }
    void str(const char* s) {
        while (s != nullptr && *s != 0) {
            ch(*s++);
        }
    }
    void u32(uint32_t value) {
        char tmp[11];
        uint8_t n = 0;
        do {
            tmp[n++] = (char)('0' + value % 10);
            value /= 10;
        } while (value != 0 && n < sizeof(tmp));
        while (n > 0) {
            ch(tmp[--n]);
        }
    }
    void i32(int32_t value) {
        if (value < 0) {
            ch('-');
            u32((uint32_t)(-value));
        } else {
            u32((uint32_t)value);
        }
    }
    void f1(float value) {
        int32_t tenths = (int32_t)(value * 10.0f + 0.5f);
        if (tenths < 0) {
            tenths = 0;
        }
        u32((uint32_t)(tenths / 10));
        ch('.');
        ch((char)('0' + (tenths % 10)));
    }
    void f2(float value) {
        int32_t hundredths = (int32_t)(value * 100.0f + 0.5f);
        if (hundredths < 0) {
            hundredths = 0;
        }
        u32((uint32_t)(hundredths / 100));
        ch('.');
        uint32_t frac = (uint32_t)(hundredths % 100);
        ch((char)('0' + frac / 10));
        ch((char)('0' + frac % 10));
    }
    // Signed one-decimal value (f1/f2 clamp negatives to 0, so they cannot be
    // used for dB values).
    void i1(float value) {
        int32_t tenths = (int32_t)(value * 10.0f + (value < 0.0f ? -0.5f : 0.5f));
        i32(tenths / 10);
        ch('.');
        uint32_t frac = (uint32_t)(tenths < 0 ? -(tenths % 10) : (tenths % 10));
        ch((char)('0' + frac));
    }
    void hex16(uint16_t value) {
        static const char digits[] = "0123456789ABCDEF";
        ch(digits[(value >> 12) & 0x0F]);
        ch(digits[(value >> 8) & 0x0F]);
        ch(digits[(value >> 4) & 0x0F]);
        ch(digits[value & 0x0F]);
    }
    void u16le(uint16_t value) {
        ch((char)(value & 0xFF));
        ch((char)((value >> 8) & 0xFF));
    }
    void f32le(float value) {
        uint32_t bits;
        memcpy(&bits, &value, sizeof(bits));
        ch((char)(bits & 0xFF));
        ch((char)((bits >> 8) & 0xFF));
        ch((char)((bits >> 16) & 0xFF));
        ch((char)((bits >> 24) & 0xFF));
    }
    void raw(const uint8_t* data, uint16_t len) {
        for (uint16_t i = 0; i < len; ++i) {
            ch((char)data[i]);
        }
    }
    uint16_t remaining() const {
        return (uint16_t)(sizeof(buf_) - 1 - len_);
    }
    const char* data() const {
        return buf_;
    }
    uint16_t size() const {
        return len_;
    }

private:
    char buf_[512];
    uint16_t len_ = 0;
};

Writer writer;
char line[kLineMax + 1];
uint16_t lineLen;
bool lineOverflow;
const char* outPtr;
uint16_t outRemaining;
OutState outState;
bool holdScreen;
bool shotPending;
uint32_t shotPendingSince;
uint32_t lastProgress;
uint32_t shotOffset;
uint8_t shotChunk[256];
bool shotRle;
bool shotPendingRle;
uint32_t rlePixel;
uint16_t rleColor;
uint16_t rleCount;
bool rleHaveRun;
bool rleDone;

__attribute__((section(".ram_d1"))) volatile uint32_t paramMap[kMapWords];
volatile bool paramsDirty;
// State notifications (N lines). Set from the listener, which may run in the
// audio ISR: only bits, never formatting or USB calls.
volatile uint8_t notifyLoadMask;
volatile uint8_t notifyEngineMask;
volatile uint8_t notifyNameMask;
bool dumpActive;
uint16_t dumpOrdinal;
int8_t dumpTimbre;
DumpKind dumpKind;
uint16_t dumpCount;
DumpStage dumpStage;
uint8_t dumpTarget;
uint32_t firmwareOffset;
uint32_t firmwareCrc;
uint8_t dumpMeterTimbres[NUMBER_OF_TIMBRES];
uint8_t dumpMeterCount;
uint8_t pushName[4];
uint8_t pushFloatBytes[4];
uint8_t pushFloatFill;
uint16_t pushSampleIndex;
uint16_t pushSampleCount;
bool pushActive;
uint8_t pushTarget;
DumpKind pushKind;
uint16_t pushRemaining;
uint8_t pushNameFill;
uint8_t pushBuf[64];
uint32_t pushLastMs;
bool wasConnected;
bool rebootPending;

// --- SD file navigation / upload -------------------------------------------
constexpr uint16_t kPathMax = 128;
constexpr uint16_t kFileChunk = 512;
constexpr uint32_t kFilePushMaxBytes = 32u * 1024u * 1024u;

char consoleCwd[kPathMax] = "0:/";
char consolePath[kPathMax];

bool lsActive;
bool lsFirst;
char lsPath[kPathMax];
// DIR/FIL hold a sector buffer (FF_FS_TINY == 0), so they must be DMA-accessible.
__attribute__((section(".ram_d2c"))) DIR navDir;
__attribute__((section(".ram_d2c"))) FILINFO lsInfo;

bool filePushActive;
bool filePullActive;
__attribute__((section(".ram_d2c"))) FIL fileXferFile;
__attribute__((section(".ram_d2c"))) uint8_t fileXferBuf[kFileChunk];
// fileXferPath is the path actually opened: the target for a pull, the
// temporary file for a push. filePushTarget holds the final destination.
char fileXferPath[kPathMax];
char filePushTarget[kPathMax];
uint32_t filePushRemaining;
uint32_t filePushLastMs;
FileChangeType filePushChangeType = FileChangeType::Added;
uint32_t filePullRemaining;
uint32_t filePullLastMs;
bool discardInput;
uint32_t discardInputSince;

// Active engine of `timbre`, or nullptr when it is not part of the build.
SynthEngine* engineForTimbre(int timbre);

// Engine ordinals the timbre's engine exposes in the console protocol. 0 when
// the engine implements no console parameters: its timbre then exposes only the
// shared Arp/Fx/name parameters.
uint16_t engineParamCount(SynthEngine* engine) {
    return engine != nullptr ? engine->consoleParamCount() : 0;
}

class ConsoleParamListener : public SynthParamListener {
public:
    void newEngineParamValue(int timbre, int paramId, int context, float oldValue, float newValue) override {
        (void)oldValue;
        onEngineParamChange(timbre, paramId, context, newValue);
    }
    void newEngineParamValueFromExternal(int timbre, int paramId, int context, float oldValue, float newValue) override {
        (void)oldValue;
        onEngineParamChange(timbre, paramId, context, newValue);
    }
    void newMixerValueFromExternal(int timbre, int mixerValueType, float oldValue, float newValue) override {
        (void)timbre;
        (void)mixerValueType;
        (void)oldValue;
        (void)newValue;
    }
    void newTimbre(int timbre) override {
        (void)timbre;
    }
    void newMixerValue(uint8_t valueType, uint8_t timbre, float oldValue, float newValue) override {
        (void)oldValue;
        (void)newValue;
        // Only the engine change is interesting to a host: it invalidates the
        // whole parameter set for that timbre.
        if (valueType == MIXER_VALUE_ENGINE && timbre < NUMBER_OF_TIMBRES) {
            notifyEngineMask |= (uint8_t)(1u << timbre);
        }
    }
    void newMixerEdit(int oldButton, int newButton) override {
        (void)oldButton;
        (void)newButton;
    }
    void beforeNewParamsLoad(int timbre) override {
        (void)timbre;
    }
    void afterNewParamsLoad(int timbre) override {
        if (timbre >= 0 && timbre < NUMBER_OF_TIMBRES) {
            notifyLoadMask |= (uint8_t)(1u << timbre);
        }
    }
    void afterNewMixerLoad() override {
        notifyLoadMask = 0x3F;
    }
    void newPresetName(int timbre) override {
        if (timbre >= 0 && timbre < NUMBER_OF_TIMBRES) {
            notifyNameMask |= (uint8_t)(1u << timbre);
        }
    }
    void playNote(int timbre, char note, char velocity) override {
        (void)timbre;
        (void)note;
        (void)velocity;
    }
    void stopNote(int timbre, char note) override {
        (void)timbre;
        (void)note;
    }

private:
    // May run from the audio ISR: only set a dirty bit, never transmit.
    static void onEngineParamChange(int timbre, int paramId, int context, float newValue) {
        (void)newValue;
        if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
            return;
        }
        uint16_t slot;
        if (context == CONTEXT_COMMON) {
            uint16_t index = commonParamIndex((CommonParamId)paramId);
            if (index == 0xFFFF || index >= kMaxCommonParams) {
                return;
            }
            // Fixed slot layout, independent of the engine: the consumer must
            // use the same base even if the timbre's engine changes meanwhile.
            slot = (uint16_t)(kMaxEngineParams + index);
        } else {
            SynthEngine* engine = engineForTimbre(timbre);
            if (engine == nullptr) {
                return;
            }
            slot = engine->consoleParamIndex((uint16_t)paramId, (uint8_t)context);
            if (slot >= kMaxEngineParams) {
                return;
            }
        }
        uint32_t bit = (uint32_t)timbre * kMaxParamSlots + slot;
        __atomic_fetch_or(&paramMap[bit >> 5], (uint32_t)(1u << (bit & 31)), __ATOMIC_RELAXED);
        paramsDirty = true;
    }
};

ConsoleParamListener paramListener;

void sendStr(const char* s);

// True while the device is streaming something to the host, i.e. while a CAN
// byte is meaningful.
bool deviceToHostActive() {
    return filePullActive || dumpActive || lsActive || shotPending || outState == OUT_SHOT_BODY || outState == OUT_SHOT_RLE ||
           outState == OUT_RLE_TEXT;
}

// Return every subsystem to a usable state: close the open file or directory,
// drop the transfer flags, reset the output state machine and the line buffer.
// `err` is queued afterwards (nullptr for a silent reset).
void cancelTransfer(const char* err) {
    if (filePullActive || filePushActive) {
        f_close(&fileXferFile);
    }
    if (filePushActive) {
        // Only the temporary file exists at this point: the target is untouched.
        f_unlink(fileXferPath);
    }
    // A cancelled upload leaves payload bytes in the RX FIFO; they must not be
    // parsed as commands.
    if (filePushActive || pushActive) {
        discardInput = true;
        discardInputSince = HAL_GetTick();
    }
    if (lsActive) {
        f_closedir(&navDir);
        lsActive = false;
    }
    filePullActive = false;
    filePushActive = false;
    pushActive = false;
    dumpActive = false;
    shotPending = false;
    shotPendingRle = false;
    shotRle = false;
    holdScreen = false;
    rleDone = false;
    rleHaveRun = false;
    outPtr = nullptr;
    outRemaining = 0;
    outState = OUT_IDLE;
    lineLen = 0;
    lineOverflow = false;
    filePullRemaining = 0;
    filePushRemaining = 0;
    if (err != nullptr) {
        sendStr(err);
    }
}

void abortOutput() {
    cancelTransfer(nullptr);
}

void sendWriter() {
    outPtr = writer.data();
    outRemaining = writer.size();
    outState = OUT_TEXT;
    lastProgress = HAL_GetTick();
}

void sendStr(const char* s) {
    outPtr = s;
    outRemaining = (uint16_t)strlen(s);
    outState = OUT_TEXT;
    lastProgress = HAL_GetTick();
}

bool drainOutput(uint32_t now) {
    if (outRemaining == 0) {
        return true;
    }
    uint32_t written = tud_cdc_write(outPtr, outRemaining);
    if (written > 0) {
        outPtr += written;
        outRemaining = (uint16_t)(outRemaining - written);
        lastProgress = now;
    }
    tud_cdc_write_flush();
    if (outRemaining == 0) {
        return true;
    }
    if (now - lastProgress > kIdleMs) {
        abortOutput();
        return false;
    }
    return false;
}

void errArg(const char* cmd) {
    writer.reset();
    writer.str("ERR ");
    writer.str(cmd);
    writer.str(" takes no argument\n");
    sendWriter();
}

SynthEngine* engineForTimbre(int timbre) {
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
        return nullptr;
    }
    Timbre* t = synthState.getTimbre(timbre);
    if (t == nullptr) {
        return nullptr;
    }
    return SynthEngineFactory::get(t->getEngine(), timbre);
}

bool resolveTimbre(uint32_t timbreValue, bool hasTimbre, int* out) {
    int timbre = hasTimbre ? (int)timbreValue - 1 : synthState.getCurrentTimbre();
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
        sendStr("ERR timbre\n");
        return false;
    }
    *out = timbre;
    return true;
}

bool equalIgnoreCase(const char* a, const char* b) {
    while (*a != 0 && *b != 0) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca + ('a' - 'A'));
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb + ('a' - 'A'));
        }
        if (ca != cb) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

// Console wire encoding. FloatGrid parameters are quantized to `increment`
// steps from `min`; Raw parameters carry the integer value.
uint16_t encodeWire(const ConsoleParamDesc& d, float value) {
    float n;
    if (d.increment > 0.0f) {
        n = (value - d.min) / d.increment;
        float maxN = (d.max - d.min) / d.increment;
        if (n < 0.0f) {
            n = 0.0f;
        }
        if (n > maxN) {
            n = maxN;
        }
    } else {
        n = value;
        if (n < 0.0f) {
            n = 0.0f;
        }
        if (n > 65535.0f) {
            n = 65535.0f;
        }
    }
    return (uint16_t)(n + 0.5f);
}

float decodeWire(const ConsoleParamDesc& d, uint16_t wireValue) {
    if (d.increment > 0.0f) {
        return d.min + (float)wireValue * d.increment;
    }
    return (float)wireValue;
}

// Shared (Arp/Fx/name) parameters are described by the common table; convert
// its ParamDesc into the console shape so one encoder serves both ranges.
ConsoleParamDesc commonAsConsoleDesc(CommonParamId id) {
    const ParamDesc& d = commonDesc(id);
    ConsoleParamDesc out;
    out.id = (uint16_t)id;
    out.context = CONTEXT_COMMON;
    out.access = d.step > 0.0f ? (uint8_t)ConsoleParamAccess::FloatGrid : (uint8_t)ConsoleParamAccess::Raw;
    out.flags = 0;
    out.min = d.min;
    out.max = d.max;
    out.increment = d.step;
    return out;
}

bool parseUintToken(const char*& s, uint32_t* out) {
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    bool any = false;
    uint32_t value = 0;
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (uint32_t)(*s - '0');
        any = true;
        ++s;
    }
    if (!any) {
        return false;
    }
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    *out = value;
    return true;
}

__attribute__((unused)) DumpTargetParse parseDumpTarget(const char* arg, DumpTarget* out) {
    if (arg == nullptr || *arg == 0) {
        return DumpTargetParse::INVALID;
    }
    const char* p = arg;
    uint32_t value = 0;
    if (!parseUintToken(p, &value) || *p != 0) {
        return DumpTargetParse::INVALID;
    }
    if (value >= 1 && value <= 6) {
        out->kind = DUMP_PARAM;
        out->target = (uint8_t)value;
        out->index = (uint8_t)(value - 1);
        return DumpTargetParse::OK;
    }
    if (value >= 7 && value <= 9) {
        return DumpTargetParse::RESERVED;
    }
    if (value == 10 || value == 11 || value == 12 || value == 13) {
        out->kind = DUMP_TEXT;
        out->target = (uint8_t)value;
        out->index = 0;
        return DumpTargetParse::OK;
    }
    if (value >= 21 && value <= 26) {
        out->kind = DUMP_WAVE;
        out->target = (uint8_t)value;
        out->index = (uint8_t)(value - 21);
        return DumpTargetParse::OK;
    }
    if (value >= 31 && value <= 34) {
        out->kind = DUMP_ENV;
        out->target = (uint8_t)value;
        out->index = (uint8_t)(value - 31);
        return DumpTargetParse::OK;
    }
    if (value >= 41 && value <= 46) {
        out->kind = DUMP_BUILTIN;
        out->target = (uint8_t)value;
        out->index = (uint8_t)(value - 41);
        return DumpTargetParse::OK;
    }
    return DumpTargetParse::INVALID;
}

// Sent directly (not via Writer) so sendStr/drainOutput can stream it across
// several USB task passes; the text lives in flash, no RAM cost.
static const char kHelp[] = "preenfm3 console 7\n"
                            "- help\n"
                            "- status\n"
                            "- stats\n"
                            "- dump <target>\n"
                            "- param set [timbre] <ord> <step>  (s)\n"
                            "- param get [timbre] <ord>  (g)\n"
                            "- wave <target> <bytes>  push a user table\n"
                            "- write <target>\n"
                            "- ls [path] / sdls [path]  list a directory\n"
                            "- cd [path]  change directory\n"
                            "- pwd  print working directory\n"
                            "- firmware dump  send the running firmware as a flashable bin\n"
                            "- firmware flash  reboot to the bootloader and flash 0:/FIRMWARE.BIN\n"
                            "- del <path>  delete a file\n"
                            "- mkdir <path>  create a directory\n"
                            "- rmdir <path>  remove an empty directory\n"
                            "- push <remote> <bytes>  upload a file, then raw bytes\n"
                            "- pull <path>  send a file to the host\n"
                            "- sdprof [on|off|reset]  worst FatFs call durations\n"
                            "- usbdrops [reset]  frames lost in the USB audio paths\n"
                            "- ps / shot  raw screenshot\n"
                            "- pc  compressed screenshot\n"
                            "- send 0x18 (CAN) to cancel a pull/dump/ls/shot\n"
                            "E <timbre> <ord> <step>  event stream\n"
                            "N <kind> <timbre>  state change (load/engine/name)\n"
                            "OK\n";

void cmdHelp() {
    sendStr(kHelp);
}

const char* modeName(SynthEditMode mode) {
    switch (mode) {
    case SYNTH_MODE_MIXER:
        return "mixer";
    case SYNTH_MODE_EDITOR:
        return "editor";
    case SYNTH_MODE_MENU:
        return "menu";
    case SYNTH_MODE_SEQUENCER:
        return "sequencer";
    case SYNTH_MODE_REINIT_TFT:
        return "reinit";
    default:
        return "unknown";
    }
}

void cmdStatus() {
    int timbre = synthState.getCurrentTimbre();
    const char* preset = synthState.getTimbreName(timbre);
    uint8_t audioMode = synthState.fullState_.midiConfigValue[MIDICONFIG_USB_AUDIO];

    writer.reset();
    writer.str("firmware ");
    writer.str(PFM3_FIRMWARE_VERSION);
    writer.ch('\n');
    writer.str("mode ");
    writer.str(modeName(synthState.getSynthMode()));
    writer.ch('\n');
    writer.str("timbre ");
    writer.u32((uint32_t)(timbre + 1));
    writer.ch('\n');
    writer.str("preset ");
    if (preset != nullptr && *preset != 0) {
        for (const char* p = preset; *p != 0 && (p - preset) < 12; ++p) {
            char c = *p;
            if (c < 32 || c > 126) {
                c = '?';
            }
            writer.ch(c);
        }
    } else {
        writer.str("-");
    }
    writer.ch('\n');
    writer.str("usb_audio ");
    writer.str(audioMode == 2 ? "2/6 16b" : "2/2 24b");
    writer.ch('\n');
    writer.str("OK\n");
    sendWriter();
}

void cmdStats() {
    writer.reset();
    writer.str("cpu_pct ");
    writer.f1(synth.getCpuUsage());
    writer.ch('\n');
    writer.str("voices ");
    writer.u32(synth.getNumberOfPlayingVoices());
    writer.ch('\n');
    writer.str("tft_errors ");
    writer.u32((uint32_t)ili9341NumberOfErrors);
    writer.ch('\n');
    writer.str("OK\n");
    sendWriter();
}


// Resolve `arg` against the console cwd into `out` ("0:/..." form). Handles
// absolute paths ("0:/x", "/x") and "." / ".." components. Returns false on
// overflow.
bool resolvePath(const char* arg, char* out) {
    char tmp[kPathMax];
    uint16_t n = 0;
    bool absolute = (arg[0] == '/' || (arg[0] == '0' && arg[1] == ':'));
    const char* p = arg;
    if (absolute) {
        if (p[0] == '0' && p[1] == ':') {
            p += 2;
        }
        tmp[n++] = '0';
        tmp[n++] = ':';
    } else {
        while (consoleCwd[n] != 0 && n < kPathMax - 1) {
            tmp[n] = consoleCwd[n];
            ++n;
        }
    }
    while (*p != 0) {
        while (*p == '/') {
            ++p;
        }
        if (*p == 0) {
            break;
        }
        const char* start = p;
        uint16_t len = 0;
        while (p[len] != 0 && p[len] != '/') {
            ++len;
        }
        if (len == 1 && start[0] == '.') {
            // current directory: no-op
        } else if (len == 2 && start[0] == '.' && start[1] == '.') {
            // pop last component, but never above the root
            if (n > 2) {
                while (n > 2 && tmp[n - 1] != '/') {
                    --n;
                }
                if (n > 2) {
                    --n;
                }
            }
        } else {
            if (n + 1 + len >= kPathMax) {
                return false;
            }
            tmp[n++] = '/';
            for (uint16_t i = 0; i < len; ++i) {
                tmp[n++] = start[i];
            }
        }
        p += len;
    }
    if (n == 0) {
        tmp[n++] = '0';
        tmp[n++] = ':';
    }
    if (n == 2) {
        tmp[n++] = '/';
    }
    tmp[n] = 0;
    memcpy(out, tmp, (size_t)n + 1);
    return true;
}

// Extract the first whitespace-delimited token of `arg` into `out`.
void parsePathToken(const char* arg, char* out, uint16_t max) {
    const char* p = arg;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    uint16_t n = 0;
    while (*p != 0 && *p != ' ' && *p != '\t' && n < max - 1) {
        out[n++] = *p++;
    }
    out[n] = 0;
}

// Tell the engines that `fullPath` changed. The path passed to the engines is
// relative to the volume root (e.g. "samples/kick.wav").
void notifyFileChanged(FileChangeType type, const char* fullPath) {
    int s = (fullPath[0] == '0' && fullPath[1] == ':') ? 2 : 0;
    while (fullPath[s] == '/') {
        ++s;
    }
    char rel[kPathMax];
    int k = 0;
    while (fullPath[s] != 0 && k < kPathMax - 1) {
        rel[k++] = fullPath[s++];
    }
    rel[k] = 0;
    SynthEngineFactory::notifyFileChanged(type, rel);
}

void startLs(const char* arg) {
    char raw[kPathMax];
    parsePathToken(arg, raw, sizeof(raw));
    if (raw[0] == 0) {
        // No argument: list the current directory.
        memcpy(raw, consoleCwd, sizeof(raw));
    }
    if (!resolvePath(raw, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    FRESULT fr = f_opendir(&navDir, consolePath);
    if (fr != FR_OK) {
        writer.reset();
        writer.str("ERR opendir fr=");
        writer.u32((uint32_t)fr);
        writer.ch('\n');
        sendWriter();
        return;
    }
    memcpy(lsPath, consolePath, sizeof(lsPath));
    lsActive = true;
    lsFirst = true;
}

void buildLsBatch() {
    writer.reset();
    if (lsFirst) {
        writer.str("dir ");
        writer.str(lsPath);
        writer.ch('\n');
        lsFirst = false;
    }
    while (writer.remaining() > 160) {
        FRESULT fr = f_readdir(&navDir, &lsInfo);
        if (fr != FR_OK) {
            f_closedir(&navDir);
            lsActive = false;
            writer.str("ERR readdir fr=");
            writer.u32((uint32_t)fr);
            writer.ch('\n');
            break;
        }
        if (lsInfo.fname[0] == 0) {
            f_closedir(&navDir);
            lsActive = false;
            writer.str("OK\n");
            break;
        }
        if (lsInfo.fattrib & AM_DIR) {
            writer.str("d ");
            writer.str(lsInfo.fname);
            writer.str("/\n");
        } else {
            writer.str("f ");
            writer.str(lsInfo.fname);
            writer.ch(' ');
            writer.u32((uint32_t)lsInfo.fsize);
            writer.ch('\n');
        }
    }
    sendWriter();
}

void cmdPwd() {
    writer.reset();
    writer.str(consoleCwd);
    writer.ch('\n');
    writer.str("OK\n");
    sendWriter();
}

void cmdCd(const char* arg) {
    char raw[kPathMax];
    parsePathToken(arg, raw, sizeof(raw));
    if (raw[0] == 0) {
        // No argument: go to the root.
        raw[0] = '0';
        raw[1] = ':';
        raw[2] = '/';
        raw[3] = 0;
    }
    if (!resolvePath(raw, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    FRESULT fr = f_opendir(&navDir, consolePath);
    if (fr != FR_OK) {
        writer.reset();
        writer.str("ERR cd fr=");
        writer.u32((uint32_t)fr);
        writer.ch('\n');
        sendWriter();
        return;
    }
    f_closedir(&navDir);
    memcpy(consoleCwd, consolePath, sizeof(consoleCwd));
    sendStr("OK\n");
}

void cmdDel(const char* arg) {
    char raw[kPathMax];
    parsePathToken(arg, raw, sizeof(raw));
    if (raw[0] == 0) {
        sendStr("ERR usage: del <path>\n");
        return;
    }
    if (!resolvePath(raw, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    // Files only: directories are removed with rmdir.
    FRESULT st = f_stat(consolePath, &lsInfo);
    if (st == FR_OK && (lsInfo.fattrib & AM_DIR)) {
        sendStr("ERR not a file, use rmdir\n");
        return;
    }
    FRESULT fr = f_unlink(consolePath);
    if (fr != FR_OK) {
        writer.reset();
        writer.str("ERR unlink fr=");
        writer.u32((uint32_t)fr);
        writer.ch('\n');
        sendWriter();
        return;
    }
    notifyFileChanged(FileChangeType::Deleted, consolePath);
    sendStr("OK\n");
}

void cmdMkdir(const char* arg) {
    char raw[kPathMax];
    parsePathToken(arg, raw, sizeof(raw));
    if (raw[0] == 0) {
        sendStr("ERR usage: mkdir <path>\n");
        return;
    }
    if (!resolvePath(raw, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    FRESULT fr = f_mkdir(consolePath);
    if (fr != FR_OK) {
        writer.reset();
        writer.str("ERR mkdir fr=");
        writer.u32((uint32_t)fr);
        writer.ch('\n');
        sendWriter();
        return;
    }
    sendStr("OK\n");
}

void cmdRmdir(const char* arg) {
    char raw[kPathMax];
    parsePathToken(arg, raw, sizeof(raw));
    if (raw[0] == 0) {
        sendStr("ERR usage: rmdir <path>\n");
        return;
    }
    if (!resolvePath(raw, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    FRESULT st = f_stat(consolePath, &lsInfo);
    if (st != FR_OK) {
        writer.reset();
        writer.str("ERR rmdir fr=");
        writer.u32((uint32_t)st);
        writer.ch('\n');
        sendWriter();
        return;
    }
    if (!(lsInfo.fattrib & AM_DIR)) {
        sendStr("ERR not a directory\n");
        return;
    }
    FRESULT fr = f_unlink(consolePath);
    if (fr != FR_OK) {
        writer.reset();
        writer.str("ERR rmdir fr=");
        writer.u32((uint32_t)fr);
        writer.ch('\n');
        sendWriter();
        return;
    }
    sendStr("OK\n");
}

// Build "<dir>/PFM3.TMP" next to `target`, so the final rename stays inside one
// directory. A cancelled upload then never touches the destination file.
bool buildTempPath(const char* target, char* out) {
    const char* slash = nullptr;
    for (const char* p = target; *p != 0; ++p) {
        if (*p == '/') {
            slash = p;
        }
    }
    uint16_t prefix = (uint16_t)((slash == nullptr) ? 0 : (slash - target + 1));
    static const char kTempName[] = "PFM3.TMP";
    if (prefix + sizeof(kTempName) > kPathMax) {
        return false;
    }
    memcpy(out, target, prefix);
    memcpy(out + prefix, kTempName, sizeof(kTempName));
    return true;
}

// Move the finished temporary file onto the destination.
FRESULT commitPush(const char* tempPath, const char* targetPath) {
    if (f_stat(targetPath, &lsInfo) == FR_OK) {
        f_unlink(targetPath);
    }
    return f_rename(tempPath, targetPath);
}

void cmdPushFile(const char* arg) {
    const char* p = arg;
    char name[kPathMax];
    uint16_t n = 0;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    while (*p != 0 && *p != ' ' && *p != '\t' && n < (int)sizeof(name) - 1) {
        name[n++] = *p++;
    }
    name[n] = 0;
    uint32_t bytes = 0;
    if (n == 0 || !parseUintToken(p, &bytes) || *p != 0) {
        sendStr("ERR usage: push <remote> <bytes>\n");
        return;
    }
    if (bytes > kFilePushMaxBytes) {
        sendStr("ERR push too big\n");
        return;
    }
    if (filePushActive || filePullActive) {
        sendStr("ERR busy\n");
        return;
    }
    if (!resolvePath(name, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    // Does the target already exist? (determines Added vs Updated)
    FileChangeType changeType = FileChangeType::Added;
    if (f_stat(consolePath, &lsInfo) == FR_OK) {
        changeType = FileChangeType::Updated;
    }
    memcpy(filePushTarget, consolePath, sizeof(filePushTarget));
    if (!buildTempPath(consolePath, fileXferPath)) {
        sendStr("ERR path too long\n");
        return;
    }
    if (f_open(&fileXferFile, fileXferPath, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
        sendStr("ERR open\n");
        return;
    }
    filePushRemaining = bytes;
    if (bytes == 0) {
        FRESULT fr = f_close(&fileXferFile);
        if (fr == FR_OK) {
            fr = commitPush(fileXferPath, filePushTarget);
        }
        if (fr != FR_OK) {
            f_unlink(fileXferPath);
            sendStr(kErrSd);
        } else {
            notifyFileChanged(changeType, filePushTarget);
            sendStr("PUSH 0\nOK\n");
        }
        return;
    }
    filePushLastMs = HAL_GetTick();
    filePushActive = true;
    filePushChangeType = changeType;
    writer.reset();
    writer.str("PUSH ");
    writer.u32(bytes);
    writer.ch('\n');
    sendWriter();
}

void processFilePush() {
    if (!filePushActive) {
        return;
    }
    uint32_t now = HAL_GetTick();
    uint32_t available = tud_cdc_available();
    if (available == 0) {
        if (now - filePushLastMs > kIdleMs) {
            cancelTransfer(kErrCancelled);
        }
        return;
    }
    uint32_t toRead = available > kFileChunk ? kFileChunk : available;
    if (toRead > filePushRemaining) {
        toRead = filePushRemaining;
    }
    uint32_t n = tud_cdc_read(fileXferBuf, toRead);
    if (n == 0) {
        return;
    }
    filePushLastMs = now;
    UINT written = 0;
    if (f_write(&fileXferFile, fileXferBuf, n, &written) != FR_OK || written != n) {
        f_close(&fileXferFile);
        f_unlink(fileXferPath);
        filePushActive = false;
        sendStr("ERR write\n");
        return;
    }
    filePushRemaining -= n;
    if (filePushRemaining == 0) {
        FRESULT fr = f_close(&fileXferFile);
        filePushActive = false;
        if (fr == FR_OK) {
            fr = commitPush(fileXferPath, filePushTarget);
        }
        if (fr != FR_OK) {
            f_unlink(fileXferPath);
            sendStr(kErrSd);
        } else {
            notifyFileChanged(filePushChangeType, filePushTarget);
            sendStr("OK\n");
        }
    }
}

void cmdPull(const char* arg) {
    char name[kPathMax];
    parsePathToken(arg, name, sizeof(name));
    if (name[0] == 0) {
        sendStr("ERR usage: pull <path>\n");
        return;
    }
    if (filePushActive || filePullActive) {
        sendStr("ERR busy\n");
        return;
    }
    if (!resolvePath(name, consolePath)) {
        sendStr("ERR path too long\n");
        return;
    }
    if (f_open(&fileXferFile, consolePath, FA_READ) != FR_OK) {
        sendStr("ERR open\n");
        return;
    }
    uint32_t size = (uint32_t)f_size(&fileXferFile);
    if (size == 0) {
        f_close(&fileXferFile);
        sendStr("PULL 0\nOK\n");
        return;
    }
    filePullRemaining = size;
    filePullLastMs = HAL_GetTick();
    filePullActive = true;
    writer.reset();
    writer.str("PULL ");
    writer.u32(size);
    writer.ch('\n');
    sendWriter();
}

void processPull() {
    if (!filePullActive) {
        return;
    }
    uint32_t now = HAL_GetTick();
    uint32_t available = tud_cdc_write_available();
    if (available == 0) {
        if (now - filePullLastMs > kIdleMs) {
            cancelTransfer(kErrCancelled);
        }
        return;
    }
    uint32_t toRead = available > kFileChunk ? kFileChunk : available;
    if (toRead > filePullRemaining) {
        toRead = filePullRemaining;
    }
    UINT br = 0;
    if (f_read(&fileXferFile, fileXferBuf, toRead, &br) != FR_OK) {
        f_close(&fileXferFile);
        filePullActive = false;
        sendStr("ERR read\n");
        return;
    }
    uint32_t written = tud_cdc_write(fileXferBuf, br);
    tud_cdc_write_flush();
    if (written < br) {
        // Rewind the bytes the host did not accept yet.
        f_lseek(&fileXferFile, f_tell(&fileXferFile) - (FSIZE_t)(br - written));
    }
    filePullLastMs = now;
    filePullRemaining -= written;
    if (filePullRemaining == 0) {
        f_close(&fileXferFile);
        filePullActive = false;
        sendStr("OK\n");
    }
}

void startPresetDump(int timbre) {
    uint16_t count = (uint16_t)(engineParamCount(engineForTimbre(timbre)) + commonParamCount());
    dumpActive = true;
    dumpKind = DUMP_PARAM;
    dumpTimbre = (int8_t)timbre;
    dumpOrdinal = 0;
    dumpCount = count;
    dumpStage = DUMP_STAGE_PARAMS;
    writer.reset();
    writer.str("D ");
    writer.u32((uint32_t)(timbre + 1));
    writer.ch(' ');
    writer.u32((uint32_t)count);
    writer.str(" preset\n");
    sendWriter();
}

void startTextDump(uint8_t target) {
    uint16_t count = 0;
    if (target == 10) {
        count = NUMBER_OF_TIMBRES;
    } else if (target == 11) {
        count = 14 + GLOBALFX_PARAMS_SIZE + NUMBER_OF_TIMBRES * 15;
    } else if (target == 12) {
        count = MIDICONFIG_SIZE + 12;
    } else if (target == 13) {
        // Only instruments whose meter is above the -60 dB floor.
        dumpMeterCount = 0;
        for (int t = 0; t < NUMBER_OF_TIMBRES; ++t) {
            float level = synth.getCompInstrument(t).getCurrentVolume();
            if (synthState.mixerState_.instrumentState_[t].numberOfVoices == 0) {
                level = -(float)METER_DB_RANGE;
            }
            if (level > -(float)METER_DB_RANGE) {
                dumpMeterTimbres[dumpMeterCount++] = (uint8_t)t;
            }
        }
        count = dumpMeterCount;
    } else {
        sendStr(kErrDumpTarget);
        return;
    }
    dumpActive = true;
    dumpKind = DUMP_TEXT;
    dumpTarget = target;
    dumpCount = count;
    dumpOrdinal = 0;
    dumpStage = DUMP_STAGE_TEXT;
    writer.reset();
    writer.str("D ");
    writer.u32((uint32_t)target);
    writer.ch(' ');
    writer.u32((uint32_t)count);
    writer.str(" text\n");
    sendWriter();
}

void startUserDump(uint8_t target) {
    uint16_t count = 0;
    if (target >= 21 && target <= 26) {
        count = (uint16_t)(waveTables[target - 21 + 8].max + 1);
        dumpKind = DUMP_WAVE;
    } else if (target >= 31 && target <= 34) {
        count = 64;
        dumpKind = DUMP_ENV;
    } else if (target >= 41 && target <= 46) {
        count = (uint16_t)(waveTables[target - 41].max + 1);
        dumpKind = DUMP_BUILTIN;
    } else {
        sendStr(kErrDumpTarget);
        return;
    }
    dumpActive = true;
    dumpTarget = target;
    dumpCount = count;
    dumpOrdinal = 0;
    dumpStage = DUMP_STAGE_USER_NAME;
    writer.reset();
    writer.str("D ");
    writer.u32((uint32_t)target);
    writer.ch(' ');
    writer.u32((uint32_t)count);
    writer.str((dumpKind == DUMP_ENV) ? " env\n" : " wave\n");
    sendWriter();
}

void cmdDump(const char* arg) {
    DumpTarget target;
    switch (parseDumpTarget(arg, &target)) {
    case DumpTargetParse::OK:
        if (target.kind == DUMP_PARAM) {
            startPresetDump((int)target.index);
        } else if (target.kind == DUMP_TEXT) {
            startTextDump(target.target);
        } else if (target.kind == DUMP_WAVE || target.kind == DUMP_ENV || target.kind == DUMP_BUILTIN) {
            startUserDump(target.target);
        } else {
            sendStr(kErrDumpTarget);
        }
        return;
    case DumpTargetParse::RESERVED:
        sendStr(kErrReserved);
        return;
    default:
        sendStr(kErrDumpTarget);
        return;
    }
}

// Size of the flash image, computed the way `objcopy -O binary` does it: from
// the application base up to the end of the load image of .data.
uint32_t firmwareImageSize() {
    return (uint32_t)(_sidata - reinterpret_cast<const uint8_t*>(kFirmwareBase)) + (uint32_t)(_edata - _sdata);
}

void startFirmwareDump() {
    firmwareOffset = 0;
    firmwareCrc = 0xFFFFFFFFu;
    dumpActive = true;
    dumpKind = DUMP_FIRMWARE;
    writer.reset();
    writer.str("FW ");
    writer.u32(firmwareImageSize());
    writer.ch(' ');
    writer.str(PFM3_FIRMWARE_VERSION);
    writer.ch('\n');
    sendWriter();
}

void cmdFirmware(const char* arg) {
    while (*arg == ' ' || *arg == '\t') {
        ++arg;
    }
    if (strcmp(arg, "dump") == 0) {
        startFirmwareDump();
    } else if (strcmp(arg, "flash") == 0) {
        // No validation here: the bootloader verifies the file and its CRC.
        pfm3RequestFirmwareUpdate();
        sendStr("OK flashing\n");
        rebootPending = true;
    } else {
        sendStr("ERR usage: firmware dump|flash\n");
    }
}

void finalizeBuiltinWaveform(int index, int sampleCount) {
    waveTables[index].max = sampleCount - 1;
    waveTables[index].precomputedValue = (float)sampleCount * waveTables[index].useFreq * PREENFM_FREQUENCY_INVERSED;
    waveTables[index].phaseMul = 1.f / (float)sampleCount;
    if (index == 0) {
        sinTableSize = (uint16_t)sampleCount;
    }
}

void cmdWave(const char* arg) {
    const char* p = arg;
    uint32_t target = 0;
    uint32_t bytes = 0;
    if (!parseUintToken(p, &target) || !parseUintToken(p, &bytes) || *p != 0) {
        sendStr("ERR usage: p <target> <bytes>\n");
        return;
    }

    DumpKind kind;
    uint16_t sampleCount;
    if (target >= 21 && target <= 26) {
        if (bytes < 4 + 32 * 4 || bytes > 4 + 1024 * 4 || ((bytes - 4) & 3) != 0) {
            sendStr(kErrPushSize);
            return;
        }
        kind = DUMP_WAVE;
        sampleCount = (uint16_t)((bytes - 4) / 4);
    } else if (target >= 31 && target <= 34) {
        if (bytes != 260) {
            sendStr(kErrPushSize);
            return;
        }
        kind = DUMP_ENV;
        sampleCount = 64;
    } else if (isBuiltinTarget(target)) {
        const int index = (int)(target - 41);
        const uint32_t samples = (bytes - 4) / 4;
        if (bytes < 4 + 8 * 4 || ((bytes - 4) & 3) != 0 || samples > (uint32_t)builtinCapacity(index) || !isPowerOfTwo(samples)) {
            sendStr(kErrPushSize);
            return;
        }
        kind = DUMP_BUILTIN;
        sampleCount = (uint16_t)samples;
    } else {
        sendStr(kErrPushTarget);
        return;
    }

    if (pushActive) {
        sendStr("ERR busy\n");
        return;
    }

    pushActive = true;
    pushTarget = (uint8_t)target;
    pushKind = kind;
    pushRemaining = (uint16_t)bytes;
    pushNameFill = 0;
    pushFloatFill = 0;
    pushSampleIndex = 0;
    pushSampleCount = sampleCount;
    pushLastMs = HAL_GetTick();

    writer.reset();
    writer.str("P ");
    writer.u32(target);
    writer.ch(' ');
    writer.u32(bytes);
    writer.str(kind == DUMP_ENV ? " env\n" : " wave\n");
    sendWriter();
}

void cmdWrite(const char* arg) {
    if (*arg == 0) {
        sendStr("ERR usage: w <target>\n");
        return;
    }

    const char* p = arg;
    uint32_t target = 0;
    if (!parseUintToken(p, &target) || *p != 0) {
        sendStr(kErrTarget);
        return;
    }

    if (isBuiltinTarget(target)) {
        sendStr(kErrCannotSave);
        return;
    }

    Storage* storage = synthState.getStorage();
    bool ok;
    if (target >= 21 && target <= 26) {
        ok = storage->getUserWaveform()->saveUserWaveform((int)(target - 21));
    } else if (target >= 31 && target <= 34) {
        ok = storage->getUserEnvCurve()->saveUserEnvCurve((int)(target - 31));
    } else {
        sendStr(kErrTarget);
        return;
    }

    sendStr(ok ? "OK\n" : kErrSd);
}

void cmdShortSet(const char* arg) {
    const char* p = arg;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    if (!parseUintToken(p, &a) || *p == 0) {
        sendStr("ERR usage: param set [timbre] <ord> <step>\n");
        return;
    }
    if (!parseUintToken(p, &b)) {
        sendStr("ERR usage: param set [timbre] <ord> <step>\n");
        return;
    }
    uint32_t ord = 0;
    uint32_t step = 0;
    bool hasTimbre = false;
    uint32_t timbreValue = 0;
    if (*p == 0) {
        ord = a;
        step = b;
    } else {
        if (!parseUintToken(p, &c) || *p != 0) {
            sendStr("ERR usage: param set [timbre] <ord> <step>\n");
            return;
        }
        hasTimbre = true;
        timbreValue = a;
        ord = b;
        step = c;
    }
    int timbre;
    if (!resolveTimbre(timbreValue, hasTimbre, &timbre)) {
        return;
    }
    SynthEngine* engine = engineForTimbre(timbre);
    const uint16_t engineCount = engineParamCount(engine);

    if (ord >= engineCount) {
        // Shared (Arp/Fx/name) parameters: same ordinal range for every engine.
        CommonParamId cid = commonParamFromOrdinal((uint16_t)ord);
        if (cid == COMMON_PARAM_NONE) {
            sendStr("ERR param\n");
            return;
        }
        ConsoleParamDesc d = commonAsConsoleDesc(cid);
        float value = decodeWire(d, (uint16_t)step);
        if (value < d.min) {
            value = d.min;
        }
        if (value > d.max) {
            value = d.max;
        }
        if (engine != nullptr && engine->consoleCommonParamSet((uint16_t)cid, value)) {
            sendStr("OK\n");
            return;
        }
        // Generic path: write the owner (TimbreSharedParams) and propagate.
        Timbre* target = synthState.getTimbre(timbre);
        if (commonBlockOf(cid) == (uint8_t)CommonBlock::PresetName) {
            int character = (int)(value + 0.5f);
            character = character < 32 ? 32 : (character > 126 ? 126 : character);
            target->setPresetNameChar(commonFieldOf(cid), (char)character);
        } else {
            float oldValue = commonGetParam(target->sharedParams(), cid);
            commonSetParam(target->sharedParams(), cid, value);
            if (oldValue != value) {
                synthState.propagateNewEngineParamValueFromExternal(timbre, (int)cid, CONTEXT_COMMON, oldValue, value);
            }
        }
        sendStr("OK\n");
        return;
    }

    ConsoleParamDesc d;
    if (engine == nullptr || !engine->consoleParamDesc((uint16_t)ord, d)) {
        sendStr("ERR param\n");
        return;
    }
    if ((d.flags & CONSOLE_PARAM_READ_ONLY) != 0) {
        sendStr("ERR param\n");
        return;
    }
    float value = decodeWire(d, (uint16_t)step);
    if (value < d.min) {
        value = d.min;
    }
    if (value > d.max) {
        value = d.max;
    }
    if (!engine->consoleParamSet((uint16_t)ord, value)) {
        // Generic path: the engine takes its parameters through the MIDI/UI
        // propagation instead of a direct write.
        float oldValue = engine->consoleParamValue((uint16_t)ord);
        synthState.propagateNewEngineParamValueFromExternal(timbre, (int)d.id, (int)d.context, oldValue, value);
    }
    sendStr("OK\n");
}

void cmdShortGet(const char* arg) {
    const char* p = arg;
    uint32_t a;
    uint32_t b;
    if (!parseUintToken(p, &a)) {
        sendStr("ERR usage: param get [timbre] <ord>\n");
        return;
    }
    uint32_t ord = 0;
    bool hasTimbre = false;
    uint32_t timbreValue = 0;
    if (*p == 0) {
        ord = a;
    } else {
        if (!parseUintToken(p, &b) || *p != 0) {
            sendStr("ERR usage: param get [timbre] <ord>\n");
            return;
        }
        hasTimbre = true;
        timbreValue = a;
        ord = b;
    }
    int timbre;
    if (!resolveTimbre(timbreValue, hasTimbre, &timbre)) {
        return;
    }
    SynthEngine* engine = engineForTimbre(timbre);
    const uint16_t engineCount = engineParamCount(engine);

    ConsoleParamDesc d;
    float value;
    if (ord >= engineCount) {
        CommonParamId cid = commonParamFromOrdinal((uint16_t)ord);
        if (cid == COMMON_PARAM_NONE) {
            sendStr("ERR param\n");
            return;
        }
        d = commonAsConsoleDesc(cid);
        const TimbreSharedParams& shared = synthState.getTimbre(timbre)->sharedParams();
        value = commonGetParam(shared, cid);
    } else {
        if (engine == nullptr || !engine->consoleParamDesc((uint16_t)ord, d)) {
            sendStr("ERR param\n");
            return;
        }
        value = engine->consoleParamValue((uint16_t)ord);
    }

    uint16_t wireValue = encodeWire(d, value);
    writer.reset();
    writer.str("V ");
    writer.u32((uint32_t)(timbre + 1));
    writer.ch(' ');
    writer.u32(ord);
    writer.ch(' ');
    writer.u32((uint32_t)wireValue);
    writer.str("\nOK\n");
    sendWriter();
}

void cmdParam(char* arg) {
    char* sub = arg;
    char* p = sub;
    while (*p != 0 && *p != ' ' && *p != '\t') {
        ++p;
    }
    if (*p != 0) {
        *p++ = 0;
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
    }
    char* rest = p;
    char* end = rest + strlen(rest);
    while (end > rest && (end[-1] == ' ' || end[-1] == '\t')) {
        --end;
    }
    *end = 0;

    if (equalIgnoreCase(sub, "dump")) {
        sendStr("ERR param dump removed, use dump\n");
        return;
    }
    if (equalIgnoreCase(sub, "watch") || equalIgnoreCase(sub, "unwatch")) {
        sendStr("ERR watch removed, use dump\n");
        return;
    }
    if (equalIgnoreCase(sub, "set")) {
        cmdShortSet(rest);
        return;
    }
    if (equalIgnoreCase(sub, "get")) {
        cmdShortGet(rest);
        return;
    }

    writer.reset();
    writer.str("ERR unknown param command: ");
    writer.str(sub);
    writer.ch('\n');
    sendWriter();
}

void startShot(uint32_t now, bool rle) {
    if (!tud_cdc_connected()) {
        return;
    }
    if (!PFM_IS_DMA2D_READY()) {
        shotPending = true;
        shotPendingRle = rle;
        shotPendingSince = now;
        return;
    }

    __DSB();
    shotRle = rle;
    shotOffset = 0;
    holdScreen = true;
    lastProgress = now;
    outState = OUT_SHOT_HEADER;
    if (rle) {
        rlePixel = 0;
        rleColor = 0;
        rleCount = 0;
        rleHaveRun = false;
        rleDone = false;
        outPtr = kShotRleHeader;
        outRemaining = (uint16_t)(sizeof(kShotRleHeader) - 1);
    } else {
        outPtr = kShotHeader;
        outRemaining = (uint16_t)(sizeof(kShotHeader) - 1);
    }
}

void sendShotBody(uint32_t now) {
    uint32_t available = tud_cdc_write_available();
    if (available < 2) {
        if (now - lastProgress > kIdleMs) {
            cancelTransfer(kErrCancelled);
        }
        return;
    }

    uint32_t remaining = kShotBytes - shotOffset;
    uint32_t count = available;
    if (count > sizeof(shotChunk)) {
        count = sizeof(shotChunk);
    }
    if (count > remaining) {
        count = remaining;
    }
    count &= ~1u;
    if (count == 0) {
        return;
    }

    const uint8_t* src = reinterpret_cast<const uint8_t*>(tftMemory) + shotOffset;
    for (uint32_t i = 0; i < count; ++i) {
        shotChunk[i] = src[i];
    }

    uint32_t written = tud_cdc_write(shotChunk, count);
    written &= ~1u;
    if (written > 0) {
        shotOffset += written;
        lastProgress = now;
    }
    tud_cdc_write_flush();

    if (shotOffset >= kShotBytes) {
        holdScreen = false;
        outState = OUT_SHOT_OK;
        outPtr = "OK\n";
        outRemaining = 3;
        lastProgress = now;
    } else if (now - lastProgress > kIdleMs) {
        abortOutput();
    }
}

void sendShotRleBatch() {
    writer.reset();
    while (writer.remaining() >= 3) {
        if (!rleHaveRun) {
            if (rlePixel >= kShotPixels) {
                break;
            }
            rleColor = tftMemory[rlePixel];
            rleCount = 1;
            rleHaveRun = true;
            ++rlePixel;
            continue;
        }
        if (rlePixel < kShotPixels && tftMemory[rlePixel] == rleColor && rleCount < 255) {
            ++rleCount;
            ++rlePixel;
            continue;
        }
        writer.ch((char)rleCount);
        writer.u16le(rleColor);
        rleHaveRun = false;
    }
    if (rlePixel >= kShotPixels && !rleHaveRun) {
        if (writer.remaining() >= 3) {
            writer.str("OK\n");
            rleDone = true;
            holdScreen = false;
        }
    }
    if (writer.size() > 0) {
        sendWriter();
        outState = OUT_RLE_TEXT;
    } else if (rleDone) {
        outState = OUT_IDLE;
    }
}

void executeLine() {
    char* cmd = line;
    while (*cmd == ' ' || *cmd == '\t') {
        ++cmd;
    }
    if (*cmd == 0) {
        return;
    }

    char* arg = cmd;
    while (*arg != 0 && *arg != ' ' && *arg != '\t') {
        ++arg;
    }
    if (*arg != 0) {
        *arg++ = 0;
        while (*arg == ' ' || *arg == '\t') {
            ++arg;
        }
    }
    for (char* p = cmd; *p != 0; ++p) {
        if (*p >= 'A' && *p <= 'Z') {
            *p = (char)(*p + ('a' - 'A'));
        }
    }

    if (strcmp(cmd, "ps") == 0) {
        if (*arg != 0) {
            errArg("ps");
        } else {
            startShot(HAL_GetTick(), false);
        }
    } else if (strcmp(cmd, "pc") == 0) {
        if (*arg != 0) {
            errArg("pc");
        } else {
            startShot(HAL_GetTick(), true);
        }
    } else if (strcmp(cmd, "shot") == 0) {
        if (*arg != 0) {
            errArg("shot");
        } else {
            startShot(HAL_GetTick(), false);
        }
    } else if (strcmp(cmd, "dump") == 0) {
        cmdDump(arg);
    } else if (strcmp(cmd, "wave") == 0) {
        cmdWave(arg);
    } else if (strcmp(cmd, "push") == 0) {
        cmdPushFile(arg);
    } else if (strcmp(cmd, "pull") == 0) {
        cmdPull(arg);
    } else if (strcmp(cmd, "ls") == 0) {
        startLs(arg);
    } else if (strcmp(cmd, "sdls") == 0) {
        // Legacy alias: default to the sample folder when no path is given.
        const char* a = arg;
        while (*a == ' ' || *a == '\t') {
            ++a;
        }
        startLs(*a == 0 ? "0:/samples" : arg);
    } else if (strcmp(cmd, "cd") == 0) {
        cmdCd(arg);
    } else if (strcmp(cmd, "pwd") == 0) {
        if (*arg != 0) {
            errArg("pwd");
        } else {
            cmdPwd();
        }
    } else if (strcmp(cmd, "firmware") == 0) {
        cmdFirmware(arg);
    } else if (strcmp(cmd, "del") == 0) {
        cmdDel(arg);
    } else if (strcmp(cmd, "mkdir") == 0) {
        cmdMkdir(arg);
    } else if (strcmp(cmd, "rmdir") == 0) {
        cmdRmdir(arg);
    } else if (strcmp(cmd, "write") == 0) {
        cmdWrite(arg);
    } else if (strcmp(cmd, "s") == 0) {
        cmdShortSet(arg);
    } else if (strcmp(cmd, "g") == 0) {
        cmdShortGet(arg);
    } else if (strcmp(cmd, "help") == 0) {
        if (*arg != 0) {
            errArg("help");
        } else {
            cmdHelp();
        }
    } else if (strcmp(cmd, "status") == 0) {
        if (*arg != 0) {
            errArg("status");
        } else {
            cmdStatus();
        }
    } else if (strcmp(cmd, "stats") == 0) {
        if (*arg != 0) {
            errArg("stats");
        } else {
            cmdStats();
        }
    } else if (strcmp(cmd, "usbdrops") == 0) {
        if (strcmp(arg, "reset") == 0) {
            usbAudioPlaybackClearDropped();
            usbAudioPlaybackClearStats();
            usbAudioPlaybackClearFifoStats();
            audioStreamClearMisses();
            preenfm3ClearAudioIsrLate();
            usbResetCallCounters();
            sendStr("OK\n");
        } else if (*arg != 0) {
            sendStr("ERR usage: usbdrops [reset]\n");
        } else {
            writer.reset();
            writer.str("pb_dropped=");
            writer.u32(usbAudioPlaybackDropped());
            writer.str("\n pb_underruns=");
            writer.u32(usbAudioPlaybackUnderruns());
            writer.str("\n pb_fill_min=");
            writer.u32(usbAudioPlaybackFillMin());
            writer.str("/");
            writer.u32(usbAudioPlaybackFillTarget());
            writer.str("\n under_gap_max_ms=");
            writer.u32(usbAudioPlaybackUnderGapMaxMs());
            writer.str("\n tap_dropped=");
            writer.u32(usbInputDropped(USB_INPUT_CONSUMER_RECORDER));
            writer.str("\n rom_misses=");
            writer.u32(audioStreamMisses());
            writer.str("\n drain_calls=");
            writer.u32(usbAudioPlaybackDrainCalls());
            writer.str("\n drain_empty=");
            writer.u32(usbAudioPlaybackDrainEmpty());
            writer.str("\n drain_frames=");
            writer.u32(usbAudioPlaybackDrainFrames());
            writer.str("\n drain_empty_run_max=");
            writer.u32(usbAudioPlaybackEmptyRunMax());
            writer.str("\n pb_fifo_full=");
            writer.u32(usbAudioPlaybackFifoFull());
            writer.str("\n pb_fifo_peak=");
            writer.u32(usbAudioPlaybackFifoPeakFrames());
            writer.str("/");
            writer.u32(usbAudioPlaybackFifoDepthFrames());
            writer.str("\n drain_gap_max_ms=");
            writer.u32(usbAudioPlaybackDrainGapMaxMs());
            writer.str("\n out_packets=");
            writer.u32(usbAudioPlaybackOutPackets());
            writer.str("\n out_gap_max_ms=");
            writer.u32(usbAudioPlaybackOutGapMaxMs());
            writer.str("\n sd_hook_calls=");
            writer.u32(usbSdWaitHookCallCount());
            writer.str("\n usb_task_calls=");
            writer.u32(usbTaskCallCount());
            writer.str("\n isr_late=");
            writer.u32(preenfm3AudioIsrLate());
            writer.str("\n isr_max_ms=");
            writer.u32(preenfm3AudioIsrMaxGapMs());
            writer.str("\n isr_calls=");
            writer.u32(preenfm3AudioIsrCalls());
            writer.str("\n isr_per_ms_max=");
            writer.u32(preenfm3AudioIsrPerMsMax());
            writer.str("\n pb_resets=");
            writer.u32(usbAudioPlaybackResetCount());
            writer.str("\n ms=");
            writer.u32(usbAudioPlaybackStatsMs());
            writer.str("\n in_gap_max_ms=");
            writer.u32(usbAudioPlaybackInGapMaxMs());
            writer.str("\nOK\n");
            sendWriter();
        }
    } else if (strcmp(cmd, "sdprof") == 0) {
        if (*arg == 0) {
            // Dump: per operation, worst duration, call count, slow count.
            writer.reset();
            for (int i = 0; i < SD_PROF_COUNT; i++) {
                writer.str(sdProfName(i));
                writer.str(": max=");
                writer.u32(sdProfMaxUs(i) / 1000u);
                writer.str("ms n=");
                writer.u32(sdProfCalls(i));
                writer.str(" slow=");
                writer.u32(sdProfSlow(i));
                writer.str("\n");
            }
            writer.str("OK\n");
            sendWriter();
        } else if (strcmp(arg, "on") == 0) {
            sdProfSetEnabled(1);
            sendStr("OK\n");
        } else if (strcmp(arg, "off") == 0) {
            sdProfSetEnabled(0);
            sendStr("OK\n");
        } else if (strcmp(arg, "reset") == 0) {
            sdProfReset();
            sendStr("OK\n");
        } else {
            sendStr("ERR usage: sdprof [on|off|reset]\n");
        }
    } else if (strcmp(cmd, "param") == 0) {
        if (*arg == 0) {
            sendStr("ERR usage: param set|get ...\n");
        } else {
            cmdParam(arg);
        }
    } else {
        writer.reset();
        writer.str("ERR unknown command: ");
        writer.str(cmd);
        writer.str(", try help\n");
        sendWriter();
    }
}

const char* const kFxNames[GLOBALFX_PARAMS_SIZE] = {"predelayTime", "decay",     "predelayMix", "size",      "diffusion",
                                                    "damping",      "lfoDepth",  "lfoSpeed",    "inputBase", "inputWidth",
                                                    "loopHp",       "notchBase", "notchSpread"};

void writeTrimmed(Writer& w, const char* s, int maxLen) {
    if (s == nullptr || maxLen <= 0) {
        return;
    }
    int len = 0;
    while (len < maxLen && s[len] != 0) {
        ++len;
    }
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
        --len;
    }
    for (int i = 0; i < len; ++i) {
        w.ch(s[i]);
    }
}

void formatMixerField(Writer& line, const MixerInstrumentState& inst, int field) {
    switch (field) {
    case 0:
        line.str("out ");
        line.u32(inst.out);
        break;
    case 1:
        line.str("compressorType ");
        line.u32(inst.compressorType);
        break;
    case 2:
        line.str("midiChannel ");
        line.u32(inst.midiChannel);
        break;
    case 3:
        line.str("firstNote ");
        line.u32(inst.firstNote);
        break;
    case 4:
        line.str("lastNote ");
        line.u32(inst.lastNote);
        break;
    case 5:
        line.str("shiftNote ");
        line.i32(inst.shiftNote);
        break;
    case 6:
        line.str("numberOfVoices ");
        line.u32(inst.numberOfVoices);
        break;
    case 7:
        line.str("scalaEnable ");
        line.u32(inst.scalaEnable);
        break;
    case 8:
        line.str("scalaMapping ");
        line.u32(inst.scalaMapping);
        break;
    case 9:
        line.str("scaleScaleNumber ");
        line.u32(inst.scaleScaleNumber);
        break;
    case 10:
        line.str("scalaScaleFileName ");
        writeTrimmed(line, inst.scalaScaleFileName, 13);
        break;
    case 11:
        line.str("volumeDb ");
        line.i1(inst.volume);
        break;
    case 12:
        line.str("pan ");
        line.i32(inst.pan);
        break;
    case 13:
        line.str("send ");
        line.f2(inst.send);
        break;
    case 14:
        line.str("engine ");
        line.u32(inst.engine);
        break;
    case 15:
        line.str("thresholdDb ");
        line.i32(inst.thresholdDb);
        break;
    }
}

void formatTextLine(Writer& line, uint8_t target, uint16_t index) {
    if (target == 10) {
        if (index >= NUMBER_OF_TIMBRES) {
            return;
        }
        const MixerInstrumentState& inst = synthState.mixerState_.instrumentState_[index];
        line.str("T ");
        line.u32((uint32_t)(index + 1));
        line.ch(' ');
        line.str(SynthEngineFactory::getEngineDisplayName((SynthEngineType)inst.engine));
        line.ch(' ');
        writeTrimmed(line, synthState.getTimbreName((int)index), 13);
        return;
    }
    if (target == 11) {
        const MixerState& ms = synthState.mixerState_;
        const uint16_t globalCount = 14;
        if (index < globalCount) {
            switch (index) {
            case 0:
                line.str("M mix.name ");
                writeTrimmed(line, ms.mixName_, 13);
                break;
            case 1:
                line.str("M mix.currentChannel ");
                line.u32(ms.currentChannel_);
                break;
            case 2:
                line.str("M mix.globalChannel ");
                line.u32(ms.globalChannel_);
                break;
            case 3:
                line.str("M mix.midiThru ");
                line.u32(ms.midiThru_);
                break;
            case 4:
                line.str("M mix.tuning ");
                line.f2(ms.tuning_);
                break;
            case 5:
                line.str("M mix.levelMeterWhere ");
                line.u32(ms.levelMeterWhere_);
                break;
            case 6:
                line.str("M mix.reverbPreset ");
                line.u32(ms.reverbPreset_);
                break;
            case 7:
                line.str("M mix.reverbOutput ");
                line.u32(ms.reverbOutput_);
                break;
            case 8:
                line.str("M mix.reverbLevel ");
                line.f2(ms.reverbLevel_);
                break;
            case 9:
                line.str("M mix.userCC1 ");
                line.u32(ms.userCC_[0]);
                break;
            case 10:
                line.str("M mix.userCC2 ");
                line.u32(ms.userCC_[1]);
                break;
            case 11:
                line.str("M mix.userCC3 ");
                line.u32(ms.userCC_[2]);
                break;
            case 12:
                line.str("M mix.userCC4 ");
                line.u32(ms.userCC_[3]);
                break;
            case 13:
                line.str("M mix.mpeInst1 ");
                line.u32(ms.MPE_inst1_);
                break;
            }
            return;
        }
        uint16_t rel = index - globalCount;
        if (rel < GLOBALFX_PARAMS_SIZE) {
            line.str("M mix.fx.");
            line.str(kFxNames[rel]);
            line.ch(' ');
            line.f2(ms.fxBus_.masterfxConfig_[rel]);
            return;
        }
        rel -= GLOBALFX_PARAMS_SIZE;
        const uint16_t fieldsPerInst = 16;
        uint16_t instIndex = rel / fieldsPerInst;
        uint16_t field = rel % fieldsPerInst;
        if (instIndex >= NUMBER_OF_TIMBRES) {
            return;
        }
        line.str("M mix.inst");
        line.u32((uint32_t)(instIndex + 1));
        line.ch('.');
        formatMixerField(line, ms.instrumentState_[instIndex], field);
        return;
    }
    if (target == 12) {
        const FullState& fs = synthState.fullState_;
        if (index < MIDICONFIG_SIZE) {
            line.str("G ");
            line.str(midiConfig[index].nameInFile);
            line.ch(' ');
            line.u32(fs.midiConfigValue[index]);
            return;
        }
        uint16_t extra = index - MIDICONFIG_SIZE;
        switch (extra) {
        case 0:
            line.str("G preenFMBankNumber ");
            line.u32(fs.preenFMBankNumber);
            break;
        case 1:
            line.str("G preenFMPresetNumber ");
            line.u32(fs.preenFMPresetNumber);
            break;
        case 2:
            line.str("G preenFMMixerNumber ");
            line.u32(fs.preenFMMixerNumber);
            break;
        case 3:
            line.str("G preenFMMixerPresetNumber ");
            line.u32(fs.preenFMMixerPresetNumber);
            break;
        case 4:
            line.str("G preenFMSeqBankNumber ");
            line.u32(fs.preenFMSeqBankNumber);
            break;
        case 5:
            line.str("G preenFMSeqSequencerNumber ");
            line.u32(fs.preenFMSeqSequencerNumber);
            break;
        case 6:
            line.str("G dx7BankNumber ");
            line.u32(fs.dx7BankNumber);
            break;
        case 7:
            line.str("G dx7PresetNumber ");
            line.u32(fs.dx7PresetNumber);
            break;
        case 8:
            line.str("G mixerCurrentEdit ");
            line.u32(fs.mixerCurrentEdit);
            break;
        case 9:
            line.str("G menuCurrentEdit ");
            line.u32(fs.menuCurrentEdit);
            break;
        case 10:
            line.str("G synthMode ");
            line.u32((uint32_t)fs.synthMode);
            break;
        case 11:
            line.str("G currentTimbre ");
            line.u32((uint32_t)(synthState.getCurrentTimbre() + 1));
            break;
        }
        return;
    }
    if (target == 13) {
        if (index >= dumpMeterCount) {
            return;
        }
        const int t = dumpMeterTimbres[index];
        float level = synth.getCompInstrument(t).getCurrentVolume();
        if (synthState.mixerState_.instrumentState_[t].numberOfVoices == 0) {
            level = -(float)METER_DB_RANGE;
        }
        float gr = synth.getCompInstrument(t).getCurrentGainReduction();
        line.str("V ");
        line.u32((uint32_t)(t + 1));
        line.ch(' ');
        line.i1(level);
        line.ch(' ');
        line.i1(gr);
        return;
    }
}

void buildTextDumpBatch() {
    if (!dumpActive) {
        return;
    }
    writer.reset();
    Writer line;
    bool queued = false;
    while (dumpOrdinal < dumpCount) {
        line.reset();
        formatTextLine(line, dumpTarget, dumpOrdinal);
        if (line.size() == 0) {
            ++dumpOrdinal;
            continue;
        }
        line.ch('\n');
        if ((uint16_t)(line.size() + 3) > writer.remaining()) {
            if (writer.size() == 0) {
                ++dumpOrdinal;
                queued = true;
                continue;
            }
            break;
        }
        writer.raw((const uint8_t*)line.data(), line.size());
        ++dumpOrdinal;
        queued = true;
    }
    if (dumpOrdinal >= dumpCount) {
        writer.str("OK\n");
        dumpActive = false;
        queued = true;
    }
    if (queued) {
        sendWriter();
    }
}

void buildUserDumpBatch() {
    if (!dumpActive) {
        return;
    }
    int index = (dumpKind == DUMP_WAVE) ? (dumpTarget - 21) : ((dumpKind == DUMP_ENV) ? (dumpTarget - 31) : (dumpTarget - 41));
    writer.reset();
    bool queued = false;
    if (dumpStage == DUMP_STAGE_USER_NAME) {
        const char* name = (dumpKind == DUMP_WAVE)  ? oscShapeNames[8 + index]
                           : (dumpKind == DUMP_ENV) ? envCurveNames[3 + index]
                                                    : oscShapeNames[index];
        for (int i = 0; i < 4; ++i) {
            char c = (name != nullptr) ? name[i] : ' ';
            writer.ch(c == 0 ? ' ' : c);
        }
        dumpStage = DUMP_STAGE_USER_BODY;
        queued = true;
    }
    if (dumpStage == DUMP_STAGE_USER_BODY) {
        while (dumpOrdinal < dumpCount && writer.remaining() >= 4) {
            float value = (dumpKind == DUMP_WAVE)  ? userWaveform[index][dumpOrdinal]
                          : (dumpKind == DUMP_ENV) ? userEnvCurves[index][dumpOrdinal]
                                                   : waveTables[index].table[dumpOrdinal];
            writer.f32le(value);
            ++dumpOrdinal;
            queued = true;
        }
        if (dumpOrdinal >= dumpCount && writer.remaining() >= 3) {
            writer.str("OK\n");
            dumpActive = false;
            queued = true;
        }
    }
    if (queued) {
        sendWriter();
    }
}

void buildFirmwareDumpBatch() {
    uint32_t size = firmwareImageSize();
    if (firmwareOffset < size) {
        uint32_t available = tud_cdc_write_available();
        if (available == 0) {
            if (HAL_GetTick() - lastProgress > kIdleMs) {
                cancelTransfer(kErrCancelled);
            }
            return;
        }
        uint32_t count = available;
        if (count > size - firmwareOffset) {
            count = size - firmwareOffset;
        }
        const uint8_t* src = reinterpret_cast<const uint8_t*>(kFirmwareBase) + firmwareOffset;
        uint32_t written = tud_cdc_write(src, count);
        if (written > 0) {
            firmwareCrc = pfm3Crc32Update(firmwareCrc, src, written);
            firmwareOffset += written;
            lastProgress = HAL_GetTick();
        }
        tud_cdc_write_flush();
        return;
    }
    // Body complete: CRC trailer, same value the bootloader checks in
    // FIRMWARE.CRC, then the normal terminator.
    uint32_t crc = firmwareCrc ^ 0xFFFFFFFFu;
    writer.reset();
    writer.str("C ");
    writer.hex16((uint16_t)(crc >> 16));
    writer.hex16((uint16_t)(crc & 0xFFFF));
    writer.ch('\n');
    writer.str("OK\n");
    dumpActive = false;
    sendWriter();
}

void buildDumpBatch() {
    if (!dumpActive) {
        return;
    }
    if (dumpKind == DUMP_FIRMWARE) {
        buildFirmwareDumpBatch();
        return;
    }
    if (dumpKind == DUMP_TEXT) {
        buildTextDumpBatch();
        return;
    }
    if (dumpKind == DUMP_WAVE || dumpKind == DUMP_ENV || dumpKind == DUMP_BUILTIN) {
        buildUserDumpBatch();
        return;
    }
    if (dumpKind != DUMP_PARAM) {
        dumpActive = false;
        sendStr(kErrDumpTarget);
        return;
    }
    SynthEngine* engine = engineForTimbre(dumpTimbre);
    writer.reset();
    bool queued = false;
    if (dumpStage == DUMP_STAGE_PARAMS) {
        const uint16_t engineCount = engineParamCount(engine);
        while (dumpOrdinal < dumpCount && writer.remaining() > 8) {
            uint16_t ordinal;
            uint16_t wireValue;
            if (dumpOrdinal < engineCount) {
                ConsoleParamDesc d;
                if (engine == nullptr || !engine->consoleParamDesc(dumpOrdinal, d)) {
                    ++dumpOrdinal;
                    continue;
                }
                wireValue = encodeWire(d, engine->consoleParamValue(dumpOrdinal));
                ordinal = dumpOrdinal;
            } else {
                CommonParamId cid = commonParamByIndex((uint16_t)(dumpOrdinal - engineCount));
                if (cid == COMMON_PARAM_NONE) {
                    ++dumpOrdinal;
                    continue;
                }
                const TimbreSharedParams& shared = synthState.getTimbre(dumpTimbre)->sharedParams();
                wireValue = encodeWire(commonAsConsoleDesc(cid), commonGetParam(shared, cid));
                ordinal = commonParamOrdinal(cid);
            }
            writer.u16le(ordinal);
            writer.u16le(wireValue);
            ++dumpOrdinal;
            queued = true;
        }
        if (dumpOrdinal >= dumpCount) {
            dumpStage = DUMP_STAGE_DONE;
        }
    }
    if (dumpStage == DUMP_STAGE_DONE) {
        writer.str("OK\n");
        dumpActive = false;
        queued = true;
    }
    if (queued) {
        sendWriter();
    }
}

// Clear every dirty parameter bit for `timbre`: the load replaced all values,
// and the host is about to re-dump, so the pending E lines would be noise.
void clearTimbreParams(uint16_t timbre) {
    uint32_t firstBit = (uint32_t)timbre * kMaxParamSlots;
    uint32_t lastBit = firstBit + kMaxParamSlots;
    for (uint32_t w = firstBit >> 5; w <= (lastBit - 1) >> 5 && w < kMapWords; ++w) {
        __atomic_store_n(&paramMap[w], 0, __ATOMIC_RELAXED);
    }
}

// One `N <kind> <timbre>` line per pending state change. No payload: the host
// refetches whatever it needs (dump <timbre> for load/engine, dump 10 for name).
void buildNotifyBatch() {
    if (!tud_cdc_connected()) {
        notifyLoadMask = 0;
        notifyEngineMask = 0;
        notifyNameMask = 0;
        return;
    }
    uint8_t loads = notifyLoadMask;
    uint8_t engines = notifyEngineMask;
    uint8_t names = notifyNameMask;
    if (loads == 0 && engines == 0 && names == 0) {
        return;
    }
    notifyLoadMask = 0;
    notifyEngineMask = 0;
    notifyNameMask = 0;

    writer.reset();
    bool queued = false;
    for (uint8_t t = 0; t < NUMBER_OF_TIMBRES; ++t) {
        uint8_t bit = (uint8_t)(1u << t);
        const char* kind = nullptr;
        if (loads & bit) {
            kind = "load";
            clearTimbreParams(t);
        } else if (engines & bit) {
            kind = "engine";
            clearTimbreParams(t);
        } else if (names & bit) {
            kind = "name";
        }
        if (kind == nullptr) {
            continue;
        }
        if (writer.remaining() < 16) {
            // Out of room: leave the rest for the next pass.
            if (loads & bit) {
                notifyLoadMask |= bit;
            } else if (engines & bit) {
                notifyEngineMask |= bit;
            } else {
                notifyNameMask |= bit;
            }
            break;
        }
        writer.str("N ");
        writer.str(kind);
        writer.ch(' ');
        writer.u32((uint32_t)(t + 1));
        writer.ch('\n');
        queued = true;
    }
    if (queued) {
        sendWriter();
    }
}

void buildEventBatch() {
    if (!tud_cdc_connected()) {
        paramsDirty = false;
        return;
    }
    paramsDirty = false;
    writer.reset();
    bool queued = false;
    bool pending = false;
    for (uint16_t w = 0; w < kMapWords; ++w) {
        uint32_t bits = __atomic_exchange_n(&paramMap[w], 0, __ATOMIC_RELAXED);
        if (bits == 0) {
            continue;
        }
        while (bits != 0) {
            if (writer.remaining() < 16) {
                __atomic_fetch_or(&paramMap[w], bits, __ATOMIC_RELAXED);
                pending = true;
                break;
            }
            uint32_t bitIndex = (uint32_t)__builtin_ctz(bits);
            bits &= bits - 1;
            uint32_t flat = (uint32_t)w * 32 + bitIndex;
            uint16_t t = (uint16_t)(flat / kMaxParamSlots);
            uint16_t slot = (uint16_t)(flat % kMaxParamSlots);
            if (t >= NUMBER_OF_TIMBRES) {
                continue;
            }
            uint16_t ordinal;
            uint16_t wireValue;
            if (slot < kMaxEngineParams) {
                SynthEngine* engine = engineForTimbre((int)t);
                ConsoleParamDesc d;
                if (engine == nullptr || !engine->consoleParamDesc(slot, d)) {
                    continue;
                }
                wireValue = encodeWire(d, engine->consoleParamValue(slot));
                ordinal = slot;
            } else {
                CommonParamId cid = commonParamByIndex((uint16_t)(slot - kMaxEngineParams));
                if (cid == COMMON_PARAM_NONE) {
                    continue;
                }
                const TimbreSharedParams& shared = synthState.getTimbre((int)t)->sharedParams();
                wireValue = encodeWire(commonAsConsoleDesc(cid), commonGetParam(shared, cid));
                ordinal = commonParamOrdinal(cid);
            }
            writer.str("E ");
            writer.u32((uint32_t)(t + 1));
            writer.ch(' ');
            writer.u32((uint32_t)ordinal);
            writer.ch(' ');
            writer.u32((uint32_t)wireValue);
            writer.ch('\n');
            queued = true;
        }
        if (pending) {
            break;
        }
    }
    paramsDirty = pending;
    if (queued) {
        sendWriter();
    }
}

void processPush() {
    if (!pushActive) {
        return;
    }

    uint32_t now = HAL_GetTick();
    uint32_t available = tud_cdc_available();
    if (available == 0) {
        if (now - pushLastMs > kIdleMs) {
            cancelTransfer(kErrCancelled);
        }
        return;
    }

    uint32_t toRead = available > 64 ? 64 : available;
    uint32_t n = tud_cdc_read(pushBuf, toRead);
    if (n == 0) {
        return;
    }
    pushLastMs = now;

    for (uint32_t i = 0; i < n; ++i) {
        uint8_t b = pushBuf[i];
        if (pushNameFill < 4) {
            pushName[pushNameFill++] = b;
        } else {
            pushFloatBytes[pushFloatFill++] = b;
            if (pushFloatFill == 4) {
                uint32_t bits = (uint32_t)pushFloatBytes[0] | ((uint32_t)pushFloatBytes[1] << 8) | ((uint32_t)pushFloatBytes[2] << 16) |
                                ((uint32_t)pushFloatBytes[3] << 24);
                float value;
                memcpy(&value, &bits, sizeof(value));
                int index = (pushKind == DUMP_WAVE) ? (pushTarget - 21) : (pushKind == DUMP_ENV) ? (pushTarget - 31) : (pushTarget - 41);
                if (pushSampleIndex < pushSampleCount) {
                    if (pushKind == DUMP_WAVE) {
                        synthState.getStorage()->getUserWaveform()->setUserWaveformSample(index, pushSampleIndex, value);
                    } else if (pushKind == DUMP_ENV) {
                        synthState.getStorage()->getUserEnvCurve()->setUserEnvCurveSample(index, pushSampleIndex, value);
                    } else {
                        if (value != value) {
                            value = 0.0f;
                        } else if (value < -1.0f) {
                            value = -1.0f;
                        } else if (value > 1.0f) {
                            value = 1.0f;
                        }
                        ((float*)waveTables[index].table)[pushSampleIndex] = value;
                    }
                }
                ++pushSampleIndex;
                pushFloatFill = 0;
            }
        }
        --pushRemaining;
        if (pushRemaining == 0) {
            break;
        }
    }

    if (pushRemaining == 0) {
        int index = (pushKind == DUMP_WAVE) ? (pushTarget - 21) : (pushKind == DUMP_ENV) ? (pushTarget - 31) : (pushTarget - 41);
        if (pushSampleIndex == pushSampleCount) {
            if (pushKind == DUMP_WAVE) {
                synthState.getStorage()->getUserWaveform()->finalizeUserWaveform(index, (const char*)pushName, pushSampleCount);
            } else if (pushKind == DUMP_ENV) {
                synthState.getStorage()->getUserEnvCurve()->finalizeUserEnvCurve(index, (const char*)pushName);
            } else {
                setBuiltinShapeName(index, (const char*)pushName);
                finalizeBuiltinWaveform(index, pushSampleCount);
            }
            synthState.notifyDisplayNeedsRefresh();
            sendStr("OK\n");
        } else {
            sendStr(kErrPushSize);
        }
        pushActive = false;
    }
}

} // namespace

extern "C" void usbConsoleInit(void) {
    // The common tables must be ready before the audio ISR can report a shared
    // parameter change (onEngineParamChange -> commonParamIndex).
    commonInitTables();
    synthState.insertParamListener(&paramListener);
}

extern "C" void usbConsoleTask(void) {
    const uint32_t now = HAL_GetTick();

    bool connected = tud_cdc_connected();
    if (!connected) {
        if (wasConnected) {
            wasConnected = false;
            abortOutput();
            paramsDirty = false;
            pushRemaining = 0;
            discardInput = false;
            notifyLoadMask = 0;
            notifyEngineMask = 0;
            notifyNameMask = 0;
        }
    } else if (!wasConnected) {
        wasConnected = true;
        abortOutput();
        discardInput = false;
        for (uint16_t w = 0; w < kMapWords; ++w) {
            __atomic_store_n(&paramMap[w], 0, __ATOMIC_RELAXED);
        }
        paramsDirty = false;
        // Changes made while nobody was reading are not replayed.
        notifyLoadMask = 0;
        notifyEngineMask = 0;
        notifyNameMask = 0;
    }

    // A CAN / Ctrl-C byte cancels a device-to-host stream. Peek first so a
    // command pipelined behind the cancel byte is left for the parser.
    if (deviceToHostActive()) {
        uint8_t b;
        if (tud_cdc_peek(&b) && (b == kCancelByte || b == kCancelByteAlt)) {
            tud_cdc_read(&b, 1);
            cancelTransfer(kErrCancelled);
            return;
        }
    }

    if (shotPending) {
        if (!tud_cdc_connected()) {
            shotPending = false;
            return;
        }
        if (PFM_IS_DMA2D_READY()) {
            shotPending = false;
            startShot(now, shotPendingRle);
            return;
        }
        if (now - shotPendingSince > kPendingMs) {
            shotPending = false;
            sendStr("ERR busy\n");
        }
        return;
    }

    switch (outState) {
    case OUT_TEXT:
        if (drainOutput(now)) {
            outState = OUT_IDLE;
        }
        return;
    case OUT_SHOT_HEADER:
        if (drainOutput(now)) {
            outState = shotRle ? OUT_SHOT_RLE : OUT_SHOT_BODY;
        }
        return;
    case OUT_SHOT_BODY:
        sendShotBody(now);
        return;
    case OUT_SHOT_RLE:
        sendShotRleBatch();
        return;
    case OUT_RLE_TEXT:
        if (drainOutput(now)) {
            outState = rleDone ? OUT_IDLE : OUT_SHOT_RLE;
        }
        return;
    case OUT_SHOT_OK:
        if (drainOutput(now)) {
            outState = OUT_IDLE;
        }
        return;
    case OUT_IDLE:
    default:
        break;
    }

    if (rebootPending) {
        rebootPending = false;
        __disable_irq();
        NVIC_SystemReset();
    }

    if (!tud_cdc_connected()) {
        return;
    }

    if (filePushActive) {
        processFilePush();
        return;
    }

    if (filePullActive) {
        processPull();
        return;
    }

    if (lsActive) {
        buildLsBatch();
        return;
    }

    if (pushActive) {
        processPush();
        return;
    }

    if (dumpActive) {
        buildDumpBatch();
        return;
    }
    if (notifyLoadMask != 0 || notifyEngineMask != 0 || notifyNameMask != 0) {
        buildNotifyBatch();
        return;
    }
    if (paramsDirty) {
        buildEventBatch();
        return;
    }

    // Leftover push payload: drop it instead of parsing it as a command. Runs
    // after the output state machine so the "ERR cancelled" line still drains.
    if (discardInput) {
        uint8_t tmp[64];
        while (tud_cdc_available() > 0) {
            if (tud_cdc_read(tmp, sizeof(tmp)) == 0) {
                break;
            }
            discardInputSince = now;
        }
        if (now - discardInputSince > kDiscardQuietMs) {
            discardInput = false;
        }
        return;
    }

    for (int i = 0; i < 64; ++i) {
        int c = tud_cdc_read_char();
        if (c < 0) {
            break;
        }
        if (c == '\r' || c == '\n') {
            if (lineOverflow) {
                lineOverflow = false;
                lineLen = 0;
                sendStr("ERR line too long, 128 max\n");
                return;
            }
            if (lineLen == 0) {
                continue;
            }
            line[lineLen] = 0;
            executeLine();
            lineLen = 0;
            return;
        }
        // A cancel byte pressed just as a transfer ended must not leak into
        // the command line.
        if (c == kCancelByte || c == kCancelByteAlt) {
            continue;
        }
        if (lineLen < kLineMax) {
            line[lineLen++] = (char)c;
        } else {
            lineOverflow = true;
        }
    }
}

extern "C" bool usbConsoleHoldScreen(void) {
    return holdScreen;
}