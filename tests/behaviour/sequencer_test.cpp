#include "doctest.h"

#include <cmath>
#include <cstring>
#include <vector>

#include "SynthHarness.h"

// Notes on the steps 0, 4, 8 and 12 of every bar: one every 500 ms at 120 BPM.
static void writeBeat(SynthHarness& h, int timbre) {
    static uint8_t steps[MAX_STEPS][8];
    memset(steps, 0, sizeof(steps));
    for (int s = 0; s < 64; s += 4) {
        steps[s][0] = 50;                           // gate %
        steps[s][2] = 100;                          // velocity
        steps[s][3] = (uint8_t)(60 + (s / 4) % 4);  // note
    }
    const uint8_t assignment[NUMBER_OF_TIMBRES] = {0, 1, 2, 3, 4, 5};
    sequencer.setPatternAssignment(0, assignment);
    sequencer.selectPattern(0);
    sequencer.setExternalClock(false);
    sequencer.setPrecountBars(0);
    sequencer.setTempo(120);
    sequencer.writeSequence(timbre, &steps[0][0]);
}

TEST_CASE("sequencer: plays the steps in time") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    writeBeat(h, 0);
    CHECK(h.recordNotes(0, 500).empty());

    sequencer.start();
    // Over the end of the 4 bars, to check the loop too.
    const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 9900);
    REQUIRE(notes.size() == 20);
    CHECK(notes[0].ms < 10.0);
    for (size_t i = 0; i < notes.size(); i++) {
        CHECK(notes[i].note == 60 + (int)(i % 4));
        CHECK(std::fabs(notes[i].ms - i * 500.0) < 10.0);
    }
}

TEST_CASE("sequencer: stop releases the notes") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    writeBeat(h, 0);
    sequencer.start();
    h.render(520);
    CHECK(h.heldVoices(0) == 1);
    sequencer.stop();
    h.render(20);
    CHECK(h.heldVoices(0) == 0);
    CHECK(h.recordNotes(0, 2000).empty());
}

TEST_CASE("sequencer: mute and solo") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    h.setEngine(1, SYNTH_ENGINE_PFM3, 4);
    writeBeat(h, 0);
    writeBeat(h, 1);
    sequencer.setMuted(0, true);
    sequencer.start();
    h.render(20);
    CHECK(h.heldVoices(0) == 0);
    CHECK(h.heldVoices(1) == 1);
    CHECK(h.recordNotes(0, 2000).empty());

    // Past the gate of the current step, which an unmute would play.
    h.render(200);
    sequencer.setMuted(0, false);
    CHECK(h.recordNotes(0, 2000).size() == 4);

    sequencer.setSolo(1, true);
    h.render(20);
    CHECK(h.recordNotes(0, 2000).empty());
    CHECK(h.recordNotes(1, 2000).size() == 4);
}

TEST_CASE("sequencer: follows the external MIDI clock") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    writeBeat(h, 0);
    sequencer.setExternalClock(true);
    sequencer.start();
    h.midi({0xFA});
    // The first clock after the start is the first beat, then one beat is 24
    // clocks. Nine bars, to pass the end of the 4-bar loop twice.
    std::vector<int> clocks;
    for (int clock = 1; clock <= 9 * 96; clock++) {
        h.midi({0xF8});
        if (!h.recordNotes(0, 10).empty()) {
            clocks.push_back(clock);
        }
    }
    REQUIRE(clocks.size() == 36);
    for (int beat = 0; beat < 36; beat++) {
        CHECK_MESSAGE(clocks[beat] == 1 + beat * 24, "beat " << beat + 1);
    }
    h.midi({0xFC});
    h.render(50);
    CHECK(h.recordNotes(0, 1000).empty());
}

TEST_CASE("sequencer: continues from the MIDI song position") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    writeBeat(h, 0);
    sequencer.setExternalClock(true);
    sequencer.start();
    // In sixteenth notes: the start, beat 2, bar 2, beat 2 of bar 2, bar 5.
    const int positions[] = {0, 4, 16, 20, 64};
    for (int position : positions) {
        h.midi({0xFC, 0xF2, (uint8_t)position, 0, 0xFB});
        h.render(50);
        h.midi({0xF8});
        const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 20);
        REQUIRE_MESSAGE(notes.size() == 1, "position " << position);
        CHECK(notes[0].note == 60 + (position / 4) % 4);
    }
}

TEST_CASE("sequencer: the internal clock ignores the MIDI song position") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    writeBeat(h, 0);
    sequencer.start();
    h.render(600);
    h.midi({0xF2, 0, 0});
    const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 600);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].note == 62);
    CHECK(std::fabs(notes[0].ms - 400.0) < 10.0);
}
