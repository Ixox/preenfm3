# Better meter refresh

Status: planned.

## Goal

- Show a light separator line between the low, mid and high blocks of every
  level meter.
- Draw the full meter (border, separators, current level) as soon as the page
  is refreshed, instead of waiting for the periodic meter refresh.

The separator is horizontal on a vertical meter and vertical on a horizontal
meter.

## Current behaviour

The meter is painted only by
[refreshMeter()](../firmware/src/app/ui/ScreenCoordinator.cpp#L110), which:

- returns while a page refresh is in progress
  (`refreshStatus_ != 0`);
- processes one timbre at a time every 25 ms;
- returns early when the compressor has nothing new to show;
- returns early when the timbre has no active voice.

The rectangle is therefore drawn a little after the rest of the page. The
low/mid/high split exists in
[drawLevelMetter()](../preen_lib/src/display/TftDisplay.cpp#L1643) as a colour
change at 70 % and 90 %, with no separator line.

## Changes

### 1. Separator lines in the meter

In [drawLevelMetter()](../preen_lib/src/display/TftDisplay.cpp#L1643), after
the bar and gain reduction and before the compressor threshold marker, draw
1 px separator lines at the existing 70 % / 90 % boundaries.

- Vertical meter: horizontal lines at
  `innerY + innerHeight - lowEnd` and `innerY + innerHeight - midEnd`, across
  `innerWidth`.
- Horizontal meter: vertical lines at `innerX + greenEnd` and
  `innerX + yellowEnd`, across `innerHeight`.
- Colour: `COLOR_GRAY_LIGHT`, so the line stays visible on black and on the
  coloured blocks.
- Skip a line when its boundary is `<= 0` or `>= inner size` (very short
  meters).

This applies to every meter: Mixer, Sequencer, PFM3, Drum909 and Byos. The
existing 1 px border stays as it is; the meter already fills the whole
rectangle with `COLOR_GRAY_DARK` before drawing the interior.

### 2. One shared meter draw

Add a small helper, in new files `firmware/src/app/ui/ScreenMeter.h` and
`firmware/src/app/ui/ScreenMeter.cpp`:

```cpp
void drawTimbreMeter(TftDisplay* tft, SynthState* synthState, int timbre,
                     const Rect& rect, const MeterColors& colors, bool vertical);
```

It performs the same work as the tail of
[refreshMeter()](../firmware/src/app/ui/ScreenCoordinator.cpp#L110):

- read [getCompInstrumentVolume()](../firmware/src/app/preenfm3.cpp#L620),
  `getCompInstrumentGainReduction()` and `getCompInstrumentThreshold()`;
- read [compressorType](../firmware/src/app/synth/MixerState.h#L44) from
  [instrumentState_](../firmware/src/app/synth/MixerState.h#L80) for
  `isCompressed`;
- when [numberOfVoices](../firmware/src/app/synth/MixerState.h#L48) is 0, use
  `volume = -(float)METER_DB_RANGE` and `gr = 0`, so the frame is empty (0 dB
  would draw a full bar);
- clamp `gr` to 0 above -0.1 dB;
- call [drawLevelMetter()](../preen_lib/src/display/TftDisplay.cpp#L1643).

`METER_DB_RANGE`, `MeterColors` and `Rect` are defined in
[TftDisplay.h](../preen_lib/include/TftDisplay.h#L154) and
[ScreenTypes.h](../firmware/src/app/ui/ScreenTypes.h#L83).

Then refactor
[refreshMeter()](../firmware/src/app/ui/ScreenCoordinator.cpp#L110) to call
this helper, so the forced draw and the periodic refresh share one path.

### 3. Forced draw when the page refreshes

Call the helper when the page draws its preset name or algorithm, so the meter
appears immediately:

- **Mixer** — in
  [refreshMixerByStep()](../firmware/src/app/ui/ScreenMixer.cpp#L576), cases
  14..19, inside `if (!isGlobalSettings)` after the preset name and magic:
  use [getMeterGeometry()](../firmware/src/app/ui/ScreenMixer.cpp#L833) and
  draw with `MeterColors{}`, `vertical = false`.
- **Sequencer** — in
  [refreshSequencerByStep()](../firmware/src/app/ui/ScreenSequencer.cpp#L52),
  cases 14..9, after the instrument name: use
  [getMeterGeometry()](../firmware/src/app/ui/ScreenSequencer.cpp#L716) and
  draw with `MeterColors{}`, `vertical = false`.
- **Editor, all engines with a meter** — add a private
  `ScreenEditor::drawMeter()` that uses
  [getMeterGeometry()](../firmware/src/app/ui/ScreenEditor.cpp#L300),
  [getMeterColors()](../firmware/src/app/ui/ScreenEditor.cpp#L315) and
  [getMeterVertical()](../firmware/src/app/ui/ScreenEditor.cpp#L325), then
  calls the helper. Call it:
  - after `editor->drawAlgorithm()` in
    [ScreenEditor::drawAlgorithm()](../firmware/src/app/ui/ScreenEditor.cpp#L137);
  - after `engineEditor->drawAlgorithm()` in
    [refreshEditorByStep()](../firmware/src/app/ui/ScreenEditor.cpp#L163),
    cases 10 and 21.

  This covers the PFM3 meter
  ([EditorPfm3.cpp:59](../firmware/src/app/engine/pfm3/EditorPfm3.cpp#L59)),
  the Drum909 meter
  ([EditorDrum909.cpp:199](../firmware/src/app/engine/drum909/EditorDrum909.cpp#L199))
  and the Byos meter
  ([EditorByos.cpp:123](../firmware/src/app/engine/byos/EditorByos.cpp#L123)).

`drawLevelMetter()` paints the whole rectangle, so the border, separators,
current bar, gain reduction and compressor threshold marker all appear with
the row or algorithm. The periodic refresh keeps updating them afterwards.

## Verification

- `cmake --build build -j"$(nproc)"`; check the DTCMRAM and RAM_D1 report.
- Flash and check Mixer, Sequencer and the PFM3/909/Byos editor: the frame and
  separators appear with the page, and the bars still move.
