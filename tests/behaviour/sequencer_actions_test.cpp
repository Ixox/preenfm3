#include "doctest.h"

#include <cstdlib>
#include <cstring>
#include <vector>

#include "DrumStep.h"
#include "ScreenSequencer.h"
#include "SynthHarness.h"

extern ScreenSequencer displaySequencer;

enum { BD = 0, SD = 1, RS = 5, CP = 6, CH = 7 };
// Indexes of the encoders of the actions.
enum { E_BARS = 0, E_VARY = 2, E_SHIFT = 3, E_HUMAN = 4, E_FILL = 5 };

static void prepare(SynthHarness& h, SynthEngineType engine) {
    h.setEngine(0, engine, 1);
    const uint8_t assignment[NUMBER_OF_TIMBRES] = {0, 1, 2, 3, 4, 5};
    sequencer.setPatternAssignment(0, assignment);
    sequencer.selectPattern(0);
    sequencer.writeSequence(0, nullptr);
    sequencer.setSequenceBars(0, 1);
    synthState.buttonPressed(BUTTON_SWITCH_SEQUENCER);
    synthState.buttonPressed(BUTTON_SWITCH_2);
}

static void turnWith(int button, int encoder, int clicks) {
    for (int i = 0; i < abs(clicks); i++) {
        synthState.encoderTurnedWhileButtonPressed(encoder, clicks > 0 ? 1 : -1, button);
    }
}

// Steps held: the selected drum.
static void turn(int encoder, int clicks) {
    turnWith(BUTTON_SWITCH_2, encoder, clicks);
}

// Edit held: all the drums.
static void turnAll(int encoder, int clicks) {
    turnWith(BUTTON_SWITCH_3, encoder, clicks);
}

static void undo() {
    synthState.twoButtonsPressed(BUTTON_SWITCH_2, BUTTON_SWITCH_5);
}

static int level(int step, int drum) {
    DrumHit hit;
    return sequencer.getDrumHit(0, step, drum, hit) ? hit.level : 0;
}

static std::vector<uint64_t> content() {
    std::vector<uint64_t> steps;
    for (int s = 0; s < MAX_STEPS; s++) {
        steps.push_back(sequencer.getStepData(0, s));
    }
    return steps;
}

static uint8_t value(int step, int index) {
    return sequencer.getSequenceData(0)[step * 8 + index];
}

// note, number of steps, gate of the last one.
static void addNote(uint8_t* steps, int step, int note, int size = 1, int gate = 50) {
    for (int i = 0; i < size; i++) {
        uint8_t* s = steps + (step + i) * 8;
        s[0] = (uint8_t)((i > 0 ? 0x80 : 0) | (i == size - 1 ? gate : 0));
        s[2] = 100;
        s[3] = (uint8_t)note;
    }
}

TEST_CASE("step actions: shift one drum, and back") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.toggleDrumHits(0, BD, 0, 1);
    sequencer.toggleDrumHits(0, BD, 15, 16);
    sequencer.toggleDrumHits(0, CH, 0, 1);
    const std::vector<uint64_t> before = content();
    turn(E_SHIFT, 2);
    CHECK(level(2, BD) > 0);
    CHECK(level(1, BD) > 0); // from the step 15
    CHECK(level(0, BD) == 0);
    CHECK(level(15, BD) == 0);
    CHECK(level(0, CH) > 0);
    turn(E_SHIFT, -3);
    CHECK(level(15, BD) > 0);
    CHECK(level(14, BD) > 0);
    turn(E_SHIFT, 1);
    CHECK(content() == before);
    turn(E_SHIFT, 5);
    undo();
    CHECK(content() == before);
}

TEST_CASE("step actions: a shift over a full step loses nothing") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.toggleDrumHits(0, BD, 0, 1);
    for (int d = SD; d <= CP; d++) {
        sequencer.toggleDrumHits(0, d, 1, 2);
    }
    const uint64_t full = sequencer.getStepData(0, 1);
    REQUIRE(drumStepCount(full) == DRUM_STEP_MAX_HITS);
    turn(E_SHIFT, 1);
    CHECK(sequencer.getStepData(0, 1) == full);
    turn(E_SHIFT, 1);
    CHECK(level(2, BD) > 0);
    CHECK(sequencer.getStepData(0, 1) == full);
}

TEST_CASE("step actions: humanize the levels of one drum, 0 gives them back") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.toggleDrumHits(0, BD, 0, 16);
    sequencer.toggleDrumHits(0, CH, 0, 16);
    sequencer.changeDrumLevel(0, BD, 0, 16, -5);
    const std::vector<uint64_t> before = content();
    const int start = level(0, BD);
    const int hat = level(0, CH);
    turn(E_HUMAN, 3);
    int changed = 0;
    for (int s = 0; s < 16; s++) {
        CHECK(abs(level(s, BD) - start) <= 3);
        CHECK(level(s, CH) == hat);
        changed += level(s, BD) != start;
    }
    CHECK(changed > 0);
    turn(E_HUMAN, -3);
    CHECK(content() == before);

    // Turned left at 0: the undo of the previous edit is still there.
    undo();
    sequencer.toggleDrumHits(0, SD, 3, 4);
    turn(E_HUMAN, -1);
    undo();
    CHECK(level(3, SD) == 0);
}

TEST_CASE("step actions: fill a drum") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    // Even in an empty sequence.
    turn(E_FILL, 1);
    for (int s = 0; s < 16; s++) {
        CHECK((level(s, BD) > 0) == (s % 4 == 0));
    }
    turn(E_FILL, 1);
    for (int s = 0; s < 16; s++) {
        CHECK((level(s, BD) > 0) == (s % 4 == 2));
    }
    turn(E_FILL, 1);
    for (int s = 0; s < 16; s++) {
        CHECK((level(s, BD) > 0) == (s % 2 == 0));
    }
    turn(E_FILL, 5);
    CHECK(level(15, BD) > 0);
    turn(E_FILL, -4);
    for (int s = 0; s < 16; s++) {
        CHECK(level(s, BD) == 0);
    }

    // The hits already there stay, and give their level.
    sequencer.toggleDrumHits(0, BD, 3, 4);
    sequencer.changeDrumLevel(0, BD, 3, 4, -4);
    turn(E_FILL, 1);
    CHECK(level(3, BD) > 0);
    CHECK(level(8, BD) == level(3, BD));
}

TEST_CASE("step actions: only the steps under the cursor") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    // 4 steps, from the step 4.
    synthState.encoderTurned(1, 1);
    synthState.encoderTurned(1, 1);
    synthState.encoderTurned(0, 1);
    turn(E_FILL, 4);
    for (int s = 0; s < 32; s++) {
        CHECK((level(s, BD) > 0) == (s >= 4 && s < 8));
    }
}

TEST_CASE("step actions: tied notes are cut at the edges") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_PFM3);
    uint8_t steps[MAX_STEPS][8] = {};
    addNote(&steps[0][0], 0, 60);
    addNote(&steps[0][0], 13, 62, 3, 70);
    sequencer.writeSequence(0, &steps[0][0]);
    const std::vector<uint64_t> before = content();
    turn(E_SHIFT, 1);
    CHECK(value(1, 3) == 60);
    CHECK(value(14, 3) == 62);
    CHECK((value(14, 0) & 0x80) == 0);
    CHECK(value(15, 0) == 0x80);
    // The end of the long note is now alone on the first step.
    CHECK(value(0, 3) == 62);
    CHECK(value(0, 0) == 70);
    turn(E_SHIFT, -1);
    CHECK(content() == before);
}

TEST_CASE("step actions: humanize and fill notes") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_PFM3);
    // Nothing to repeat.
    turn(E_FILL, 4);
    CHECK(value(4, 3) == 0);

    uint8_t steps[MAX_STEPS][8] = {};
    addNote(&steps[0][0], 0, 60, 3, 80);
    addNote(&steps[0][0], 5, 64);
    sequencer.writeSequence(0, &steps[0][0]);
    const std::vector<uint64_t> before = content();
    turn(E_FILL, 1);
    CHECK(value(4, 3) == 60);
    CHECK(value(4, 0) == 80);
    CHECK(value(8, 3) == 60);
    CHECK(value(12, 3) == 60);
    CHECK(value(5, 3) == 64);
    CHECK(value(3, 3) == 0);
    turn(E_FILL, -1);
    CHECK(content() == before);

    turn(E_HUMAN, 8);
    CHECK(content() != before);
    // One velocity for a long note, and the start only on its first step.
    CHECK(value(1, 2) == value(0, 2));
    CHECK(value(2, 2) == value(0, 2));
    CHECK(value(1, 6) == 0);
    CHECK(value(5, 6) <= 25);
    CHECK(value(5, 3) == 64);
    turn(E_HUMAN, -8);
    CHECK(content() == before);
}

TEST_CASE("Edit held: bars, and back") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.toggleDrumHits(0, BD, 3, 4);
    const std::vector<uint64_t> before = content();
    // Never shorter than the original, and the previous undo is kept.
    turnAll(E_BARS, -1);
    CHECK(sequencer.getSequenceBars(0) == 1);
    undo();
    CHECK(level(3, BD) == 0);
    undo();

    turnAll(E_BARS, 1);
    CHECK(sequencer.getSequenceBars(0) == 2);
    CHECK(level(19, BD) == level(3, BD));
    CHECK(level(35, BD) == 0);
    turnAll(E_BARS, 5);
    CHECK(sequencer.getSequenceBars(0) == 4);
    CHECK(level(51, BD) == level(3, BD));
    turnAll(E_BARS, -1);
    CHECK(sequencer.getSequenceBars(0) == 2);
    CHECK(level(35, BD) == 0);
    turnAll(E_BARS, -3);
    CHECK(sequencer.getSequenceBars(0) == 1);
    CHECK(content() == before);

    // Undo and redo take the length too. Edit + Del does nothing.
    turnAll(E_BARS, 2);
    synthState.twoButtonsPressed(BUTTON_SWITCH_3, BUTTON_SWITCH_5);
    CHECK(sequencer.getSequenceBars(0) == 4);
    undo();
    CHECK(sequencer.getSequenceBars(0) == 1);
    CHECK(content() == before);
    undo();
    CHECK(sequencer.getSequenceBars(0) == 4);
    CHECK(level(51, BD) > 0);
    // Another edit after it leaves the length alone.
    sequencer.toggleDrumHits(0, SD, 0, 1);
    turnAll(E_BARS, 1);
    undo();
    CHECK(sequencer.getSequenceBars(0) == 4);
    CHECK(level(0, SD) == 0);
}

TEST_CASE("Edit held: shift and humanize all the drums") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.toggleDrumHits(0, BD, 0, 16);
    sequencer.toggleDrumHits(0, CH, 0, 1);
    sequencer.changeDrumLevel(0, BD, 0, 16, -5);
    const std::vector<uint64_t> before = content();
    const int hat = level(0, CH);
    turnAll(E_SHIFT, 2);
    CHECK(level(2, CH) == hat);
    CHECK(level(0, CH) == 0);
    turnAll(E_SHIFT, -2);
    CHECK(content() == before);
    turnAll(E_HUMAN, 8);
    CHECK(level(0, CH) > 0);
    CHECK(content() != before);
    const std::vector<uint64_t> first = content();
    turnAll(E_HUMAN, -8);
    CHECK(content() == before);
    // Another random result.
    turnAll(E_HUMAN, 8);
    CHECK(content() != first);
    // The same encoder with Steps held is another action.
    turn(E_HUMAN, 1);
    undo();
    CHECK(content() != before);
}

TEST_CASE("vary: only the drum, only the selection, and back") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.setSequenceBars(0, 2);
    sequencer.toggleDrumHits(0, BD, 0, 1);
    sequencer.toggleDrumHits(0, BD, 8, 9);
    sequencer.toggleDrumHits(0, CH, 0, 32);
    const std::vector<uint64_t> before = content();
    int same = 0;
    for (int i = 0; i < 100; i++) {
        for (int n = 0; n < STEP_VARY_MAX; n++) {
            const std::vector<uint64_t> previous = content();
            turn(E_VARY, 1);
            same += content() == previous;
            int hits = 0;
            for (int s = 0; s < 32; s++) {
                REQUIRE(level(s, CH) > 0);
                hits += s < 16 && level(s, BD) > 0;
                REQUIRE((s < 16 || sequencer.getStepData(0, s) == before[s]));
            }
            REQUIRE(hits > 0);
        }
        turn(E_VARY, -STEP_VARY_MAX);
        REQUIRE(content() == before);
    }
    CHECK(same < 80);
    // All the drums: the hats change too.
    turnAll(E_VARY, STEP_VARY_MAX);
    int hats = 0;
    for (int s = 0; s < 16; s++) {
        hats += level(s, CH) > 0;
    }
    CHECK(hats < 16);
}

TEST_CASE("vary: only the notes already there") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_PFM3);
    uint8_t steps[MAX_STEPS][8] = {};
    addNote(&steps[0][0], 0, 60, 4);
    addNote(&steps[0][0], 6, 64);
    addNote(&steps[0][0], 10, 67);
    sequencer.writeSequence(0, &steps[0][0]);
    const std::vector<uint64_t> before = content();
    for (int i = 0; i < 100; i++) {
        // The same action with both buttons.
        void (*vary)(int, int) = (i & 1) ? turn : turnAll;
        for (int n = 0; n < STEP_VARY_MAX; n++) {
            vary(E_VARY, 1);
            int count = 0;
            for (int s = 0; s < 16; s++) {
                const int note = value(s, 3);
                count += note != 0;
                REQUIRE((note == 0 || note == 60 || note == 64 || note == 67));
                REQUIRE((note == 0 || value(s, 2) > 0));
            }
            REQUIRE(count > 0);
        }
        vary(E_VARY, -STEP_VARY_MAX);
        REQUIRE(content() == before);
    }
}

static void checkBeats(SynthEngineType engine) {
    SynthHarness h;
    prepare(h, engine);
    if (engine == SYNTH_ENGINE_PFM3) {
        sequencer.setDrumSequence(0, true);
    }
    const std::vector<uint64_t> empty = content();
    for (int beat = 1; beat <= STEP_BEAT_MAX; beat++) {
        CAPTURE(beat);
        CHECK(strlen(Sequencer::getBeatName(beat)) <= 4);
        turnAll(E_FILL, 1);
        uint32_t drums = 0;
        for (int s = 0; s < 16; s++) {
            const uint64_t step = sequencer.getStepData(0, s);
            drums |= (uint32_t)step & 0xfff;
            CHECK((step >> 60) == 0);
        }
        CHECK(__builtin_popcount(drums) >= 3);
        CHECK(__builtin_popcount(drums) <= 6);
        CHECK(level(0, BD) >= 13);
        CHECK(sequencer.getStepData(0, 16) == 0);
    }
    turnAll(E_FILL, -STEP_BEAT_MAX);
    CHECK(content() == empty);
}

TEST_CASE("Edit held: fill a beat on the 909") {
    checkBeats(SYNTH_ENGINE_DRUM909);
}

TEST_CASE("Edit held: fill a beat with the General MIDI drums") {
    checkBeats(SYNTH_ENGINE_PFM3);
}

TEST_CASE("Edit held: a beat goes around the drums already there") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.setSequenceResolution(0, 32);
    sequencer.toggleDrumHits(0, BD, 5, 6);
    turnAll(E_FILL, 1);
    int clap = 0;
    for (int s = 0; s < 32; s++) {
        CHECK((level(s, BD) > 0) == (s == 5));
        // On the 1/16 only.
        CHECK(((s % 2) == 0 || s == 5 || sequencer.getStepData(0, s) == 0));
        clap += level(s, CP) >= 13;
    }
    CHECK(level(8, CP) >= 13);
    CHECK(level(24, CP) >= 13);
    CHECK(clap == 2);
    undo();

    // Six other drums fill the step: the clap is refused there.
    sequencer.setSequenceResolution(0, 16);
    for (int d : {1, 2, 3, 4, 5, 9}) {
        sequencer.toggleDrumHits(0, d, 4, 5);
    }
    const uint64_t full = sequencer.getStepData(0, 4);
    turnAll(E_FILL, 1);
    CHECK(sequencer.getStepData(0, 4) == full);
    CHECK(level(12, CP) > 0);

    // Notes: the fill of the Steps button.
    prepare(h, SYNTH_ENGINE_PFM3);
    uint8_t steps[MAX_STEPS][8] = {};
    addNote(&steps[0][0], 0, 60);
    sequencer.writeSequence(0, &steps[0][0]);
    turnAll(E_FILL, 1);
    CHECK(value(4, 3) == 60);
    CHECK(value(12, 3) == 60);
}

TEST_CASE("help: two pages for the steps, one for the others") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    for (int i = 0; i < 2; i++) {
        synthState.buttonPressed(BUTTON_SWITCH_6);
        CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_HELP);
        synthState.buttonPressed(BUTTON_SWITCH_6);
        CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_HELP);
        synthState.buttonPressed(BUTTON_SWITCH_6);
        CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_STEPS);
    }
    synthState.buttonPressed(BUTTON_SWITCH_1);
    synthState.buttonPressed(BUTTON_SWITCH_6);
    synthState.buttonPressed(BUTTON_SWITCH_6);
    CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_TRACK);
}

TEST_CASE("Steps or Edit held: the boxes show the actions") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    // Main loop, every 10 ms.
    auto hold = [&](int button, int ms) {
        for (int t = 0; t < ms; t += 10) {
            displaySequencer.setHeldButton(button);
            h.render(10);
        }
        displaySequencer.setHeldButton(button);
    };
    // Two short presses do not add up.
    hold(BUTTON_SWITCH_2, 150);
    hold(-1, 50);
    hold(BUTTON_SWITCH_2, 150);
    CHECK_FALSE(displaySequencer.showsActionBoxes());
    hold(BUTTON_SWITCH_2, 200);
    CHECK(displaySequencer.showsActionBoxes());
    hold(-1, 0);
    CHECK_FALSE(displaySequencer.showsActionBoxes());

    // At once when an encoder turns.
    hold(BUTTON_SWITCH_2, 20);
    turn(E_FILL, 1);
    CHECK(displaySequencer.showsActionBoxes());
    hold(-1, 0);
    CHECK_FALSE(displaySequencer.showsActionBoxes());

    // Released after the boxes: no click. The main loop gives the click first.
    for (int button : {BUTTON_SWITCH_2, BUTTON_SWITCH_3}) {
        CAPTURE(button);
        hold(button, 400);
        CHECK(displaySequencer.showsActionBoxes());
        synthState.buttonPressed(button);
        CHECK(displaySequencer.showsActionBoxes());
        CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_STEPS);
        hold(-1, 0);
    }
    // A long press does nothing more.
    synthState.buttonLongPressed(BUTTON_SWITCH_3);
    CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_STEPS);
    // A short one still opens the page.
    hold(BUTTON_SWITCH_3, 100);
    synthState.buttonPressed(BUTTON_SWITCH_3);
    CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_GROOVE);
    hold(-1, 0);
    synthState.buttonPressed(BUTTON_SWITCH_2);

    // Not with another button, on another page or under the copy popup.
    hold(BUTTON_SWITCH_1, 400);
    CHECK_FALSE(displaySequencer.showsActionBoxes());
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    hold(BUTTON_SWITCH_2, 400);
    CHECK_FALSE(displaySequencer.showsActionBoxes());
    synthState.buttonPressed(BUTTON_SWITCH_6);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    hold(BUTTON_SWITCH_2, 400);
    CHECK_FALSE(displaySequencer.showsActionBoxes());
}

TEST_CASE("Steps or Edit held: the buttons show what they do") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    sequencer.clearUndo();
    // Main loop, every 10 ms: the labels once the display is ready.
    auto labels = [&](int button) {
        for (int t = 0; t < 400; t += 10) {
            displaySequencer.setHeldButton(button);
            h.render(10);
        }
        return (int)displaySequencer.getHeldLabels();
    };
    CHECK(labels(-1) == 0);
    CHECK(labels(BUTTON_SWITCH_2) == HELD_LABEL_STEPS);
    turn(E_FILL, 1);
    const int saved = HELD_LABEL_STEPS | HELD_LABEL_SAVED;
    CHECK(labels(BUTTON_SWITCH_2) == saved);
    undo();
    CHECK(labels(BUTTON_SWITCH_2) == (saved | HELD_LABEL_REDO));
    undo();
    CHECK(labels(BUTTON_SWITCH_2) == saved);
    // Recording on, then off.
    synthState.twoButtonsPressed(BUTTON_SWITCH_2, BUTTON_SWITCH_4);
    CHECK(sequencer.isRecording(0));
    CHECK(labels(BUTTON_SWITCH_2) == (saved | HELD_LABEL_ARMED));
    synthState.twoButtonsPressed(BUTTON_SWITCH_2, BUTTON_SWITCH_4);
    CHECK(labels(BUTTON_SWITCH_2) == saved);

    // Edit: the same with or without something to undo.
    CHECK(labels(BUTTON_SWITCH_3) == HELD_LABEL_EDIT);
    sequencer.clearUndo();
    CHECK(labels(BUTTON_SWITCH_3) == HELD_LABEL_EDIT);
    CHECK(labels(-1) == 0);
}

TEST_CASE("Steps page: the beat bar shows the bars of the grid") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909);
    // Main loop, as if each refresh was over: only its own check draws the beat bar.
    static int refreshStatus, endRefreshStatus;
    displaySequencer.setRefreshStatusPointer(&refreshStatus, &endRefreshStatus);
    auto blocks = [&]() {
        for (int t = 0; t < 400; t += 10) {
            refreshStatus = 0;
            displaySequencer.mainLoopTask();
            h.render(10);
        }
        return (int)displaySequencer.getBeatBlocks();
    };
    // Bits 0..3: on screen, bits 4..7: joined to the bar before.
    sequencer.setSequenceBars(0, 4);
    CHECK(blocks() == 0x01);
    // Encoder 1 moves the cursor, by one bar with the size 1/1.
    for (int i = 0; i < 10; i++) {
        synthState.encoderTurned(1, 1);
    }
    synthState.encoderTurned(0, 1);
    synthState.encoderTurned(0, 1);
    CHECK(blocks() == 0x04);
    synthState.encoderTurned(0, -1);
    synthState.encoderTurned(0, -1);
    sequencer.setSequenceBars(0, 2);
    CHECK(blocks() == 0x05);
    synthState.encoderTurned(0, 1);
    CHECK(blocks() == 0x0a);
    synthState.encoderTurned(0, -1);
    sequencer.setSequenceBars(0, 1);
    CHECK(blocks() == 0x0f);

    // Notes, on another instrument.
    sequencer.setSequenceBars(1, 2);
    synthState.buttonPressed(BUTTON_NEXT_INSTRUMENT);
    REQUIRE_FALSE(sequencer.isDrumSequence(1));
    CHECK(blocks() == 0xaf);
    sequencer.setSequenceBars(1, 1);
    CHECK(blocks() == 0x0f);
    sequencer.setSequenceBars(1, 4);
    CHECK(blocks() == 0xef);
    // Another sequence for the same instrument.
    const uint8_t assignment[NUMBER_OF_TIMBRES] = {0, 6, 2, 3, 4, 5};
    sequencer.setSequenceBars(6, 2);
    sequencer.setPatternAssignment(0, assignment);
    sequencer.selectPattern(0);
    CHECK(blocks() == 0xaf);
    // Another page.
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(blocks() == 0);
}
