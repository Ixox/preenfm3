/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorPreenWave.h"

#include <math.h>
#include <string.h>

#include "FirmwareTftDisplay.h"
#include "PreenWaveDsp.h"
#include "PreenWaveEngine.h"
#ifdef IMAGE_PREENWAVE
#include "PreenWaveLogo.h"
#endif
#include "PreenWaveTables.h"
#include "ScreenEditor.h"
#include "SharedPictures.h"
#include "SynthEngineFactory.h"
#include "SynthState.h"
#include "Timbre.h"
#include "stm32h7xx_hal.h"

enum { BOX_OSC_A = 0, BOX_OSC_B, BOX_FILTER, BOX_ENV, BOX_LFO, BOX_COUNT };
// ZONE_BOX: the first one of the home page. ZONE_KNOB: the one of the first encoder.
enum { ZONE_PICTURE = 0, ZONE_BOX, ZONE_KNOB = ZONE_BOX + BOX_COUNT, ZONE_TABS = ZONE_KNOB + NUMBER_OF_ENCODERS };
enum { TAB_HOME = -1, TAB_OSC_A = 0, TAB_OSC_B, TAB_FILTER, TAB_ENV, TAB_LFO, TAB_MATRIX, TAB_ARP, TAB_FX, TAB_VOICE, TAB_MIX, TAB_COUNT };
enum { ARP_PLAY = 0, ARP_PATTERN, ARP_FEEL, ARP_VIEWS };

// 128 rows: one transfer, so the picture does not tear.
static const int kPictureY = 21, kPictureH = 128;
static const int kBoxH = kPictureH / 2 - 1;
static const int kKnobsY = kPictureY + kPictureH, kKnobsH = 57, kKnobW = Canvas::WIDTH / 3;
static const int kTabsY = kKnobsY + 2 * kKnobsH, kTabsH = 57;

static const uint32_t kPictureMillis = 50;
static const uint32_t kMarkerMillis = 100;
static const uint32_t kLitMillis = 1000;
// The list of the tables stays after the last turn.
static const uint32_t kBrowserMillis = 1500;

static constexpr CanvasColor kBack = canvasRgb(0x000000);
static constexpr CanvasColor kPanel = canvasRgb(0x0c1118);
static constexpr CanvasColor kPanelEdge = canvasRgb(0x262d39); // last line of a panel
static constexpr CanvasColor kTab = canvasRgb(0x151a22);
static constexpr CanvasColor kLine = canvasRgb(0x2a323f);
static constexpr CanvasColor kOff = canvasRgb(0x4b5666);
static constexpr CanvasColor kDim = canvasRgb(0x8f9bad);
static constexpr CanvasColor kText = canvasRgb(0xe8edf5);
static constexpr CanvasColor kWhite = canvasRgb(0xffffff);
static constexpr CanvasColor kOscColor[2] = {canvasRgb(0x4fe0b0), canvasRgb(0xffc14d)};
static constexpr CanvasColor kFilterColor = canvasRgb(0xff7468);
static constexpr CanvasColor kEnvColor = canvasRgb(0xb49bff);
static constexpr CanvasColor kLfoColor = canvasRgb(0x5fb4ff);
static constexpr CanvasColor kMatrixColor = canvasRgb(0xf48fd0);

static constexpr CanvasColor kArpColor = canvasRgb(0xc3e05a);
static constexpr CanvasColor kFxColor = canvasRgb(0x4fd6e8);
static constexpr CanvasColor kVoiceColor = canvasRgb(0xff9d4a);

static const char* const tabNames[TAB_COUNT] = {"OSC A", "OSC B", "FILTER", "ENV", "LFO", "MATRIX", "ARP", "FX", "VOICE", "MIX"};
static const uint8_t tabViews[TAB_COUNT] = {2, 2, 1, 3, 3, 1, ARP_VIEWS, 1, 1, 1};
static const CanvasColor tabColors[TAB_COUNT] = {kOscColor[0], kOscColor[1], kFilterColor, kEnvColor,   kLfoColor,
                                                 kMatrixColor, kArpColor,    kFxColor,     kVoiceColor, kText};
// Tab of the first five buttons, by row. The sixth one changes the row.
static const int kRowButton = 5;
static const uint8_t rowTabs[2][kRowButton] = {{TAB_OSC_A, TAB_OSC_B, TAB_FILTER, TAB_ENV, TAB_LFO},
                                               {TAB_MIX, TAB_VOICE, TAB_MATRIX, TAB_FX, TAB_ARP}};
// Three envelopes, three LFOs.
static const int kSourcesByButton = 3;

#define PW_B PW_OSC_PARAM_COUNT
// clang-format off
static const int8_t oscParams[2][2][NUMBER_OF_ENCODERS] = {
    {{PW_TABLE, PW_POSITION, PW_LEVEL, PW_WARP, PW_WARP_AMOUNT, PW_PAN},
     {PW_UNISON, PW_DETUNE, PW_WIDTH, PW_OCTAVE, PW_SEMI, PW_FINE}},
    {{PW_B + PW_TABLE, PW_B + PW_POSITION, PW_B + PW_LEVEL, PW_B + PW_WARP, PW_B + PW_WARP_AMOUNT, PW_B + PW_PAN},
     {PW_B + PW_UNISON, PW_B + PW_DETUNE, PW_B + PW_WIDTH, PW_B + PW_OCTAVE, PW_B + PW_SEMI, PW_B + PW_FINE}},
};
static const int8_t filterParams[NUMBER_OF_ENCODERS] = {PW_FILTER_TYPE, PW_CUTOFF, PW_RESO, PW_DRIVE, PW_KEY_TRACK, PW_FILTER_MIX};
static const int8_t mixParams[NUMBER_OF_ENCODERS] = {PW_LEVEL, PW_B + PW_LEVEL, PW_SUB, PW_NOISE, PW_SUB_WAVE, PW_VOLUME};
// clang-format on

static const char* const clearNames[] = {"turn"};
static const char* const clockNames[] = {"Off", "Internal", "External"};
static const char* const directionNames[] = {"Up",       "Down",     "Up&Down",  "Played",   "Random",   "Chord",   "Rot up", "Rot down",
                                             "Rot u&d",  "Shift up", "Shift dn", "Shft u&d", "Down&Up",  "U&D incl", "Converge", "Diverge",
                                             "Thumb",    "Pinky",    "Walk",     "Stride",   "Leap",     "Octave"};
static const char* const divisionNames[] = {"2/1", "3/2", "1/1",  "3/4",  "2/3",  "1/2",  "3/8",  "1/3", "1/4",
                                            "1/6", "1/8", "1/12", "1/16", "1/24", "1/32", "1/48", "1/96"};
static const char* const patternNames[] = {"1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",      "10",     "11",     "12",    "13",
                                           "14", "15", "16", "17", "18", "19", "20", "21", "22", "User 1", "User 2", "User 3", "User 4"};
static const char* const offOnNames[] = {"Off", "On"};
static const char* const stepNames[] = {"Off", "On", "Accent"};
// By FILTER2_TYPE
static const char* const fxParamNames[][2] = {{"", ""},
                                              {"Rate", "Feedback"},
                                              {"Rate", "M/S"},
                                              {"Rate", "Vibrato"},
                                              {"Detune", "Freq"},
                                              {"Pitch", "Feedback"},
                                              {"Pitch 1", "Pitch 2"},
                                              {"Freq", "Feedback"},
                                              {"Time", "Feedback"},
                                              {"Time", "Feedback"},
                                              {"Time", "Feedback"},
                                              {"Size", "Spread"},
                                              {"Tune", "Spread"},
                                              {"Freq", "Reso"}};
#define PW_NAMES(names) 0.0f, (float)(sizeof(names) / sizeof(names[0]) - 1), 1.0f, 0.0f, PW_NAME, names
static_assert(sizeof(patternNames) / sizeof(patternNames[0]) == ARPEGGIATOR_PATTERN_COUNT, "patternNames");
static_assert(sizeof(fxParamNames) / sizeof(fxParamNames[0]) == FILTER2_LAST, "fxParamNames");

// In the order of the UI_ values.
static const PreenWaveParamInfo uiInfo[] = {
    {"Point", 1.0f, PW_LFO_POINTS, 1.0f, 1.0f, PW_NUMBER, nullptr},
    {"Slot", 1.0f, PW_CONNECTIONS, 1.0f, 1.0f, PW_NUMBER, nullptr},
    {"Clear", 0.0f, 0.0f, 1.0f, 0.0f, PW_NAME, clearNames},
    {"Clock", PW_NAMES(clockNames)},
    {"BPM", 10.0f, 240.0f, 1.0f, 120.0f, PW_NUMBER, nullptr},
    {"Direction", PW_NAMES(directionNames)},
    {"Octave", 1.0f, 3.0f, 1.0f, 1.0f, PW_NUMBER, nullptr},
    {"Division", PW_NAMES(divisionNames)},
    {"Duration", PW_NAMES(divisionNames)},
    {"Pattern", PW_NAMES(patternNames)},
    {"Latch", PW_NAMES(offOnNames)},
    {"Type", PW_NAMES(fx2LongNames)},
    {"", 0.0f, 1.0f, 0.01f, 0.5f, PW_PERCENT, nullptr},
    {"", 0.0f, 1.0f, 0.01f, 0.5f, PW_PERCENT, nullptr},
    // From 100 %, the effect gets louder.
    {"Mix", 0.0f, 2.0f, 0.01f, 1.0f, PW_PERCENT, nullptr},
    {"Reverb", 0.0f, 1.0f, 0.01f, 0.0f, PW_PERCENT, nullptr},
    {"Cursor", 1.0f, 16.0f, 1.0f, 1.0f, PW_NUMBER, nullptr},
    {"Step", PW_NAMES(stepNames)},
    {"Mode", PW_NAMES(arpModeNames)},
    {"Length", 0.0f, 16.0f, 1.0f, 16.0f, PW_NUMBER, nullptr},
    {"Swing", 0.0f, 0.5f, 0.01f, 0.0f, PW_PERCENT, nullptr},
    {"Groove", 0.0f, ARP_SWING_GROOVE_COUNT - 1, 1.0f, 0.0f, PW_NUMBER, nullptr},
    {"Humanize", 0.0f, 1.0f, 0.01f, 0.0f, PW_PERCENT, nullptr},
    {"", 0.0f, 1.0f, 1.0f, 0.0f, PW_NUMBER, nullptr},
};

// From UI_SHARED
static const CommonParamId sharedIds[] = {
    commonParam(CommonBlock::Arp1, 0, 0),    commonParam(CommonBlock::Arp1, 0, 1),    commonParam(CommonBlock::Arp1, 0, 2),
    commonParam(CommonBlock::Arp1, 0, 3),    commonParam(CommonBlock::Arp2, 0, 1),    commonParam(CommonBlock::Arp2, 0, 2),
    commonParam(CommonBlock::Arp2, 0, 0),    commonParam(CommonBlock::Arp2, 0, 3),    commonParam(CommonBlock::Effect2, 0, 0),
    commonParam(CommonBlock::Effect2, 0, 1), commonParam(CommonBlock::Effect2, 0, 2), commonParam(CommonBlock::Effect2, 0, 3),
    commonParam(CommonBlock::Reverb, 0, 0)};

// The target of the matrix moved by a knob.
static int destOf(int param) {
    if (param < 2 * PW_B) {
        const int osc = param / PW_B;
        switch (param % PW_B) {
        case PW_POSITION:
            return oscDest(osc, PW_DST_POSITION);
        case PW_LEVEL:
            return oscDest(osc, PW_DST_LEVEL);
        case PW_WARP_AMOUNT:
            return oscDest(osc, PW_DST_WARP);
        case PW_PAN:
            return oscDest(osc, PW_DST_PAN);
        case PW_DETUNE:
            return oscDest(osc, PW_DST_DETUNE);
        case PW_WIDTH:
            return oscDest(osc, PW_DST_WIDTH);
        case PW_FINE:
            return oscDest(osc, PW_DST_FINE);
        default:
            return PW_DST_NONE;
        }
    }
    switch (param) {
    case PW_CUTOFF:
        return PW_DST_CUTOFF;
    case PW_RESO:
        return PW_DST_RESO;
    case PW_DRIVE:
        return PW_DST_DRIVE;
    case PW_FILTER_MIX:
        return PW_DST_MIX;
    case PW_SUB:
        return PW_DST_SUB;
    case PW_NOISE:
        return PW_DST_NOISE;
    case PW_VOLUME:
        return PW_DST_VOLUME;
    default:
        return PW_DST_NONE;
    }
}

// An amount of 1 goes from one end of the knob to the other, except for Fine:
// one octave, for a knob of two semitones.
static float partOfAmount(int dest, float amount) {
    return dest == oscDest(0, PW_DST_FINE) || dest == oscDest(1, PW_DST_FINE) ? amount * 6.0f : amount;
}

static CanvasColor colorOfSource(int source) {
    if (source >= PW_SRC_ENV1 && source < PW_SRC_LFO1) {
        return kEnvColor;
    }
    if (source >= PW_SRC_LFO1 && source < PW_SRC_MACRO1) {
        return kLfoColor;
    }
    return source >= PW_SRC_MACRO1 && source < PW_SRC_VELOCITY ? kMatrixColor : kText;
}

// The LFOs, the note and the bend go to both sides.
static bool isTwoSided(int source) {
    return (source >= PW_SRC_LFO1 && source < PW_SRC_MACRO1) || source == PW_SRC_NOTE || source == PW_SRC_BEND;
}

static const char* sourceName(int source) {
    return preenWaveParamInfo[connectionParam(0, PW_SOURCE)].valueNames[source];
}

static const char* targetName(int dest) {
    return preenWaveParamInfo[connectionParam(0, PW_TARGET)].valueNames[dest];
}

static inline float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static char* putInt(char* out, int value) {
    char digits[6];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0 && n < 6);
    while (n > 0) {
        *out++ = digits[--n];
    }
    return out;
}

// Three digits: 1.24, 12.4, 124.
static char* putThreeDigits(char* out, float value) {
    const int decimals = value < 9.995f ? 2 : (value < 99.95f ? 1 : 0);
    const int scale = decimals == 2 ? 100 : (decimals == 1 ? 10 : 1);
    const int v = (int)(value * scale + 0.5f);
    out = putInt(out, v / scale);
    if (decimals > 0) {
        *out++ = '.';
        if (decimals == 2) {
            *out++ = (char)('0' + v / 10 % 10);
        }
        *out++ = (char)('0' + v % 10);
    }
    return out;
}

const PreenWaveParamInfo& EditorPreenWave::infoOf(int param) {
    return param < PW_PARAM_COUNT ? preenWaveParamInfo[param] : uiInfo[param - PW_PARAM_COUNT];
}

CanvasColor EditorPreenWave::colorOf(int param) {
    if (param < 2 * PW_B) {
        return kOscColor[param / PW_B];
    }
    if (param <= PW_FILTER_MIX) {
        return kFilterColor;
    }
    if (param < PW_ENVS) {
        return kText;
    }
    if (param < PW_LFOS) {
        return kEnvColor;
    }
    if (param >= PW_VOICE && param < PW_PARAM_COUNT) {
        return kVoiceColor;
    }
    if (param >= UI_SHARED) {
        return param >= UI_FX_TYPE && param <= UI_REVERB ? kFxColor : kArpColor;
    }
    return param < PW_MACRO || param == UI_POINT ? kLfoColor : kMatrixColor;
}

void EditorPreenWave::formatValue(int param, float value, char* out) {
    const PreenWaveParamInfo& info = infoOf(param);
    const int rounded = (int)(value < 0.0f ? value - 0.5f : value + 0.5f);
    switch (info.format) {
    case PW_NAME:
        strcpy(out, info.valueNames[rounded]);
        return;
    case PW_NUMBER:
        out = putInt(out, rounded);
        break;
    case PW_SIGNED:
        if (rounded != 0) {
            *out++ = rounded > 0 ? '+' : '-';
        }
        out = putInt(out, rounded < 0 ? -rounded : rounded);
        break;
    case PW_PERCENT:
        out = putInt(out, (int)(value * 100.0f + 0.5f));
        *out++ = '%';
        break;
    case PW_SIGNED_PERCENT: {
        const int percent = (int)(fabsf(value) * 100.0f + 0.5f);
        if (percent != 0) {
            *out++ = value > 0.0f ? '+' : '-';
        }
        out = putInt(out, percent);
        *out++ = '%';
        break;
    }
    case PW_BALANCE: {
        const int side = (int)(fabsf(value) * 100.0f + 0.5f);
        *out++ = side == 0 ? 'C' : (value < 0.0f ? 'L' : 'R');
        if (side != 0) {
            out = putInt(out, side);
        }
        break;
    }
    case PW_HERTZ: {
        const float hertz = 20.0f * powf(1000.0f, value);
        if (hertz < 999.5f) {
            out = putInt(out, (int)(hertz + 0.5f));
        } else {
            out = putThreeDigits(out, hertz * 0.001f);
            *out++ = 'k';
        }
        break;
    }
    case PW_TIME: {
        const float seconds = preenWaveSeconds(value);
        if (seconds < 0.9995f) {
            out = putInt(out, (int)(seconds * 1000.0f + 0.5f));
            *out++ = 'm';
        } else {
            out = putThreeDigits(out, seconds);
        }
        *out++ = 's';
        break;
    }
    }
    *out = 0;
}

EditorPreenWave::EditorPreenWave()
    : pictureMillis_(0), unisonDrift_(0.0f), markerMillis_(0), slot_(0), more_(false), browser_(false), browserMillis_(0),
      heldSource_(PW_SRC_NONE), heldPages_(false), heldDest_(PW_DST_NONE), matrixFull_(false), heldSlots_(0) {
    memset(&shown_, 0, sizeof(shown_));
    memset(drawn_, 0, sizeof(drawn_));
    memset(point_, 0, sizeof(point_));
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        changedMillis_[e] = 0;
        changed_[e] = false;
    }
    // Header
    theme_.pageLabelColor = COLOR_MAGENTA_LIGHT;
    theme_.buttonColor = COLOR_STEEL_BLUE_LIGHT;
}

void EditorPreenWave::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorPreenWave::getEngineType() const {
    return SYNTH_ENGINE_PREENWAVE;
}

const char* EditorPreenWave::getTitleText() const {
    return "PreenWave";
}

const TftLogo* EditorPreenWave::getLogo() const {
#ifdef IMAGE_PREENWAVE
    return &preenwaveLogo;
#else
    return nullptr;
#endif
}

const struct EditorMenu* EditorPreenWave::getEngineMenu(int page) const {
    (void)page;
    return nullptr;
}

bool EditorPreenWave::drawsWholeScreen() const {
    return true;
}

bool EditorPreenWave::wantsLiveOscillo() const {
    return false;
}

void EditorPreenWave::refreshOscilloBG() {
}

PreenWaveEngine* EditorPreenWave::engine() const {
    return static_cast<PreenWaveEngine*>(SynthEngineFactory::getForStorageMagic(PREENWAVE_PRESET_MAGIC, currentTimbre()));
}

// The page of another engine can be one without view here: home page.
int EditorPreenWave::tab() const {
    const int page = synthState_->fullState_.mainPage;
    return page >= 0 && page < TAB_COUNT ? page : (int)TAB_HOME;
}

int EditorPreenWave::viewOf(int t) const {
    return t == TAB_HOME || enginePageState_[t] >= tabViews[t] ? 0 : enginePageState_[t];
}

int EditorPreenWave::view() const {
    return viewOf(tab());
}

int EditorPreenWave::paramOf(int encoder) const {
    const int v = view();
    switch (tab()) {
    case TAB_HOME:
        return PW_MACRO + encoder;
    case TAB_ENV:
        return envParam(v, encoder);
    case TAB_LFO: {
        const int params[NUMBER_OF_ENCODERS] = {
            lfoParam(v, PW_LFO_SHAPE), lfoParam(v, PW_LFO_RATE), lfoParam(v, PW_LFO_MODE), UI_POINT, lfoParam(v, PW_LFO_POINT + point_[v]),
            lfoParam(v, PW_LFO_CURVE)};
        return params[encoder];
    }
    case TAB_MATRIX: {
        const int params[NUMBER_OF_ENCODERS] = {UI_SLOT,
                                                connectionParam(slot_, PW_SOURCE),
                                                connectionParam(slot_, PW_TARGET),
                                                connectionParam(slot_, PW_AMOUNT),
                                                connectionParam(slot_, PW_SMOOTH),
                                                UI_CLEAR};
        return params[encoder];
    }
    case TAB_ARP: {
        static const int16_t params[ARP_VIEWS][NUMBER_OF_ENCODERS] = {
            {UI_ARP_CLOCK, UI_ARP_BPM, UI_ARP_DIRECTION, UI_ARP_OCTAVE, UI_ARP_DIVISION, UI_ARP_DURATION},
            {UI_ARP_PATTERN, UI_ARP_LATCH, UI_ARP_CURSOR, UI_ARP_STEP, UI_ARP_MODE, UI_ARP_LENGTH},
            {UI_ARP_SWING, UI_ARP_GROOVE, UI_ARP_HUMANIZE, UI_NONE, UI_NONE, UI_NONE}};
        return params[v][encoder];
    }
    case TAB_FX: {
        static const int16_t params[NUMBER_OF_ENCODERS] = {UI_FX_TYPE, UI_FX_PARAM1, UI_FX_PARAM2, UI_FX_MIX, UI_REVERB, UI_NONE};
        const int param = params[encoder];
        const bool off = (int)sharedParams().effect2.type == FILTER2_OFF;
        return off && param > UI_FX_TYPE && param <= UI_FX_MIX ? (int)UI_NONE : param;
    }
    case TAB_FILTER:
        return filterParams[encoder];
    case TAB_VOICE:
        return encoder < PW_PARAM_COUNT - PW_VOICE ? PW_VOICE + encoder : (int)UI_NONE;
    case TAB_MIX:
        return mixParams[encoder];
    default:
        return oscParams[tab()][v][encoder];
    }
}

void EditorPreenWave::readShown(Shown& shown) const {
    PreenWaveEngine* e = engine();
    memcpy(shown.value, ((const PreenWaveParams*)e->getPatchMemory())->value, PW_PARAM_COUNT * sizeof(float));
    shown.value[UI_POINT] = point_[tab() == TAB_LFO ? view() : 0] + 1.0f;
    shown.value[UI_SLOT] = slot_ + 1.0f;
    shown.value[UI_CLEAR] = 0.0f;
    readShared(shown);
    memcpy(shown.file, ((const PreenWaveParams*)e->getPatchMemory())->file, sizeof(shown.file));
    for (int o = 0; o < 2; o++) {
        shown.fileState[o] = (int)shown.value[oscParam(o, PW_TABLE)] == PW_FACTORY_TABLES ? e->getFileState(o) : PW_FILE_READY;
        shown.table[o] = e->getTable(o);
    }
    shown.browser = browser_;
    const PreenWaveVoice* voice = e->lastVoice();
    shown.playing = voice != nullptr && voice->started;
    for (int o = 0; o < 2; o++) {
        shown.position[o] = shown.playing ? voice->position[o] : shown.value[oscParam(o, PW_POSITION)];
        shown.amount[o] = shown.playing ? voice->warpAmount[o] : shown.value[oscParam(o, PW_WARP_AMOUNT)];
    }
    shown.cutoff = shown.playing ? voice->cutoff : shown.value[PW_CUTOFF];
    shown.reso = shown.playing ? voice->reso : shown.value[PW_RESO];
    for (int i = 0; i < PW_DST_COUNT; i++) {
        shown.mod[i] = shown.playing ? voice->mod[i] : 0.0f;
    }
    for (int i = 0; i < 3; i++) {
        shown.envLevel[i] = shown.playing ? voice->envLevel[i] : 0.0f;
        shown.envFrom[i] = shown.playing ? voice->envFrom[i] : 0.0f;
        shown.envStage[i] = shown.playing ? voice->envStage[i] : 0;
        if (shown.playing) {
            shown.lfoPhase[i] = voice->lfoPhase[i];
        } else {
            shown.lfoPhase[i] = (int)shown.value[lfoParam(i, PW_LFO_MODE)] == PW_LFO_FREE ? e->lfoPhase(i) : -1.0f;
        }
    }
    shown.heldSource = heldSource_;
    shown.heldPages = heldPages_;
    shown.heldDest = heldDest_;
    shown.matrixFull = matrixFull_;
}

void EditorPreenWave::readShared(Shown& shown) const {
    const TimbreSharedParams& shared = sharedParams();
    for (int i = 0; i < (int)(sizeof(sharedIds) / sizeof(sharedIds[0])); i++) {
        shown.value[UI_SHARED + i] = commonGetParam(shared, sharedIds[i]);
    }
    const int pattern = arpPatternIndex();
    const bool factory = pattern < ARPEGGIATOR_PRESET_PATTERN_COUNT;
    int modes[16];
    getArpStepDisplay(pattern, factory, shown.stepsOn, shown.stepsAccent, shown.stepCount, modes);
    for (int i = 0; i < 16; i++) {
        shown.stepMode[i] = (uint8_t)modes[i];
    }
    const int cursor = patternSelect_;
    const bool on = (shown.stepsOn >> cursor & 1) != 0;
    shown.value[UI_ARP_CURSOR] = cursor + 1.0f;
    shown.value[UI_ARP_STEP] = !on ? 0.0f : ((shown.stepsAccent >> cursor & 1) != 0 ? 2.0f : 1.0f);
    shown.value[UI_ARP_MODE] = (float)modes[cursor];
    shown.value[UI_ARP_LENGTH] = (float)(factory ? arpAdvancedGetEuclideanSeed(shared.arpAdvanced) : shown.stepCount);
    shown.value[UI_ARP_SWING] = arpAdvancedGetSwing(shared.arpAdvanced) * 0.01f;
    shown.value[UI_ARP_GROOVE] = (float)arpAdvancedGetGroove(shared.arpAdvanced);
    shown.value[UI_ARP_HUMANIZE] = arpAdvancedGetHumanize(shared.arpAdvanced) * 0.01f;
    shown.value[UI_NONE] = 0.0f;
    shown.stepPlayed = synthState_->getTimbre(currentTimbre())->getArpeggiatorStep();
}

// From shown_.
bool EditorPreenWave::isFactoryPattern() const {
    return shown_.value[UI_ARP_PATTERN] < ARPEGGIATOR_PRESET_PATTERN_COUNT;
}

// What must be drawn for an encoder, from shown_.
void EditorPreenWave::readKnob(int encoder, uint32_t now, DrawnKnob& knob) const {
    const int param = paramOf(encoder);
    const int dest = param < PW_ENVS ? destOf(param) : (int)PW_DST_NONE;
    knob.value = shown_.value[param];
    knob.lit = isLit(encoder, now);
    knob.held = (uint8_t)shown_.heldSource;
    knob.marker = -1;
    knob.name = infoOf(param).name;
    if (tab() == TAB_HOME) {
        knob.name = macroName(encoder);
    } else if (tab() == TAB_FILTER && param < 2 * PW_B) {
        knob.name = param < PW_B ? "Osc A" : "Osc B";
    } else if (param == UI_FX_PARAM1 || param == UI_FX_PARAM2) {
        knob.name = fxParamNames[(int)shown_.value[UI_FX_TYPE]][param - UI_FX_PARAM1];
    } else if (param == UI_ARP_LENGTH && isFactoryPattern()) {
        knob.name = "Euclid";
    }
    knob.locked = (param == UI_ARP_STEP || param == UI_ARP_MODE) && isFactoryPattern();
    memset(knob.file, 0, sizeof(knob.file));
    knob.fileState = PW_FILE_READY;
    if ((param == PW_TABLE || param == PW_B + PW_TABLE) && (int)knob.value == PW_FACTORY_TABLES) {
        memcpy(knob.file, shown_.file[param / PW_B], sizeof(knob.file));
        knob.fileState = (uint8_t)shown_.fileState[param / PW_B];
    }
    memset(knob.mods, 0, sizeof(knob.mods));
    if (dest == PW_DST_NONE) {
        return;
    }
    const float mod = shown_.mod[dest];
    if (fabsf(mod) > 0.004f) {
        const PreenWaveParamInfo& info = infoOf(param);
        const float part = (knob.value - info.min) / (info.max - info.min);
        knob.marker = (int8_t)(clamp01(part + partOfAmount(dest, mod)) * 100.0f + 0.5f);
    }
    // The strongest ones first
    int count = 0;
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        const float* c = shown_.value + connectionParam(i, 0);
        const int source = (int)c[PW_SOURCE];
        const int amount = (int)(c[PW_AMOUNT] * 100.0f + (c[PW_AMOUNT] < 0.0f ? -0.5f : 0.5f));
        if (source == PW_SRC_NONE || amount == 0 || (int)c[PW_TARGET] != dest ||
            (shown_.heldSource != PW_SRC_NONE && source != shown_.heldSource)) {
            continue;
        }
        int place = count;
        while (place > 0 && abs(amount) > abs(knob.mods[place - 1].amount)) {
            place--;
        }
        if (place == kMaxMods) {
            continue;
        }
        count = count < kMaxMods ? count + 1 : kMaxMods;
        for (int m = count - 1; m > place; m--) {
            knob.mods[m] = knob.mods[m - 1];
        }
        knob.mods[place].source = (uint8_t)source;
        knob.mods[place].amount = (int8_t)amount;
    }
}

bool EditorPreenWave::isLit(int encoder, uint32_t now) const {
    return changed_[encoder] && now - changedMillis_[encoder] < kLitMillis;
}

void EditorPreenWave::drawKnob(int encoder) {
    tft_->drawCanvas(this, (uint8_t)(ZONE_KNOB + encoder), (uint16_t)(kKnobsY + encoder / 3 * kKnobsH), kKnobsH);
}

void EditorPreenWave::drawWholeScreen() {
    readShown(shown_);
    pictureMillis_ = HAL_GetTick();
    tft_->drawCanvas(this, ZONE_PICTURE, kPictureY, kPictureH);
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        changed_[e] = false;
        readKnob(e, 0, drawn_[e]);
        drawKnob(e);
    }
    tft_->drawCanvas(this, ZONE_TABS, kTabsY, kTabsH);
}

// The next ones tell if what a picture shows is not the same in `before`. When a
// picture shows something new, add it here.
bool EditorPreenWave::valuesMoved(const Shown& before, int first, int count) const {
    return memcmp(before.value + first, shown_.value + first, count * sizeof(float)) != 0;
}

bool EditorPreenWave::oscMoved(const Shown& before, int osc) const {
    return valuesMoved(before, oscParam(osc, 0), PW_OSC_PARAM_COUNT) || before.table[osc] != shown_.table[osc] ||
           before.fileState[osc] != shown_.fileState[osc] || memcmp(before.file[osc], shown_.file[osc], sizeof(shown_.file[osc])) != 0 ||
           before.position[osc] != shown_.position[osc] || before.amount[osc] != shown_.amount[osc];
}

bool EditorPreenWave::filterMoved(const Shown& before) const {
    return before.cutoff != shown_.cutoff || before.reso != shown_.reso || valuesMoved(before, PW_FILTER_TYPE, 1) ||
           valuesMoved(before, PW_FILTER_MIX, 1);
}

bool EditorPreenWave::envMoved(const Shown& before, int env) const {
    return valuesMoved(before, envParam(env, 0), PW_ENV_PARAM_COUNT) || before.playing != shown_.playing ||
           before.envLevel[env] != shown_.envLevel[env] || before.envFrom[env] != shown_.envFrom[env] ||
           before.envStage[env] != shown_.envStage[env];
}

bool EditorPreenWave::lfoMoved(const Shown& before, int lfo) const {
    return valuesMoved(before, lfoParam(lfo, 0), PW_LFO_PARAM_COUNT) || before.lfoPhase[lfo] != shown_.lfoPhase[lfo];
}

bool EditorPreenWave::boxMoved(const Shown& before, int box) const {
    switch (box) {
    case BOX_OSC_A:
    case BOX_OSC_B:
        return oscMoved(before, box);
    case BOX_FILTER:
        return filterMoved(before);
    case BOX_ENV:
        return envMoved(before, 0);
    default:
        return lfoMoved(before, 0);
    }
}

// Not for the home page.
bool EditorPreenWave::pictureMoved(const Shown& before) const {
    const int v = view();
    switch (tab()) {
    case TAB_OSC_A:
    case TAB_OSC_B:
        // The detuned copies drift while a note is played.
        return oscMoved(before, tab()) || before.browser != shown_.browser ||
               (v == 1 && (shown_.playing || before.playing != shown_.playing));
    case TAB_FILTER:
        return filterMoved(before);
    case TAB_VOICE:
        return valuesMoved(before, PW_VOICE, PW_PARAM_COUNT - PW_VOICE) || valuesMoved(before, envParam(0, 0), PW_ENV_PARAM_COUNT);
    case TAB_MIX:
        return valuesMoved(before, PW_LEVEL, 1) || valuesMoved(before, PW_B + PW_LEVEL, 1) || valuesMoved(before, PW_SUB, 1) ||
               valuesMoved(before, PW_NOISE, 1) || before.envLevel[0] != shown_.envLevel[0];
    case TAB_ENV:
        return envMoved(before, v);
    case TAB_LFO:
        return lfoMoved(before, v) || valuesMoved(before, UI_POINT, 1);
    case TAB_ARP:
        return before.stepsOn != shown_.stepsOn || before.stepsAccent != shown_.stepsAccent || before.stepCount != shown_.stepCount ||
               memcmp(before.stepMode, shown_.stepMode, sizeof(shown_.stepMode)) != 0 || valuesMoved(before, UI_ARP_PATTERN, 1) ||
               (v == ARP_PATTERN && valuesMoved(before, UI_ARP_CURSOR, 1)) ||
               (v == ARP_PLAY && (before.stepPlayed != shown_.stepPlayed || valuesMoved(before, UI_ARP_DIRECTION, 1) ||
                                  valuesMoved(before, UI_ARP_DIVISION, 1)));
    case TAB_FX:
        return valuesMoved(before, UI_FX_TYPE, UI_REVERB - UI_FX_TYPE + 1);
    default:
        return valuesMoved(before, PW_MATRIX, PW_CONNECTIONS * PW_CONNECTION_PARAM_COUNT) || valuesMoved(before, UI_SLOT, 1);
    }
}

// What the encoders do while ENV or LFO is held is over the picture.
bool EditorPreenWave::heldMoved(const Shown& before) const {
    return before.heldSource != shown_.heldSource ||
           (shown_.heldSource != PW_SRC_NONE && (before.heldDest != shown_.heldDest || before.matrixFull != shown_.matrixFull ||
                                                 valuesMoved(before, PW_MATRIX, PW_CONNECTIONS * PW_CONNECTION_PARAM_COUNT)));
}

// Compares the model with what is drawn: it also follows the changes that come
// from MIDI or from the console.
void EditorPreenWave::mainLoopTask() {
    if (tft_->getNumberOfPendingActions() > 0) {
        return;
    }
    const uint32_t now = HAL_GetTick();
    if (now - pictureMillis_ < kPictureMillis) {
        return;
    }
    const uint32_t elapsed = now - pictureMillis_;
    pictureMillis_ = now;

    if (browser_ && now - browserMillis_ >= kBrowserMillis) {
        browser_ = false;
    }
    Shown before = shown_;
    readShown(shown_);
    if (tab() == TAB_OSC_A || tab() == TAB_OSC_B) {
        // Added step by step: a modulated detune changes the speed, without jumps.
        const float detune = clamp01(shown_.value[oscParam(tab(), PW_DETUNE)] + shown_.mod[oscDest(tab(), PW_DST_DETUNE)]);
        unisonDrift_ += (elapsed < 200 ? elapsed : 200) * 0.0006f * detune;
        // 30 turns are whole turns for every copy, from 2 to 7 copies.
        if (unisonDrift_ >= 30.0f) {
            unisonDrift_ -= 30.0f;
        }
    }

    const bool moveMarkers = now - markerMillis_ >= kMarkerMillis;
    if (moveMarkers) {
        markerMillis_ = now;
    }
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        DrawnKnob& drawn = drawn_[e];
        if (shown_.value[paramOf(e)] != drawn.value ||
            (drawn.file[0] != 0 && memcmp(drawn.file, shown_.file[tab() == TAB_OSC_B], sizeof(drawn.file)) != 0)) {
            changed_[e] = true;
            changedMillis_[e] = now;
        }
        DrawnKnob knob;
        readKnob(e, now, knob);
        if (knob.value != drawn.value || knob.name != drawn.name || knob.lit != drawn.lit || knob.held != drawn.held ||
            knob.locked != drawn.locked ||
            knob.fileState != drawn.fileState || memcmp(knob.file, drawn.file, sizeof(knob.file)) != 0 ||
            memcmp(knob.mods, drawn.mods, sizeof(knob.mods)) != 0 || (moveMarkers && knob.marker != drawn.marker)) {
            drawn = knob;
            drawKnob(e);
        }
    }

    if (before.heldSource != shown_.heldSource || before.heldPages != shown_.heldPages) {
        tft_->drawCanvas(this, ZONE_TABS, kTabsY, kTabsH);
    }
    const bool home = tab() == TAB_HOME;
    if (heldMoved(before) || (!home && pictureMoved(before))) {
        tft_->drawCanvas(this, ZONE_PICTURE, kPictureY, kPictureH);
        return;
    }
    for (int b = 0; home && b < BOX_COUNT; b++) {
        if (!boxMoved(before, b)) {
            continue;
        }
        if (shown_.heldSource != PW_SRC_NONE) {
            tft_->drawCanvas(this, ZONE_PICTURE, kPictureY, kPictureH);
            return;
        }
        tft_->drawCanvas(this, (uint8_t)(ZONE_BOX + b), (uint16_t)boxY(b), kBoxH);
    }
}

void EditorPreenWave::setParam(int param, float value) {
    const float oldValue = ((const PreenWaveParams*)engine()->getPatchMemory())->value[param];
    if (value != oldValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), param, 0, oldValue, value);
    }
}

static float moved(const PreenWaveParamInfo& info, float value, int ticks) {
    const float newValue = info.min + (roundf((value - info.min) / info.step) + ticks) * info.step;
    return newValue < info.min ? info.min : (newValue > info.max ? info.max : newValue);
}

void EditorPreenWave::encoderTurned(int encoder, int ticks) {
    const int param = paramOf(encoder);
    const PreenWaveParamInfo& info = infoOf(param);
    if (param == UI_POINT) {
        int& point = point_[view()];
        point = (int)moved(info, point + 1.0f, ticks) - 1;
    } else if (param == PW_TABLE || param == PW_B + PW_TABLE) {
        turnTable(param / PW_B, ticks);
    } else if (param == UI_SLOT) {
        slot_ = (int)moved(info, slot_ + 1.0f, ticks) - 1;
    } else if (param == UI_CLEAR) {
        clearSlot(slot_);
    } else if (param == UI_NONE) {
        return;
    } else if (param >= UI_ARP_SWING) {
        encoderTurnedForCustom(
            encoder, {EditorSlotKind::Custom, (uint16_t)(param - UI_ARP_SWING), (uint8_t)EditorCustomContext::ArpAdvanced}, ticks);
    } else if (param >= UI_ARP_CURSOR) {
        encoderTurnedForCustom(
            encoder, {EditorSlotKind::Custom, (uint16_t)(param - UI_ARP_CURSOR), (uint8_t)EditorCustomContext::ArpPattern}, ticks);
    } else if (param >= UI_SHARED) {
        applyCommonTicks(sharedIds[param - UI_SHARED], ticks);
    } else {
        setParam(param, moved(info, ((const PreenWaveParams*)engine()->getPatchMemory())->value[param], ticks));
    }
}

// Place in the list: the tables in flash, then the files. -1 for a file that is
// not on the card, or a table that is not in this firmware.
int EditorPreenWave::tableIndex(int osc) const {
    const PreenWaveParams* params = (const PreenWaveParams*)engine()->getPatchMemory();
    const int table = (int)params->value[oscParam(osc, PW_TABLE)];
    if (table < PW_FACTORY_TABLES) {
        return table < preenWaveFactoryCount() ? table : -1;
    }
    for (int i = 0; i < preenWaveFileCount(); i++) {
        if (strcmp(preenWaveFileName(i), params->file[osc]) == 0) {
            return preenWaveFactoryCount() + i;
        }
    }
    return -1;
}

void EditorPreenWave::turnTable(int osc, int ticks) {
    if (!browser_) {
        // The card can have changed.
        preenWaveScanFiles();
        browser_ = true;
    }
    browserMillis_ = HAL_GetTick();
    const int inFlash = preenWaveFactoryCount();
    const int old = tableIndex(osc);
    int index = (old == -1 ? inFlash - 1 : old) + ticks;
    const int last = inFlash + preenWaveFileCount() - 1;
    index = index < 0 ? 0 : (index > last ? last : index);
    if (index == old) {
        return;
    }
    const int param = oscParam(osc, PW_TABLE);
    const float oldValue = ((const PreenWaveParams*)engine()->getPatchMemory())->value[param];
    float value = (float)index;
    if (index >= inFlash) {
        value = PW_FACTORY_TABLES;
        engine()->setFile(osc, preenWaveFileName(index - inFlash));
    }
    synthState_->propagateNewEngineParamValue(currentTimbre(), param, 0, oldValue, value);
}

// From shown_.
const char* EditorPreenWave::tableName(int osc) const {
    const int table = (int)shown_.value[oscParam(osc, PW_TABLE)];
    return table < PW_FACTORY_TABLES ? preenWaveParamInfo[PW_TABLE].valueNames[table] : shown_.file[osc];
}

// The envelope or the LFO last shown on the page of a button.
// Only on the first row.
int EditorPreenWave::sourceOfButton(int button) const {
    if (more_ || (button != TAB_ENV && button != TAB_LFO)) {
        return PW_SRC_NONE;
    }
    const int number = enginePageState_[button] < 3 ? enginePageState_[button] : 0;
    return (button == TAB_ENV ? PW_SRC_ENV1 : PW_SRC_LFO1) + number;
}

int EditorPreenWave::slotOf(int source, int dest) const {
    const float* v = ((const PreenWaveParams*)engine()->getPatchMemory())->value;
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        if ((int)v[connectionParam(i, PW_SOURCE)] == source && (int)v[connectionParam(i, PW_TARGET)] == dest) {
            return i;
        }
    }
    return -1;
}

void EditorPreenWave::clearSlot(int slot) {
    for (int p = 0; p < PW_CONNECTION_PARAM_COUNT; p++) {
        setParam(connectionParam(slot, p), 0.0f);
    }
}

// Changes the amount of the connection, which is created if needed.
void EditorPreenWave::connect(int source, int param, int ticks) {
    const int dest = param < PW_ENVS ? destOf(param) : (int)PW_DST_NONE;
    if (dest == PW_DST_NONE) {
        return;
    }
    heldDest_ = dest;
    int slot = slotOf(source, dest);
    if (slot == -1) {
        slot = slotOf(PW_SRC_NONE, PW_DST_NONE);
        matrixFull_ = slot == -1;
        if (matrixFull_) {
            return;
        }
        clearSlot(slot);
        setParam(connectionParam(slot, PW_TARGET), (float)dest);
        setParam(connectionParam(slot, PW_SOURCE), (float)source);
    }
    matrixFull_ = false;
    heldSlots_ |= (uint16_t)(1u << slot);
    const int amount = connectionParam(slot, PW_AMOUNT);
    setParam(amount, moved(infoOf(amount), ((const PreenWaveParams*)engine()->getPatchMemory())->value[amount], ticks));
}

void EditorPreenWave::encoderTurnedWhileButtonPressed(int encoder, int ticks, int button) {
    const int source = sourceOfButton(button);
    if (source == PW_SRC_NONE) {
        encoderTurned(encoder, ticks);
        return;
    }
    heldSource_ = source;
    connect(source, paramOf(encoder), ticks);
}

bool EditorPreenWave::buttonHeld(int button) {
    const int source = sourceOfButton(button);
    if (source == PW_SRC_NONE) {
        return false;
    }
    heldSource_ = source;
    return true;
}

// The pages with something to connect. MIX is on the button that is not held.
int EditorPreenWave::heldPageOf(int heldButton, int button) {
    if (button <= TAB_FILTER) {
        return button;
    }
    return button < kRowButton && button != heldButton ? (int)TAB_MIX : (int)TAB_HOME;
}

// While ENV or LFO is held, the last button changes what the other ones choose:
// which envelope or LFO, or the page.
void EditorPreenWave::twoButtonsPressed(int button1, int button2) {
    if (sourceOfButton(button1) == PW_SRC_NONE || button2 < 0 || button2 > kRowButton) {
        return;
    }
    if (button2 == kRowButton) {
        heldPages_ = !heldPages_;
    } else if (heldPages_) {
        const int t = heldPageOf(button1, button2);
        if (t == TAB_HOME) {
            return;
        }
        browser_ = false;
        openTab(t);
        heldDest_ = PW_DST_NONE;
    } else if (button2 < kSourcesByButton) {
        enginePageState_[button1] = (uint8_t)button2;
        heldDest_ = PW_DST_NONE;
    } else {
        return;
    }
    heldSource_ = sourceOfButton(button1);
    matrixFull_ = false;
    if (heldPages_ && button2 != kRowButton) {
        synthState_->propagateNewScreenPage();
    }
}

void EditorPreenWave::buttonReleased(int button) {
    heldPages_ = false;
    if (heldSource_ == PW_SRC_NONE) {
        return;
    }
    // The connections left at 0 are removed.
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        if ((heldSlots_ >> i & 1) != 0 &&
            fabsf(((const PreenWaveParams*)engine()->getPatchMemory())->value[connectionParam(i, PW_AMOUNT)]) < 0.005f) {
            clearSlot(i);
        }
    }
    heldSource_ = PW_SRC_NONE;
    heldDest_ = PW_DST_NONE;
    matrixFull_ = false;
    heldSlots_ = 0;
}

// Pressed again: the next view.
void EditorPreenWave::openTab(int t) {
    if (tab() == t) {
        enginePageState_[t] = (uint8_t)((view() + 1) % tabViews[t]);
    }
    synthState_->fullState_.mainPage = (int8_t)t;
    editPage_ = 0;
}

void EditorPreenWave::buttonPressed(int button) {
    int8_t& page = synthState_->fullState_.mainPage;
    browser_ = false;
    if (button == BUTTON_BACK || button == BUTTON_SWITCH_EDIT || button == BUTTON_SWITCH_MENU) {
        page = TAB_HOME;
        more_ = false;
    } else if (button == kRowButton) {
        more_ = !more_;
    } else if (button >= 0 && button < kRowButton) {
        openTab(rowTabs[more_][button]);
    }
}

void EditorPreenWave::buttonLongPressed(int instrument, int button) {
    (void)instrument;
    if (tab() != TAB_ARP || view() != ARP_PATTERN) {
        return;
    }
    if (button == BUTTON_PREVIOUS_INSTRUMENT) {
        copyArpUserPattern();
    } else if (button == BUTTON_NEXT_INSTRUMENT) {
        pasteArpUserPattern();
    }
}

void EditorPreenWave::paintCanvas(int zone, Canvas& canvas) {
    if (zone >= ZONE_BOX && zone < ZONE_BOX + BOX_COUNT) {
        paintBox(canvas, zone - ZONE_BOX);
        return;
    }
    if (zone >= ZONE_KNOB && zone < ZONE_KNOB + NUMBER_OF_ENCODERS) {
        const int encoder = zone - ZONE_KNOB;
        const int x = encoder % 3 * kKnobW;
        const int y = kKnobsY + encoder / 3 * kKnobsH;
        canvas.setClip(x, y, x + kKnobW, y + kKnobsH);
        canvas.fill(x, y, kKnobW, kKnobsH, kBack);
        paintKnob(canvas, encoder, x, y);
        return;
    }
    canvas.fill(0, 0, Canvas::WIDTH, 320, kBack);
    if (zone == ZONE_TABS) {
        paintTabs(canvas);
        return;
    }
    paintPicture(canvas);
    if (shown_.heldSource != PW_SRC_NONE) {
        paintHeld(canvas);
    }
}

void EditorPreenWave::paintPicture(Canvas& canvas) {
    const int t = tab();
    if (t == TAB_HOME) {
        for (int b = 0; b < BOX_COUNT; b++) {
            paintBox(canvas, b);
        }
        canvas.clearClip();
        return;
    }
    canvas.fill(0, kPictureY, Canvas::WIDTH, kPictureH, kPanel);
    switch (t) {
    case TAB_OSC_A:
    case TAB_OSC_B: {
        if (view() == 1) {
            paintUnison(canvas, t);
            break;
        }
        if (shown_.browser) {
            paintBrowser(canvas, t);
            break;
        }
        paintWaves(canvas, t, 12, kPictureY + 16, 216, kPictureH - 20, 18);
        const int warp = (int)shown_.value[oscParam(t, PW_WARP)];
        canvas.text(tableName(t), 6, kPictureY + 4, kOscColor[t]);
        if (shown_.fileState[t] != PW_FILE_READY) {
            static const char* const messages[] = {"", "loading", "not found", "no room"};
            const int state = shown_.fileState[t];
            canvas.text(messages[state], 78, kPictureY + 4, state == PW_FILE_LOADING ? kDim : kFilterColor);
        }
        if (warp != PW_WARP_OFF) {
            canvas.textRight(preenWaveParamInfo[PW_WARP].valueNames[warp], 234, kPictureY + 4, kDim);
        }
        break;
    }
    case TAB_FILTER:
        paintFilter(canvas, 0, kPictureY, Canvas::WIDTH, kPictureH, true);
        break;
    case TAB_ENV:
        paintEnvelope(canvas, view(), 6, kPictureY + 18, 228, kPictureH - 20, true);
        break;
    case TAB_LFO:
        paintLfo(canvas, view(), 6, kPictureY + 18, 228, kPictureH - 22, true);
        break;
    case TAB_MATRIX:
        paintMatrix(canvas);
        break;
    case TAB_ARP:
        paintArp(canvas);
        break;
    case TAB_FX:
        paintFx(canvas);
        break;
    case TAB_VOICE:
        paintVoice(canvas);
        break;
    case TAB_MIX:
        paintMix(canvas);
        break;
    }
    canvas.fill(0, kPictureY + kPictureH - 1, Canvas::WIDTH, 1, kPanelEdge);
}

int EditorPreenWave::boxY(int box) {
    return kPictureY + (box <= BOX_OSC_B ? 0 : kBoxH + 2);
}

// One box of the home page. The canvas stays clipped to it.
void EditorPreenWave::paintBox(Canvas& canvas, int box) {
    static const char* const names[BOX_COUNT] = {"A", "B", "FILTER", "ENV", "LFO"};
    static const CanvasColor colors[BOX_COUNT] = {kOscColor[0], kOscColor[1], kFilterColor, kEnvColor, kLfoColor};
    static const uint8_t left[BOX_COUNT] = {0, 121, 0, 121, 181};
    static const uint8_t width[BOX_COUNT] = {119, 119, 119, 58, 59};
    const int x = left[box];
    const int y = boxY(box);
    const int w = width[box];
    canvas.setClip(x, y, x + w, y + kBoxH);
    canvas.fill(x, y, w, kBoxH, kPanel);
    switch (box) {
    case BOX_OSC_A:
    case BOX_OSC_B:
        paintWaves(canvas, box, x + 6, y + 5, 107, kBoxH - 7, 9);
        break;
    case BOX_FILTER:
        paintFilter(canvas, x, y + 6, w, kBoxH - 6, false);
        break;
    case BOX_ENV:
        paintEnvelope(canvas, 0, x + 4, y + 18, w - 8, kBoxH - 20, false);
        break;
    default:
        paintLfo(canvas, 0, x + 4, y + 18, w - 8, kBoxH - 22, false);
        break;
    }
    canvas.fill(x, y + kBoxH - 1, w, 1, kPanelEdge);
    canvas.text(names[box], x + 4, y + (box <= BOX_OSC_B ? 4 : 2), colors[box]);
}

// The frames of the table one behind the other. The one played is lit.
void EditorPreenWave::paintWaves(Canvas& canvas, int osc, int x, int y, int w, int h, int frames) {
    static uint16_t index[Canvas::WIDTH + 1];
    static float shape[Canvas::WIDTH + 1];

    const CanvasColor color = kOscColor[osc];
    const float* v = shown_.value + oscParam(osc, 0);
    const int16_t* table = shown_.table[osc];
    const bool on = v[PW_LEVEL] > 0.0f && shown_.fileState[osc] == PW_FILE_READY;
    const float slideX = w * 0.26f;
    const float slideY = h * 0.52f;
    const float height = h * 0.19f;
    const int n = w - (int)slideX;
    const float position = shown_.position[osc];
    preenWaveShapeIndex((int)v[PW_WARP], shown_.amount[osc], index, n);

    bool playedDone = false;
    for (int i = frames - 1; i >= -1; i--) {
        // The played one goes in its place, between two frames.
        const float place = i < 0 ? -1.0f : (float)i / (frames - 1);
        const bool played = !playedDone && place <= position;
        const float p = played ? position : place;
        if (played) {
            playedDone = true;
            i++;
        } else if (i < 0) {
            break;
        }
        const int left = x + (int)(p * slideX + 0.5f);
        const float middle = y + h - height - 2.0f - p * slideY;
        preenWaveShape(table, p, index, shape, n);
        for (int k = 0; k <= n; k++) {
            shape[k] = middle - shape[k] * height;
        }
        const int base = (int)(middle + height) + 2;
        canvas.curveFill(left, shape, n, base, kPanel);
        if (played) {
            // Not beyond the frame in front: it hides the rest of the area.
            const int front = x + (int)(place * slideX + 0.5f);
            canvas.curveFill(left, shape, n - (left - front), base, color, on ? 0.35f : 0.1f);
            canvas.curve(left, shape, n, 5.0f, color, on ? 0.35f : 0.1f);
            canvas.curve(left, shape, n, 1.6f, on ? kWhite : kDim);
        } else {
            canvas.curve(left, shape, n, 1.0f, color, on ? 0.75f - 0.5f * p : 0.2f);
        }
    }
}

// Five names around the chosen one, with the shapes of the tables in flash.
void EditorPreenWave::paintBrowser(Canvas& canvas, int osc) {
    static const int kRows = 5, kRowH = 25, kShapes = 4, kShapeW = 28;
    uint16_t index[kShapeW + 1];
    float shape[kShapeW + 1];
    const int chosen = tableIndex(osc);
    const int inFlash = preenWaveFactoryCount();
    const int count = inFlash + preenWaveFileCount();
    preenWaveShapeIndex(PW_WARP_OFF, 0.0f, index, kShapeW);
    for (int row = 0; row < kRows; row++) {
        const int table = (chosen == -1 ? inFlash - 1 : chosen) + row - kRows / 2;
        if (table < 0 || table >= count) {
            continue;
        }
        const int y = kPictureY + 2 + row * kRowH;
        const bool lit = table == chosen;
        if (lit) {
            canvas.fill(2, y, 236, kRowH - 1, kLine);
            canvas.fill(2, y, 2, kRowH - 1, kOscColor[osc]);
        }
        if (table >= inFlash) {
            canvas.text(preenWaveFileName(table - inFlash), 12, y + 6, lit ? kWhite : kDim);
            canvas.textRight(".wav", 232, y + 6, kOff);
            continue;
        }
        canvas.text(preenWaveParamInfo[PW_TABLE].valueNames[table], 12, y + 6, lit ? kWhite : kDim);
        for (int s = 0; s < kShapes; s++) {
            preenWaveShape(preenWaveFactoryTable(table), (float)s / (kShapes - 1), index, shape, kShapeW);
            for (int i = 0; i <= kShapeW; i++) {
                shape[i] = y + 12 - shape[i] * 9.0f;
            }
            canvas.curve(100 + s * 34, shape, kShapeW, 1.4f, kOscColor[osc], lit ? 1.0f : 0.35f);
        }
    }
}

// The copies, from left to right as they are heard, with their tuning in cents.
void EditorPreenWave::paintUnison(Canvas& canvas, int osc) {
    static const int kWidth = 40;
    static const int kFade = 12;
    uint16_t index[kWidth + 1];
    float shape[kWidth + 1];
    float moved[kWidth + 1];

    const CanvasColor color = kOscColor[osc];
    const float* v = shown_.value + oscParam(osc, 0);
    const int copies = (int)v[PW_UNISON];
    const float detuneNow = clamp01(v[PW_DETUNE] + shown_.mod[oscDest(osc, PW_DST_DETUNE)]);
    const float width = clamp01(v[PW_WIDTH] + shown_.mod[oscDest(osc, PW_DST_WIDTH)]);
    const int bottom = kPictureY + kPictureH;
    preenWaveShapeIndex((int)v[PW_WARP], shown_.amount[osc], index, kWidth);
    preenWaveShape(shown_.table[osc], shown_.position[osc], index, shape, kWidth);

    char text[12];
    char* end = putInt(text, copies);
    *end = 0;
    canvas.text(text, 6, kPictureY + 4, color);
    canvas.text(copies > 1 ? "copies" : "copy", 22, kPictureY + 4, kDim);
    canvas.text("L", 6, bottom - 14, kDim);
    canvas.textRight("R", 234, bottom - 14, kDim);
    canvas.fill(120, kPictureY + 18, 1, kPictureH - 36, kLine);

    for (int i = 0; i < copies; i++) {
        const float spread = copies > 1 ? 2.0f * i / (copies - 1) - 1.0f : 0.0f;
        const float detune = spread * detuneNow;
        const int center = 120 + (int)(spread * width * 84.0f);
        const float middle = kPictureY + 58 - fabsf(spread) * 8.0f;
        // Detuned copies drift apart.
        const float drift = shown_.playing ? unisonDrift_ * spread : detune * 0.25f;
        const int shift = (int)((drift - floorf(drift)) * kWidth);
        for (int k = 0; k <= kWidth; k++) {
            moved[k] = middle - shape[(k + shift) % kWidth] * 26.0f;
        }
        // The two ends fade: the wave slides through, with no hard edge.
        for (int k = 0; k < kWidth; k++) {
            const int edge = k < kWidth - 1 - k ? k : kWidth - 1 - k;
            canvas.curve(center - kWidth / 2 + k, moved + k, 1, 1.6f, color, edge < kFade ? (edge + 1.0f) / (kFade + 1) : 1.0f);
        }

        const int cents = (int)(detune * 51.9f + (detune < 0.0f ? -0.5f : 0.5f));
        end = text;
        if (cents != 0) {
            *end++ = cents > 0 ? '+' : '-';
        }
        end = putInt(end, cents < 0 ? -cents : cents);
        *end = 0;
        // On two lines, or they would overlap.
        const int line = bottom - (i % 2 == 0 ? 26 : 14);
        canvas.fill(center - 1, bottom - 36, 3, 6, color);
        if (width > 0.25f || i == copies / 2) {
            canvas.textCentered(text, center, line, kText);
        }
    }
}

void EditorPreenWave::paintFilter(Canvas& canvas, int x, int y, int w, int h, bool big) {
    float curve[Canvas::WIDTH + 1];
    const int type = (int)shown_.value[PW_FILTER_TYPE];
    const float k = 1.8f - 1.7f * shown_.reso;
    const float mix = shown_.value[PW_FILTER_MIX];
    const float zero = y + h * 0.4f;
    const float octave = h * 0.1f;

    if (big) {
        for (int i = 1; i < 4; i++) {
            canvas.fill(0, y + h * i / 4, w, 1, kLine);
        }
        // 100 Hz, 1 kHz, 10 kHz on 20 Hz to 20 kHz.
        static const char* const names[3] = {"100", "1k", "10k"};
        for (int i = 0; i < 3; i++) {
            const int gridX = (int)(w * (0.233f + i / 3.0f));
            canvas.fill(gridX, y, 1, h, kLine);
            canvas.textRight(names[i], gridX - 3, y + h - 13, kDim);
        }
    }

    for (int i = 0; i <= w; i += 2) {
        const float r = powf(1000.0f, (float)i / w - shown_.cutoff);
        const float real = 1.0f - r * r;
        const float imaginary = k * r;
        const float down = 1.0f / (real * real + imaginary * imaginary);
        float power; // square of the gain
        switch (type) {
        case PW_LP24:
            power = down * down;
            break;
        case PW_BAND:
            power = imaginary * imaginary * down;
            break;
        case PW_HIGH:
            power = r * r * r * r * down;
            break;
        case PW_NOTCH:
            power = real * real * down;
            break;
        default:
            power = down;
            break;
        }
        power = power * mix * mix + (1.0f - mix) * (1.0f - mix) + 0.00001f;
        float level = zero - log2f(power) * 0.5f * octave;
        level = level < y + 2.0f ? y + 2.0f : (level > y + h ? (float)(y + h) : level);
        curve[i] = level;
        if (i > 0) {
            curve[i - 1] = (curve[i - 2] + level) * 0.5f;
        }
    }
    if (w % 2 == 1) {
        curve[w] = curve[w - 1];
    }
    canvas.curveFill(x, curve, w, y + h, kFilterColor, 0.22f);
    canvas.curve(x, curve, w, big ? 2.0f : 1.6f, kFilterColor);

    if (big) {
        const float dotX = w * shown_.cutoff;
        const float dotY = curve[(int)dotX];
        canvas.disc(x + dotX, dotY, 5.0f, kFilterColor);
        canvas.disc(x + dotX, dotY, 3.0f, kWhite);
        canvas.text(preenWaveParamInfo[PW_FILTER_TYPE].valueNames[type], 6, y + 4, kFilterColor);
    }
}

void EditorPreenWave::paintMix(Canvas& canvas) {
    static const char* const names[4] = {"OSC A", "OSC B", "SUB", "NOISE"};
    static const int8_t params[4] = {PW_LEVEL, PW_B + PW_LEVEL, PW_SUB, PW_NOISE};
    static const CanvasColor colors[4] = {kOscColor[0], kOscColor[1], kText, kDim};
    for (int i = 0; i < 4; i++) {
        const int y = kPictureY + 3 + i * 31;
        const float level = shown_.value[params[i]];
        canvas.fill(6, y, 228, 28, kLine);
        canvas.fill(6, y, (int)(228 * level), 28, colors[i], 0.35f);
        // The part heard now.
        canvas.fill(6, y + 23, (int)(228 * level * shown_.envLevel[0]), 5, colors[i]);
        canvas.text(names[i], 14, y + 6, kWhite);
        char text[12];
        formatValue(params[i], level, text);
        canvas.textRight(text, 226, y + 6, kWhite);
    }
}

// Part of the way done after a part of the time, and the opposite.
static float stagePart(float bend, float time) {
    return (1.0f - expf(-bend * time)) / (1.0f - expf(-bend));
}
static float stageTime(float bend, float part) {
    const float left = 1.0f - part * (1.0f - expf(-bend));
    return left > 0.0f ? -logf(left) / bend : 1.0f;
}

void EditorPreenWave::paintEnvelope(Canvas& canvas, int env, int x, int y, int w, int h, bool big) {
    float curve[Canvas::WIDTH + 1];
    const float* v = shown_.value + envParam(env, 0);
    const float sustain = v[PW_SUSTAIN];
    const float attackBend = preenWaveAttackBend(v[PW_ENV_CURVE]);
    const float decayBend = preenWaveDecayBend(v[PW_ENV_CURVE]);
    const float attackW = w * (0.01f + 0.29f * v[PW_ATTACK]);
    const float decayW = w * (0.01f + 0.29f * v[PW_DECAY]);
    const float releaseX = w * 0.68f;
    const float releaseW = w * (0.01f + 0.3f * v[PW_RELEASE]);
    const float height = h - 6.0f;
    const float base = y + h - 2.0f;

    for (int i = 0; i <= w; i++) {
        float level;
        if (i < attackW) {
            level = stagePart(attackBend, i / attackW);
        } else if (i < attackW + decayW) {
            level = 1.0f - (1.0f - sustain) * stagePart(decayBend, (i - attackW) / decayW);
        } else if (i < releaseX) {
            level = sustain;
        } else if (i < releaseX + releaseW) {
            level = sustain * (1.0f - stagePart(decayBend, (i - releaseX) / releaseW));
        } else {
            level = 0.0f;
        }
        curve[i] = base - level * height;
    }
    canvas.curveFill(x, curve, w, (int)base, kEnvColor, 0.22f);
    canvas.curve(x, curve, w, big ? 2.0f : 1.6f, kEnvColor);

    if (shown_.playing) {
        const float level = shown_.envLevel[env];
        const float from = shown_.envFrom[env];
        float dotX;
        switch (shown_.envStage[env]) {
        case PW_ENV_ATTACK:
            dotX = stageTime(attackBend, level) * attackW;
            break;
        case PW_ENV_DECAY:
            dotX = attackW + (sustain < 0.999f ? stageTime(decayBend, (1.0f - level) / (1.0f - sustain)) : 1.0f) * decayW;
            break;
        case PW_ENV_SUSTAIN:
            dotX = (attackW + decayW + releaseX) * 0.5f;
            break;
        default:
            dotX = releaseX + (from > 0.0f ? stageTime(decayBend, 1.0f - level / from) : 1.0f) * releaseW;
            break;
        }
        canvas.disc(x + dotX, base - level * height, big ? 5.0f : 3.5f, kEnvColor);
        canvas.disc(x + dotX, base - level * height, big ? 3.0f : 2.0f, kWhite);
    }
    if (big) {
        canvas.text(sourceName(PW_SRC_ENV1 + env), 6, kPictureY + 4, kEnvColor);
        if (env == 0) {
            canvas.text("volume", 60, kPictureY + 4, kDim);
        }
    }
}

// Two notes: the pitch, the keys, then envelope 1.
void EditorPreenWave::paintVoice(Canvas& canvas) {
    static const int kFirst = 12, kSecond = 100, kEnd = 200, kWidth = 216;
    float curve[kWidth + 1];
    const float* v = shown_.value;
    const int mode = (int)v[PW_MODE];
    const bool overlap = mode == PW_LEGATO || (int)v[PW_GLIDE_ON] == PW_GLIDE_TIED;
    const int firstEnd = overlap ? kSecond + 24 : kSecond - 12;
    const float glideW = v[PW_GLIDE] > 0.0f ? 4.0f + 84.0f * v[PW_GLIDE] : 0.0f;
    const int low = kPictureY + 54, high = kPictureY + 28;

    canvas.text(infoOf(PW_MODE).valueNames[mode], 6, kPictureY + 4, kVoiceColor);

    // The first note stays when there are several voices.
    for (int i = 0; i <= kWidth; i++) {
        const float t = i - (kSecond - kFirst);
        curve[i] = t <= 0.0f ? low : (t < glideW ? low + (high - low) * t / glideW : (float)high);
    }
    if (mode == PW_POLY) {
        canvas.fill(kFirst, low - 1, firstEnd - kFirst, 2, kVoiceColor, 0.6f);
        canvas.curve(kSecond, curve + kSecond - kFirst + (glideW > 0.0f ? 0 : 1), kEnd - kSecond, 2.0f, kVoiceColor);
    } else {
        canvas.curve(kFirst, curve, kEnd - kFirst, 2.0f, kVoiceColor);
    }

    canvas.fill(kFirst, kPictureY + 66, firstEnd - kFirst, 4, kDim);
    canvas.fill(kSecond, kPictureY + 72, kEnd - kSecond, 4, kText);

    // Short stages: only their shape.
    const float sustain = v[envParam(0, PW_SUSTAIN)];
    const float attackW = 3.0f + 24.0f * v[envParam(0, PW_ATTACK)];
    const float decayW = 3.0f + 24.0f * v[envParam(0, PW_DECAY)];
    const float releaseW = 3.0f + 24.0f * v[envParam(0, PW_RELEASE)];
    const int base = kPictureY + kPictureH - 6;
    const float height = 36.0f;
    const int notes = mode == PW_LEGATO ? 1 : 2;
    for (int n = 0; n < notes; n++) {
        const int start = n == 0 ? kFirst : kSecond;
        const int stop = n == 0 && notes == 2 ? (mode == PW_MONO && overlap ? kSecond : firstEnd) : kEnd;
        const int end = mode == PW_MONO && n == 0 ? kSecond : kFirst + kWidth;
        const int w = end - start;
        float level = 0.0f, from = 0.0f;
        for (int i = 0; i <= w; i++) {
            if (start + i <= stop) {
                level = i < attackW ? i / attackW : (i < attackW + decayW ? 1.0f - (1.0f - sustain) * (i - attackW) / decayW : sustain);
                from = level;
            } else {
                level = from * (1.0f - (start + i - stop) / releaseW);
                level = level > 0.0f ? level : 0.0f;
            }
            curve[i] = base - level * height;
        }
        // Darker, like the pitch of the first note.
        const bool dark = mode == PW_POLY && n == 0;
        canvas.curveFill(start, curve, w, base, kEnvColor, dark ? 0.12f : 0.22f);
        canvas.curve(start, curve, w, 1.6f, kEnvColor, dark ? 0.45f : 1.0f);
    }
}

// One cycle, with its points.
void EditorPreenWave::paintLfo(Canvas& canvas, int lfo, int x, int y, int w, int h, bool big) {
    float curve[Canvas::WIDTH + 1];
    PreenWaveLfoPatch patch;
    const float* v = shown_.value + lfoParam(lfo, 0);
    preenWaveSetLfo(patch, v);
    const float middle = y + h * 0.5f;
    const float height = h * 0.5f - 6.0f;
    for (int i = 0; i <= w; i++) {
        curve[i] = middle - preenWaveLfoValue(patch, i < w ? (float)i / w : 0.9999f) * height;
    }
    if (big) {
        for (int i = 0; i <= PW_LFO_POINTS; i++) {
            canvas.fill(x + w * i / PW_LFO_POINTS, y, 1, h, kLine);
        }
    }
    canvas.fill(x, (int)middle, w, 1, kLine);
    canvas.curveFill(x, curve, w, y + h, kLfoColor, 0.18f);
    canvas.curve(x, curve, w, big ? 2.0f : 1.6f, kLfoColor);
    if (big) {
        for (int i = 0; i < PW_LFO_POINTS; i++) {
            const bool chosen = i == point_[lfo];
            const float dotX = x + (float)w * i / PW_LFO_POINTS;
            const float dotY = middle - patch.point[i] * height;
            canvas.disc(dotX, dotY, chosen ? 6.0f : 3.5f, kLfoColor);
            canvas.disc(dotX, dotY, chosen ? 4.0f : 2.0f, chosen ? kPanel : kLfoColor);
        }
    }
    const float phase = shown_.lfoPhase[lfo];
    if (phase >= 0.0f) {
        const float dotY = middle - preenWaveLfoValue(patch, phase) * height;
        if (big) {
            canvas.fill(x + (int)(phase * w), y, 1, h, kWhite, 0.4f);
        }
        canvas.disc(x + phase * w, dotY, big ? 3.0f : 2.0f, kWhite);
    }
    if (big) {
        canvas.text(sourceName(PW_SRC_LFO1 + lfo), 6, kPictureY + 4, kLfoColor);
        canvas.textRight(infoOf(lfoParam(lfo, PW_LFO_RATE)).valueNames[(int)v[PW_LFO_RATE]], 234, kPictureY + 4, kDim);
    }
}

// Seven connections around the chosen one.
void EditorPreenWave::paintMatrix(Canvas& canvas) {
    static const int kRows = 7, kRowH = 18, kBarX = 114, kBarW = 40;
    int first = slot_ - kRows / 2;
    first = first < 0 ? 0 : (first > PW_CONNECTIONS - kRows ? PW_CONNECTIONS - kRows : first);
    for (int row = 0; row < kRows; row++) {
        const int slot = first + row;
        const int y = kPictureY + 1 + row * kRowH;
        const float* c = shown_.value + connectionParam(slot, 0);
        const int source = (int)c[PW_SOURCE];
        const int dest = (int)c[PW_TARGET];
        const bool chosen = slot == (int)shown_.value[UI_SLOT] - 1;
        const bool used = source != PW_SRC_NONE || dest != PW_DST_NONE;
        if (chosen) {
            canvas.fill(2, y, 236, kRowH - 1, kLine);
            canvas.fill(2, y, 2, kRowH - 1, kMatrixColor);
        }
        char text[8];
        *putInt(text, slot + 1) = 0;
        canvas.textRight(text, 24, y + 3, chosen ? kWhite : kOff);
        if (!used) {
            canvas.text("-", 34, y + 3, kOff);
            continue;
        }
        const CanvasColor color = colorOfSource(source);
        canvas.text(sourceName(source), 34, y + 3, source == PW_SRC_NONE ? kOff : color);
        canvas.fill(kBarX, y + 7, kBarW, 3, chosen ? kOff : kLine);
        const int length = (int)(fabsf(c[PW_AMOUNT]) * kBarW * 0.5f + 0.5f);
        canvas.fill(kBarX + kBarW / 2 - (c[PW_AMOUNT] < 0.0f ? length : 0), y + 7, length, 3, color);
        canvas.fill(kBarX + kBarW / 2, y + 5, 1, 7, kDim);
        canvas.text(targetName(dest), 164, y + 3, dest == PW_DST_NONE ? kOff : kText);
    }
}

// The steps of the pattern: high for an accent, with a cap of the colour of the
// mode.
void EditorPreenWave::paintArp(Canvas& canvas) {
    const int v = view();
    const int pattern = (int)shown_.value[UI_ARP_PATTERN];
    const int cursor = (int)shown_.value[UI_ARP_CURSOR] - 1;
    if (isFactoryPattern()) {
        canvas.text("Pattern", 6, kPictureY + 4, kArpColor);
        canvas.text(patternNames[pattern], 70, kPictureY + 4, kArpColor);
    } else {
        canvas.text(patternNames[pattern], 6, kPictureY + 4, kArpColor);
    }
    if (v == ARP_PLAY) {
        canvas.textRight(divisionNames[(int)shown_.value[UI_ARP_DIVISION]], 234, kPictureY + 4, kDim);
        canvas.textRight(directionNames[(int)shown_.value[UI_ARP_DIRECTION]], 190, kPictureY + 4, kDim);
    } else if (v == ARP_PATTERN) {
        const int mode = shown_.stepMode[cursor];
        canvas.textRight(arpModeNames[mode], 234, kPictureY + 4, arpModeColors[mode]);
    }
    int modes[16];
    for (int i = 0; i < 16; i++) {
        modes[i] = shown_.stepMode[i];
    }
    StepPicture steps;
    setArpSteps(steps, shown_.stepsOn, shown_.stepsAccent, shown_.stepCount, modes);
    steps.cursor = (int8_t)(v == ARP_PATTERN ? cursor : -1);
    steps.played = (int8_t)(v == ARP_PLAY ? shown_.stepPlayed : -1);
    paintSteps(canvas, steps, 8, kPictureY + 113, 14, 72, kArpColor, kLine);
}

// The way of the sound: the effect with the dry sound above it, then the reverb.
void EditorPreenWave::paintFx(Canvas& canvas) {
    static const int kLineY = kPictureY + 50, kDryY = kPictureY + 20, kReverbY = kPictureY + 98;
    const int type = (int)shown_.value[UI_FX_TYPE];
    const bool on = type != FILTER2_OFF;
    const float mix = clamp01(shown_.value[UI_FX_MIX]);
    const float send = shown_.value[UI_REVERB];
    if (on) {
        const float dry = 1.0f - 0.8f * mix;
        const float wet = 0.2f + 0.8f * mix;
        canvas.fill(54, kLineY - 1, 10, 2, kDim);
        canvas.fill(64, kDryY, 2, kLineY - kDryY + 1, kDim, dry);
        canvas.fill(66, kDryY, 104, 2, kDim, dry);
        canvas.fill(170, kDryY, 2, kLineY - kDryY + 1, kDim, dry);
        canvas.fill(66, kLineY - 1, 104, 2, kFxColor, wet);
        canvas.fill(172, kLineY - 1, 22, 2, kDim);
    } else {
        canvas.fill(54, kLineY - 1, 140, 2, kDim);
    }
    canvas.fill(181, kLineY + 1, 2, kReverbY - kLineY, kFxColor, 0.2f + 0.8f * send);
    canvas.fill(156, kReverbY - 1, 25, 2, kFxColor, 0.2f + 0.8f * send);
    paintEffectBox(canvas, "WAVE", 6, kLineY - 14, 48, 28, kOscColor[0], true);
    paintEffectBox(canvas, fx2LongNames[type], 78, kLineY - 16, 80, 32, on ? kFxColor : kOff, on);
    paintEffectBox(canvas, "OUT", 194, kLineY - 14, 40, 28, kDim, true);
    paintEffectBox(canvas, "Reverb", 78, kReverbY - 14, 80, 28, send > 0.0f ? kFxColor : kOff, send > 0.0f);
    char text[12];
    formatValue(UI_REVERB, send, text);
    canvas.text(text, 190, kReverbY - 6, send > 0.0f ? kFxColor : kDim);
}

// What the encoders do while ENV or LFO is held.
void EditorPreenWave::paintHeld(Canvas& canvas) {
    static const int kW = 148;
    const bool hint = shown_.heldDest == PW_DST_NONE;
    const int h = hint ? 49 : 34;
    const int x = Canvas::WIDTH - kW;
    const CanvasColor color = colorOfSource(shown_.heldSource);
    canvas.fill(x, kPictureY, kW, h, kBack);
    canvas.fill(x, kPictureY, 2, h, color);
    canvas.fill(x, kPictureY + h, kW, 1, kLine);
    canvas.text(sourceName(shown_.heldSource), x + 10, kPictureY + 4, color);
    if (hint) {
        canvas.text("Turn knobs to", x + 10, kPictureY + 19, kText);
        canvas.text("add modulation", x + 10, kPictureY + 34, kText);
        return;
    }
    canvas.textRight(targetName(shown_.heldDest), 234, kPictureY + 4, kText);
    if (shown_.matrixFull) {
        canvas.text("Matrix full", x + 10, kPictureY + 19, kFilterColor);
        return;
    }
    float amount = 0.0f;
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        const float* c = shown_.value + connectionParam(i, 0);
        if ((int)c[PW_SOURCE] == shown_.heldSource && (int)c[PW_TARGET] == shown_.heldDest) {
            amount = c[PW_AMOUNT];
            break;
        }
    }
    char text[12];
    formatValue(connectionParam(0, PW_AMOUNT), amount, text);
    canvas.text(text, x + 10, kPictureY + 19, kWhite);
    const int length = (int)(fabsf(amount) * 40.0f + 0.5f);
    canvas.fill(x + 60, kPictureY + 24, 80, 3, kLine);
    canvas.fill(x + 100 - (amount < 0.0f ? length : 0), kPictureY + 24, length, 3, color);
    canvas.fill(x + 100, kPictureY + 21, 1, 9, kDim);
}

// A macro has the name of what it moves.
const char* EditorPreenWave::macroName(int macro) const {
    for (int i = 0; i < PW_CONNECTIONS; i++) {
        const float* c = shown_.value + connectionParam(i, 0);
        if ((int)c[PW_SOURCE] == PW_SRC_MACRO1 + macro && (int)c[PW_TARGET] != PW_DST_NONE) {
            return targetName((int)c[PW_TARGET]);
        }
    }
    return sourceName(PW_SRC_MACRO1 + macro);
}

// The name, the value and a bar. Under the bar, how far the strongest connections
// can move it. The other connections are dots beside the value.
void EditorPreenWave::paintKnob(Canvas& canvas, int encoder, int x, int y) {
    static const int kBarW = 68, kBarH = 4, kModH = 2, kModStep = 3;
    const int param = paramOf(encoder);
    if (param == UI_NONE) {
        return;
    }
    const PreenWaveParamInfo& info = infoOf(param);
    const DrawnKnob& knob = drawn_[encoder];
    const float value = knob.value;
    // Held: the knobs that cannot be modulated are dark.
    const bool dark = knob.locked || (knob.held != PW_SRC_NONE && (param >= PW_ENVS || destOf(param) == PW_DST_NONE));
    const CanvasColor color = dark ? kOff : colorOf(param);
    const int left = x + 6;
    const int bar = y + 38;

    canvas.text(knob.name, left, y + 6, dark ? kOff : kDim);

    char text[12];
    if (knob.file[0] != 0) {
        strcpy(text, knob.file);
    } else {
        formatValue(param, value, text);
    }
    const bool wrong = knob.fileState == PW_FILE_MISSING || knob.fileState == PW_FILE_NO_ROOM;
    canvas.text(text, left, y + 20, dark ? kOff : (wrong ? kFilterColor : (knob.lit ? color : kText)));

    const int count = (int)(info.max - info.min) + 1;
    if (param == UI_CLEAR) {
        canvas.fill(left, bar, kBarW, kBarH, kLine);
        return;
    }
    if ((info.format == PW_NAME || info.format == PW_NUMBER) && count <= 9) {
        // One segment for each choice.
        const int chosen = (int)(value - info.min + 0.5f);
        for (int i = 0; i < count; i++) {
            const int from = (kBarW + 2) * i / count;
            const int to = (kBarW + 2) * (i + 1) / count - 2;
            const bool lit = info.format == PW_NUMBER ? i <= chosen : i == chosen;
            canvas.fill(left + from, bar, to - from, kBarH, lit ? color : kLine);
        }
        return;
    }

    const float part = (value - info.min) / (info.max - info.min);
    const int place = (int)(part * kBarW + 0.5f);
    const int zero = info.min < 0.0f ? kBarW / 2 : 0;
    canvas.fill(left, bar, kBarW, kBarH, kLine);
    canvas.fill(left + (place < zero ? place : zero), bar, abs(place - zero), kBarH, color);
    const int mark = place < 1 ? 0 : (place > kBarW - 1 ? kBarW - 2 : place - 1);
    canvas.fill(left + mark, bar - 2, 2, kBarH + 4, dark ? kOff : kText);

    for (int i = 0; i < kMaxMods && knob.mods[i].source != PW_SRC_NONE; i++) {
        const CanvasColor modColor = colorOfSource(knob.mods[i].source);
        if (i >= kModLines) {
            canvas.fill(left + kBarW - 3 - (i - kModLines) * 4, y + 25, 3, 3, modColor);
            continue;
        }
        const float way = partOfAmount(destOf(param), knob.mods[i].amount * 0.01f);
        const float a = clamp01(part + way);
        const float b = isTwoSided(knob.mods[i].source) ? clamp01(part - way) : part;
        int from = (int)((a < b ? a : b) * kBarW + 0.5f);
        const int to = (int)((a < b ? b : a) * kBarW + 0.5f);
        // Always visible, also at the end of the bar.
        from = to - from < 2 ? (to < 2 ? 0 : to - 2) : from;
        canvas.fill(left + from, bar + kBarH + 3 + i * kModStep, to - from < 2 ? 2 : to - from, kModH, modColor);
    }
    if (knob.marker >= 0) {
        canvas.disc(left + knob.marker * 0.01f * kBarW, bar + kBarH * 0.5f, 3.0f, kWhite);
    }
}

void EditorPreenWave::paintTabs(Canvas& canvas) {
    const bool held = shown_.heldSource != PW_SRC_NONE;
    const int heldTab = shown_.heldSource >= PW_SRC_LFO1 ? TAB_LFO : TAB_ENV;
    const int number = shown_.heldSource - (heldTab == TAB_LFO ? PW_SRC_LFO1 : PW_SRC_ENV1);
    for (int b = 0; b <= kRowButton; b++) {
        const int x = (b % 3) * 81;
        const int y = kTabsY + 2 + (b / 3) * 28;
        if (b == kRowButton) {
            paintRowButton(canvas, x, y);
        } else if (!held) {
            paintTab(canvas, rowTabs[more_][b], x, y);
        } else if (b == heldTab || (!shown_.heldPages && b < kSourcesByButton)) {
            const bool down = b == heldTab;
            const bool chosen = down || b == number;
            char text[8];
            strcpy(text, tabNames[heldTab]);
            strcat(text, " ");
            putInt(text + strlen(text), (down ? number : b) + 1)[0] = 0;
            canvas.fill(x, y, 78, 26, down ? tabColors[heldTab] : (chosen ? kLine : kTab));
            canvas.fill(x, y, 78, 2, tabColors[heldTab], chosen ? 1.0f : 0.45f);
            canvas.textCentered(text, x + 39, y + 7, down ? kBack : (chosen ? kWhite : kDim));
        } else if (shown_.heldPages) {
            paintTab(canvas, heldPageOf(heldTab, b), x, y);
        } else {
            canvas.fill(x, y, 78, 26, kTab, 0.4f);
        }
    }
}

void EditorPreenWave::paintTab(Canvas& canvas, int t, int x, int y) {
    const bool active = t == tab();
    canvas.fill(x, y, 78, 26, active ? kLine : kTab);
    canvas.fill(x, y, 78, 2, tabColors[t], active ? 1.0f : 0.45f);
    canvas.textCentered(tabNames[t], x + 39, y + 6, active ? kWhite : kDim);
    for (int i = 0; tabViews[t] > 1 && i < tabViews[t]; i++) {
        // The current view is also marked on the other tabs.
        const bool current = i == viewOf(t);
        canvas.fill(x + 34 + i * 7, y + 21, 4, 3, current ? tabColors[t] : kOff, active ? 1.0f : (current ? 0.8f : 0.5f));
    }
}

// Like the action buttons of the other screens. Two squares: the full one is what
// the buttons show now. While ENV or LFO is held, in its colour and with a wave.
void EditorPreenWave::paintRowButton(Canvas& canvas, int x, int y) {
    static const int kWaveW = 18;
    const bool held = shown_.heldSource != PW_SRC_NONE;
    const CanvasColor color = held ? colorOfSource(shown_.heldSource) : kWhite;
    const CanvasColor edge = held ? color : kDim;
    const float edgeAlpha = held ? 1.0f : 0.45f;
    canvas.fill(x, y, 78, 26, kBack);
    canvas.fill(x, y, 78, 1, edge, edgeAlpha);
    canvas.fill(x, y + 25, 78, 1, edge, edgeAlpha);
    canvas.fill(x, y + 1, 1, 24, edge, edgeAlpha);
    canvas.fill(x + 77, y + 1, 1, 24, edge, edgeAlpha);

    const bool second = held ? shown_.heldPages != 0 : more_;
    for (int i = 0; i < 2; i++) {
        const int squareX = x + (held ? 38 : 25) + i * 17;
        const bool full = second == (i == 1);
        canvas.fill(squareX, y + 8, 11, 11, full ? color : kDim);
        if (!full) {
            canvas.fill(squareX + 1, y + 9, 9, 9, kBack);
        }
    }
    if (held) {
        float wave[kWaveW + 1];
        for (int i = 0; i <= kWaveW; i++) {
            wave[i] = y + 13.5f - 4.5f * sinf(i * (6.2831853f / kWaveW));
        }
        canvas.curve(x + 11, wave, kWaveW, 1.8f, color);
    }
}
