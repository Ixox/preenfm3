# 9W9 — TR-909 and TR-808 drum engine

The 9W9 engine is preenFM3's TR-909 drum machine. One carrier voice per timbre
(`getMaxVoices() == 1`) plays the whole kit: the 909 mixes its eleven voices
internally, and `Timbre::voicesToTimbre()` sums the carrier block.

The bass drum, snare, toms, rimshot and clap are circuit-modelled (oscillators,
envelopes, filters, diode shaping); the hi-hat, ride and crash are mu-law
samples. The DSP runs at 44.1 kHz and is resampled to `PREENFM_FREQUENCY`
(47916 Hz) in `voicesNextBlock()`.

Every drum also has an 808 model (`drum808.h/.c`), chosen drum by drum. The
cowbell takes the place of the ride. The toms, the rimshot and the clap have a
third model: conga, claves, maracas. The 808 drums are all synthesised, and share
the noise, level, pan and mix of the 909 kit.

## Upstream

- **9W9** — TR-909 emulation by athousanddetails:
  <https://github.com/athousanddetails/schwung-9W9>
- The vendored DSP is the bare-metal C port from **X0X**:
  <https://github.com/charlesvestal/fm1-x0x> (`firmware/src/dsp/`)
- 9W9 grew out of **ER-99** by Matthew Cieplak.

The vendored sources, samples and generator live in `9W9/` in this folder.

The 808 bass drum, snare and hats follow the models of **Plaits** by Emilie
Gillet (<https://github.com/pichenettes/eurorack>, `plaits/dsp/drums/`), rewritten
in C. The other 808 drums are preenFM3's own.

### Local changes to `9W9/`

- `drum909.h`: noise buffer of one block instead of two (1 KB less per kit, same
  sound), 808 state and model of each drum.
- `drum909.c`: triggers, chokes and mixes the 808 drums.

## Licence

GPL-3.0. The vendored files keep their upstream SPDX headers; `drum808.h` keeps the MIT
notice of Plaits; the preenFM3
firmware is distributed under GPL-3.0 as well.

## Files

- `Drum909Engine.h/.cpp` — `SynthEngine` adapter: GM note map, carrier voice,
  44.1 → 47916 resampler.
- `drum808.h/.c` — the 808 models.
- `Drum909Params.h` — 909 values, 808 values and model of each drum.
- `EditorDrum909.h/.cpp` — six-page editor built from `drum909_param()`.
