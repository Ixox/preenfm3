#include "usb_console.h"

#include <string.h>

#include "TftDisplay.h"
#include "engine/pfm3/Env.h"
#include "engine/pfm3/Osc.h"
#include "engine/pfm3/Pfm3Param.h"
#include "engine/pfm3/Pfm3ParamUiData.h"
#include "engine/pfm3/Preenfm3Engine.h"
#include "stm32h7xx_hal.h"
#include "synth/Synth.h"
#include "synth/SynthEngineFactory.h"
#include "synth/SynthParamListener.h"
#include "synth/SynthState.h"
#include "synth/Timbre.h"
#include "tusb.h"
#include "version.h"

extern Synth synth;
extern SynthState synthState;
extern float userWaveform[6][1024];
extern int ili9341NumberOfErrors;
extern uint16_t tftMemory[240 * 320];
extern DMA2D_HandleTypeDef hdma2d;

namespace {

constexpr uint16_t kLineMax = 64;
constexpr uint32_t kShotPixels = (uint32_t)TFT_WIDTH * TFT_HEIGHT;
constexpr uint32_t kShotBytes = kShotPixels * 2;
constexpr uint32_t kStallMs = 1000;
constexpr uint32_t kPendingMs = 500;

constexpr uint16_t kMaxEngineParams = 256;

const char kShotHeader[] = "SHOT 240 320 rgb565be 153600\n";
const char kShotRleHeader[] = "SHOT 240 320 rgb565rle\n";

enum OutState { OUT_IDLE, OUT_TEXT, OUT_SHOT_HEADER, OUT_SHOT_BODY, OUT_SHOT_RLE, OUT_RLE_TEXT, OUT_SHOT_OK };

enum DumpKind { DUMP_PARAM, DUMP_TEXT, DUMP_WAVE, DUMP_ENV };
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
__attribute__((unused)) const char kErrPushTimeout[] = "ERR push timeout\n";
__attribute__((unused)) const char kErrTarget[] = "ERR target\n";
__attribute__((unused)) const char kErrSd[] = "ERR sd\n";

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

__attribute__((section(".ram_d1"))) volatile float paramValue[NUMBER_OF_TIMBRES][kMaxEngineParams];
__attribute__((section(".ram_d1"))) volatile uint16_t paramSeq[NUMBER_OF_TIMBRES][kMaxEngineParams];
__attribute__((section(".ram_d1"))) uint16_t paramSentSeq[NUMBER_OF_TIMBRES][kMaxEngineParams];
volatile bool paramsDirty;
bool dumpActive;
uint16_t dumpOrdinal;
int8_t dumpTimbre;
DumpKind dumpKind;
uint16_t dumpCount;
DumpStage dumpStage;
uint8_t dumpArpIndex;
uint8_t dumpTarget;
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

bool isPfm3Timbre(int timbre);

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
        (void)valueType;
        (void)timbre;
        (void)oldValue;
        (void)newValue;
    }
    void newMixerEdit(int oldButton, int newButton) override {
        (void)oldButton;
        (void)newButton;
    }
    void beforeNewParamsLoad(int timbre) override {
        (void)timbre;
    }
    void afterNewParamsLoad(int timbre) override {
        (void)timbre;
    }
    void afterNewMixerLoad() override {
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
    // May run from the audio ISR: only publish a snapshot, never transmit.
    static void onEngineParamChange(int timbre, int paramId, int context, float newValue) {
        if (context != 0) {
            return;
        }
        if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
            return;
        }
        if (!isPfm3Timbre(timbre)) {
            return;
        }
        uint16_t ordinal = pfm3ParamOrdinal((Pfm3Param)paramId);
        if (ordinal >= kMaxEngineParams) {
            return;
        }
        paramValue[timbre][ordinal] = newValue;
        ++paramSeq[timbre][ordinal];
        paramsDirty = true;
    }
};

ConsoleParamListener paramListener;

void abortOutput() {
    outRemaining = 0;
    outState = OUT_IDLE;
    holdScreen = false;
    shotPending = false;
    shotPendingRle = false;
    shotRle = false;
    rleDone = false;
    rleHaveRun = false;
    dumpActive = false;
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
    if (now - lastProgress > kStallMs) {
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

bool isPfm3Timbre(int timbre) {
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
        return false;
    }
    return synthState.mixerState_.instrumentState_[timbre].engine == (uint8_t)SYNTH_ENGINE_PFM3;
}

bool resolvePfm3Timbre(uint32_t timbreValue, bool hasTimbre, int* out) {
    int timbre = hasTimbre ? (int)timbreValue - 1 : synthState.getCurrentTimbre();
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
        sendStr("ERR timbre\n");
        return false;
    }
    if (!isPfm3Timbre(timbre)) {
        sendStr("ERR not pfm3\n");
        return false;
    }
    *out = timbre;
    return true;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool paramIdFromName(const char* name, uint16_t* id) {
    if ((name[0] == 'I' || name[0] == 'i') && (name[1] == 'M' || name[1] == 'm') && name[2] >= '1' && name[2] <= '6' && name[3] == 0) {
        *id = (uint16_t)pfm3Param(Pfm3Block::Mod, (uint8_t)(name[2] - '1'), 0);
        return true;
    }
    return false;
}

bool parseParamId(const char* s, uint16_t* id) {
    if (paramIdFromName(s, id)) {
        return true;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    uint32_t value = 0;
    int digits = 0;
    while (*s != 0) {
        int d = hexDigit(*s);
        if (d < 0) {
            return false;
        }
        value = (value << 4) | (uint32_t)d;
        ++digits;
        ++s;
        if (digits > 4) {
            return false;
        }
    }
    if (digits == 0) {
        return false;
    }
    *id = (uint16_t)value;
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

bool parseFloatArg(const char* s, float* out) {
    bool neg = false;
    bool any = false;
    float value = 0.0f;
    while (*s == ' ') {
        ++s;
    }
    if (*s == '-') {
        neg = true;
        ++s;
    } else if (*s == '+') {
        ++s;
    }
    while (*s >= '0' && *s <= '9') {
        value = value * 10.0f + (float)(*s - '0');
        any = true;
        ++s;
    }
    if (*s == '.') {
        ++s;
        float scale = 0.1f;
        while (*s >= '0' && *s <= '9') {
            value += (float)(*s - '0') * scale;
            scale *= 0.1f;
            any = true;
            ++s;
        }
    }
    while (*s == ' ') {
        ++s;
    }
    if (!any || *s != 0) {
        return false;
    }
    *out = neg ? -value : value;
    return true;
}

uint16_t encodeStep(const ParamDesc& d, float value) {
    float n;
    if (d.step > 0.0f) {
        n = (value - d.min) / d.step;
        float maxN = (d.max - d.min) / d.step;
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

float decodeStep(const ParamDesc& d, uint16_t step) {
    if (d.step > 0.0f) {
        return d.min + (float)step * d.step;
    }
    return (float)step;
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
    if (value == 10 || value == 11 || value == 12) {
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
    return DumpTargetParse::INVALID;
}

void cmdHelp() {
    writer.reset();
    writer.str("preenfm3 console 4\n");
    writer.str("h help  t status  u stats  ps shot raw  pc shot rle  w <target>\n");
    writer.str("p <target> <bytes>  d <target>  s [timbre] <ord> <step>  g [timbre] <ord>\n");
    writer.str("E <timbre> <ord> <step>  long: help status stats shot param set\n");
    writer.str("OK\n");
    sendWriter();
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

void sendParamInfo(uint16_t paramId, float value) {
    writer.reset();
    writer.str("PARAM 0x");
    writer.hex16(paramId);
    writer.ch(' ');
    writer.f2(value);
    writer.str("\nOK\n");
    sendWriter();
}

void startPresetDump(int timbre) {
    if (!isPfm3Timbre(timbre)) {
        sendStr("ERR not pfm3\n");
        return;
    }
    uint16_t count = pfm3EngineParamCount();
    if (count > kMaxEngineParams) {
        count = kMaxEngineParams;
    }
    dumpActive = true;
    dumpKind = DUMP_PARAM;
    dumpTimbre = (int8_t)timbre;
    dumpOrdinal = 0;
    dumpCount = count;
    dumpStage = DUMP_STAGE_PARAMS;
    dumpArpIndex = 0;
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
    dumpArpIndex = 0;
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
    } else {
        sendStr(kErrDumpTarget);
        return;
    }
    dumpActive = true;
    dumpTarget = target;
    dumpCount = count;
    dumpOrdinal = 0;
    dumpStage = DUMP_STAGE_USER_NAME;
    dumpArpIndex = 0;
    writer.reset();
    writer.str("D ");
    writer.u32((uint32_t)target);
    writer.ch(' ');
    writer.u32((uint32_t)count);
    writer.str(dumpKind == DUMP_WAVE ? " wave\n" : " env\n");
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
        } else if (target.kind == DUMP_WAVE || target.kind == DUMP_ENV) {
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

void cmdPush(const char* arg) {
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
    writer.str(kind == DUMP_WAVE ? " wave\n" : " env\n");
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
        sendStr("ERR usage: s [timbre] <ord> <step>\n");
        return;
    }
    if (!parseUintToken(p, &b)) {
        sendStr("ERR usage: s [timbre] <ord> <step>\n");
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
            sendStr("ERR usage: s [timbre] <ord> <step>\n");
            return;
        }
        hasTimbre = true;
        timbreValue = a;
        ord = b;
        step = c;
    }
    int timbre;
    if (!resolvePfm3Timbre(timbreValue, hasTimbre, &timbre)) {
        return;
    }
    if (ord >= pfm3EngineParamCount()) {
        sendStr("ERR param\n");
        return;
    }
    Pfm3Param id = pfm3ParamFromOrdinal((uint16_t)ord);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        sendStr("ERR param\n");
        return;
    }
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(timbre);
    if (engine == nullptr) {
        sendStr("ERR not pfm3\n");
        return;
    }
    const ParamDesc& d = pfm3Desc(id);
    float value = decodeStep(d, (uint16_t)step);
    if (value < d.min) {
        value = d.min;
    }
    if (value > d.max) {
        value = d.max;
    }
    if (!engine->setPfm3ValueFromExternal((uint16_t)id, value)) {
        sendStr("ERR param\n");
        return;
    }
    sendStr("OK\n");
}

void cmdShortGet(const char* arg) {
    const char* p = arg;
    uint32_t a;
    uint32_t b;
    if (!parseUintToken(p, &a)) {
        sendStr("ERR usage: g [timbre] <ord>\n");
        return;
    }
    uint32_t ord = 0;
    bool hasTimbre = false;
    uint32_t timbreValue = 0;
    if (*p == 0) {
        ord = a;
    } else {
        if (!parseUintToken(p, &b) || *p != 0) {
            sendStr("ERR usage: g [timbre] <ord>\n");
            return;
        }
        hasTimbre = true;
        timbreValue = a;
        ord = b;
    }
    int timbre;
    if (!resolvePfm3Timbre(timbreValue, hasTimbre, &timbre)) {
        return;
    }
    if (ord >= pfm3EngineParamCount()) {
        sendStr("ERR param\n");
        return;
    }
    Pfm3Param id = pfm3ParamFromOrdinal((uint16_t)ord);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        sendStr("ERR param\n");
        return;
    }
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(timbre);
    if (engine == nullptr) {
        sendStr("ERR not pfm3\n");
        return;
    }
    const ParamDesc& d = pfm3Desc(id);
    float value = pfm3GetParam(engine->pfm3Params(), id);
    uint16_t step = encodeStep(d, value);
    writer.reset();
    writer.str("V ");
    writer.u32((uint32_t)(timbre + 1));
    writer.ch(' ');
    writer.u32(ord);
    writer.ch(' ');
    writer.u32((uint32_t)step);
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
    char* name = p;
    p = name;
    while (*p != 0 && *p != ' ' && *p != '\t') {
        ++p;
    }
    if (*p != 0) {
        *p++ = 0;
        while (*p == ' ' || *p == '\t') {
            ++p;
        }
    }
    char* val = p;
    char* end = val + strlen(val);
    while (end > val && (end[-1] == ' ' || end[-1] == '\t')) {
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
    if (!equalIgnoreCase(sub, "set")) {
        writer.reset();
        writer.str("ERR unknown param command: ");
        writer.str(sub);
        writer.ch('\n');
        sendWriter();
        return;
    }
    if (*name == 0) {
        sendStr("ERR usage: param set <name|id> <value>\n");
        return;
    }
    uint16_t paramId;
    if (!parseParamId(name, &paramId)) {
        writer.reset();
        writer.str("ERR unknown param: ");
        writer.str(name);
        writer.ch('\n');
        sendWriter();
        return;
    }
    float value;
    if (*val == 0 || !parseFloatArg(val, &value)) {
        sendStr("ERR usage: param set <name|id> <value>\n");
        return;
    }

    int timbre = synthState.getCurrentTimbre();
    if (!isPfm3Timbre(timbre)) {
        sendStr("ERR not pfm3\n");
        return;
    }
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(timbre);
    if (engine == nullptr) {
        sendStr("ERR not pfm3\n");
        return;
    }
    if (pfm3ParamBlockOf((Pfm3Param)paramId) >= (uint8_t)Pfm3Block::Count || pfm3ParamOrdinal((Pfm3Param)paramId) == 0xFFFF) {
        sendStr("ERR unknown param\n");
        return;
    }

    const ParamDesc& desc = pfm3Desc((Pfm3Param)paramId);
    if (value < desc.min) {
        value = desc.min;
    }
    if (value > desc.max) {
        value = desc.max;
    }
    if (desc.step > 0.0f) {
        float steps = (value - desc.min) / desc.step;
        value = desc.min + (float)((int32_t)(steps + 0.5f)) * desc.step;
        if (value < desc.min) {
            value = desc.min;
        }
        if (value > desc.max) {
            value = desc.max;
        }
    }
    if (!engine->setPfm3ValueFromExternal(paramId, value)) {
        sendStr("ERR unknown param\n");
        return;
    }
    sendParamInfo(paramId, pfm3GetParam(engine->pfm3Params(), (Pfm3Param)paramId));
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
        if (now - lastProgress > kStallMs) {
            abortOutput();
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
    } else if (now - lastProgress > kStallMs) {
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

    if (strcmp(cmd, "h") == 0) {
        if (*arg != 0) {
            errArg("h");
        } else {
            cmdHelp();
        }
    } else if (strcmp(cmd, "t") == 0) {
        if (*arg != 0) {
            errArg("t");
        } else {
            cmdStatus();
        }
    } else if (strcmp(cmd, "u") == 0) {
        if (*arg != 0) {
            errArg("u");
        } else {
            cmdStats();
        }
    } else if (strcmp(cmd, "p") == 0) {
        cmdPush(arg);
    } else if (strcmp(cmd, "w") == 0) {
        cmdWrite(arg);
    } else if (strcmp(cmd, "ps") == 0) {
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
    } else if (strcmp(cmd, "c") == 0) {
        if (*arg != 0) {
            errArg("c");
        } else {
            startShot(HAL_GetTick(), true);
        }
    } else if (strcmp(cmd, "d") == 0 || strcmp(cmd, "dump") == 0) {
        cmdDump(arg);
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
    } else if (strcmp(cmd, "shot") == 0) {
        if (*arg != 0) {
            errArg("shot");
        } else {
            startShot(HAL_GetTick(), false);
        }
    } else if (strcmp(cmd, "param") == 0) {
        if (*arg == 0) {
            sendStr("ERR usage: param set <name|id> <value> | dump\n");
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
        line.str("volume ");
        line.f2(inst.volume);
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
        const uint16_t fieldsPerInst = 15;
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
    int index = (dumpKind == DUMP_WAVE) ? (dumpTarget - 21) : (dumpTarget - 31);
    writer.reset();
    bool queued = false;
    if (dumpStage == DUMP_STAGE_USER_NAME) {
        const char* name = (dumpKind == DUMP_WAVE) ? oscShapeNames[8 + index] : envCurveNames[3 + index];
        for (int i = 0; i < 4; ++i) {
            char c = (name != nullptr) ? name[i] : ' ';
            writer.ch(c == 0 ? ' ' : c);
        }
        dumpStage = DUMP_STAGE_USER_BODY;
        queued = true;
    }
    if (dumpStage == DUMP_STAGE_USER_BODY) {
        while (dumpOrdinal < dumpCount && writer.remaining() >= 4) {
            float value = (dumpKind == DUMP_WAVE) ? userWaveform[index][dumpOrdinal] : userEnvCurves[index][dumpOrdinal];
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

void writeArpRecord(Writer& w, int timbre, int index) {
    const TimbreSharedParams& shared = synthState.getTimbre(timbre)->sharedParams();
    arp_pattern_t word = shared.engineArpUserPatterns.patterns[index];
    w.u16le(ARP_PATTERN_GETMASK(word));
    w.u16le(ARP_PATTERN_GETACCENT(word));
    uint64_t modes = 0;
    for (int step = 0; step < 16; ++step) {
        modes |= ((uint64_t)arpAdvancedGetStepMode(shared.arpAdvanced, index, step) & 0x7u) << (step * 3);
    }
    for (int byte = 0; byte < 6; ++byte) {
        w.ch((char)((modes >> (byte * 8)) & 0xFF));
    }
    w.ch((char)arpAdvancedGetUserLength(shared.arpAdvanced, index));
    w.ch((char)arpAdvancedGetEuclideanSeed(shared.arpAdvanced));
    w.ch((char)arpAdvancedGetSwing(shared.arpAdvanced));
    w.ch((char)arpAdvancedGetGroove(shared.arpAdvanced));
    w.ch((char)arpAdvancedGetHumanize(shared.arpAdvanced));
    w.ch(0);
}

void buildDumpBatch() {
    if (!dumpActive) {
        return;
    }
    if (dumpKind == DUMP_TEXT) {
        buildTextDumpBatch();
        return;
    }
    if (dumpKind == DUMP_WAVE || dumpKind == DUMP_ENV) {
        buildUserDumpBatch();
        return;
    }
    if (dumpKind != DUMP_PARAM) {
        dumpActive = false;
        sendStr(kErrDumpTarget);
        return;
    }
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(dumpTimbre);
    if (engine == nullptr) {
        dumpActive = false;
        sendStr("ERR not pfm3\n");
        return;
    }
    writer.reset();
    bool queued = false;
    if (dumpStage == DUMP_STAGE_PARAMS) {
        while (dumpOrdinal < dumpCount && writer.remaining() > 8) {
            Pfm3Param id = pfm3ParamFromOrdinal(dumpOrdinal);
            if ((uint16_t)id == PFM3_PARAM_NONE) {
                ++dumpOrdinal;
                continue;
            }
            float value = pfm3GetParam(engine->pfm3Params(), id);
            uint16_t step = encodeStep(pfm3Desc(id), value);
            writer.ch((char)(dumpOrdinal & 0xFF));
            writer.u16le(step);
            ++dumpOrdinal;
            queued = true;
        }
        if (dumpOrdinal >= dumpCount) {
            dumpStage = DUMP_STAGE_ARP_HEADER;
        }
    }
    if (dumpStage == DUMP_STAGE_ARP_HEADER && writer.remaining() >= 16) {
        writer.str("A 4\n");
        dumpStage = DUMP_STAGE_ARP_BODY;
        dumpArpIndex = 0;
        queued = true;
    }
    if (dumpStage == DUMP_STAGE_ARP_BODY) {
        while (dumpArpIndex < 4 && writer.remaining() >= 16) {
            writeArpRecord(writer, dumpTimbre, dumpArpIndex);
            ++dumpArpIndex;
            queued = true;
        }
        if (dumpArpIndex >= 4) {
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

void buildEventBatch() {
    if (!tud_cdc_connected()) {
        paramsDirty = false;
        return;
    }
    uint16_t count = pfm3EngineParamCount();
    if (count > kMaxEngineParams) {
        count = kMaxEngineParams;
    }
    paramsDirty = false;
    writer.reset();
    bool queued = false;
    bool pending = false;
    for (int t = 0; t < NUMBER_OF_TIMBRES; ++t) {
        if (!isPfm3Timbre(t)) {
            continue;
        }
        for (uint16_t i = 0; i < count; ++i) {
            uint16_t seq1 = paramSeq[t][i];
            if (seq1 == paramSentSeq[t][i]) {
                continue;
            }
            float value = paramValue[t][i];
            uint16_t seq2 = paramSeq[t][i];
            if (seq1 != seq2) {
                pending = true;
                continue;
            }
            if (writer.remaining() < 16) {
                pending = true;
                break;
            }
            Pfm3Param id = pfm3ParamFromOrdinal(i);
            if ((uint16_t)id == PFM3_PARAM_NONE) {
                paramSentSeq[t][i] = seq2;
                continue;
            }
            uint16_t step = encodeStep(pfm3Desc(id), value);
            writer.str("E ");
            writer.u32((uint32_t)(t + 1));
            writer.ch(' ');
            writer.u32(i);
            writer.ch(' ');
            writer.u32((uint32_t)step);
            writer.ch('\n');
            paramSentSeq[t][i] = seq2;
            queued = true;
        }
        if (writer.remaining() < 16) {
            break;
        }
    }
    if (!pending) {
        for (int t = 0; t < NUMBER_OF_TIMBRES && !pending; ++t) {
            if (!isPfm3Timbre(t)) {
                continue;
            }
            for (uint16_t i = 0; i < count; ++i) {
                if (paramSeq[t][i] != paramSentSeq[t][i]) {
                    pending = true;
                    break;
                }
            }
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
        if (now - pushLastMs > 2000) {
            pushActive = false;
            sendStr(kErrPushTimeout);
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
                int index = (pushKind == DUMP_WAVE) ? (pushTarget - 21) : (pushTarget - 31);
                if (pushSampleIndex < pushSampleCount) {
                    if (pushKind == DUMP_WAVE) {
                        synthState.getStorage()->getUserWaveform()->setUserWaveformSample(index, pushSampleIndex, value);
                    } else {
                        synthState.getStorage()->getUserEnvCurve()->setUserEnvCurveSample(index, pushSampleIndex, value);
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
        int index = (pushKind == DUMP_WAVE) ? (pushTarget - 21) : (pushTarget - 31);
        if (pushSampleIndex == pushSampleCount) {
            if (pushKind == DUMP_WAVE) {
                synthState.getStorage()->getUserWaveform()->finalizeUserWaveform(index, (const char*)pushName, pushSampleCount);
            } else {
                synthState.getStorage()->getUserEnvCurve()->finalizeUserEnvCurve(index, (const char*)pushName);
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
    pfm3InitTables();
    synthState.insertParamListener(&paramListener);
}

extern "C" void usbConsoleTask(void) {
    const uint32_t now = HAL_GetTick();

    bool connected = tud_cdc_connected();
    if (!connected) {
        if (wasConnected) {
            wasConnected = false;
            abortOutput();
            lineLen = 0;
            lineOverflow = false;
            paramsDirty = false;
            pushActive = false;
            pushRemaining = 0;
        }
    } else if (!wasConnected) {
        wasConnected = true;
        abortOutput();
        lineLen = 0;
        lineOverflow = false;
        uint16_t count = pfm3EngineParamCount();
        if (count > kMaxEngineParams) {
            count = kMaxEngineParams;
        }
        for (int t = 0; t < NUMBER_OF_TIMBRES; ++t) {
            for (uint16_t i = 0; i < count; ++i) {
                paramSentSeq[t][i] = paramSeq[t][i];
            }
        }
        paramsDirty = false;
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

    if (!tud_cdc_connected()) {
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
    if (paramsDirty) {
        buildEventBatch();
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
                sendStr("ERR line too long, 64 max\n");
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