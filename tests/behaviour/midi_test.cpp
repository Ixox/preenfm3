#include "doctest.h"

#include <cmath>

#include "AudioAnalysis.h"
#include "Menu.h"
#include "SynthEngineFactory.h"
#include "SynthHarness.h"

TEST_CASE("midi: a note only reaches the timbre of its channel") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3, 4);
    h.setEngine(1, SYNTH_ENGINE_PFM3, 4);
    h.noteOn(60, 100, 2);
    h.render(20);
    CHECK(h.heldVoices(0) == 0);
    CHECK(h.isNoteHeld(1, 60));
    h.noteOn(62, 100, 9);
    h.render(20);
    CHECK(h.heldVoices(0) + h.heldVoices(1) == 1);
}

TEST_CASE("midi: running status") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.midi({0x90, 60, 100, 64, 100, 67, 100});
    h.render(20);
    CHECK(h.heldVoices(0) == 3);
    // A note on at velocity 0 is a note off.
    h.midi({60, 0, 64, 0});
    h.render(20);
    CHECK(h.heldVoices(0) == 1);
    CHECK(h.isNoteHeld(0, 67));
}

TEST_CASE("midi: a clock byte inside a message is transparent") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.midi({0x90, 0xF8, 60, 0xF8, 100});
    h.render(20);
    CHECK(h.isNoteHeld(0, 60));
}

TEST_CASE("midi: sustain pedal") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.cc(64, 127);
    h.noteOn(60);
    h.render(50);
    h.noteOff(60);
    h.render(500);
    CHECK(h.isNoteHeld(0, 60));
    h.cc(64, 0);
    h.render(50);
    CHECK(h.heldVoices(0) == 0);
}

TEST_CASE("midi: sustain pedal on PreenSamp") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    h.cc(64, 127);
    h.noteOn(69);
    h.render(50);
    h.noteOff(69);
    h.render(500);
    CHECK(h.isNoteHeld(0, 69));
    h.cc(64, 0);
    h.render(50);
    CHECK(h.heldVoices(0) == 0);
}

TEST_CASE("midi: pitch bend on PreenSamp") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PREENSAMP);
    // A very short loop is a steady tone.
    SynthEngine* engine = SynthEngineFactory::get(SYNTH_ENGINE_PREENSAMP, 0);
    engine->engineParamChanged(6, 0, 0, 56);
    h.noteOn(69);
    h.render(200);
    h.clearAudio();
    h.render(300);
    // 16 kHz sample, 56 frames.
    const double plain = measurePitch(h.mono(), kSampleRate, 16000.0 / 56.0);
    CHECK(std::fabs(cents(plain, 16000.0 / 56.0)) < 5.0);

    h.midi({0xE0, 0x7F, 0x7F});
    h.render(200);
    h.clearAudio();
    h.render(300);
    CHECK(std::fabs(cents(measurePitch(h.mono(), kSampleRate, plain * 1.1225), plain) - 200.0) < 5.0);
}

TEST_CASE("midi: pitch bend moves the pitch and comes back") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_BYOS);
    h.noteOn(69);
    h.render(200);
    h.clearAudio();
    h.render(300);
    CHECK(std::fabs(cents(measurePitch(h.mono(), kSampleRate, 440.0), 440.0)) < 5.0);

    h.midi({0xE0, 0x7F, 0x7F});
    h.render(200);
    h.clearAudio();
    h.render(300);
    const double up = cents(measurePitch(h.mono(), kSampleRate, 493.9), 440.0);
    CHECK_MESSAGE(up > 90.0, "full bend moved by " << up << " cents");

    h.midi({0xE0, 0x00, 0x40});
    h.render(200);
    h.clearAudio();
    h.render(300);
    CHECK(std::fabs(cents(measurePitch(h.mono(), kSampleRate, 440.0), 440.0)) < 5.0);
}

TEST_CASE("midi: all notes off") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    h.setEngine(1, SYNTH_ENGINE_PFM3);
    h.noteOn(60, 100, 1);
    h.noteOn(64, 100, 1);
    h.noteOn(60, 100, 2);
    h.render(50);
    h.cc(123, 0);
    h.render(50);
    CHECK(h.heldVoices(0) == 0);
    CHECK(h.heldVoices(1) == 1);
}

TEST_CASE("midi: NRPN 120 does not press buttons any more") {
    SynthHarness h;
    h.setEngine(0, SYNTH_ENGINE_PFM3);
    synthState.fullState_.midiConfigValue[MIDICONFIG_RECEIVES] = 3;
    synthState.fullState_.synthMode = SYNTH_MODE_EDITOR;
    // Button 9 was the Mixer button.
    h.midi({0xB0, 99, 120, 98, 9, 6, 0, 38, 0});
    h.render(50);
    CHECK(synthState.fullState_.synthMode == SYNTH_MODE_EDITOR);
}
