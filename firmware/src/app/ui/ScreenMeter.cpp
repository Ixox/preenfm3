#include "ScreenMeter.h"

#include "Common.h"
#include "SynthState.h"
#include "preenfm3.h"

// App-level wrapper: the display must not depend on SynthState or the compressor
// getters in preenfm3.h.
bool drawTimbreMeter(FirmwareTftDisplay* tft, SynthState* synthState, int timbre, const Rect& rect, const MeterColors& colors,
                     bool vertical, bool all) {
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES || rect.w <= 0 || rect.h <= 0) {
        return false;
    }

    const MixerInstrumentState& instrumentState = synthState->mixerState_.instrumentState_[timbre];
    MeterLevel level;
    level.compressor = instrumentState.compressorType > 0;
    level.threshold = getCompInstrumentThreshold(timbre);
    if (instrumentState.numberOfVoices != 0) {
        const float gr = getCompInstrumentGainReduction(timbre);
        level.volume = getCompInstrumentVolume(timbre);
        level.gainReduction = gr > -0.1f ? 0.0f : gr;
    }

    return tft->drawMeter(timbre, rect, colors, vertical, level, all);
}
