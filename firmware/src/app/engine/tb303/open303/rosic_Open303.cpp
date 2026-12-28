#include "rosic_Open303.h"
#ifdef TB303_STATIC_TABLES
#include "tb303_wavetables.h"
#endif
using namespace rosic;

//-------------------------------------------------------------------------------------------------
// construction/destruction:

Open303::Open303() {
    tuning = 440.0;
    ampScaler = 1.0;
    oscFreq = 440.0;
    sampleRate = 44100.0;
    baseSampleRate = 44100.0;
    oversampling = 4;
    level = -12.0;
    levelByVel = 12.0;
    accent = 0.0;
    slideTime = 60.0;
    cutoff = 1000.0;
    envUpFraction = 2.0 / 3.0;
    normalAttack = 3.0;
    accentAttack = 3.0;
    normalDecay = 1000.0;
    accentDecay = 200.0;
    normalAmpRelease = 1.0;
    accentAmpRelease = 50.0;
    accentGain = 0.0;
    pitchWheelFactor = 1.0;
    currentNote = -1;
    currentVel = 0;
    noteCount = 0;
    idle = true;

    setEnvMod(25.0);

    oscillator.setWaveTable1(&waveTable1);
    oscillator.setWaveTable2(&waveTable2);
#ifdef TB303_STATIC_TABLES
    // Shared, band-limited tables generated offline (see tb303/tools/gen_wavetables.cpp).
    waveTable1.setTableSet(tb303SawTable);
    waveTable2.setTableSet(tb303SquareTable);
#else
    oscillator.setWaveForm1(MipMappedWaveTable::SAW303);
    oscillator.setWaveForm2(MipMappedWaveTable::SQUARE303);
#endif

    // mainEnv.setNormalizeSum(true);
    mainEnv.setNormalizeSum(false);

    ampEnv.setAttack(0.0);
    ampEnv.setDecay(1230.0);
    ampEnv.setSustainLevel(0.0);
    ampEnv.setRelease(0.5);
    ampEnv.setTauScale(1.0);

    pitchSlewLimiter.setTimeConstant(60.0);
    // ampDeClicker.setTimeConstant(2.0);
    ampDeClicker.setMode(BiquadFilter::LOWPASS12);
    ampDeClicker.setGain(amp2dB(sqrt(0.5)));
    ampDeClicker.setFrequency(200.0);

    rc1.setTimeConstant(0.0);
    rc2.setTimeConstant(15.0);

    highpass1.setMode(OnePoleFilter::HIGHPASS);
    highpass2.setMode(OnePoleFilter::HIGHPASS);
    allpass.setMode(OnePoleFilter::ALLPASS);
    notch.setMode(BiquadFilter::BANDREJECT);

    setSampleRate(sampleRate);

    // tweakables:
    oscillator.setPulseWidth(50.0);
    highpass1.setCutoff(44.486);
    highpass2.setCutoff(24.167);
    allpass.setCutoff(14.008);
    notch.setFrequency(7.5164);
    notch.setBandwidth(4.7);

    filter.setFeedbackHighpassCutoff(150.0);
}

Open303::~Open303() {
}

//-------------------------------------------------------------------------------------------------
// parameter settings:

void Open303::setSampleRate(float newSampleRate) {
    baseSampleRate = newSampleRate;

    mainEnv.setSampleRate(newSampleRate);
    ampEnv.setSampleRate(newSampleRate);
    pitchSlewLimiter.setSampleRate((float)newSampleRate);
    ampDeClicker.setSampleRate((float)newSampleRate);
    rc1.setSampleRate((float)newSampleRate);
    rc2.setSampleRate((float)newSampleRate);

    highpass2.setSampleRate(newSampleRate);
    allpass.setSampleRate(newSampleRate);
    notch.setSampleRate(newSampleRate);

    highpass1.setSampleRate(oversampling * newSampleRate);

    oscillator.setSampleRate(oversampling * newSampleRate);
    filter.setSampleRate(oversampling * newSampleRate);
}

void Open303::setOversampling(int newOversampling) {
    if (newOversampling != 1 && newOversampling != 2 && newOversampling != 4)
        return;
    if (newOversampling == oversampling)
        return;
    oversampling = newOversampling;

    // Re-derive only the oversampled sub-components. At 1x the anti-alias
    // filter is bypassed, so it is not reconfigured.
    highpass1.setSampleRate(oversampling * baseSampleRate);
    oscillator.setSampleRate(oversampling * baseSampleRate);
    filter.setSampleRate(oversampling * baseSampleRate);

    if (oversampling == 4)
        antiAliasFilter.setBand(EllipticQuarterBandFilter::QUARTER);
    else if (oversampling == 2)
        antiAliasFilter.setBand(EllipticQuarterBandFilter::HALF);
}

void Open303::setCutoff(float newCutoff) {
    cutoff = newCutoff;
    calculateEnvModScalerAndOffset();
}

void Open303::setEnvMod(float newEnvMod) {
    envMod = newEnvMod;
    calculateEnvModScalerAndOffset();
}

void Open303::setAccent(float newAccent) {
    accent = 0.01 * newAccent;
}

void Open303::setVolume(float newLevel) {
    level = newLevel;
    ampScaler = dB2amp(level);
}

void Open303::setSlideTime(float newSlideTime) {
    if (newSlideTime >= 0.0) {
        slideTime = newSlideTime;
        pitchSlewLimiter.setTimeConstant((float)(0.2 * slideTime)); // \todo: tweak the scaling constant
    }
}

void Open303::setPitchBend(float newPitchBend) {
    pitchWheelFactor = pitchOffsetToFreqFactor(newPitchBend);
}

//------------------------------------------------------------------------------------------------------------
// others:

void Open303::noteOn(int noteNumber, int velocity, float detune) {
    if (velocity == 0) // velocity zero indicates note-off events
    {
        noteListRemove(noteNumber);
        if (noteListEmpty()) {
            currentNote = -1;
            currentVel = 0;
        } else {
            currentNote = noteListFront().getKey();
            currentVel = noteListFront().getVelocity();
        }
        releaseNote(noteNumber);
    } else // velocity was not zero, so this is an actual note-on
    {
        // check if the note-list is empty (indicating that currently no note is playing) - if so,
        // trigger a new note, otherwise, slide to the new note:
        if (noteListEmpty())
            triggerNote(noteNumber, velocity >= 100);
        else
            slideToNote(noteNumber, velocity >= 100);

        currentNote = noteNumber;
        currentVel = 64;

        // and we need to add the new note to our list, of course:
        // (once only, or a single note-off would leave it held)
        noteListRemove(noteNumber);
        MidiNoteEvent newNote(noteNumber, velocity);
        noteListPushFront(newNote);
    }
    idle = false;
}

void Open303::allNotesOff() {
    noteListClear();
    ampEnv.noteOff();
    currentNote = -1;
    currentVel = 0;
}

void Open303::triggerNote(int noteNumber, bool hasAccent) {
    // retrigger osc and reset filter buffers only if amplitude is near zero (to avoid clicks):
    if (idle) {
        oscillator.resetPhase();
        filter.reset();
        highpass1.reset();
        highpass2.reset();
        allpass.reset();
        notch.reset();
        antiAliasFilter.reset();
        ampDeClicker.reset();
    }

    if (hasAccent) {
        accentGain = accent;
        setMainEnvDecay(accentDecay);
        ampEnv.setRelease(accentAmpRelease);
    } else {
        accentGain = 0.0;
        setMainEnvDecay(normalDecay);
        ampEnv.setRelease(normalAmpRelease);
    }

    oscFreq = pitchToFreq(noteNumber, tuning);
    pitchSlewLimiter.setState(oscFreq);
    mainEnv.trigger();
    ampEnv.noteOn(true, noteNumber, 64);
    idle = false;
}

void Open303::slideToNote(int noteNumber, bool hasAccent) {
    oscFreq = pitchToFreq(noteNumber, tuning);

    if (hasAccent) {
        accentGain = accent;
        setMainEnvDecay(accentDecay);
        ampEnv.setRelease(accentAmpRelease);
    } else {
        accentGain = 0.0;
        setMainEnvDecay(normalDecay);
        ampEnv.setRelease(normalAmpRelease);
    }
    idle = false;
}

void Open303::releaseNote(int noteNumber) {
    // check if the note-list is empty now. if so, trigger a release, otherwise slide to the note
    // at the beginning of the list (this is the most recent one which is still in the list). this
    // initiates a slide back to the most recent note that is still being held:
    if (noteListEmpty()) {
        // filterEnvelope.noteOff();
        ampEnv.noteOff();
    } else {
        // initiate slide back:
        oscFreq = pitchToFreq(currentNote);
    }
}

void Open303::setMainEnvDecay(float newDecay) {
    mainEnv.setDecayTimeConstant(newDecay);
    updateNormalizer1();
    updateNormalizer2();
}

void Open303::calculateEnvModScalerAndOffset() {
    bool useMeasuredMapping = true; // might be shown as user parameter later
    if (useMeasuredMapping == true) {
        // define some constants that arise from the measurements:
        const float c0 = 3.138152786059267e+002; // lowest nominal cutoff
        const float c1 = 2.394411986817546e+003; // highest nominal cutoff
        const float oF = 0.048292930943553;      // factor in line equation for offset
        const float oC = 0.294391201442418;      // constant in line equation for offset
        const float sLoF = 3.773996325111173;    // factor in line eq. for scaler at low cutoff
        const float sLoC = 0.736965594166206;    // constant in line eq. for scaler at low cutoff
        const float sHiF = 4.194548788411135;    // factor in line eq. for scaler at high cutoff
        const float sHiC = 0.864344900642434;    // constant in line eq. for scaler at high cutoff

        // do the calculation of the scaler and offset:
        float e = linToLin(envMod, 0.0, 100.0, 0.0, 1.0);
        float c = expToLin(cutoff, c0, c1, 0.0, 1.0);
        float sLo = sLoF * e + sLoC;
        float sHi = sHiF * e + sHiC;
        envScaler = (1 - c) * sLo + c * sHi;
        envOffset = oF * c + oC;
    } else {
        float upRatio = pitchOffsetToFreqFactor(envUpFraction * envMod);
        float downRatio = pitchOffsetToFreqFactor(-(1.0 - envUpFraction) * envMod);
        envScaler = upRatio - downRatio;
        if (envScaler != 0.0) // avoid division by zero
            envOffset = -(downRatio - 1.0) / (upRatio - downRatio);
        else
            envOffset = 0.0;
    }
}

void Open303::updateNormalizer1() {
    n1 = LeakyIntegrator::getNormalizer(mainEnv.getDecayTimeConstant(), rc1.getTimeConstant(), sampleRate);
    n1 = 1.0; // test
}

void Open303::updateNormalizer2() {
    n2 = LeakyIntegrator::getNormalizer(mainEnv.getDecayTimeConstant(), rc2.getTimeConstant(), sampleRate);
    n2 = 1.0; // test
}
