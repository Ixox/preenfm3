/*
 * Copyright 2013 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "Synth.h"
#include "Menu.h"
#include "Sequencer.h"
#include "SynthEngineFactory.h"
#include "engine/EngineDescriptor.h"
#include "record_input.h"
#include "stm32h7xx_hal.h"
#include "waves.h"

extern RNG_HandleTypeDef hrng;
extern float noise[32];

// Cpu protection, in % of the time of one block.
#define CPU_FULL 100.0f
#define CPU_TOO_HIGH 90.0f
#define CPU_TARGET 85.0f
#define CPU_AVERAGE_BLOCKS 4
#define CPU_FADE_BLOCKS 12 // 8 ms

Synth::Synth(void) {
}

Synth::~Synth(void) {
}

inline float sqrt3(const float x) {
    union {
        int i;
        float x;
    } u;

    u.x = x;
    u.i = (1 << 29) + (u.i >> 1) - (1 << 22);
    return u.x;
}

static inline float averagePair(float*& p) {
    float a = *p++;
    float b = *p++;
    return (a + b) * 0.5f;
}

void Synth::init(SynthState* synthState) {
    initWaveTables();

    voicePool_.init();
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        timbres_[t].initVoicePool(&voicePool_);
        timbres_[t].init(synthState, t);
        for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
            timbres_[t].initVoicePointer(v, &voices_[v]);
        }
    }

    newTimbre(0);
    for (int k = 0; k < MAX_NUMBER_OF_VOICES; k++) {
        voices_[k].init(k);
    }
    // Here synthState is already initialized
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        timbres_[t].numberOfVoicesChanged(this->synthState_->mixerState_.instrumentState_[t].numberOfVoices);
        smoothVolume_[t] = 0.0f;
        smoothPan_[t] = 0.0f;

        // Default is No compressor
        // We set the sample rate /32 because we update the env only once per BLOCK
        volumeLinear_[t] = dBToLinear(synthState_->mixerState_.instrumentState_[t].volume);
        instrumentCompressor_[t].setSampleRate(PREENFM_FREQUENCY / 32.0f);
        instrumentCompressor_[t].setRatio(1.0f);
        instrumentCompressor_[t].setThresh(1000.0f);
        instrumentCompressor_[t].setKnee(0.0f);
        instrumentCompressor_[t].setAttack(10.0);
        instrumentCompressor_[t].setRelease(100.0);
    }

    for (int b = 0; b < 3; b++) {
        busLimiterGain_[b] = 1.0f;
    }

    // Cpu usage
    cptCpuUsage_ = 0;
    totalCyclesUsedInSynth_ = 0;
    numberOfPlayingVoices_ = 0;
    cpuUsage_ = 0.0f;
    totalNumberofCyclesInv_ = 1 / (SystemCoreClock * 32.0f * PREENFM_FREQUENCY_INVERSED);
    cpuSum_ = 0.0f;
    cpuSumCount_ = 0;
    stoppingVoices_ = 0;
    blocksSinceStop_ = 0;
    notesStopped_ = false;
}

void Synth::noteOn(int timbre, char note, char velocity) {
    if (sequencer_->newMidiNote(note, velocity)) {
        return;
    }
    timbres_[timbre].noteOn(note, velocity);
}

void Synth::noteOff(int timbre, char note) {
    // The sequencer screen may own this note; it then releases it on the
    // timbre that received the note on.
    if (sequencer_->newMidiNote(note, 0)) {
        return;
    }
    timbres_[timbre].noteOff(note);
}

void Synth::noteOnFromSequencer(uint8_t timbre, int16_t note, uint8_t velocity) {
    if (likely(note > 0 && note < 127)) {
        timbres_[timbre].noteOn(note, velocity);
    }
}

void Synth::noteOffFromSequencer(uint8_t timbre, int16_t note) {
    if (likely(note > 0 && note < 127)) {
        timbres_[timbre].noteOff(note);
    }
}

void Synth::midiClockContinue(int songPosition, bool tellSequencer) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        timbres_[t].midiClockContinue(songPosition);
    }
    if (tellSequencer) {
        sequencer_->onMidiContinue(songPosition);
    }
}

void Synth::midiClockStart(bool tellSequencer) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        timbres_[t].midiClockStart();
    }
    if (tellSequencer) {
        sequencer_->onMidiStart();
    }
}

void Synth::midiClockStop(bool tellSequencer) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        timbres_[t].midiClockStop();
    }
    if (tellSequencer) {
        sequencer_->onMidiStop();
    }
}

void Synth::midiTick(bool tellSequencer) {
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
        timbres_[t].processMidiClock();
    }
    if (tellSequencer) {
        sequencer_->onMidiClock();
    }
}

void Synth::midiClockSetSongPosition(int songPosition, bool tellSequencer) {
    if (tellSequencer) {
        sequencer_->midiClockSetSongPosition(songPosition);
    }
}

void Synth::setHoldPedal(int timbre, int value) {
    timbres_[timbre].setHoldPedal(value);
}

void Synth::allNoteOffQuick(int timbre) {
    timbres_[timbre].allNoteOffQuick();
}

void Synth::stopArpegiator(int timbre) {
    timbres_[timbre].resetArpeggiator();
}

void Synth::allNoteOff(int timbre) {
    timbres_[timbre].allNoteOff();
}

void Synth::allSoundOff(int timbre) {
    timbres_[timbre].allSoundOff();
}

void Synth::allSoundOff() {
    for (int k = 0; k < MAX_NUMBER_OF_VOICES; k++) {
        Timbre* timbre = voices_[k].getCurrentTimbre();
        if (timbre != nullptr) {
            timbre->killVoice(&voices_[k]);
        } else {
            voices_[k].resetVoiceState();
        }
    }
}

bool Synth::isPlaying() {
    for (int k = 0; k < MAX_NUMBER_OF_VOICES; k++) {
        if (voices_[k].isPlaying()) {
            return true;
        }
    }
    return false;
}

void Synth::mixAndPan(int32_t* dest, float* source, float& pan, float sampleMultipler) {
    float sampleR, sampleL;
    if (likely(pan == 0)) {
        for (int s = 0; s < BLOCK_SIZE; s++) {
            sampleL = *(source++);
            sampleR = *(source++);

            *dest++ += sampleR * sampleMultipler;
            *dest++ += sampleL * sampleMultipler;
        }
        // No need for final calcul
        return;
    } else if (likely(pan > 0)) {
        float oneMinusPan = 1 - pan;
        for (int s = 0; s < BLOCK_SIZE; s++) {
            sampleL = *(source++);
            sampleR = *(source++);

            *dest++ += (sampleR + sampleL * pan) * sampleMultipler;
            *dest++ += sampleL * oneMinusPan * sampleMultipler;
        }
    } else if (pan < 0) {
        float onePlusPan = 1 + pan;
        float minusPan = -pan;
        for (int s = 0; s < BLOCK_SIZE; s++) {
            sampleL = *(source++);
            sampleR = *(source++);
            *dest++ += sampleR * onePlusPan * sampleMultipler;
            *dest++ += (sampleL + sampleR * minusPan) * sampleMultipler;
        }
    }
    //     final calcul
    //     pan never become null because of smoothing
    int closeToZero = pan * 100000;
    if (closeToZero == 0) {
        pan = 0.0f;
    }
}

/**
 * return : outputSaturated bit field
 */

void Synth::processPendingTransfers() {
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        if (voices_[v].isTransferReady()) {
            Timbre* timbre = voices_[v].getCurrentTimbre();
            if (timbre != nullptr) {
                timbre->completeVoiceTransfer(&voices_[v], v, &voicePool_);
            }
        }
    }
}

uint8_t Synth::buildNewSampleBlock(int32_t* buffer1, int32_t* buffer2, int32_t* buffer3) {
    uint8_t outputSaturated = 0;

    CYCLE_MEASURE_START(cycles_all_);

    // Guard the RNG call so the audio ISR never polls the ready bit.
    uint32_t random32bit;
    if (unlikely(!__HAL_RNG_GET_FLAG(&hrng, RNG_FLAG_DRDY)) || unlikely(HAL_RNG_GenerateRandomNumber(&hrng, &random32bit) != HAL_OK)) {
        // Recreate on rnd from previous pass
        random32bit = noise[31] * 0x7fffffff;
    }

    noise[0] = (random32bit & 0xffff) * .000030518f - 1.0f; // value between -1 and 1.
    noise[1] = (random32bit >> 16) * .000030518f - 1.0f;    // value between -1 and 1.
    for (int noiseIndex = 2; noiseIndex < 32;) {
        random32bit = 214013 * random32bit + 2531011;
        noise[noiseIndex++] = (random32bit & 0xffff) * .000030518f - 1.0f; // value between -1 and 1.
        noise[noiseIndex++] = (random32bit >> 16) * .000030518f - 1.0f;    // value between -1 and 1.
    }

    numberOfPlayingVoices_ = 0;
    for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {

        // timbres_[t].cleanNextBlock();
        if (likely(timbres_[t].getMaxVoices() > 0)) {
            timbres_[t].updateArpegiatorInternalClock();
            // optionally glide
            timbres_[t].glide();
            //
            timbres_[t].prepareMatrixForNewBlock();
            // render all voices in their own buffer
            numberOfPlayingVoices_ += timbres_[t].voicesNextBlock();
        }
    }

    // Dispatch the timbres on the different out !!

    int32_t* cb1 = buffer1;
    const int32_t* endcb1 = buffer1 + 64;
    int32_t* cb2 = buffer2;
    const int32_t* endcb2 = buffer2 + 64;
    int32_t* cb3 = buffer3;
    const int32_t* endcb3 = buffer3 + 64;

    while (cb1 < endcb1) {
        *cb1++ = 0;
        *cb1++ = 0;
        *cb2++ = 0;
        *cb2++ = 0;
        *cb3++ = 0;
        *cb3++ = 0;
    }

    // fxBus - prepare empty mixing block
    FxBus* fxBus = &this->synthState_->mixerState_.fxBus_;
    fxBus->mixSumInit();

    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        // numberOfVoices = 0; => timbre is disabled
        if (timbres_[timbre].getMaxVoices() == 0) {
            continue;
        }
        // Gate and mixer are per timbre
        const float targetVolume = volumeLinear_[timbre];
        if (abs(smoothVolume_[timbre] - targetVolume) < .0005f) {
            smoothVolume_[timbre] = targetVolume;
        } else {
            smoothVolume_[timbre] = smoothVolume_[timbre] * .9f + targetVolume * .1f;
        }

        // We divide by 5 to have headroom before saturating (>1.0f)
        timbres_[timbre].voicesToTimbre(smoothVolume_[timbre] * TIMBRE_CHAIN_REF);
        timbres_[timbre].gateFx();
        timbres_[timbre].applyTimbreFx();

        // Smooth pan to avoid audio noise
        smoothPan_[timbre] = smoothPan_[timbre] * .95f + ((float)synthState_->mixerState_.instrumentState_[timbre].pan / 63.0f) * .05f;

        float* sampleFromTimbre = timbres_[timbre].getSampleBlock();

        // Even without compressor we call this meethod
        // It allows to retrieve the volume in DB
        instrumentCompressor_[timbre].compressBlock(sampleFromTimbre);

        // Engines that do not use the chain reference level are trimmed here,
        // after the compressor, so their calibration is kept.
        const float outputTrim = timbres_[timbre].getOutputTrim();
        if (outputTrim != 1.0f) {
            float* trimBlock = sampleFromTimbre;
            const float* trimEnd = trimBlock + BLOCK_SIZE * 2;
            while (trimBlock < trimEnd) {
                *trimBlock++ *= outputTrim;
            }
        }

        // Recorder of PreenSamp: before the pan and the reverb.
        if (unlikely(recordInputWantsInstrument(timbre))) {
            recordInputPushInstrument(sampleFromTimbre, BLOCK_SIZE);
        }

        // Send to bus fx, to mix with other timbres
        // The send is preset data (TimbreSharedParams), not a mixer setting:
        // every engine carries one, edited from the shared "Reverb" page.
        fxBus->mixAdd(timbres_[timbre].getSampleBlock(), timbres_[timbre].sharedParams().reverbSend,
                      synthState_->mixerState_.reverbLevel_);
        const float* reverbSend = timbres_[timbre].getReverbSendBlock();
        if (reverbSend != nullptr) {
            fxBus->mixAddMono(reverbSend, smoothVolume_[timbre] * TIMBRE_CHAIN_REF * outputTrim,
                              synthState_->mixerState_.reverbLevel_);
        }
    }

    // fxBus - mixing block process
    switch (synthState_->mixerState_.reverbOutput_) {
    case 0:
        fxBus->processBlock(buffer1);
        break;
    case 1:
        fxBus->processBlock(buffer2);
        break;
    case 2:
        fxBus->processBlock(buffer3);
        break;
    }

    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        float* sampleFromTimbre = timbres_[timbre].getSampleBlock();

        // Max is 0x7fffff * [-1:1]
        // float sampleMultipler = (float) 0x7fffff;
#ifdef REVERB_ENABLED
        float sampleMultipler = panTable[(int)((1 - synthState_->mixerState_.instrumentState_[timbre].send) * 255)] * (float)0x7fffff;
#else
        // No reverb return, so the whole timbre level stays in the dry path.
        // Without this an instrument loaded from a bank saved with a send would
        // play quieter than full scale, with no knob left to fix it.
        float sampleMultipler = panTable[255] * (float)0x7fffff;
#endif

        // Per-timbre clipping: does this timbre's own block reach full scale on
        // its own? The summed-buffer check below only knows which DAC output
        // clipped, which is always output 1 in practice.
        {
            float peak = 0.0f;
            const float* pk = sampleFromTimbre;
            const float* pkEnd = pk + BLOCK_SIZE * 2;
            while (pk < pkEnd) {
                const float a = fabsf(*pk++);
                if (a > peak) {
                    peak = a;
                }
            }
            if (peak * sampleMultipler > (float)0x7FFFFF) {
                outputSaturated |= (uint8_t)(1u << timbre);
            }
        }

        switch (synthState_->mixerState_.instrumentState_[timbre].out) {
        // 0 => out1+out2, 1 => out1, 2=> out2
        // 3 => out3+out4, 4 => out3, 5=> out4
        // 6 => out5+out6, 7 => out5, 8=> out8
        case 0:
            cb1 = buffer1;
            while (cb1 < endcb1) {
                cb1++;
                *cb1++ += (int32_t)(averagePair(sampleFromTimbre) * sampleMultipler);
            }
            break;
        case 1:
            mixAndPan(buffer1, sampleFromTimbre, smoothPan_[timbre], sampleMultipler);
            break;
        case 2:
            cb1 = buffer1;
            while (cb1 < endcb1) {
                *cb1++ += (int32_t)(averagePair(sampleFromTimbre) * sampleMultipler);
                cb1++;
            }
            break;
        case 3:
            cb2 = buffer2;
            while (cb2 < endcb2) {
                cb2++;
                *cb2++ += (int32_t)(averagePair(sampleFromTimbre) * sampleMultipler);
            }
            break;
        case 4:
            mixAndPan(buffer2, sampleFromTimbre, smoothPan_[timbre], sampleMultipler);
            break;
        case 5:
            cb2 = buffer2;
            while (cb2 < endcb2) {
                *cb2++ += (int32_t)(averagePair(sampleFromTimbre) * sampleMultipler);
                cb2++;
            }
            break;
        case 6:
            cb3 = buffer3;
            while (cb3 < endcb3) {
                cb3++;
                *cb3++ += (int32_t)(averagePair(sampleFromTimbre) * sampleMultipler);
            }
            break;
        case 7:
            mixAndPan(buffer3, sampleFromTimbre, smoothPan_[timbre], sampleMultipler);
            break;
        case 8:
            cb3 = buffer3;
            while (cb3 < endcb3) {
                *cb3++ += (int32_t)(averagePair(sampleFromTimbre) * sampleMultipler);
                cb3++;
            }
            break;
        }
    }

    processPendingTransfers();

    /*
     * Clamp the outputs. The saturation flag is not taken from here: the buffers
     * are the three DAC outputs, so a bit would only say which output clipped.
     * outputSaturated is filled per timbre above.
     */
    cb1 = buffer1;
    cb2 = buffer2;
    cb3 = buffer3;

    while (cb1 < endcb1) {
        if (unlikely(*cb1 > 0x7FFFFF)) {
            *cb1 = 0x7FFFFF;
        }
        if (unlikely(*cb1 < -0x7FFFFF)) {
            *cb1 = -0x7FFFFF;
        }
        *cb1 <<= 8;
        cb1++;

        if (unlikely(*cb2 > 0x7FFFFF)) {
            *cb2 = 0x7FFFFF;
        }
        if (unlikely(*cb2 < -0x7FFFFF)) {
            *cb2 = -0x7FFFFF;
        }
        *cb2 <<= 8;
        cb2++;

        if (unlikely(*cb3 > 0x7FFFFF)) {
            *cb3 = 0x7FFFFF;
        }
        if (unlikely(*cb3 < -0x7FFFFF)) {
            *cb3 = -0x7FFFFF;
        }
        *cb3 <<= 8;
        cb3++;
    }

    // Recorder of PreenSamp: after the pan and the reverb, before the USB sound.
    if (unlikely(recordInputWantsMix())) {
        recordInputPushMix(buffer1, buffer2, buffer3, BLOCK_SIZE);
    }

    CYCLE_MEASURE_END();

    // Take 100 of them to have a 0-100 percent value
    const uint32_t blockCycles = cycles_all_.remove();
    totalCyclesUsedInSynth_ += blockCycles;
    if (cptCpuUsage_++ == 100) {
        cpuUsage_ = totalNumberofCyclesInv_ * ((float)totalCyclesUsedInSynth_);
        cptCpuUsage_ = 0;
        totalCyclesUsedInSynth_ = 0;
    }
    protectCpu(totalNumberofCyclesInv_ * (float)blockCycles * 100.0f);

    return outputSaturated;
}

// Released notes first, then the oldest. An instrument keeps its last note.
int Synth::findVoiceToStop() {
    uint8_t notes[NUMBER_OF_TIMBRES] = {};
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        const int t = voicePool_.owner(v);
        if (t >= 0 && voices_[v].isPlaying() && !voices_[v].isTransferPending() && !isStopping(v)) {
            notes[t]++;
        }
    }

    int best = -1;
    for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
        const int t = voicePool_.owner(v);
        if (t < 0 || !voices_[v].isPlaying() || voices_[v].isTransferPending() || isStopping(v)) {
            continue;
        }
        // Unison: all the voices are one note.
        if (notes[t] < 2 || timbres_[t].isUnisonMode()) {
            continue;
        }
        if (best == -1 || (voices_[v].isReleased() && !voices_[best].isReleased()) ||
            (voices_[v].isReleased() == voices_[best].isReleased() && voices_[v].getIndex() < voices_[best].getIndex())) {
            best = v;
        }
    }
    return best;
}

void Synth::protectCpu(float cpuPercent) {
    int stopping = 0;
    if (unlikely(stoppingVoices_ != 0)) {
        for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
            // Not released: a new note already uses this voice.
            if (isStopping(v) && (!voices_[v].isPlaying() || !voices_[v].isReleased())) {
                stoppingVoices_ &= ~(1u << v);
            }
            stopping += isStopping(v) ? 1 : 0;
        }
        if (blocksSinceStop_ < 255) {
            blocksSinceStop_++;
        }
    }

    cpuSum_ += cpuPercent;
    cpuSumCount_++;
    if (likely(cpuPercent <= CPU_FULL)) {
        if (cpuSumCount_ < CPU_AVERAGE_BLOCKS) {
            return;
        }
        cpuPercent = cpuSum_ / (float)cpuSumCount_;
    }
    cpuSum_ = 0.0f;
    cpuSumCount_ = 0;
    if (likely(cpuPercent <= CPU_TOO_HIGH) || numberOfPlayingVoices_ == 0) {
        return;
    }

    // Some engines keep their own release time: cut what should be silent now.
    if (stopping > 0 && blocksSinceStop_ > CPU_FADE_BLOCKS) {
        for (int v = 0; v < MAX_NUMBER_OF_VOICES; v++) {
            const int t = voicePool_.owner(v);
            if (isStopping(v) && t >= 0 && !voices_[v].isTransferPending()) {
                timbres_[t].killVoice(&voices_[v]);
            }
        }
        stoppingVoices_ = 0;
        return;
    }

    // The voices still fading will free their part soon.
    const float cpuPerVoice = cpuPercent / (float)numberOfPlayingVoices_;
    const int toStop = (int)ceilf((cpuPercent - CPU_TARGET) / cpuPerVoice) - stopping;
    for (int k = 0; k < toStop; k++) {
        const int v = findVoiceToStop();
        if (v == -1) {
            break;
        }
        stoppingVoices_ |= 1u << v;
        blocksSinceStop_ = 0;
        notesStopped_ = true;
        timbres_[voicePool_.owner(v)].noteOffVoiceQuick(&voices_[v]);
    }
}

void Synth::beforeNewParamsLoad(int timbre) {

    for (int k = 0; k < NUMBER_OF_STORED_NOTES; k++) {
        noteBeforeNewParalsLoad_[k] = 0;
        velocityBeforeNewParalsLoad_[k] = 0;
    }

    if (timbres_[timbre].sharedParams().engineArp1.clock > 0) {
        // Arpegiator : we store pressed key
        int numberOfPressedNote = timbres_[timbre].getNoteStack().size();
        for (int k = 0; k < numberOfPressedNote && k < NUMBER_OF_STORED_NOTES; k++) {
            const NoteEntry& noteEntry = timbres_[timbre].getNoteStack().played_note(k);
            noteBeforeNewParalsLoad_[k] = noteEntry.note;
            velocityBeforeNewParalsLoad_[k] = noteEntry.velocity;
        }
    } else {
        int numberOfVoices = timbres_[timbre].getNumberOfVoices();
        for (int k = 0; k < numberOfVoices && k < NUMBER_OF_STORED_NOTES; k++) {
            // voice number k of timbre
            int n = timbres_[timbre].getVoiceNumber(k);
            if (voices_[n].isPlaying() && !voices_[n].isReleased()) {
                noteBeforeNewParalsLoad_[k] = voices_[n].getNote();
                velocityBeforeNewParalsLoad_[k] = voices_[n].getMidiVelocity();
            }
        }
    }

    timbres_[timbre].resetArpeggiator();
    // Stop all voices
    allNoteOffQuick(timbre);
    // Let's allow the buffer to catch up
    // We can do that because we're in the lower priority thread
    HAL_Delay(5);
};

void Synth::afterNewParamsLoad(int timbre) {

    timbres_[timbre].afterNewParamsLoad();
    // values to force check lfo used
    timbres_[timbre].verifyLfoUsed(0, 0.0f, 1.0f);

    for (int k = 0; k < NUMBER_OF_STORED_NOTES; k++) {
        if (noteBeforeNewParalsLoad_[k] != 0) {
            timbres_[timbre].noteOn(noteBeforeNewParalsLoad_[k], velocityBeforeNewParalsLoad_[k]);
            noteBeforeNewParalsLoad_[k] = 0;
        }
    }
}

// Engines that share one voice pool across their timbres derive each timbre's
// maximum from what the others hold. After any change to one timbre's count the
// others must be re-clamped: a timbre that just took more voices can push a
// neighbour down to zero (silent, as if it had no engine), and one that gave
// voices back lets a neighbour grow again. Which engines have such a pool, and
// how large it is, comes from the engine descriptor (sharedVoicePool).
void Synth::reclampSharedVoices(int changedTimbre) {
    (void)changedTimbre;
    for (int i = 0; i < SynthEngineFactory::count(); ++i) {
        const EngineDescriptor* descriptor = SynthEngineFactory::at(i);
        const SynthEngineType type = descriptor->type;
        const int pool = descriptor->sharedVoicePool;
        if (pool <= 0) {
            continue;
        }
        // Sequential resolution in timbre order, not the derived formula: with
        // two stored values of 4 each, "what the others left" is 0 for both and
        // the pool would deadlock at zero. Walking the timbres with a running
        // total gives the first one its share and the rest what is left.
        int used = 0;
        for (int t = 0; t < NUMBER_OF_TIMBRES; t++) {
            MixerInstrumentState& inst = synthState_->mixerState_.instrumentState_[t];
            if (inst.engine != (uint8_t)type) {
                continue;
            }
            const int left = pool - used;
            const int places = SynthEngineFactory::get(type, t)->placesPerVoice();
            // With one place left, one voice: the engine makes it fit.
            const int maxVoices = left >= places ? left / places : left;
            const int capped = (int)inst.numberOfVoices > maxVoices ? maxVoices : (int)inst.numberOfVoices;
            if (capped != (int)inst.numberOfVoices) {
                inst.numberOfVoices = (uint8_t)capped;
                timbres_[t].numberOfVoicesChanged((uint8_t)capped);
            }
            used += capped * places < left ? capped * places : left;
        }
    }
}

void Synth::afterNewMixerLoad() {

    Timbre::forgetOriginalEngine();

    // Set to 0 before rebuilding all voices/timbre relation
    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        timbres_[timbre].clearActiveVoices();
        timbres_[timbre].numberOfVoicesChanged(0);
    }
    // Only now: a note played before could take a voice that a timbre still uses.
    voicePool_.init();

    for (int timbre = 0; timbre < NUMBER_OF_TIMBRES; timbre++) {
        timbres_[timbre].setEngine((SynthEngineType)this->synthState_->mixerState_.instrumentState_[timbre].engine);
        const int maxVoices = timbres_[timbre].getEngineMaxVoices();
        if (this->synthState_->mixerState_.instrumentState_[timbre].numberOfVoices > maxVoices) {
            this->synthState_->mixerState_.instrumentState_[timbre].numberOfVoices = (uint8_t)maxVoices;
        }
        synthState_->scalaSettingsChanged(timbre);
        timbres_[timbre].numberOfVoicesChanged(this->synthState_->mixerState_.instrumentState_[timbre].numberOfVoices);
        timbres_[timbre].afterNewParamsLoad();
        // values to force check lfo used
        timbres_[timbre].verifyLfoUsed(0, 0.0f, 1.0f);
        // Update volume (stored in dB)
        volumeLinear_[timbre] = dBToLinear(this->synthState_->mixerState_.instrumentState_[timbre].volume);
        // Update compressor
        newMixerValue(MIXER_VALUE_COMPRESSOR, timbre, -1, this->synthState_->mixerState_.instrumentState_[timbre].compressorType);
    }

    // The per-timbre loop above clamps in timbre order, so a stored mixer whose
    // shared-pool voices sum to more than the pool is resolved one timbre at a
    // time. One more pass settles the derived maxima for every order.
    reclampSharedVoices(-1);

    // Update MPE
    newMixerValue(MIXER_VALUE_GLOBAL_SETTINGS_1, 0, -1, this->synthState_->mixerState_.MPE_inst1_);

    // Update Reverb local variables
    this->synthState_->mixerState_.fxBus_.paramChanged();
}

void Synth::newEngineParamValue(int timbre, int paramId, int context, float oldValue, float newValue) {
    timbres_[timbre].engineParamChanged(paramId, context, oldValue, newValue);
}

// synth is the only one who knows timbres
void Synth::newTimbre(int timbre) {
    this->synthState_->setCurrentTimbre(timbre);
}

void Synth::newMixerValue(uint8_t valueType, uint8_t timbre, float oldValue, float newValue) {
    switch (valueType) {
    case MIXER_VALUE_GLOBAL_SETTINGS_1: {
        // Timbre is the settings number we Set
        uint8_t setting = timbre;
        // Did we change MPE Inst1
        if (setting == 0) {
            // Only Inst1 is impacted
            timbres_[0].setMPESetting((uint8_t)newValue);
        }
        break;
    }
    case MIXER_VALUE_GLOBAL_SETTINGS_3:
        // timbre 0 = reverb preset, timbre 1 = master FX return level
        if (timbre == 0) {
            this->synthState_->mixerState_.fxBus_.presetChanged(this->synthState_->mixerState_.reverbPreset_);
        } else if (timbre >= 1 && timbre <= 5) {
            this->synthState_->mixerState_.fxBus_.paramChanged();
        }
        break;
    case MIXER_VALUE_GLOBAL_SETTINGS_4:
    case MIXER_VALUE_GLOBAL_SETTINGS_5:
        this->synthState_->mixerState_.fxBus_.paramChanged();
        break;
    case MIXER_VALUE_MIDI_CHANNEL:
    case MIXER_VALUE_MIDI_FIRST_NOTE:
    case MIXER_VALUE_MIDI_LAST_NOTE:
    case MIXER_VALUE_MIDI_SHIFT_NOTE:
        timbres_[timbre].resetArpeggiator();
        allNoteOff(timbre);
        break;
    case MIXER_VALUE_ENGINE:
        timbres_[timbre].changeEngine((SynthEngineType)((int)newValue));
        allNoteOff(timbre);
        if (oldValue != newValue) {
            // Engines sharing a pool start small (PreenSamp takes one voice);
            // everything else keeps taking its whole maximum.
            const int startVoices = timbres_[timbre].getEngineInitialVoices();
            synthState_->mixerState_.instrumentState_[timbre].numberOfVoices = (uint8_t)startVoices;
            timbres_[timbre].numberOfVoicesChanged((uint8_t)startVoices);
            reclampSharedVoices(timbre);
        }
        break;
    case MIXER_VALUE_NUMBER_OF_VOICES: {
        // If unison stop sound !
        if (timbres_[timbre].isUnisonMode()) {
            timbres_[timbre].stopPlayingNow();
        }

        const int maxVoices = timbres_[timbre].getEngineMaxVoices();
        int value = (int)newValue;
        if (value > maxVoices) {
            value = maxVoices;
        } else if (value < 0) {
            value = 0;
        }
        synthState_->mixerState_.instrumentState_[timbre].numberOfVoices = (uint8_t)value;

        if (value == (int)oldValue) {
            return;
        }

        timbres_[timbre].numberOfVoicesChanged((uint8_t)value);
        // A pool engine giving voices back, or taking more, changes what the
        // other pool timbres may use.
        reclampSharedVoices(timbre);
        break;
    }
    case MIXER_VALUE_COMPRESSOR:
        // Only the shape of the compressor changes: ratio, knee, attack and
        // release. The threshold is a separate per timbre setting.
        switch ((int)newValue) {
        case 0:
            instrumentCompressor_[timbre].setRatio(1.0f);
            instrumentCompressor_[timbre].setThresh(1000.0f);
            instrumentCompressor_[timbre].setKnee(0.0f);
            instrumentCompressor_[timbre].setAttack(10.0f);
            instrumentCompressor_[timbre].setRelease(100.0f);
            break;
        // Glue
        case 1:
            instrumentCompressor_[timbre].setRatio(0.58f);
            instrumentCompressor_[timbre].setKnee(10.0f);
            instrumentCompressor_[timbre].setAttack(30.0f);
            instrumentCompressor_[timbre].setRelease(550.0f);
            break;
        // Punch
        case 2:
            instrumentCompressor_[timbre].setRatio(0.10f);
            instrumentCompressor_[timbre].setKnee(2.0f);
            instrumentCompressor_[timbre].setAttack(30.0f);
            instrumentCompressor_[timbre].setRelease(50.0f);
            break;
        // Round
        case 3:
            instrumentCompressor_[timbre].setRatio(0.22f);
            instrumentCompressor_[timbre].setKnee(8.0f);
            instrumentCompressor_[timbre].setAttack(12.0f);
            instrumentCompressor_[timbre].setRelease(140.0f);
            break;
        // Limit
        case 4:
            instrumentCompressor_[timbre].setRatio(0.10f);
            instrumentCompressor_[timbre].setKnee(6.0f);
            instrumentCompressor_[timbre].setAttack(0.5f);
            instrumentCompressor_[timbre].setRelease(180.0f);
            break;
        // Tame
        case 5:
            instrumentCompressor_[timbre].setRatio(0.28f);
            instrumentCompressor_[timbre].setKnee(6.0f);
            instrumentCompressor_[timbre].setAttack(16.0f);
            instrumentCompressor_[timbre].setRelease(110.0f);
            break;
        // Squash
        case 6:
            instrumentCompressor_[timbre].setRatio(0.12f);
            instrumentCompressor_[timbre].setKnee(4.0f);
            instrumentCompressor_[timbre].setAttack(10.0f);
            instrumentCompressor_[timbre].setRelease(80.0f);
            break;
        }
        if ((int)newValue != 0) {
            setCompressorThreshold(timbre, synthState_->mixerState_.instrumentState_[timbre].thresholdDb);
        }
        // The meter has another shape, even if the level does not move.
        instrumentCompressor_[timbre].forceRedraw();
        break;
    case MIXER_VALUE_THRESHOLD:
        // The threshold is shared by all the profiles: just apply it.
        setCompressorThreshold(timbre, (int)newValue);
        instrumentCompressor_[timbre].forceRedraw();
        break;
    case MIXER_VALUE_VOLUME:
        // Stored in dB, applied as a linear gain.
        volumeLinear_[timbre] = dBToLinear(newValue);
        break;
    }
}

/*
 * Bus limiter, one per DAC output buffer, applied to the summed mix just before
 * the DAC clamp. A per timbre compressor cannot protect this sum: several loud
 * timbres on the same output would still reach full scale and be truncated.
 *
 * The whole block is known before it is scaled, so the peak is caught with no
 * overshoot and no added latency. Attack is instant (the block is scaled with a
 * constant gain when it has to come down), release is smooth so it does not
 * pump.
 */
void Synth::busLimit(int32_t* buffer, int count, int index) {
    if (count <= 0) {
        return;
    }
    // The buffers are 24-bit samples shifted left by 8 before they reach the
    // DAC (see the clamp loop in buildNewSampleBlock), so the peak is brought
    // back to the 24-bit domain the ceiling is expressed in.
    float peak = 0.0f;
    const int32_t* p = buffer;
    const int32_t* end = buffer + count;
    while (p < end) {
        float a = fabsf((float)(*p++ >> 8));
        if (a > peak) {
            peak = a;
        }
    }

    const float ceiling = BUS_LIMITER_CEILING;
    float previous = busLimiterGain_[index];
    if (peak <= ceiling) {
        if (previous >= 1.0f) {
            return;
        }
        // Release smoothly back to unity.
        float gain = 1.0f - (1.0f - previous) * BUS_LIMITER_RELEASE;
        float inc = (gain - previous) * (1.0f / (float)count);
        float g = previous;
        for (int i = 0; i < count; i++) {
            g += inc;
            buffer[i] = (int32_t)((float)buffer[i] * g);
        }
        busLimiterGain_[index] = gain;
        return;
    }

    // The peak needs `target`. Ramp from the previous gain so the envelope does
    // not step between blocks, but never go above `target`: that is what keeps
    // the block under the ceiling whatever the ramp does.
    float target = ceiling / peak;
    float inc = (target - previous) * (1.0f / (float)count);
    float g = previous;
    for (int i = 0; i < count; i++) {
        g += inc;
        float gi = (g < target) ? g : target;
        buffer[i] = (int32_t)((float)buffer[i] * gi);
    }
    busLimiterGain_[index] = target;
}

void Synth::limitOutputs(int32_t* buffer1, int32_t* buffer2, int32_t* buffer3) {
    busLimit(buffer1, BLOCK_SIZE * 2, 0);
    busLimit(buffer2, BLOCK_SIZE * 2, 1);
    busLimit(buffer3, BLOCK_SIZE * 2, 2);
}

/*
 * Threshold of the compressor profile, in dBFS. The profile itself only holds
 * the shape (ratio, knee, attack, release), so every threshold change has to go
 * through here. "Off" keeps its 1000 dB threshold so nothing moves.
 */
void Synth::setCompressorThreshold(int timbre, int thresholdDb) {
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES) {
        return;
    }
    if (thresholdDb < COMPRESSOR_THRESHOLD_MIN) {
        thresholdDb = COMPRESSOR_THRESHOLD_MIN;
    } else if (thresholdDb > COMPRESSOR_THRESHOLD_MAX) {
        thresholdDb = COMPRESSOR_THRESHOLD_MAX;
    }
    MixerInstrumentState& inst = synthState_->mixerState_.instrumentState_[timbre];
    inst.thresholdDb = (int8_t)thresholdDb;
    if (inst.compressorType != 0) {
        instrumentCompressor_[timbre].setThresh((float)thresholdDb);
    }
}

void Synth::loadPresetFromMidi(int timbre, int bank, int bankLSB, int patchNumber) {
    this->synthState_->loadPresetFromMidi(timbre, bank, bankLSB, patchNumber);
}

void Synth::setNewMixerValueFromMidi(int timbre, int mixerValue, float newValue) {
    switch (mixerValue) {
    case MIXER_VALUE_VOLUME: {
        if (newValue < MIXER_VOLUME_MIN_DB) {
            newValue = MIXER_VOLUME_MIN_DB;
        } else if (newValue > MIXER_VOLUME_MAX_DB) {
            newValue = MIXER_VOLUME_MAX_DB;
        }
        float oldValue = this->synthState_->mixerState_.instrumentState_[timbre].volume;
        this->synthState_->mixerState_.instrumentState_[timbre].volume = newValue;
        if (oldValue != newValue) {
            this->synthState_->propagateNewMixerValueFromExternal(timbre, mixerValue, oldValue, newValue);
        }
        break;
    }
    case MIXER_VALUE_PAN: {
        float oldValue = this->synthState_->mixerState_.instrumentState_[timbre].pan;
        // Can be 64
        if (newValue > 63.0f) {
            newValue = 63.0f;
        }
        this->synthState_->mixerState_.instrumentState_[timbre].pan = newValue;
        if (oldValue != newValue) {
            this->synthState_->propagateNewMixerValueFromExternal(timbre, mixerValue, oldValue, newValue);
        }
        break;
    }
    case MIXER_VALUE_SEND: {
        if (newValue < 0.0f)
            newValue = 0.0f;
        else if (newValue > 1.0f)
            newValue = 1.0f;
        float oldValue = this->synthState_->mixerState_.instrumentState_[timbre].send;
        this->synthState_->mixerState_.instrumentState_[timbre].send = newValue;
        if (oldValue != newValue) {
            this->synthState_->propagateNewMixerValueFromExternal(timbre, mixerValue, oldValue, newValue);
        }
        break;
    }
    case MIXER_VALUE_COMPRESSOR: {
        int compProfile = (int)newValue;
        if (compProfile < 0)
            compProfile = 0;
        if (compProfile > 6)
            compProfile = 6;
        float oldValue = (float)this->synthState_->mixerState_.instrumentState_[timbre].compressorType;
        this->synthState_->mixerState_.instrumentState_[timbre].compressorType = compProfile;
        newMixerValue(MIXER_VALUE_COMPRESSOR, timbre, oldValue, (float)compProfile);
        if (oldValue != (float)compProfile) {
            this->synthState_->propagateNewMixerValueFromExternal(timbre, mixerValue, oldValue, (float)compProfile);
        }
        break;
    }
    case MIXER_VALUE_THRESHOLD: {
        int threshold = (int)newValue;
        if (threshold < COMPRESSOR_THRESHOLD_MIN)
            threshold = COMPRESSOR_THRESHOLD_MIN;
        if (threshold > COMPRESSOR_THRESHOLD_MAX)
            threshold = COMPRESSOR_THRESHOLD_MAX;
        float oldValue = (float)this->synthState_->mixerState_.instrumentState_[timbre].thresholdDb;
        newMixerValue(MIXER_VALUE_THRESHOLD, timbre, oldValue, (float)threshold);
        if (oldValue != (float)threshold) {
            this->synthState_->propagateNewMixerValueFromExternal(timbre, mixerValue, oldValue, (float)threshold);
        }
        break;
    }
    case MIXER_VALUE_GLOBAL_SETTINGS_3: {
        if (timbre == 0) {
            int revPreset = (int)(newValue + 0.5f);
            if (revPreset < 0)
                revPreset = 0;
            else if (revPreset > 18)
                revPreset = 18;
            float oldValue = (float)this->synthState_->mixerState_.reverbPreset_;
            this->synthState_->mixerState_.reverbPreset_ = (uint8_t)revPreset;
            this->synthState_->mixerState_.fxBus_.presetChanged(revPreset);
            if (oldValue != (float)revPreset) {
                this->synthState_->propagateNewMixerValueFromExternal(0, mixerValue, oldValue, (float)revPreset);
            }
        } else if (timbre == 1) {
            if (newValue < 0.0f)
                newValue = 0.0f;
            else if (newValue > 1.0f)
                newValue = 1.0f;
            float oldValue = this->synthState_->mixerState_.reverbLevel_;
            this->synthState_->mixerState_.reverbLevel_ = newValue;
            if (oldValue != newValue) {
                this->synthState_->propagateNewMixerValueFromExternal(1, mixerValue, oldValue, newValue);
            }
        }
        break;
    }
    }
}

void Synth::setNewSeqValueFromMidi(uint8_t timbre, uint8_t seqValue, uint8_t newValue) {
    sequencer_->setNewSeqValueFromMidi(timbre, seqValue, newValue);
}

void Synth::setCurrentInstrument(int value) {
    if (value >= 1 && value <= (NUMBER_OF_TIMBRES + 1)) {
        this->synthState_->setCurrentInstrument(value);
    }
}
