// Timbre level meter shared by the coordinator, mixer, sequencer and editor.
// It derives a timbre's meter values from SynthState and calls
// FirmwareTftDisplay::drawMeter(), so each screen can refresh its own meter.

#ifndef HARDWARE_SCREENMETER_H_
#define HARDWARE_SCREENMETER_H_

#include "FirmwareTftDisplay.h"
#include "ScreenTypes.h"

class SynthState;

// With `all`, the whole meter. If not, only what has changed: false when there
// is nothing to draw.
bool drawTimbreMeter(FirmwareTftDisplay* tft, SynthState* synthState, int timbre, const Rect& rect, const MeterColors& colors,
                     bool vertical, bool all);

#endif /* HARDWARE_SCREENMETER_H_ */
