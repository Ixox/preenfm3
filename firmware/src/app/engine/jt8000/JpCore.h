/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef JP8000_CORE_H_
#define JP8000_CORE_H_

#include "Common.h"
#include "Jp8000ParamTable.h"
#include "core/ParameterStore.h"
#include "core/SynthCore.h"

/*
 * The engine's runtime: upstream's ParameterStore plus SynthCore.
 *
 * SynthCore owns the voices, both layers, the arpeggiator, both sequencers,
 * the tempo clock and the FX chain, and renders one stereo bus for all of it.
 * The engine hands it notes and parameter values and writes the bus into one
 * carrier voice (see Jp8000Engine::voicesNextBlock()).
 *
 * One instance for the whole firmware: only the timbre that owns it renders.
 */
class JpCore {
public:
    JpCore();

    void init();

    // `index` is a JP8000_Pn id, `norm` the knob position 0..1.
    void setParam(int index, float norm);
    float paramValue(int index) const;
    void resetParams();

    // One timbre owns the core at a time.
    void bind(int timbre);
    int boundTimbre() const {
        return boundTimbre_;
    }

    void noteOn(int note, int velocity);
    void noteOff(int note);
    // Live performance controls. Both are routed to layer A (channel 0), the
    // same convention noteOn() uses: the engine's voices all live there, so
    // passing a real channel would lose bend/mod in Dual or Split mode.
    void modWheel(uint8_t value7);
    void pitchBend(uint16_t value14);
    void killAll();
    void clearDelayLine();
    bool anyVoiceActive() const;
    bool isIdle() const {
        return core_.isIdle();
    }

    // Import one 248-byte JP program (see Jp8000Sysex). Resets that layer's
    // Patch scope first, then applies the patch. PatchShared (delay, EQ, mod
    // FX) and Global (tempo) keep their current values.
    // The whole import is published in one go, so the audio plane never hears
    // half a patch.
    bool importJpPatch(const uint8_t* patch248, int layer);

    // MIDI clock and transport (tempo, start/stop/continue).
    void setExternalBpm(float bpm);
    void transportStart();
    void transportStop();
    void transportContinue();

    // One stereo block for the whole engine, interleaved (BLOCK_SIZE frames).
    void renderBlock(float* interleaved);

    // Voices SynthCore currently has sounding, for the mixer's count.
    int activeVoices() const;

private:
    JT::ParameterStore store_;
    JT::SynthCore core_;

    // The pools SynthCore works from. They are members so they land in .ram_d1
    // with the rest of the engine; each must be contiguous, which is why they
    // are separate arrays rather than one carve-up. No reverb pool: the plate
    // is gone in favour of the host's global reverb (see SynthCore.h).
    float combPool_[JT::SynthCore::kCombPoolFloats];       // 15.0 K
    float fxPool_[JT::SynthCore::kFxPoolFloats];           // 19.2 K, drive/tone/mod


    int boundTimbre_;
};

#endif
