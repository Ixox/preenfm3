# Clean console renaming: `<step>` to `<wireValue>`

Status: planned. No behaviour change; this is a naming cleanup of the USB
console parameter protocol and the PFM3 parameter descriptor.

## Why

The compact console protocol carries a number for every parameter, but that
number is **not** always the parameter value:

- For PFM3 it is the value quantized on the parameter grid:
  `n = round((value - min) / increment)`. IM1 `4.20` is sent as `420`; an
  oscillator frequency of `1.0` with a `1/12` increment is sent as `12`.
- For raw parameters (DX7, 909, 303, and PFM3 fields whose increment is 0) the
  increment is 1 and `min` is 0, so the number happens to equal the integer
  value.

Calling this field `step` collides with two other meanings:

1. The **encoder increment** of a parameter, which is a float
   (`ParamDesc::step`, e.g. `0.01`, `0.1`, `1/12`).
2. A **step** of the arpeggiator or step sequencer.

The wire field is really the encoded value that travels over USB CDC. Rename it
to `wireValue`, and rename the descriptor field to `increment` so the two
concepts no longer share a name.

The protocol is positional: commands and records have no field names, so this
rename changes only help text, documentation and internal names. The grammar and
the binary layout stay identical.

## Terminology

| Concept | Old name | New name |
|---|---|---|
| Encoded value on the wire | `<step>`, `step` | `<wireValue>`, `wireValue` |
| Encoder increment (float) | `ParamDesc::step` | `ParamDesc::increment` |
| UI increment field | `ParamInfo::step`, `incValue` | unchanged |
| Arp / sequencer step | `step` | unchanged |

## Firmware changes

### PFM3 descriptor

[firmware/src/app/engine/pfm3/Pfm3Param.h](../firmware/src/app/engine/pfm3/Pfm3Param.h#L152-L159):
rename `ParamDesc::step` to `ParamDesc::increment`.

```cpp
struct ParamDesc {
    ParamAccess access;
    uint16_t fieldOffset;
    float min;
    float max;
    float increment;    // 0 = raw (char / bitfield / step index), no quantization
    MidiTransform midi;
};
```

[Pfm3ParamTable.cpp](../firmware/src/app/engine/pfm3/Pfm3ParamTable.cpp) is the
only aggregate initializer of `ParamDesc`; its initializers are positional, so
only comments mentioning the field need updating.

### Editor

[firmware/src/app/ui/EditorParamPage.cpp](../firmware/src/app/ui/EditorParamPage.cpp#L769)
and the two lines around
[EditorParamPage.cpp:1084-1085](../firmware/src/app/ui/EditorParamPage.cpp#L1084-L1085)
read `desc.step`; change them to `desc.increment`. `ParamInfo::step` and
`ParamInfo::incValue` stay as they are: they are encoder increments.

### USB console

[firmware/src/platform/usb/usb_console.cpp](../firmware/src/platform/usb/usb_console.cpp):

- Rename the helpers
  [encodeStep()](../firmware/src/platform/usb/usb_console.cpp#L444) and
  [decodeStep()](../firmware/src/platform/usb/usb_console.cpp#L467) to
  `encodeWireValue()` and `decodeWireValue()`, and use
  `d.increment` inside them.
- Rename the local `step` variables to `wireValue` in
  [cmdShortSet()](../firmware/src/platform/usb/usb_console.cpp#L1334),
  [cmdShortGet()](../firmware/src/platform/usb/usb_console.cpp#L1424),
  [buildDumpBatch()](../firmware/src/platform/usb/usb_console.cpp#L2111) and
  [buildEventBatch()](../firmware/src/platform/usb/usb_console.cpp#L2180).
- Update the help text and usage errors at
  [usb_console.cpp:547](../firmware/src/platform/usb/usb_console.cpp#L547),
  [usb_console.cpp:562](../firmware/src/platform/usb/usb_console.cpp#L562) and
  the four `ERR usage` strings in `cmdShortSet()`.
- The event formatter at
  [buildEventBatch()](../firmware/src/platform/usb/usb_console.cpp#L2180) keeps
  the same output bytes, only the variable name changes.

### Engine API (follow-up)

The generic per-engine console API planned separately uses the same wording:

- `consoleParamWireValue(...)`
- `consoleParamSetWireValue(...)`

These replace the earlier draft names `consoleParamStep` /
`consoleParamSetStep`.

## Host script

[scripts/preenfm3-console.html](../scripts/preenfm3-console.html):

- Rename the local `step` variables to `wireValue` in
  [parseDumpBody()](../scripts/preenfm3-console.html#L549),
  [handleEvent()](../scripts/preenfm3-console.html#L567) and
  [sendParamSet()](../scripts/preenfm3-console.html#L936).
- Keep `IM_STEP` unchanged: it is the PFM3 increment used to convert a slider
  float to a wire value.

## Documentation

- [doc/preenfm3_usb_console.md](preenfm3_usb_console.md): rename every
  `<step>` in commands, responses, the event stream, the dump record and the
  help block. Replace the "Step indices" section with a "Wire values" section
  that explains the grid encoding and that raw engines send the integer value
  directly. Update the pseudocode to use `desc.increment`.
- [doc/nrpn_v2_firmware_implementation.md](nrpn_v2_firmware_implementation.md):
  rename `ParamDesc::step` and `desc.step` to `increment`.
- [doc/pfm3_clean_params.md](pfm3_clean_params.md): add `increment` to the
  `ParamDesc` snippet if the struct is shown.
- Check [doc/preenfm3_usb_console_plus.md](preenfm3_usb_console_plus.md) and the
  other console documents for stale `<step>` references.

## Non-goals

- No change to the command grammar, response framing or binary dump layout.
- No change to `ParamInfo::step` / `incValue` (UI encoder increments).
- No change to `IM_STEP` or to arpeggiator / sequencer step naming.

## Verification

1. `cmake --build build -j"$(nproc)"`.
2. Confirm the console `help` output shows `<wireValue>`.
3. Confirm `param set`, `param get`, `dump` and `E` events still parse
   identically in the host page.
4. Confirm a PFM3 value round-trips: IM1 `4.20` -> wire value `420` -> `4.20`.
5. Confirm DX7/909/303 raw values still pass through unchanged.
