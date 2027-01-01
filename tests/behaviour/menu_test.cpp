// The pages of the menu.
#include "doctest.h"

#include <cstring>
#include <set>
#include <string>

#include "Menu.h"
#include "NameEditor.h"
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

// A name editor on its own buffer, with characters after it.
struct TypedName {
    TypedName(const char* name, NameEditorMode mode) {
        memset(buffer, 0, sizeof(buffer));
        strncpy(buffer, name, 8);
        strcpy(buffer + 8, ".EXT");
        editor.begin(buffer, 8, mode, NameEditorTheme());
    }
    void press(int button, int times = 1) {
        for (int i = 0; i < times; i++) {
            CHECK(editor.buttonPressed(button) == NameEditorResult::Editing);
        }
    }
    std::string name() const {
        CHECK(std::string(buffer + 8) == ".EXT");
        return std::string(buffer, 8);
    }
    char buffer[13];
    NameEditor editor;
};

enum { NAME_SAVE, NAME_SECOND, NAME_CLEAR, NAME_DELETE, NAME_INSERT, NAME_TYPE };

TEST_CASE("name editor: the chosen key is written, and moving changes nothing") {
    TypedName t("", NameEditorMode::File);
    t.editor.encoderTurned(2, 1); // K
    t.editor.encoderTurned(0, 1);
    CHECK(t.name() == "K       ");
    t.editor.encoderTurned(1, -2); // from K to I
    t.editor.encoderTurned(0, 1);
    CHECK(t.name() == "KI      ");

    // Over the whole name and after it, and back.
    t.editor.encoderTurned(0, 50);
    CHECK(t.editor.cursor() == 8);
    t.editor.encoderTurned(1, 1);
    t.editor.encoderTurned(0, -50);
    CHECK(t.editor.cursor() == 0);
    CHECK(t.name() == "KI      ");

    // From the letter of the box, not from the last key.
    t.editor.encoderTurned(1, 1);
    CHECK(t.name() == "LI      ");
}

TEST_CASE("name editor: Type writes the same key again") {
    TypedName t("KICK", NameEditorMode::File);
    t.press(NAME_TYPE, 2);
    CHECK(t.name() == "KKCK    ");
    CHECK(t.editor.cursor() == 2);

    // A full name does not go further.
    t.press(NAME_TYPE, 20);
    CHECK(t.name() == "KKKKKKKK");
    CHECK(t.editor.cursor() == 8);
    t.press(NAME_INSERT);
    CHECK(t.name() == "KKKKKKKK");
}

TEST_CASE("name editor: the keyboard follows the letter, and the letter its set") {
    TypedName t("Mix 7", NameEditorMode::Text);
    t.press(NAME_SECOND);
    CHECK(t.name() == "mix 7   ");
    t.press(NAME_SECOND, 2);
    CHECK(t.name() == "Mix 7   ");

    // A small letter: its set comes with it.
    t.editor.encoderTurned(0, 1);
    t.editor.encoderTurned(1, 1);
    CHECK(t.name() == "Mjx 7   ");

    // A space and a digit are the same in all the sets.
    t.editor.encoderTurned(0, 2);
    t.press(NAME_SECOND, 2);
    t.editor.encoderTurned(0, 1);
    t.press(NAME_SECOND);
    CHECK(t.name() == "Mjx 7   ");
}

TEST_CASE("name editor: Delete removes the character at the cursor") {
    TypedName t("KICK", NameEditorMode::File);
    t.editor.encoderTurned(0, 2);
    t.press(NAME_DELETE);
    CHECK(t.name() == "KIK     ");
    CHECK(t.editor.cursor() == 2);

    // A space inside the name.
    t.press(NAME_INSERT);
    CHECK(t.name() == "KI K    ");
    t.press(NAME_DELETE);
    CHECK(t.name() == "KIK     ");
    CHECK(t.editor.cursor() == 2);

    // From the last letter, then backwards.
    t.press(NAME_DELETE);
    CHECK(t.name() == "KI      ");
    t.press(NAME_DELETE);
    CHECK(t.name() == "K       ");
    CHECK(t.editor.cursor() == 1);
    t.press(NAME_DELETE, 5);
    CHECK(t.editor.isBlank());
    CHECK(t.editor.cursor() == 0);
}

TEST_CASE("name editor: Delete after the last box of a full name, and Insert in it") {
    TypedName t("ABCDEFGH", NameEditorMode::File);
    t.editor.encoderTurned(0, 50);
    CHECK(t.editor.cursor() == 8);
    t.press(NAME_DELETE);
    CHECK(t.name() == "ABCDEFG ");
    CHECK(t.editor.cursor() == 7);
    t.editor.encoderTurned(0, -6);
    t.press(NAME_INSERT, 2);
    CHECK(t.name() == "A  BCDEF");
}

TEST_CASE("name editor: Clear writes a space, a long Clear empties the name") {
    TypedName t("KICK", NameEditorMode::File);
    t.editor.encoderTurned(0, 1);
    t.press(NAME_CLEAR, 2);
    CHECK(t.name() == "K CK    ");
    CHECK(t.editor.cursor() == 1);

    CHECK(!t.editor.buttonLongPressed(NAME_DELETE));
    CHECK(t.name() == "K CK    ");
    CHECK(t.editor.buttonLongPressed(NAME_CLEAR));
    CHECK(t.editor.isBlank());
    CHECK(t.editor.cursor() == 0);
}

// Every key, by the key encoder one way and the row encoder the other way.
static std::string allKeys(NameEditorMode mode, int keySet) {
    TypedName t("", mode);
    if (keySet > 0) {
        t.press(NAME_SECOND, keySet);
    }
    std::string keys;
    for (int i = 0; i < 40; i++) {
        t.editor.buttonLongPressed(NAME_CLEAR);
        t.press(NAME_TYPE);
        keys += t.name()[0];
        t.editor.encoderTurned(1, 1);
    }
    for (int i = 0; i < 40; i++) {
        t.editor.encoderTurned(1, -1);
        for (int row = -4; row <= 4; row++) {
            t.editor.encoderTurned(2, row);
            t.editor.buttonLongPressed(NAME_CLEAR);
            t.press(NAME_TYPE);
            keys += t.name()[0];
        }
    }
    return keys;
}

TEST_CASE("name editor: a file name has only the characters allowed on the card") {
    const std::string keys = allKeys(NameEditorMode::File, 0);
    const std::string allowed = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
    CHECK(keys.find_first_not_of(allowed) == std::string::npos);
    CHECK(std::set<char>(keys.begin(), keys.end()).size() == allowed.size());

    TypedName t("KICK", NameEditorMode::File);
    CHECK(t.editor.buttonPressed(NAME_SECOND) == NameEditorResult::Cancelled);
    CHECK(t.editor.buttonPressed(NAME_SAVE) == NameEditorResult::Saved);
}

TEST_CASE("name editor: every printable character is on a keyboard of the menus") {
    std::set<char> keys;
    for (int keySet = 0; keySet < 3; keySet++) {
        const std::string some = allKeys(NameEditorMode::Text, keySet);
        keys.insert(some.begin(), some.end());
    }
    for (int c = ' '; c < 127; c++) {
        CAPTURE(c);
        CHECK(keys.count((char)c) == 1);
    }
    CHECK(keys.size() == 95);
}

TEST_CASE("menu: a preset is saved with the typed name, never without a name") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    synth.getTimbre(0)->setPresetName("My Sound");
    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    static PFM3File bank = {"TEST.BNK", FILE_OK, 0};
    synthState.fullState_.preenFMBank = &bank;
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page() == MENU_PRESET_SAVE_ENTER_NAME);

    synthState.buttonLongPressed(BUTTON_SWITCH_3); // Clear
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page() == MENU_PRESET_SAVE_ENTER_NAME);
    CHECK(presetName() == "My Sound");

    synthState.encoderTurned(2, -3); // from M to C
    synthState.encoderTurned(1, -1); // B
    synthState.encoderTurned(0, 1);
    synthState.buttonPressed(BUTTON_SWITCH_2); // small letters
    synthState.encoderTurned(1, -1); // a
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(page() != MENU_PRESET_SAVE_ENTER_NAME);
    CHECK(presetName() == "Ba");
}

TEST_CASE("menu: out of Load without loading, the number of voices comes back") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_DRUM909);
    static uint8_t drums[1019];
    REQUIRE(synth.getTimbre(0)->getStorageBlob(drums, sizeof(drums)) > 0);
    const uint32_t magic = synth.getTimbre(0)->getStorageMagic();
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.setMixerValue(0, MIXER_VALUE_NUMBER_OF_VOICES, 12);

    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    REQUIRE(page() == MENU_PRESET_LOAD_SELECT);
    // No bank on the card of the tests: a 909 preset, as the page loads it.
    MixerInstrumentState& instrument = synthState.mixerState_.instrumentState_[0];
    REQUIRE(synth.getTimbre(0)->loadStorageBlob(drums, sizeof(drums), magic));
    instrument.engine = (uint8_t)SYNTH_ENGINE_DRUM909;
    CHECK(instrument.numberOfVoices == 1);

    synthState.buttonPressed(BUTTON_SWITCH_MENU);
    CHECK(page() != MENU_PRESET_LOAD_SELECT);
    CHECK(instrument.engine == (uint8_t)SYNTH_ENGINE_PFM3);
    CHECK(instrument.numberOfVoices == 12);
    CHECK(synth.getTimbre(0)->getMaxVoices() == 12);
}
