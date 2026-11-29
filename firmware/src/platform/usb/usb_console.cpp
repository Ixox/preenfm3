#include "usb_console.h"

#include <string.h>

#include "TftDisplay.h"
#include "engine/pfm3/Pfm3Param.h"
#include "engine/pfm3/Preenfm3Engine.h"
#include "stm32h7xx_hal.h"
#include "synth/Synth.h"
#include "synth/SynthEngineFactory.h"
#include "synth/SynthParamListener.h"
#include "synth/SynthState.h"
#include "tusb.h"
#include "version.h"

extern Synth synth;
extern SynthState synthState;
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

volatile float paramValue[kMaxEngineParams];
volatile uint16_t paramSeq[kMaxEngineParams];
volatile int8_t paramTimbre[kMaxEngineParams];
uint16_t paramSentSeq[kMaxEngineParams];
volatile bool paramsDirty;
bool dumpActive;
uint16_t dumpOrdinal;
int8_t dumpTimbre;
bool wasConnected;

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
        if (timbre != synthState.getCurrentTimbre()) {
            return;
        }
        uint16_t ordinal = pfm3ParamOrdinal((Pfm3Param)paramId);
        if (ordinal >= kMaxEngineParams) {
            return;
        }
        paramValue[ordinal] = newValue;
        paramTimbre[ordinal] = (int8_t)timbre;
        ++paramSeq[ordinal];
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

void cmdHelp() {
    writer.reset();
    writer.str("preenfm3 console 2\n");
    writer.str("h help  t status  u stats  p shot raw  c shot rle\n");
    writer.str("d dump  s <ord> <step>  g <ord>\n");
    writer.str("long: help status stats shot param set|dump\n");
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

void cmdDumpStart() {
    int timbre = synthState.getCurrentTimbre();
    if (!isPfm3Timbre(timbre)) {
        sendStr("ERR not pfm3\n");
        return;
    }
    dumpActive = true;
    dumpOrdinal = 0;
    dumpTimbre = (int8_t)timbre;
    writer.reset();
    writer.str("D ");
    writer.u32((uint32_t)(timbre + 1));
    writer.ch(' ');
    writer.u32((uint32_t)pfm3EngineParamCount());
    writer.ch('\n');
    sendWriter();
}

void cmdShortSet(const char* arg) {
    const char* p = arg;
    uint32_t ordinal;
    uint32_t step;
    if (!parseUintToken(p, &ordinal) || !parseUintToken(p, &step) || *p != 0) {
        sendStr("ERR usage: s <ord> <step>\n");
        return;
    }
    if (ordinal >= pfm3EngineParamCount()) {
        sendStr("ERR param\n");
        return;
    }
    Pfm3Param id = pfm3ParamFromOrdinal((uint16_t)ordinal);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        sendStr("ERR param\n");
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
    uint32_t ordinal;
    if (!parseUintToken(p, &ordinal) || *p != 0) {
        sendStr("ERR usage: g <ord>\n");
        return;
    }
    if (ordinal >= pfm3EngineParamCount()) {
        sendStr("ERR param\n");
        return;
    }
    Pfm3Param id = pfm3ParamFromOrdinal((uint16_t)ordinal);
    if ((uint16_t)id == PFM3_PARAM_NONE) {
        sendStr("ERR param\n");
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
    const ParamDesc& d = pfm3Desc(id);
    float value = pfm3GetParam(engine->pfm3Params(), id);
    uint16_t step = encodeStep(d, value);
    writer.reset();
    writer.str("V ");
    writer.u32(ordinal);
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
        if (*name != 0) {
            sendStr("ERR dump takes no argument\n");
            return;
        }
        cmdDumpStart();
        return;
    }
    if (equalIgnoreCase(sub, "watch") || equalIgnoreCase(sub, "unwatch")) {
        sendStr("ERR watch removed, use param dump\n");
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
        if (*arg != 0) {
            errArg("p");
        } else {
            startShot(HAL_GetTick(), false);
        }
    } else if (strcmp(cmd, "c") == 0) {
        if (*arg != 0) {
            errArg("c");
        } else {
            startShot(HAL_GetTick(), true);
        }
    } else if (strcmp(cmd, "d") == 0) {
        if (*arg != 0) {
            errArg("d");
        } else {
            cmdDumpStart();
        }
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

void buildDumpBatch() {
    Preenfm3Engine* engine = SynthEngineFactory::getPfm3(dumpTimbre);
    uint16_t count = pfm3EngineParamCount();
    if (engine == nullptr || count > kMaxEngineParams) {
        dumpActive = false;
        sendStr("ERR not pfm3\n");
        return;
    }
    writer.reset();
    while (dumpOrdinal < count && writer.remaining() > 8) {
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
    }
    if (dumpOrdinal >= count) {
        writer.str("OK\n");
        dumpActive = false;
    }
    sendWriter();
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
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t seq1 = paramSeq[i];
        if (seq1 == paramSentSeq[i]) {
            continue;
        }
        float value = paramValue[i];
        uint16_t seq2 = paramSeq[i];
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
            paramSentSeq[i] = seq2;
            continue;
        }
        uint16_t step = encodeStep(pfm3Desc(id), value);
        writer.str("E ");
        writer.u32(i);
        writer.ch(' ');
        writer.u32((uint32_t)step);
        writer.ch('\n');
        paramSentSeq[i] = seq2;
        queued = true;
    }
    if (!pending) {
        for (uint16_t i = 0; i < count; ++i) {
            if (paramSeq[i] != paramSentSeq[i]) {
                pending = true;
                break;
            }
        }
    }
    paramsDirty = pending;
    if (queued) {
        sendWriter();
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
        for (uint16_t i = 0; i < count; ++i) {
            paramSentSeq[i] = paramSeq[i];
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