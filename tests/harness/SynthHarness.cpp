#include "SynthHarness.h"
#include "PersistenceMagic.h"
#include "Pfm3FlashFormat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "FirmwareTftDisplay.h"
#include "ScreenCoordinator.h"
#include "ScreenEditor.h"
#include "ScreenMenu.h"
#include "ScreenMixer.h"
#include "ScreenSequencer.h"
#include "Storage.h"
#include "SynthEngineFactory.h"
#include "engine/EngineDescriptor.h"
#include "stm32h7xx_hal.h"

// Same global objects as firmware/src/app/preenfm3.cpp.
SynthState synthState;
ScreenCoordinator fmDisplay3;
ScreenEditor displayEditor;
ScreenMenu displayMenu;
ScreenMixer displayMixer;
ScreenSequencer displaySequencer;
MidiDecoder midiDecoder;
FirmwareTftDisplay tft;
TftAlgo tftAlgo;
Synth synth;
Storage sdCard;
Sequencer sequencer;

extern RingBuffer<uint8_t, 64> usartBufferOut;

extern "C" {
float getCompInstrumentVolume(int t) { return synth.getCompInstrument(t).getCurrentVolume(); }
float getCompInstrumentGainReduction(int t) { return synth.getCompInstrument(t).getCurrentGainReduction(); }
float getCompInstrumentThreshold(int t) { return synth.getCompInstrument(t).getThresh(); }
int compNeedsUiRedraw(int t) { return synth.getCompInstrument(t).needsUiRedraw(); }
void clearCompUiRedraw(int t) { synth.getCompInstrument(t).clearUiRedraw(); }
void forceCompRedraw(int t) { synth.getCompInstrument(t).forceRedraw(); }
}

SynthHarness::SynthHarness() : samples_(0), sequencerMs_(0), renderDebt_(0) {
    tft.init(&tftAlgo);
    SynthEngineFactory::initDsp();

    // Keep in step with dependencyInjection() in firmware/src/app/preenfm3.cpp.
    synthState.init(&displayMixer, &displayEditor, &displayMenu, &displaySequencer);
    synth.setSynthState(&synthState);
    synth.setSequencer(&sequencer);
    sequencer.setSynth(&synth);
    sequencer.setDisplaySequencer(&displaySequencer);
    displaySequencer.setSequencer(&sequencer);

    fmDisplay3.setSynthState(&synthState);
    fmDisplay3.init(&tft);
    fmDisplay3.setDisplays(&displayMixer, &displayEditor, &displayMenu, &displaySequencer);
    midiDecoder.setSynthState(&synthState);
    midiDecoder.setVisualInfo(&fmDisplay3);
    midiDecoder.setSynth(&synth);
    midiDecoder.setStorage(&sdCard);

    displayMixer.init(&synthState, &tft);
    displayMenu.init(&synthState, &tft, &sdCard);
    displayEditor.init(&synthState, &tft);
    displaySequencer.init(&synthState, &tft);

    synthState.insertParamListener(&fmDisplay3);
    synthState.insertParamListener(&midiDecoder);
    synthState.insertParamListener(&synth);
    synthState.insertMenuListener(&fmDisplay3);

    synthState.setStorage(&sdCard);
    synthState.setTimbres(synth.getTimbres());
    sdCard.init(synth.getTimbre(0), synth.getTimbre(1), synth.getTimbre(2), synth.getTimbre(3), synth.getTimbre(4), synth.getTimbre(5));
    sdCard.getMixerBank()->setMixerState(&synthState.mixerState_);
    sdCard.getMixerBank()->setScalaFile(sdCard.getScalaFile());
    sdCard.getMixerBank()->setSequencer(&sequencer);
    sdCard.getSequenceBank()->setSequencer(&sequencer);

    // No SD card: the mixer of a new bank instead of the saved default one.
    static char mixer[4096];
    uint32_t mixerSize = 0;
    synthState.mixerState_.getFullDefaultState(mixer, &mixerSize, 0);
    synthState.mixerState_.restoreFullState(mixer);
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        MixerInstrumentState& instrument = synthState.mixerState_.instrumentState_[t];
        instrument.engine = (uint8_t)SynthEngineFactory::defaultType();
        instrument.numberOfVoices = 0;
        instrument.out = 1;
        instrument.compressorType = 0;
    }
    synthState.enforceEngineInstances();
    SynthEngineFactory::bootLoad(&sdCard);
    synthState.propagateAfterNewMixerLoad();
}

// The tests measure pitch, channels and levels: on PFM3 they need one centred
// sine without effects, not the sound of the "New preset" menu.
static void loadPlainPfm3Sound(int timbre) {
    Pfm3Preset plain = newPresetParams;
    plain.engine1.algo = ALGO1;
    plain.engineIm1 = {0, 0, 0, 0};
    plain.engineIm2 = {0, 0, 0, 0};
    plain.engineIm3 = {0, 0, 0, 0};
    plain.engineMix1 = {1, 0, 1, 0};
    plain.engineMix2 = {1, 0, 1, 0};
    plain.engineMix3 = {1, 0, 1, 0};
    const float ratio[] = {1, 1, 2, 4, 6, 2.5f};
    for (int o = 0; o < 6; o++) {
        (&plain.osc1)[o] = {OSC_SHAPE_SIN, OSC_FT_KEYBOARD, ratio[o], 0};
        (&plain.env1Time)[o] = {o == 0 ? .07f : 0, .3f, 0, .4f};
        (&plain.env1Level)[o] = {1, 1, 1, 0};
    }
    plain.effect2 = {FILTER2_OFF, .5f, .5f, 1};
    plain.reverbSend = 0;

    static uint32_t slot[256];
    pfm3ParamsToFlash(&plain, (struct FlashSynthParams*)slot);
    synth.getTimbre(timbre)->loadStorageBlob((const uint8_t*)slot, sizeof(slot) - 5, PRESET_CURRENT_VERSION);
    synth.afterNewParamsLoad(timbre);
}

void SynthHarness::setEngine(int timbre, SynthEngineType engine, int voices) {
    MixerInstrumentState& instrument = synthState.mixerState_.instrumentState_[timbre];
    const uint8_t old = instrument.engine;
    instrument.engine = (uint8_t)engine;
    synthState.propagateNewMixerValue(MIXER_VALUE_ENGINE, (uint8_t)timbre, old, (float)engine);
    synthState.initNewPreset(timbre);
    if (engine == SYNTH_ENGINE_PFM3) {
        loadPlainPfm3Sound(timbre);
    }
    setMixerValue(timbre, MIXER_VALUE_NUMBER_OF_VOICES, (float)(voices > 0 ? voices : synth.getTimbre(timbre)->getEngineInitialVoices()));
}

void SynthHarness::setMixerValue(int timbre, int valueType, float value) {
    MixerInstrumentState& instrument = synthState.mixerState_.instrumentState_[timbre];
    float old = 0;
    switch (valueType) {
    case MIXER_VALUE_NUMBER_OF_VOICES:
        old = instrument.numberOfVoices;
        instrument.numberOfVoices = (uint8_t)value;
        break;
    case MIXER_VALUE_VOLUME:
        old = instrument.volume;
        instrument.volume = value;
        break;
    case MIXER_VALUE_OUT:
        old = instrument.out;
        instrument.out = (uint8_t)value;
        break;
    case MIXER_VALUE_COMPRESSOR:
        old = instrument.compressorType;
        instrument.compressorType = (uint8_t)value;
        break;
    case MIXER_VALUE_THRESHOLD:
        old = instrument.thresholdDb;
        instrument.thresholdDb = (int8_t)value;
        break;
    default:
        fprintf(stderr, "SynthHarness::setMixerValue: value type %d is not handled\n", valueType);
        abort();
    }
    synthState.propagateNewMixerValue((uint8_t)valueType, (uint8_t)timbre, old, value);
}

void SynthHarness::setCommonParam(int timbre, SharedParamId param, float value) {
    Timbre* t = synth.getTimbre(timbre);
    t->setCommonParamValue(t->getSharedParamId(param), value);
}

void SynthHarness::midi(const std::vector<uint8_t>& bytes) {
    pendingMidi_.insert(pendingMidi_.end(), bytes.begin(), bytes.end());
}

void SynthHarness::noteOn(int note, int velocity, int channel) {
    midi({(uint8_t)(0x90 | (channel - 1)), (uint8_t)note, (uint8_t)velocity});
}

void SynthHarness::noteOff(int note, int channel) {
    midi({(uint8_t)(0x80 | (channel - 1)), (uint8_t)note, 0});
}

void SynthHarness::cc(int number, int value, int channel) {
    midi({(uint8_t)(0xB0 | (channel - 1)), (uint8_t)number, (uint8_t)value});
}

void SynthHarness::renderBlock() {
    for (size_t i = 0; i < pendingMidi_.size(); i++) {
        midiDecoder.newByte(pendingMidi_[i]);
    }
    pendingMidi_.clear();

    // The audio interrupt.
    int32_t buffers[3][BLOCK_SIZE * 2];
    synth.buildNewSampleBlock(buffers[0], buffers[1], buffers[2]);
    synth.limitOutputs(buffers[0], buffers[1], buffers[2]);
    for (int b = 0; b < 3; b++) {
        for (int i = 0; i < BLOCK_SIZE; i++) {
            outputs_[b * 2].push_back((float)(buffers[b][i * 2] / 2147483648.0));
            outputs_[b * 2 + 1].push_back((float)(buffers[b][i * 2 + 1] / 2147483648.0));
        }
    }

    // The 1 ms timer.
    samples_ += BLOCK_SIZE;
    const uint32_t ms = (uint32_t)((double)samples_ * 1000.0 / kSampleRate);
    fakeSetTick(ms);
    while (sequencerMs_ < ms) {
        sequencer.ticMillis();
        sequencerMs_++;
    }

    // The main loop.
    midiDecoder.processAsyncActions();
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        synth.getTimbre(t)->mainLoopTask();
    }
    SynthEngineFactory::mainLoop();
    // Nothing drains the DIN output here.
    usartBufferOut.clear();
}

void SynthHarness::render(double ms) {
    renderDebt_ += ms * kSampleRate / 1000.0;
    while (renderDebt_ >= BLOCK_SIZE) {
        renderBlock();
        renderDebt_ -= BLOCK_SIZE;
    }
}

static uint32_t heldNoteIndex(int timbre, int note);

std::vector<SynthHarness::NoteStart> SynthHarness::recordNotes(int timbre, double ms) {
    std::vector<NoteStart> starts;
    uint32_t held[128];
    for (int n = 0; n < 128; n++) {
        held[n] = heldNoteIndex(timbre, n);
    }
    const uint64_t begin = samples_;
    while ((samples_ - begin) * 1000.0 / kSampleRate < ms) {
        renderBlock();
        for (int n = 0; n < 128; n++) {
            const uint32_t now = heldNoteIndex(timbre, n);
            if (now > held[n]) {
                NoteStart start = {(samples_ - begin) * 1000.0 / kSampleRate, n};
                starts.push_back(start);
            }
            held[n] = now;
        }
    }
    return starts;
}

void SynthHarness::clearAudio() {
    for (int o = 0; o < 6; o++) {
        outputs_[o].clear();
    }
}

std::vector<float> SynthHarness::mono() const {
    std::vector<float> sum(outputs_[0].size());
    for (size_t i = 0; i < sum.size(); i++) {
        sum[i] = outputs_[0][i] + outputs_[1][i];
    }
    return sum;
}

float SynthHarness::peak() const {
    float peak = 0;
    for (int o = 0; o < 6; o++) {
        for (size_t i = 0; i < outputs_[o].size(); i++) {
            peak = std::fmax(peak, std::fabs(outputs_[o][i]));
        }
    }
    return peak;
}

bool SynthHarness::allFinite() const {
    // A NaN is lost in the conversion to the DAC integers: look before it.
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        const float* block = synth.getTimbre(t)->getSampleBlock();
        for (int i = 0; i < BLOCK_SIZE * 2; i++) {
            if (!std::isfinite(block[i])) {
                return false;
            }
        }
    }
    return true;
}

int SynthHarness::playingVoices() const {
    return synth.getNumberOfPlayingVoices();
}

// Reads the private Synth::voices_ without changing the firmware header.
typedef Voice (Synth::*SynthVoices)[MAX_NUMBER_OF_VOICES];
SynthVoices synthVoicesMember();
template <SynthVoices Member> struct ExposeSynthVoices {
    friend SynthVoices synthVoicesMember() {
        return Member;
    }
};
template struct ExposeSynthVoices<&Synth::voices_>;

int SynthHarness::heldVoices(int timbre) const {
    int count = 0;
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        Voice& voice = (synth.*synthVoicesMember())[v];
        if (voice.isPlaying() && !voice.isReleased() && voice.getCurrentTimbre() == synth.getTimbre(timbre)) {
            count++;
        }
    }
    return count;
}

// 0 when the note is not held. Goes up each time the note starts.
static uint32_t heldNoteIndex(int timbre, int note) {
    uint32_t index = 0;
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        Voice& voice = (synth.*synthVoicesMember())[v];
        if (voice.isPlaying() && !voice.isReleased() && voice.getNote() == note && voice.getCurrentTimbre() == synth.getTimbre(timbre)) {
            index = std::max(index, voice.getIndex() + 1);
        }
    }
    return index;
}

bool SynthHarness::isNoteHeld(int timbre, int note) const {
    return heldNoteIndex(timbre, note) != 0;
}

void SynthHarness::writeWav(const std::string& path) const {
    FILE* file = fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return;
    }
    const uint32_t frames = (uint32_t)outputs_[0].size();
    const uint32_t bytes = frames * 4;
    const uint32_t rate = (uint32_t)kSampleRate;
    const uint32_t riffSize = 36 + bytes, fmtSize = 16, byteRate = rate * 4;
    const uint16_t pcm = 1, channels = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, file);
    fwrite(&riffSize, 4, 1, file);
    fwrite("WAVEfmt ", 1, 8, file);
    fwrite(&fmtSize, 4, 1, file);
    fwrite(&pcm, 2, 1, file);
    fwrite(&channels, 2, 1, file);
    fwrite(&rate, 4, 1, file);
    fwrite(&byteRate, 4, 1, file);
    fwrite(&align, 2, 1, file);
    fwrite(&bits, 2, 1, file);
    fwrite("data", 1, 4, file);
    fwrite(&bytes, 4, 1, file);
    for (uint32_t i = 0; i < frames; i++) {
        const int16_t frame[2] = {(int16_t)(outputs_[0][i] * 32767.0f), (int16_t)(outputs_[1][i] * 32767.0f)};
        fwrite(frame, 2, 2, file);
    }
    fclose(file);
}

const char* engineName(SynthEngineType engine) {
    return SynthEngineFactory::at(SynthEngineFactory::indexOf(engine))->displayName;
}
