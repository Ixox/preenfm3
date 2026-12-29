/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "EditorJp8000.h"

#include <math.h>
#include <string.h>

#include "Jp8000Logo.h"
#include "Jp8000Pages.h"
#include "Jp8000Params.h"
#include "ScreenEditor.h"
#include "SynthState.h"
#include "Timbre.h"
#include "core/dsp/Curves.h"
#include "core/dsp/FxChain.h"
#include "gen/ParamTable.h"

namespace {


// Shown by the generic Info popup (slot 6 of the main page). Blank strings are
// blank lines; see ScreenEditor::showInfoPopup().
static const char* const jt8000InfoLines[] = {
    "",
    "JP-8000 style engine",
    "",
    "bk40-home/Jteensy8000",
    "(c) 2026 Kris Bishop",
    "MIT licence",
    "",
    "preenFM3 port",
    "Xavier Hosxe 2026",
    nullptr,
};


// The third encoder column only has 64 px before the screen edge: six large
// characters, which does not even hold "20000.0". Values are therefore drawn in
// the small font (8 px a character, so eight of them) and formatted to fit.
constexpr int kValueChars = 8;

const JT::Params::ParamDesc* descOf(int index) {
    if (index < 0 || index >= JP8000_PARAM_COUNT) {
        return nullptr;
    }
    return JT::Params::find(kJp8000ParamIds[index]);
}

float normOf(const Jp8000Params* params, int index) {
    return (float)params->value[index] * (1.0f / 255.0f);
}

// Highest position the engine can play: the delay line is a little shorter than
// the TIME scale.
float maxNormOf(int index) {
    const JT::Params::ParamDesc* d = index == JP8000_P100 ? descOf(index) : nullptr;
    return d == nullptr ? 1.0f : JT::Curves::toNorm(*d, JT::FxChain::kLongestDelayMs);
}

// First JP-8000 option of fx.mod_effect. Those types ignore RATE and FB.
constexpr int kFirstJpModType = 12;

bool isModRateOrFeedback(int index) {
    return index >= 0 && index < JP8000_PARAM_COUNT
        && (kJp8000ParamIds[index] == JT::Params::ID::FX_MOD_RATE
            || kJp8000ParamIds[index] == JT::Params::ID::FX_MOD_FEEDBACK);
}

// Text shown instead of the value of RATE or FB, nullptr to show the value.
const char* modOverrideText(const Jp8000Params* params, int index) {
    if (!isModRateOrFeedback(index)) {
        return nullptr;
    }
    for (int i = 0; i < JP8000_PARAM_COUNT; i++) {
        if (kJp8000ParamIds[i] == JT::Params::ID::FX_MOD_EFFECT) {
            const JT::Params::ParamDesc* d = descOf(i);
            if (d != nullptr && JT::Curves::toOptionIndex(*d, normOf(params, i)) >= kFirstJpModType) {
                return "--";
            }
            break;
        }
    }
    // 0 means the type's own value.
    return params->value[index] == 0 ? "Auto" : nullptr;
}

// Plain integer digits, no padding.
int appendInt(char* out, int value) {
    char tmp[8];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0 && n < 8) {
        tmp[n++] = (char)('0' + value % 10);
        value /= 10;
    }
    for (int i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }
    return n;
}

// `hundredths` / 100 with `decimals` digits after the point.
int appendFixed(char* out, int hundredths, int decimals) {
    int n = 0;
    if (hundredths < 0) {
        out[n++] = '-';
        hundredths = -hundredths;
    }
    n += appendInt(out + n, hundredths / 100);
    if (decimals > 0) {
        out[n++] = '.';
        int frac = hundredths % 100;
        if (decimals == 1) {
            out[n++] = (char)('0' + frac / 10);
        } else {
            if (frac < 10) {
                out[n++] = '0';
            }
            n += appendInt(out + n, frac);
        }
    }
    return n;
}

void appendString(char* out, int& n, const char* s) {
    while (*s != '\0' && n < kValueChars) {
        out[n++] = *s++;
    }
}

// Short panel names for options whose upstream text does not fit in
// kValueChars. Without these the truncation is ambiguous: "MoogDV L" is both
// LP4 and LP2, and "Flanger " is three different presets.
struct OptionShortName {
    uint16_t id;
    uint8_t option;
    const char* text;
};

static const OptionShortName kShortNames[] = {
    {JT::Params::ID::FILTER_MODE, 5, "XpanderM"},
    {JT::Params::ID::FILTER_VA_TYPE, 8, "DiodeLP4"},
    {JT::Params::ID::FILTER_VA_TYPE, 9, "Korg35LP"},
    {JT::Params::ID::FILTER_VA_TYPE, 10, "Korg35HP"},
    {JT::Params::ID::FILTER_VA_TYPE, 13, "MDV LP4"},
    {JT::Params::ID::FILTER_VA_TYPE, 14, "MDV LP2"},
    {JT::Params::ID::FILTER_VA_TYPE, 15, "MDV HP4"},
    {JT::Params::ID::FILTER_VA_TYPE, 16, "MDV BP"},
    {JT::Params::ID::FILTER_VA_TYPE, 17, "JP LPF24"},
    {JT::Params::ID::FILTER_VA_TYPE, 18, "JP LPF12"},
    {JT::Params::ID::FILTER_VA_TYPE, 19, "JP HPF24"},
    {JT::Params::ID::FILTER_VA_TYPE, 20, "JP HPF12"},
    {JT::Params::ID::FILTER_VA_TYPE, 21, "JP BPF24"},
    {JT::Params::ID::FILTER_VA_TYPE, 22, "JP BPF12"},
    {JT::Params::ID::FX_MOD_EFFECT, 4, "Flangr1"},
    {JT::Params::ID::FX_MOD_EFFECT, 5, "Flangr2"},
    {JT::Params::ID::FX_MOD_EFFECT, 6, "Flangr3"},
    {JT::Params::ID::FX_MOD_EFFECT, 11, "SuperChr"},
    {JT::Params::ID::FX_MOD_EFFECT, 12, "SChrSLW"},
    {JT::Params::ID::FX_MOD_EFFECT, 13, "SChrMID"},
    {JT::Params::ID::FX_MOD_EFFECT, 14, "SChrFST"},
    {JT::Params::ID::FX_MOD_EFFECT, 15, "SChrCLR"},
    {JT::Params::ID::FX_MOD_EFFECT, 16, "FlgSLW"},
    {JT::Params::ID::FX_MOD_EFFECT, 17, "FlgDEEP"},
    {JT::Params::ID::FX_MOD_EFFECT, 18, "FlgFST"},
    {JT::Params::ID::FX_MOD_EFFECT, 19, "DphSLW"},
    {JT::Params::ID::FX_MOD_EFFECT, 20, "JetPhas"},
    {JT::Params::ID::FX_MOD_EFFECT, 22, "Freeze1"},
    {JT::Params::ID::FX_MOD_EFFECT, 23, "Freeze2"},
};

const char* shortNameFor(uint16_t id, int option) {
    for (size_t i = 0; i < sizeof(kShortNames) / sizeof(kShortNames[0]); i++) {
        if (kShortNames[i].id == id && kShortNames[i].option == option) {
            return kShortNames[i].text;
        }
    }
    return nullptr;
}

// A few "norm" parameters are knobs whose physical unit the JP panel shows.
// Without a scale they read "0.00", which says nothing.
struct NormScale {
    uint16_t id;
    float scale;
    uint8_t decimals;
    const char* suffix;
};

static const NormScale kNormScales[] = {
    {JT::Params::ID::OSC1_FINE_TUNE, 100.0f, 0, "c"},
    {JT::Params::ID::OSC2_FINE_TUNE, 50.0f, 0, "c"},
    {JT::Params::ID::OSC1_DETUNE, 12.0f, 1, "st"},
    {JT::Params::ID::OSC2_DETUNE, 12.0f, 1, "st"},
};

const NormScale* normScaleFor(uint16_t id) {
    for (size_t i = 0; i < sizeof(kNormScales) / sizeof(kNormScales[0]); i++) {
        if (kNormScales[i].id == id) {
            return &kNormScales[i];
        }
    }
    return nullptr;
}

// One value, at most kValueChars characters, space padded so that a shorter
// value erases the longer one it replaces.
void formatValue(char* out, const JT::Params::ParamDesc* d, float norm) {
    int n = 0;

    if (d == nullptr) {
        // Nothing to show: blank the cell.
        for (int i = 0; i < kValueChars; i++) {
            out[i] = ' ';
        }
        out[kValueChars] = '\0';
        return;
    }

    if (d->type == JT::Params::Type::Select) {
        const int opt = JT::Curves::toOptionIndex(*d, norm);
        const char* shortName = shortNameFor(d->id, opt);
        if (shortName != nullptr) {
            appendString(out, n, shortName);
        } else if (d->options != nullptr && opt >= 0 && opt < d->optionCount) {
            appendString(out, n, d->options[opt]);
        }
    } else if (d->type == JT::Params::Type::Toggle) {
        appendString(out, n, norm >= 0.5f ? "ON" : "OFF");
    } else {
        const float eng = JT::Curves::toEngineering(*d, norm);
        const float magnitude = eng < 0.0f ? -eng : eng;
        const char* unit = d->unit != nullptr ? d->unit : "";

        if (strcmp(unit, "Hz") == 0) {
            if (magnitude >= 10000.0f) {
                n += appendFixed(out + n, (int)(eng / 10.0f + (eng < 0 ? -0.5f : 0.5f)), 1);
                out[n++] = 'k';
            } else if (magnitude >= 1000.0f) {
                n += appendFixed(out + n, (int)(eng / 10.0f + (eng < 0 ? -0.5f : 0.5f)), 2);
                out[n++] = 'k';
            } else if (magnitude >= 10.0f) {
                n += appendFixed(out + n, (int)(eng * 100.0f + (eng < 0 ? -0.5f : 0.5f)), 1);
            } else {
                n += appendFixed(out + n, (int)(eng * 100.0f + (eng < 0 ? -0.5f : 0.5f)), 2);
            }
        } else if (strcmp(unit, "ms") == 0 && magnitude >= 1000.0f) {
            n += appendFixed(out + n, (int)(eng / 10.0f + (eng < 0 ? -0.5f : 0.5f)), 2);
            out[n++] = 's';
        } else if (strcmp(unit, "norm") == 0) {
            const NormScale* scale = normScaleFor(d->id);
            if (scale != nullptr) {
                const float value = eng * scale->scale;
                if (value >= 0.0f && d->bipolarUi) {
                    out[n++] = '+';
                }
                n += appendFixed(out + n, (int)(value * 100.0f + (value < 0 ? -0.5f : 0.5f)),
                                 scale->decimals);
                appendString(out, n, scale->suffix);
            } else if (d->id == JT::Params::ID::GLIDE_TIME) {
                // The knob is a position on a log law; the time is what matters.
                constexpr float kGlideMaxMs = 5000.0f;
                constexpr float kGlideMinMs = 2.0f;
                const float ms = kGlideMinMs * exp2f(norm * log2f(kGlideMaxMs / kGlideMinMs));
                if (ms >= 1000.0f) {
                    n += appendFixed(out + n, (int)(ms / 10.0f + 0.5f), 2);
                    out[n++] = 's';
                } else {
                    n += appendInt(out + n, (int)(ms + 0.5f));
                    appendString(out, n, "ms");
                }
            } else {
                // 0..1 knob: percent reads better than "0.79" in 8 characters.
                const int percent = (int)(eng * 100.0f + (eng < 0 ? -0.5f : 0.5f));
                if (percent < 0) {
                    out[n++] = '-';
                } else if (d->bipolarUi) {
                    out[n++] = '+';
                }
                const int absPercent = percent < 0 ? -percent : percent;
                n += appendInt(out + n, absPercent);
                out[n++] = '%';
            }
        } else if (magnitude >= 100.0f) {
            n += appendInt(out + n, (int)(eng + (eng < 0 ? -0.5f : 0.5f)));
        } else if (magnitude >= 10.0f) {
            n += appendFixed(out + n, (int)(eng * 100.0f + (eng < 0 ? -0.5f : 0.5f)), 1);
        } else {
            n += appendFixed(out + n, (int)(eng * 100.0f + (eng < 0 ? -0.5f : 0.5f)), 2);
        }
    }

    for (int i = n; i < kValueChars; i++) {
        out[i] = ' ';
    }
    out[kValueChars] = '\0';
}

void printValue(FirmwareTftDisplay* tft, const JT::Params::ParamDesc* d, float norm) {
    char text[kValueChars + 1];
    formatValue(text, d, norm);
    tft->printSmallChars(text);
}

void printText(FirmwareTftDisplay* tft, const char* s) {
    char text[kValueChars + 1];
    int n = 0;
    appendString(text, n, s);
    while (n < kValueChars) {
        text[n++] = ' ';
    }
    text[n] = '\0';
    tft->printSmallChars(text);
}

} // namespace


EditorJp8000::EditorJp8000() {
    // The JP-8000's own panel: black body, steel-blue panels, cream lettering.
    // Every panel and button is the same steel blue — the selected page button
    // is told apart by its label colour and its state bar, not by its fill.
    theme_.backgroundColor = COLOR_BLACK;

    theme_.headerBackground = COLOR_STEEL_BLUE_DARK;
    theme_.headerInstrumentColor = COLOR_CREAM;
    theme_.headerPresetName = COLOR_CREAM;

    theme_.titleBackgroundColor = COLOR_STEEL_BLUE;
    theme_.titleTextColor = COLOR_CREAM;

    theme_.pageLabelBackground = COLOR_STEEL_BLUE;
    theme_.pageLabelColor = COLOR_CREAM;

    theme_.buttonBackground = COLOR_STEEL_BLUE;
    theme_.buttonBackgroundInactive = COLOR_STEEL_BLUE_DARK;
    theme_.buttonText = COLOR_CREAM;
    theme_.buttonTextInactive = COLOR_GRAY_LIGHT;
    theme_.buttonIndicatorActive = COLOR_CREAM;
    theme_.buttonIndicatorInactive = COLOR_GRAY_DARK;

    theme_.paramNameColor = COLOR_CREAM;
    theme_.paramValueColor = COLOR_CREAM;
    theme_.paramValueChangedColor = COLOR_YELLOW;

    theme_.infoPopupBorder = COLOR_STEEL_BLUE_LIGHT;
    theme_.infoPopupBackground = COLOR_STEEL_BLUE_DARK;
    theme_.infoPopupTitle = COLOR_YELLOW;
    theme_.infoPopupText = COLOR_WHITE;

    // Three encoder columns. The third one starts at paramX + 2 x cell, so a
    // 7-character name (the table's longest) must end before x = 240:
    // 6 + 2 x 78 + 70 = 232. Values are drawn in the small font, 8 px a
    // character, so they fit in the same width.
    theme_.paramX = 6;
    theme_.paramCellSpaceX = 78;

    theme_.oscilloX = 20;
    theme_.oscilloW = 152;
    theme_.oscilloTraceColor = COLOR_YELLOW;

    theme_.meterVertical = true;
    theme_.meterRect.x = 204;
    theme_.meterRect.y = 160;
    theme_.meterRect.w = 16;
    theme_.meterRect.h = 100;
    theme_.meterColors = {COLOR_YELLOW, COLOR_ORANGE, COLOR_RED};
}

void EditorJp8000::init(ScreenEditor* parent, SynthState* synthState, FirmwareTftDisplay* tft) {
    parent_ = parent;
    synthState_ = synthState;
    tft_ = tft;
    parent->insertEditor(this);
}

SynthEngineType EditorJp8000::getEngineType() const {
    return SYNTH_ENGINE_JT8000;
}

const char* EditorJp8000::getTitleText() const {
    return "JT-8000";
}

EditorInfo EditorJp8000::getInfo() const {
    return EditorInfo{"JT-8000", jt8000InfoLines};
}

const TftLogo* EditorJp8000::getLogo() const {
#ifdef IMAGE_JT8000
    return &jp8000Logo;
#else
    return nullptr;
#endif
}

void EditorJp8000::displayEditorTitle() {
#ifdef IMAGE_JT8000
    // 240x60 asset centred in the free title band (y=21..159).
    tft_->drawLogoAt(&jp8000Logo, 0, 60);
#else
    EditorEngine::displayEditorTitle();
#endif
}

// One main page per generated menu. No shared page is exposed: both the FX
// chain and the arpeggiator are the engine's own, so preenFM3's would only
// offer a second, inert copy of each.
const struct EditorMenu* EditorJp8000::getEngineMenu(int page) const {
    if (page < 0 || page >= JP8000_MAIN_PAGE_COUNT) {
        return nullptr;
    }
    return kJp8000Menus[page];
}

Timbre* EditorJp8000::timbre() {
    return synthState_->getTimbre(currentTimbre());
}

void EditorJp8000::drawEditorButton(int button, const struct EditorMenu* editMenu, const struct EditorPageButton* page) {
    drawEditorButtonDefault(button, editMenu, page);
}

// The page header is the button's own name, so the state that follows reads as
// "AMP TIME" rather than a bare "TIME" that three buttons share.
void EditorJp8000::printPageHeader() {
    const struct EditorPageButton* page = currentPage();
    if (page != nullptr && page->buttonLabel != nullptr) {
        tft_->print(page->buttonLabel);
        tft_->print(" ");
    }
}

void EditorJp8000::printParameterName(int button, const EditorSlot& slot, const struct EditorMenu* editMenu,
                                      const struct EditorPageButton* page) {
    (void)editMenu;
    (void)page;

    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(getTheme().paramNameColor);
    setRowCursor(button, false);

    if (slot.kind == EditorSlotKind::Param && slot.context == (uint8_t)CONTEXT_COMMON) {
        EditorParamPage::printParameterName(button, slot, editMenu, page);
        return;
    }
    if (slot.kind == EditorSlotKind::Param && slot.id < JP8000_PARAM_COUNT) {
        tft_->print(kJp8000ParamLabels[slot.id]);
    } else {
        tft_->print("       ");
    }
}

void EditorJp8000::displayParamValueImpl(int encoder, bool changed) {
    const EditorSlot slot = slotForEncoder(encoder);

    if (slot.kind == EditorSlotKind::Param && slot.context == (uint8_t)CONTEXT_COMMON) {
        // The shared parameter (reverb send) is drawn by the common page code,
        // exactly like on the shared Arp/Fx page. Drawing a second, small-font
        // copy here put two values under the same name.
        EditorParamPage::displayParamValueImpl(encoder, changed);
        return;
    }

    setRowCursor(encoder, true);
    tft_->setCharBackgroundColor(getTheme().backgroundColor);
    tft_->setCharColor(themeValueColor(changed));

    if (slot.kind != EditorSlotKind::Param || slot.id >= JP8000_PARAM_COUNT) {
        printValue(tft_, nullptr, 0.0f);
        return;
    }

    const Jp8000Params* params = (const Jp8000Params*)timbre()->getPatchMemory();
    const char* text = modOverrideText(params, slot.id);
    if (text != nullptr) {
        printText(tft_, text);
        return;
    }
    printValue(tft_, descOf(slot.id), fminf(normOf(params, slot.id), maxNormOf(slot.id)));
}

void EditorJp8000::encoderTurned(int encoder, int ticks) {
    const EditorSlot slot = slotForEncoder(encoder);
    if (slot.kind == EditorSlotKind::Param && slot.context == (uint8_t)CONTEXT_COMMON) {
        EditorParamPage::encoderTurned(encoder, ticks);
        return;
    }
    if (slot.kind != EditorSlotKind::Param || slot.id >= JP8000_PARAM_COUNT) {
        return;
    }

    const JT::Params::ParamDesc* d = descOf(slot.id);
    if (d == nullptr) {
        return;
    }

    // A select with one option is a fixed value shown for information, not a
    // knob: turning it would write a new byte that means the same thing.
    // reverb.algorithm is one now that shimmer and hall are not built.
    if (d->type == JT::Params::Type::Select && d->optionCount <= 1) {
        return;
    }

    const Jp8000Params* params = (const Jp8000Params*)timbre()->getPatchMemory();
    const float oldValue = normOf(params, slot.id);
    float step = 1.0f / 255.0f;
    if (d->type == JT::Params::Type::Select) {
        step = 1.0f / (float)(d->optionCount > 1 ? d->optionCount - 1 : 1);
    } else if (d->type == JT::Params::Type::Toggle) {
        step = 1.0f;
    }

    // Rounded up to a stored step, so that the limit itself can be reached.
    const float maxValue = ceilf(maxNormOf(slot.id) * 255.0f) * (1.0f / 255.0f);
    const float shownValue = fminf(oldValue, maxValue);
    float newValue = shownValue + (float)ticks * step;
    if (newValue < 0.0f) {
        newValue = 0.0f;
    } else if (newValue > maxValue) {
        newValue = maxValue;
    }
    if (newValue != shownValue) {
        synthState_->propagateNewEngineParamValue(currentTimbre(), slot.id, 0, oldValue, newValue);
    }
}

void EditorJp8000::newEngineParamValue(int& refreshStatus, int timbre, int paramId, int context,
                                       float oldValue, float newValue) {
    // The screen's own flash timer redraws the changed engine parameter; shared
    // ones are the base's job.
    if (context == CONTEXT_COMMON) {
        EditorParamPage::newEngineParamValue(refreshStatus, timbre, paramId, context, oldValue, newValue);
        return;
    }
    if (synthState_->fullState_.mainPage == -1 || paramId < 0 || paramId >= JP8000_PARAM_COUNT) {
        return;
    }
    // The type decides how RATE and FB are shown.
    if (kJp8000ParamIds[paramId] == JT::Params::ID::FX_MOD_EFFECT) {
        for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
            const EditorSlot slot = slotForEncoder(e);
            if (slot.kind == EditorSlotKind::Param && slot.context != (uint8_t)CONTEXT_COMMON
                && isModRateOrFeedback(slot.id)) {
                displayParamValue(e);
            }
        }
    }
}

void EditorJp8000::buttonPressed(int button) {
    struct FullState* fullState = &synthState_->fullState_;
    int mainPage = fullState->mainPage;
    const struct EditorMenu* editMenu = currentEditMenu();
    const struct EditorPageButton* page = currentPage();
    if (editMenu == nullptr || page == nullptr) {
        return;
    }

    switch (button) {
    case BUTTON_SWITCH_EDIT:
    case BUTTON_SWITCH_MENU:
        fullState->mainPage = -1;
        break;
    case BUTTON_SWITCH_1:
    case BUTTON_SWITCH_2:
    case BUTTON_SWITCH_3:
    case BUTTON_SWITCH_4:
    case BUTTON_SWITCH_5:
    case BUTTON_SWITCH_6:
        if (editPage_ == button) {
            if (page->stateCount > 0) {
                uint8_t& state = buttonStateRef(page->buttonId);
                state = (state + 1) % page->stateCount;
            }
        } else if (button < editMenu->buttonCount) {
            if (editMenu->buttons[button]->stateCount > 0) {
                setEditPageSelected(mainPage, button);
                editPage_ = button;
            }
        }
        break;
    }

    synthState_->propagateNewScreenPage();
}

void EditorJp8000::slowTick() {
}

void EditorJp8000::refreshOscilloBG() {
    tft_->oscilloBgActionClear();
}
