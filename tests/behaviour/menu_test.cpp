// The pages of the menu.
#include "doctest.h"

#include <cstring>
#include <set>
#include <string>

#include "Menu.h"
#include "PresetNames.h"
#include "SynthHarness.h"

static MenuState page() {
    return synthState.fullState_.currentMenuItem->menuState;
}

// Preset > Random
static void openRandom() {
    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_4);
    CHECK(page() == MENU_PRESET_RANDOM);
}

static std::string presetName() {
    return synth.getTimbre(0)->getPresetName();
}

TEST_CASE("menu: the suggested names are all different and fit") {
    std::set<std::string> names;
    std::string last = " ";
    for (int i = 0; i < PRESET_NAME_COUNT; i++) {
        char text[13];
        presetNameOf(i, text);
        const std::string name = text;
        CHECK(name.size() <= 12);
        const size_t space = name.find(' ');
        CHECK(space != std::string::npos);
        CHECK(name.substr(0, space) != last.substr(0, last.find(' ')));
        CHECK(name.substr(space) != last.substr(last.find(' ')));
        names.insert(name);
        last = name;
    }
    CHECK(names.size() == PRESET_NAME_COUNT);
}

TEST_CASE("menu: Random > Name gives a name to the preset of any engine") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_BYOS);
    const std::string before = presetName();

    // BYOS has no random sounds.
    openRandom();
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page() == MENU_PRESET_RANDOM);

    // Nothing changes without Apply.
    synthState.buttonPressed(BUTTON_SWITCH_2);
    CHECK(page() == MENU_PRESET_RANDOM_NAME);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.encoderTurned(0, 3);
    CHECK(page() == MENU_PRESET_RANDOM_NAME);
    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    CHECK(page() == MENU_PRESET_RANDOM);
    CHECK(presetName() == before);

    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(presetName() != before);
    CHECK(presetName().find(' ') != std::string::npos);
    CHECK(page() == MENU_DONE);
    CHECK(synthState.fullState_.temporaryReturnState == MENU_PRESET);
}

TEST_CASE("menu: Random > Preset opens with the engines that have random sounds") {
    SynthHarness h;
    const SynthEngineType engines[] = {SYNTH_ENGINE_PFM3, SYNTH_ENGINE_PREENWAVE, SYNTH_ENGINE_DX7, SYNTH_ENGINE_DRUM909,
                                       SYNTH_ENGINE_TB303};
    for (int t = 0; t < 5; t++) {
        CAPTURE((int)engines[t]);
        h.setEngine(t, engines[t]);
        synthState.setCurrentInstrument(t + 1);
        const char* const* names = synth.getTimbre(t)->getRandomizerNames();
        REQUIRE(names != nullptr);
        for (int i = 0; i < 4; i++) {
            CHECK(strlen(names[i]) <= 8);
        }
        openRandom();
        synthState.buttonPressed(BUTTON_SWITCH_1);
        CHECK(page() == MENU_PRESET_RANDOMIZER);
        for (int i = 0; i < 3; i++) {
            synthState.buttonPressed(BUTTON_SWITCH_MENU);
        }
    }
}

TEST_CASE("menu: Random > Preset, the encoder 6 is for the effects") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_TB303);
    openRandom();
    synthState.buttonPressed(BUTTON_SWITCH_1);
    REQUIRE(page() == MENU_PRESET_RANDOMIZER);
    const TimbreSharedParams& shared = synth.getTimbre(0)->sharedParams();
    const TimbreSharedParams before = shared;
    const int modulation = synthState.fullState_.randomizer.Modl;

    // No box at the place of the encoder 3.
    const Randomizer fields = synthState.fullState_.randomizer;
    synthState.encoderTurned(2, 1);
    CHECK(memcmp(&fields, &synthState.fullState_.randomizer, sizeof(fields)) == 0);

    // "--": Shuffle does not touch the effects.
    synthState.encoderTurned(5, -1);
    CHECK(synthState.fullState_.randomizer.Effects == 0);
    CHECK(synthState.fullState_.randomizer.Modl == modulation);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    CHECK(memcmp(&before.effect1, &shared.effect1, sizeof(before.effect1)) == 0);
    CHECK(memcmp(&before.effect2, &shared.effect2, sizeof(before.effect2)) == 0);
    CHECK(before.reverbSend == shared.reverbSend);

    for (int i = 0; i < 5; i++) {
        synthState.encoderTurned(5, 1);
    }
    CHECK(synthState.fullState_.randomizer.Effects == 3);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    CHECK(shared.effect2.type != before.effect2.type);
    CHECK(shared.reverbSend > 0.0f);

    // Out of the page without Apply: the sound comes back with its effects.
    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    CHECK(page() == MENU_PRESET_RANDOM);
    CHECK(memcmp(&before.effect1, &shared.effect1, sizeof(before.effect1)) == 0);
    CHECK(memcmp(&before.effect2, &shared.effect2, sizeof(before.effect2)) == 0);
    CHECK(before.reverbSend == shared.reverbSend);
}

TEST_CASE("menu: Shuffle then one step back gives the first name again") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    // The clock does not move: the page opens on the same name.
    openRandom();
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    const std::string first = presetName();
    synthState.fullState_.currentMenuItem = MenuItemUtil::getMenuItem(MENU_PRESET_RANDOM);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.encoderTurned(0, -5);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(presetName() == first);
}

TEST_CASE("menu: Save proposes the name of the current preset") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENWAVE);
    synth.getTimbre(0)->setPresetName("My Sound");
    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    CHECK(page() == MENU_PRESET_SAVE_SELECT);
    // No bank on the card of the tests.
    static PFM3File bank = {"TEST.BNK", FILE_OK, 0};
    synthState.fullState_.preenFMBank = &bank;
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page() == MENU_PRESET_SAVE_ENTER_NAME);
    CHECK(std::string(synthState.fullState_.name, 12) == "My Sound    ");
}
