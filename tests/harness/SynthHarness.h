#ifndef SYNTH_HARNESS_H_
#define SYNTH_HARNESS_H_

#include <cstdint>
#include <string>
#include <vector>

#include "Common.h"
#include "MidiDecoder.h"
#include "Sequencer.h"
#include "Synth.h"
#include "SynthState.h"

extern Synth synth;
extern SynthState synthState;
extern Sequencer sequencer;
extern MidiDecoder midiDecoder;

static const double kSampleRate = PREENFM_FREQUENCY;

/*
 * The whole synth without its hardware: MIDI bytes in, the three stereo DAC
 * buffers out. The synth is made of global objects, so create one harness per
 * process (CTest runs each test case in its own).
 *
 * Boot state: default mixer, timbre t on MIDI channel t + 1, no voices except
 * on the timbres given to setEngine().
 */
class SynthHarness {
public:
    SynthHarness();

    // Selects an engine with its default sound. voices = 0 keeps the engine's
    // own default.
    void setEngine(int timbre, SynthEngineType engine, int voices = 0);
    void setMixerValue(int timbre, int valueType, float value);
    void setCommonParam(int timbre, SharedParamId param, float value);

    // Bytes are decoded at the start of the next rendered block, as on the device.
    void midi(const std::vector<uint8_t>& bytes);
    void noteOn(int note, int velocity = 100, int channel = 1);
    void noteOff(int note, int channel = 1);
    void cc(int number, int value, int channel = 1);

    // Appends the audio to left(), right() (output 1-2) and outputs 3 to 6.
    void render(double ms);
    // One block of 32 samples (0.67 ms).
    void renderBlock();

    // Renders and reports every note that starts on a timbre, also when it starts
    // again in the same block as its release. Two at the same pitch in one block
    // count as one.
    struct NoteStart {
        double ms;
        int note;
    };
    std::vector<NoteStart> recordNotes(int timbre, double ms);
    void clearAudio();

    const std::vector<float>& output(int index) const {
        return outputs_[index];
    }
    // Sum of the outputs 1 and 2.
    std::vector<float> mono() const;
    // Loudest sample over all the outputs since clearAudio().
    float peak() const;
    bool allFinite() const;

    int playingVoices() const;
    // Voices of one timbre that sound and are not released yet.
    int heldVoices(int timbre) const;
    bool isNoteHeld(int timbre, int note) const;

    void writeWav(const std::string& path) const;

private:
    std::vector<uint8_t> pendingMidi_;
    std::vector<float> outputs_[6];
    uint64_t samples_;
    uint32_t sequencerMs_;
    double renderDebt_;
};

const char* engineName(SynthEngineType engine);

#endif
