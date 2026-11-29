// Timbre level meter shared by the coordinator, mixer, sequencer and editor.
// It derives a timbre's meter values from SynthState and calls TftDisplay's
// low-level drawLevelMetter(), so each screen can refresh its own meter.

#ifndef HARDWARE_SCREENMETER_H_
#define HARDWARE_SCREENMETER_H_

#include "ScreenTypes.h"
#include "TftDisplay.h"

class SynthState;

void drawTimbreMeter(TftDisplay* tft, SynthState* synthState, int timbre, const Rect& rect, const MeterColors& colors, bool vertical);

#endif /* HARDWARE_SCREENMETER_H_ */
