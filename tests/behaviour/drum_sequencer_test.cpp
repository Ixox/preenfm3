#include "doctest.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "DrumStep.h"
#include "ScreenSequencer.h"
#include "SynthHarness.h"
#include "Timbre.h"

extern ScreenSequencer displaySequencer;

// Drums of the 909, and of the General MIDI list.
enum { BD = 0, SD = 1, LT = 2, MT = 3, HT = 4, RS = 5, CP = 6, CH = 7 };

static void prepare(SynthHarness& h, SynthEngineType engine, int voices) {
    h.setEngine(0, engine, voices);
    const uint8_t assignment[NUMBER_OF_TIMBRES] = {0, 1, 2, 3, 4, 5};
    sequencer.setPatternAssignment(0, assignment);
    sequencer.selectPattern(0);
    sequencer.setExternalClock(false);
    sequencer.setPrecountBars(0);
    sequencer.setTempo(120);
    sequencer.writeSequence(0, nullptr);
}

static int level(int step, int drum) {
    DrumHit hit;
    return sequencer.getDrumHit(0, step, drum, hit) ? hit.level : 0;
}

// STEPS page, with the first instrument armed.
static void openSteps() {
    synthState.buttonPressed(BUTTON_SWITCH_SEQUENCER);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    sequencer.setRecording(0, true);
}

TEST_CASE("drum step: any edit gives back what was written") {
    srand(1);
    uint64_t step = 0;
    DrumHit expected[DRUM_STEP_MAX_DRUMS] = {};
    int count = 0;
    for (int i = 0; i < 200000; i++) {
        const int drum = rand() % DRUM_STEP_MAX_DRUMS;
        if (rand() % 3 == 0) {
            step = drumStepRemove(step, drum);
            count -= expected[drum].level != 0;
            expected[drum].level = 0;
        } else {
            const DrumHit hit = {(uint8_t)(1 + rand() % 16), (uint8_t)(1 + rand() % 4), (uint8_t)(rand() % 4)};
            const bool fits = expected[drum].level != 0 || count < DRUM_STEP_MAX_HITS;
            const uint64_t before = step;
            REQUIRE(drumStepSet(step, drum, hit) == fits);
            if (fits) {
                count += expected[drum].level == 0;
                expected[drum] = hit;
            } else {
                REQUIRE(step == before);
            }
        }
        REQUIRE(drumStepCount(step) == count);
        REQUIRE((step >> 60) == 0);
        REQUIRE((step == 0) == (count == 0));
        for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
            DrumHit hit;
            REQUIRE(drumStepGet(step, d, hit) == (expected[d].level != 0));
            if (expected[d].level != 0) {
                REQUIRE(hit.level == expected[d].level);
                REQUIRE(hit.ratchet == expected[d].ratchet);
                REQUIRE(hit.chance == expected[d].chance);
            }
        }
    }
    for (int l = 1; l <= DRUM_STEP_LEVELS; l++) {
        CHECK(drumVelocityToLevel(drumLevelToVelocity(l)) == l);
    }
}

TEST_CASE("drum sequence: the drums of the 909 play their own note") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    Timbre* timbre = synth.getTimbre(0);
    REQUIRE(timbre->getDrumCount() >= 9);
    REQUIRE(timbre->getDrumCount() <= DRUM_STEP_MAX_DRUMS);
    for (int d = 0; d < timbre->getDrumCount(); d++) {
        DrumInfo info;
        timbre->getDrum(d, info);
        CHECK(timbre->getDrumOfNote(info.note) == d);
        CHECK(strlen(info.name) == 2);
    }
    CHECK(timbre->getDrumOfNote(100) == -1);
}

TEST_CASE("drum sequence: a new drum keeps the others, the 7th is refused") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    CHECK(sequencer.isDrumSequence(0));
    CHECK(sequencer.toggleDrumHits(0, CH, 0, 1));
    CHECK(sequencer.toggleDrumHits(0, BD, 0, 1));
    CHECK(level(0, CH) > 0);
    CHECK(level(0, BD) > 0);
    for (int d = SD; d <= RS; d++) {
        CHECK(sequencer.toggleDrumHits(0, d, 0, 1) == (d <= HT));
    }
    CHECK(level(0, RS) == 0);
    CHECK(level(0, CH) > 0);
    // Only the bass drum goes.
    CHECK(sequencer.toggleDrumHits(0, BD, 0, 1));
    CHECK(level(0, BD) == 0);
    CHECK(level(0, CH) > 0);
    CHECK(level(0, SD) > 0);
    sequencer.clearDrum(0, CH);
    CHECK(level(0, CH) == 0);
    CHECK(level(0, SD) > 0);
    bool redone;
    CHECK(sequencer.undo(redone) == 0);
    CHECK(level(0, CH) > 0);
}

TEST_CASE("drum sequence: level, ratchet and probability of several steps") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    CHECK(sequencer.toggleDrumHits(0, CH, 0, 16));
    const int start = level(0, CH);
    sequencer.changeDrumLevel(0, CH, 4, 5, -3);
    sequencer.changeDrumLevel(0, CH, 0, 16, 1);
    CHECK(level(0, CH) == start + 1);
    CHECK(level(4, CH) == start - 2);
    sequencer.changeDrumLevel(0, CH, 0, 16, -50);
    CHECK(level(0, CH) == 1);
    sequencer.changeDrumLevel(0, CH, 0, 1, -1);
    CHECK(level(0, CH) == 0);
    CHECK(level(1, CH) == 1);
    sequencer.changeDrumRatchet(0, CH, 0, 16, 9);
    sequencer.changeDrumChance(0, CH, 0, 16, -1);
    DrumHit hit;
    REQUIRE(sequencer.getDrumHit(0, 15, CH, hit));
    CHECK(hit.ratchet == 4);
    CHECK(drumChanceToPercent(hit.chance) == 75);
}

// DX7: the notes are those of the General MIDI list.
TEST_CASE("drum sequence: plays in time, with ratchets") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DX7, 8);
    CHECK_FALSE(sequencer.isDrumSequence(0));
    sequencer.setDrumSequence(0, true);
    for (int s = 0; s < 64; s += 4) {
        sequencer.toggleDrumHits(0, BD, s, s + 1);
    }
    sequencer.toggleDrumHits(0, SD, 4, 5);
    sequencer.toggleDrumHits(0, CH, 8, 9);
    sequencer.changeDrumRatchet(0, CH, 8, 9, 3);
    // Not transposed.
    sequencer.setTranspose(0, 5);
    sequencer.start();
    const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 9900);
    int bass = 0;
    int snare = 0;
    std::vector<double> hats;
    for (const SynthHarness::NoteStart& n : notes) {
        if (n.note == 36) {
            CHECK(std::fabs(n.ms - bass * 500.0) < 10.0);
            bass++;
        } else if (n.note == 38) {
            CHECK(std::fabs(n.ms - 500.0 - snare * 8000.0) < 10.0);
            snare++;
        } else if (n.note == 42) {
            hats.push_back(n.ms);
        } else {
            FAIL_CHECK("note " << n.note);
        }
    }
    CHECK(bass == 20);
    CHECK(snare == 2);
    REQUIRE(hats.size() == 8);
    for (int i = 0; i < 4; i++) {
        CHECK(std::fabs(hats[i] - 1000.0 - i * 31.25) < 6.0);
    }
    sequencer.stop();
    h.render(20);
    CHECK(h.heldVoices(0) == 0);
}

TEST_CASE("drum sequence: probability is per drum") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DX7, 8);
    sequencer.setDrumSequence(0, true);
    // Every other step: the harness needs a release between two notes.
    for (int s = 0; s < 64; s += 2) {
        sequencer.toggleDrumHits(0, BD, s, s + 1);
        sequencer.toggleDrumHits(0, SD, s, s + 1);
    }
    sequencer.changeDrumChance(0, SD, 0, 64, -2);
    sequencer.start();
    int count[128] = {};
    for (const SynthHarness::NoteStart& n : h.recordNotes(0, 32000)) {
        count[n.note]++;
    }
    CHECK(count[36] == 128);
    CHECK(count[38] > 40);
    CHECK(count[38] < 88);
}

TEST_CASE("drum sequence: the 909 sounds, and stop is silent") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    sequencer.toggleDrumHits(0, BD, 0, 1);
    sequencer.toggleDrumHits(0, CH, 0, 1);
    sequencer.start();
    h.render(200);
    CHECK(h.peak() > 0.01f);
    CHECK(h.allFinite());
    sequencer.stop();
    h.render(3000);
    h.clearAudio();
    h.render(500);
    CHECK(h.peak() < 0.001f);
}

TEST_CASE("drum sequence: step recording adds to the step") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    REQUIRE(sequencer.isRecording(0));
    sequencer.toggleDrumHits(0, CH, 0, 1);
    h.noteOn(36, 127);
    h.noteOn(38, 20);
    h.render(20);
    h.noteOff(36);
    h.noteOff(38);
    h.render(20);
    CHECK(level(0, CH) > 0);
    CHECK(level(0, BD) == 16);
    CHECK(level(0, SD) == 3);
    // The cursor moved on when the keys were released.
    h.noteOn(36, 64);
    h.render(20);
    h.noteOff(36);
    h.render(20);
    CHECK(level(1, BD) > 0);
    CHECK(level(1, CH) == 0);
    // A note without drum changes nothing.
    h.noteOn(100, 64);
    h.render(20);
    h.noteOff(100);
    h.render(20);
    for (int d = 0; d < DRUM_STEP_MAX_DRUMS; d++) {
        CHECK(level(2, d) == 0);
    }
}

TEST_CASE("drum sequence: live recording goes to the closest step") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DX7, 8);
    sequencer.setDrumSequence(0, true);
    sequencer.toggleDrumHits(0, CH, 4, 5);
    openSteps();
    sequencer.start();
    // Steps are 125 ms apart: 15 ms before step 4.
    h.render(485);
    h.noteOn(36, 100);
    const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 200);
    h.noteOff(36);
    h.render(20);
    CHECK(level(4, BD) > 0);
    CHECK(level(4, CH) > 0);
    CHECK(level(3, BD) == 0);
    // Heard once: not played again by the sequencer 15 ms later.
    int bass = 0;
    int hat = 0;
    for (const SynthHarness::NoteStart& n : notes) {
        bass += n.note == 36;
        hat += n.note == 42;
    }
    CHECK(bass == 1);
    CHECK(hat == 1);
    // At the next pass it plays.
    int again = 0;
    for (const SynthHarness::NoteStart& n : h.recordNotes(0, 8000)) {
        again += n.note == 36;
    }
    CHECK(again == 1);
}

TEST_CASE("drum sequence: conversion from and to notes") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    uint8_t steps[MAX_STEPS][8] = {};
    const uint8_t first[8] = {50, 50, 127, 36, 42, 100, 10, 2}; // 100 is not a drum
    const uint8_t tie[8] = {STEP_TIE_BIT, 0, 127, 36, 42, 0, 0, 0};
    memcpy(steps[0], first, 8);
    memcpy(steps[1], tie, 8);
    sequencer.writeSequence(0, &steps[0][0]);
    CHECK_FALSE(sequencer.isDrumSequence(0));
    uint8_t before[MAX_STEPS * 8];
    memcpy(before, sequencer.getSequenceData(0), sizeof(before));

    sequencer.setDrumSequence(0, true);
    CHECK(sequencer.isDrumSequence(0));
    DrumHit hit;
    REQUIRE(sequencer.getDrumHit(0, 0, BD, hit));
    CHECK(hit.level == 16);
    CHECK(hit.ratchet == 2);
    CHECK(drumChanceToPercent(hit.chance) == 50);
    CHECK(level(0, CH) == 16);
    CHECK(level(1, BD) == 0);

    bool redone;
    sequencer.undo(redone);
    CHECK_FALSE(sequencer.isDrumSequence(0));
    CHECK(memcmp(before, sequencer.getSequenceData(0), sizeof(before)) == 0);
    sequencer.undo(redone);
    CHECK(sequencer.isDrumSequence(0));
    CHECK(level(0, CH) == 16);

    sequencer.toggleDrumHits(0, SD, 0, 1);
    sequencer.toggleDrumHits(0, LT, 0, 1);
    sequencer.setDrumSequence(0, false);
    CHECK_FALSE(sequencer.isDrumSequence(0));
    const uint8_t* data = sequencer.getSequenceData(0);
    CHECK(data[3] == 36);
    CHECK(data[4] == 38);
    CHECK(data[5] == 41);
    CHECK(data[2] == 127);
}

TEST_CASE("drum sequence: copy and paste stay in the same type") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    sequencer.toggleDrumHits(0, BD, 0, 1);
    sequencer.toggleDrumHits(0, CH, 0, 1);
    sequencer.copySequence(0, 0, 1);
    CHECK(sequencer.pasteSequence(0, 8));
    CHECK(level(8, BD) > 0);
    CHECK(level(8, CH) > 0);

    uint8_t steps[MAX_STEPS][8] = {};
    steps[0][2] = 100;
    steps[0][3] = 60;
    sequencer.writeSequence(1, &steps[0][0]);
    CHECK_FALSE(sequencer.pasteSequence(1, 0));
    CHECK(sequencer.getSequenceData(1)[3] == 60);
    // An empty sequence takes the type of the copy.
    sequencer.writeSequence(1, nullptr);
    CHECK(sequencer.pasteSequence(1, 0));
    CHECK(sequencer.isDrumSequence(1));
    CHECK(sequencer.getStepData(1, 0) == sequencer.getStepData(0, 0));
}

TEST_CASE("drum sequence: saved with the sequences, absent from older saves") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DX7, 4);
    sequencer.setInstrumentStepSeq(0, 31);
    sequencer.setDrumSequence(0, true);
    static uint8_t state[1024];
    uint32_t size = 0;
    sequencer.getFullState(state, &size);
    REQUIRE(size < sizeof(state));

    static uint8_t empty[1024];
    uint32_t emptySize = 0;
    sequencer.getFullDefaultState(empty, &emptySize, 0);
    CHECK(emptySize == size);
    sequencer.setFullState(empty);
    sequencer.setInstrumentStepSeq(0, 31);
    CHECK_FALSE(sequencer.isDrumSequence(0));

    sequencer.setFullState(state);
    CHECK(sequencer.getInstrumentStepSeq(0) == 31);
    CHECK(sequencer.isDrumSequence(0));

    // Before the drums, these 4 bytes were not used: 0.
    memset(state + size - 4, 0, 4);
    sequencer.setFullState(state);
    CHECK_FALSE(sequencer.isDrumSequence(0));
}

TEST_CASE("drum STEPS page: copy one drum to another line, or all of them") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    sequencer.toggleDrumHits(0, BD, 0, 1);
    sequencer.toggleDrumHits(0, SD, 0, 1);
    sequencer.toggleDrumHits(0, CH, 4, 5);
    sequencer.changeDrumLevel(0, SD, 0, 1, -2);
    sequencer.changeDrumRatchet(0, SD, 0, 1, 2);
    sequencer.changeDrumChance(0, SD, 0, 1, -1);
    DrumHit source;
    REQUIRE(sequencer.getDrumHit(0, 0, SD, source));

    // The snare of the step 0, to the clap of the step 4.
    synthState.encoderTurned(3, 1);
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_STEPS);
    synthState.encoderTurned(3, CP - SD);
    for (int i = 0; i < 4; i++) {
        synthState.encoderTurned(0, 1);
    }
    synthState.buttonLongPressed(BUTTON_NEXT_INSTRUMENT);
    DrumHit hit;
    REQUIRE(sequencer.getDrumHit(0, 4, CP, hit));
    CHECK(hit.level == source.level);
    CHECK(hit.ratchet == source.ratchet);
    CHECK(hit.chance == source.chance);
    CHECK(level(4, CH) > 0);
    CHECK(level(4, BD) == 0);
    CHECK(level(4, SD) == 0);
    synthState.twoButtonsPressed(BUTTON_SWITCH_2, BUTTON_SWITCH_5);
    CHECK(level(4, CP) == 0);
    CHECK(level(4, CH) > 0);

    // All of the step 4, to the step 5.
    sequencer.toggleDrumHits(0, BD, 4, 5);
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.encoderTurned(0, 1);
    synthState.buttonLongPressed(BUTTON_NEXT_INSTRUMENT);
    CHECK(sequencer.getStepData(0, 5) == sequencer.getStepData(0, 4));
}

TEST_CASE("drum STEPS page: the copy popup can be cancelled") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    sequencer.toggleDrumHits(0, BD, 0, 1);
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    sequencer.toggleDrumHits(0, SD, 0, 1);
    const uint64_t before = sequencer.getStepData(0, 0);

    // The buttons and the encoder only close the popup, even held.
    synthState.encoderTurned(3, 1);
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.buttonPressed(BUTTON_SWITCH_5);
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.buttonLongPressed(BUTTON_SWITCH_5);
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.encoderTurned(4, -1);
    CHECK(sequencer.getStepData(0, 0) == before);

    // Still the bass drum, now on the snare line of the step 1.
    synthState.encoderTurned(0, 1);
    synthState.buttonLongPressed(BUTTON_NEXT_INSTRUMENT);
    CHECK(level(1, SD) == level(0, BD));
    CHECK(level(1, BD) == 0);

    // Another instrument closes it too: button 1 is the Pattern tab again.
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.buttonPressed(BUTTON_NEXT_INSTRUMENT);
    synthState.buttonPressed(BUTTON_SWITCH_1);
    CHECK(displaySequencer.getSeqPage() == SEQ_PAGE_TRACK);
}

TEST_CASE("drum sequence: a single drum does not enter a full step") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    sequencer.toggleDrumHits(0, CH, 0, 2);
    for (int d = BD; d <= RS; d++) {
        sequencer.toggleDrumHits(0, d, 8, 9);
    }
    const uint64_t fullStep = sequencer.getStepData(0, 8);
    sequencer.copySequence(0, 0, 2, -1, CH);
    bool full = false;
    CHECK(sequencer.pasteSequence(0, 8, -1, CP, &full));
    CHECK(full);
    CHECK(sequencer.getStepData(0, 8) == fullStep);
    CHECK(level(9, CP) == level(1, CH));
    // A drum already in the step is replaced; without a line, the same drum.
    full = false;
    CHECK(sequencer.pasteSequence(0, 8, -1, SD, &full));
    CHECK_FALSE(full);
    CHECK(level(8, SD) == level(0, CH));
    CHECK(sequencer.pasteSequence(0, 12));
    CHECK(level(12, CH) == level(0, CH));
}

TEST_CASE("SEQ page: browsing the sequences keeps the one of the instrument") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    sequencer.setInstrumentStepSeq(0, 2);
    uint8_t steps[MAX_STEPS][8] = {};
    steps[0][2] = 100;
    steps[0][3] = 36;
    sequencer.writeSequence(2, &steps[0][0]);
    sequencer.writeSequence(4, &steps[0][0]);
    sequencer.writeSequence(5, nullptr);

    synthState.buttonPressed(BUTTON_SWITCH_SEQUENCER);
    // Edit: clock, pattern, sequence.
    for (int i = 0; i < 3; i++) {
        synthState.buttonPressed(BUTTON_SWITCH_3);
    }
    synthState.encoderTurned(0, 1);
    synthState.encoderTurned(0, 1);
    // Sequence 5 is shown: its type and its length change.
    synthState.encoderTurned(3, 1);
    synthState.encoderTurned(1, 1);
    CHECK(sequencer.isDrumSequence(0, 4));
    CHECK(sequencer.getSequenceBars(4) == 1);
    CHECK_FALSE(sequencer.isDrumSequence(0));
    CHECK(sequencer.getSequenceBars(2) == 4);
    // Copied into the next one.
    synthState.buttonLongPressed(BUTTON_PREVIOUS_INSTRUMENT);
    synthState.encoderTurned(0, 1);
    synthState.buttonLongPressed(BUTTON_NEXT_INSTRUMENT);
    CHECK(memcmp(sequencer.getSequenceData(5), sequencer.getSequenceData(4), 8) == 0);
    CHECK(sequencer.getSequenceData(5)[0] != 0);

    CHECK(sequencer.getInstrumentStepSeq(0) == 2);
    CHECK(sequencer.getPattern(0).assignment[0] == 2);
    CHECK(memcmp(sequencer.getSequenceData(2), steps, 8) == 0);
}

TEST_CASE("STEPS page: encoder 3 changes the sequence of the instrument") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    // In both states.
    synthState.encoderTurned(2, 1);
    CHECK(sequencer.getInstrumentStepSeq(0) == 1);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.encoderTurned(2, 1);
    CHECK(sequencer.getInstrumentStepSeq(0) == 2);
    CHECK(sequencer.getPattern(0).assignment[0] == 2);
}

TEST_CASE("drum STEPS page: encoders 4 to 6 in both states") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    // Drum, then a new hit with the level.
    synthState.encoderTurned(3, 1);
    synthState.encoderTurned(4, 1);
    CHECK(level(0, BD) == 0);
    DrumHit before;
    REQUIRE(sequencer.getDrumHit(0, 0, SD, before));
    synthState.encoderTurned(4, -1);
    CHECK(level(0, SD) == before.level - 1);

    // Probability in the first state, ratchet in the second.
    DrumHit hit;
    synthState.encoderTurned(5, -1);
    REQUIRE(sequencer.getDrumHit(0, 0, SD, hit));
    CHECK(drumChanceToPercent(hit.chance) == 75);
    CHECK(hit.ratchet == 1);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.encoderTurned(5, 1);
    REQUIRE(sequencer.getDrumHit(0, 0, SD, hit));
    CHECK(drumChanceToPercent(hit.chance) == 75);
    CHECK(hit.ratchet == 2);
    // The drum and the level do not change with the state.
    synthState.encoderTurned(4, -1);
    CHECK(level(0, SD) == before.level - 2);
    synthState.encoderTurned(3, -1);
    synthState.encoderTurned(4, 1);
    CHECK(level(0, BD) > 0);
}

TEST_CASE("drum STEPS page: probability and ratchet are two undo steps") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    synthState.encoderTurned(4, 1);
    synthState.encoderTurned(5, -1);
    synthState.buttonPressed(BUTTON_SWITCH_2);
    synthState.encoderTurned(5, 1);
    // Only the ratchet comes back.
    synthState.twoButtonsPressed(BUTTON_SWITCH_2, BUTTON_SWITCH_5);
    DrumHit hit;
    REQUIRE(sequencer.getDrumHit(0, 0, BD, hit));
    CHECK(hit.ratchet == 1);
    CHECK(drumChanceToPercent(hit.chance) == 75);
}

TEST_CASE("drum STEPS page: button 5 removes the hit or moves forward") {
    SynthHarness h;
    prepare(h, SYNTH_ENGINE_DRUM909, 1);
    openSteps();
    sequencer.setSequenceBars(0, 1);
    sequencer.toggleDrumHits(0, BD, 0, 1);
    sequencer.toggleDrumHits(0, CH, 0, 2);
    // The bass drum goes, the cursor stays. The hat does not count.
    synthState.buttonPressed(BUTTON_SWITCH_5);
    CHECK(level(0, BD) == 0);
    CHECK(level(0, CH) > 0);
    synthState.buttonPressed(BUTTON_SWITCH_5);
    synthState.encoderTurned(4, 1);
    CHECK(level(0, BD) == 0);
    CHECK(level(1, BD) > 0);
    CHECK(level(1, CH) > 0);
    synthState.buttonPressed(BUTTON_SWITCH_5);
    CHECK(level(1, BD) == 0);
    // From the step 1 to the end, and back to the step 0.
    for (int i = 0; i < 15; i++) {
        synthState.buttonPressed(BUTTON_SWITCH_5);
    }
    synthState.encoderTurned(4, 1);
    CHECK(level(0, BD) > 0);
    CHECK(level(15, BD) == 0);
    synthState.buttonPressed(BUTTON_SWITCH_5);
    // By the size of the cursor: 4 steps.
    synthState.encoderTurned(1, 1);
    synthState.encoderTurned(1, 1);
    synthState.buttonPressed(BUTTON_SWITCH_5);
    synthState.encoderTurned(4, 1);
    CHECK(level(3, BD) == 0);
    CHECK(level(4, BD) > 0);
    CHECK(level(7, BD) > 0);
    CHECK(level(8, BD) == 0);
    synthState.buttonPressed(BUTTON_SWITCH_5);
    CHECK(level(4, BD) == 0);
    CHECK(level(7, BD) == 0);
}
