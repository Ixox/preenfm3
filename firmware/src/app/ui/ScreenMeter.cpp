#include "ScreenMeter.h"

#include "Common.h"
#include "SynthState.h"
#include "preenfm3.h"

// App-level wrapper, deliberately not a TftDisplay method: TftDisplay lives in
// preen_lib (shared with the bootloader) and must not depend on SynthState or
// the compressor getters in preenfm3.h.
void drawTimbreMeter(TftDisplay* tft, SynthState* synthState, int timbre, const Rect& rect, const MeterColors& colors, bool vertical) {
    if (timbre < 0 || timbre >= NUMBER_OF_TIMBRES || rect.w <= 0 || rect.h <= 0) {
        return;
    }

    MixerInstrumentState& instrumentState = synthState->mixerState_.instrumentState_[timbre];
    float volume = getCompInstrumentVolume(timbre);
    float gr = getCompInstrumentGainReduction(timbre);
    float threshold = getCompInstrumentThreshold(timbre);
    bool isCompressed = instrumentState.compressorType > 0;

    if (instrumentState.numberOfVoices == 0) {
        volume = -(float)METER_DB_RANGE;
        gr = 0;
    }
    if (gr > -0.1f) {
        gr = 0;
    }

    tft->drawLevelMetter(rect.x, rect.y, rect.w, rect.h, colors, volume, isCompressed, gr, threshold, vertical);
}
