#include "doctest.h"

#include <cmath>

#include "CommonParam.h"
#include "Pfm3Params.h"
#include "SynthHarness.h"

// Arpeggiator at 120 BPM, one step every 6 clock ticks (125 ms), gate of half a
// step, on a user pattern where every step plays.
static void startArp(SynthHarness& h, int clock) {
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    synth.getTimbre(0)->setArpUserPattern(0, ARP_PATTERN_ACCENT(0xFFFFu, 0u));
    h.setCommonParam(0, SHARED_PARAM_ARP_PATTERN, ARPEGGIATOR_PRESET_PATTERN_COUNT);
    h.setCommonParam(0, SHARED_PARAM_ARP_DIRECTION, 0);
    h.setCommonParam(0, SHARED_PARAM_ARP_OCTAVE, 1);
    h.setCommonParam(0, SHARED_PARAM_ARP_DIVISION, 12);
    h.setCommonParam(0, SHARED_PARAM_ARP_DURATION, 14);
    // Arp1 field 1: BPM.
    synth.getTimbre(0)->setCommonParamValue(commonParam(CommonBlock::Arp1, 0, 1), 120);
    h.setCommonParam(0, SHARED_PARAM_ARP_CLOCK, clock);
}

TEST_CASE("arp: plays the chord upwards and in time") {
    SynthHarness h;
    startArp(h, CLOCK_INTERNAL);
    // Not in pitch order on purpose.
    h.noteOn(67);
    h.noteOn(60);
    h.noteOn(64);
    const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 4000);
    REQUIRE(notes.size() >= 30);
    CHECK(notes.size() <= 33);

    const int chord[] = {60, 64, 67};
    int offset = 0;
    while (offset < 3 && chord[offset] != notes[1].note) {
        offset++;
    }
    REQUIRE(offset < 3);
    for (size_t i = 1; i < notes.size(); i++) {
        CHECK(notes[i].note == chord[(i - 1 + offset) % 3]);
    }
    for (size_t i = 2; i < notes.size(); i++) {
        CHECK(std::fabs(notes[i].ms - notes[i - 1].ms - 125.0) < 5.0);
    }
    // No drift over the whole phrase.
    const double average = (notes.back().ms - notes[1].ms) / (notes.size() - 2);
    CHECK(std::fabs(average - 125.0) < 0.5);
}

TEST_CASE("arp: stops when the keys are released") {
    SynthHarness h;
    startArp(h, CLOCK_INTERNAL);
    h.noteOn(60);
    h.render(600);
    h.noteOff(60);
    h.render(300);
    CHECK(h.recordNotes(0, 1000).empty());
    CHECK(h.heldVoices(0) == 0);
}

TEST_CASE("arp: latch keeps playing without the keys") {
    SynthHarness h;
    startArp(h, CLOCK_INTERNAL);
    synth.getTimbre(0)->setLatchMode(1);
    h.noteOn(60);
    h.render(200);
    h.noteOff(60);
    h.render(300);
    CHECK(h.recordNotes(0, 1000).size() >= 7);
    // A new chord replaces the latched one.
    h.noteOn(72);
    h.render(300);
    const std::vector<SynthHarness::NoteStart> notes = h.recordNotes(0, 1000);
    REQUIRE(!notes.empty());
    for (size_t i = 0; i < notes.size(); i++) {
        CHECK(notes[i].note == 72);
    }
}

TEST_CASE("arp: follows the external MIDI clock") {
    SynthHarness h;
    startArp(h, CLOCK_EXTERNAL);
    h.midi({0xFA});
    h.noteOn(60);
    h.render(50);
    // No clock, no note.
    CHECK(h.recordNotes(0, 1000).empty());

    int starts = 0;
    for (int tick = 0; tick < 6 * 16; tick++) {
        h.midi({0xF8});
        starts += (int)h.recordNotes(0, 15).size();
    }
    CHECK(starts >= 15);
    CHECK(starts <= 16);

    h.midi({0xFC});
    h.render(50);
    h.midi({0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8});
    CHECK(h.recordNotes(0, 200).empty());
    CHECK(h.heldVoices(0) == 0);
}

TEST_CASE("arp: gives the step played now") {
    SynthHarness h;
    startArp(h, CLOCK_INTERNAL);
    Timbre* timbre = synth.getTimbre(0);
    // One step in four plays, on 8 steps.
    timbre->setArpUserPattern(0, ARP_PATTERN_ACCENT(0x0011u, 0u));
    ArpAdvancedParams adv = timbre->sharedParams().arpAdvanced;
    arpAdvancedSetUserLength(adv, 0, 8);
    timbre->setArpAdvanced(adv);
    CHECK(timbre->getArpeggiatorStep() == -1);

    h.noteOn(60);
    int previous = -1;
    int changes = 0;
    int notes = 0;
    for (int i = 0; i < 1000; i++) {
        const bool started = !h.recordNotes(0, 4).empty();
        const int step = timbre->getArpeggiatorStep();
        REQUIRE(step >= -1);
        REQUIRE(step < 8);
        if (started && i > 10) {
            CHECK(step % 4 == 0);
            notes++;
        }
        if (previous >= 0 && step != previous) {
            CHECK(step == (previous + 1) % 8);
            changes++;
        }
        previous = step;
    }
    // 4 seconds, 125 ms by step.
    CHECK(changes >= 30);
    CHECK(changes <= 33);
    CHECK(notes >= 7);

    h.noteOff(60);
    h.render(5);
    CHECK(timbre->getArpeggiatorStep() == -1);
    h.noteOn(60);
    h.render(50);
    CHECK(timbre->getArpeggiatorStep() == 0);
    h.setCommonParam(0, SHARED_PARAM_ARP_CLOCK, CLOCK_OFF);
    CHECK(timbre->getArpeggiatorStep() == -1);
}
