# Web editor changes for the current firmware

Firmware-side CC/NRPN support is implemented. The web editor changes below are
implemented in `/home/xavier/git/preen-web-ui`.

## Capability query

The firmware answers this NRPN request and also sends the same values at the
start of every patch dump. They are produced by
`Preenfm3Engine::midiPatchParam()` (indices 0–2), so the capability block is
part of the same enumeration used for patch dumps.

| NRPN | Meaning |
|---|---|
| `[127,126]` | feature bitfield, bit set = supported |
| `[127,125]` | maximum supported LFO shape index |
| `[127,124]` | capability protocol version |

Current firmware values:

- feature bitfield: bit 9 set (`LFO MIDI clock`), all other bits clear → `512`
- LFO shape max: `7` (only shapes `0..7` are implemented)
- capability protocol version: `1`

If no response arrives, assume full pvig support: all feature bits set and
LFO shape max `26`.

## Feature bits

| Bit | Feature |
|---|---|
| 0 | Operator phase |
| 1 | Operator warp |
| 2 | Engine decimation |
| 3 | Voice priority |
| 4 | Step-sequencer step modes + loop length |
| 5 | Extended arpeggiator |
| 6 | LFO retrigger modes |
| 7 | Extended matrix destinations (`note+`, etc.) |
| 8 | LFO envelope curves |
| 9 | LFO MIDI clock modes |

Only bit 9 (LFO MIDI clock) is currently set; all other bits are `0`.

## Web editor work

1. Request capabilities on MIDI connect and after patch pull.
2. Parse `[127,126]`, `[127,125]`, `[127,124]` and store them in `synthStore`.
3. Add a `supportsFeature(bit)` helper.
4. Use `[127,125]` to limit the LFO shape list. Hide shapes above the returned
   max index instead of showing unsupported shapes.
5. Hide or disable unsupported controls:
   - operator phase and warp
   - engine decimation
   - voice priority
   - step-sequencer step modes and loop length
   - extended arpeggiator controls
   - LFO retrigger modes
   - extended matrix destinations, including `note+`
   - LFO envelope curves
6. On patch push, skip NRPNs for unsupported features. Do not send phase/warp,
   decimation, voice-priority, step-mode/loop, extended arp, LFO retrigger,
   `note+` or (unsupported) LFO clock values.
7. Keep parsing missing values with existing defaults when pulling a patch.

## CC map

Firmware now uses the pvig CC map. The web editor constants already match;
verify these remaps:

- `40` timbre dry/wet
- `41` timbre dynamics/compressor
- `42` engine decimation (ignored by current firmware)
- `43` play mode (supported)
- `44` MFX return
- `45` MFX preset
- `33-35` and `111-113` operator warp (ignored until warp is implemented)
- `5` glide, `31`/`36`/`37`/`39` OP5/OP6 mix/pan (supported)

## NRPN notes

- `[4,0..3]` is supported: timbre dry/wet, dynamics, MFX return, MFX preset.
- `[4,4..8]` arp user-pattern/euclidean data is not supported.
- Step values `MSB=2/3, LSB=0..15` are supported.
- Step modes `MSB=5/6, LSB=0..15` and loop length `LSB=16` are not supported.
- Envelope curve NRPNs `300..323` are not implemented.
- The firmware still sends `[127,127]` full patch dumps, including preset name,
  flat parameters, step values and `[4,0..3]`.

## Tests

- Capability parsing and fallback.
- LFO shape list limited to the reported max.
- Unsupported controls hidden.
- Patch push skips unsupported NRPNs.
- CC 40–45 and play mode via CC 43 / NRPN `[0,2]`.