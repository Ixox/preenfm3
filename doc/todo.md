# Todo


- Review whether `setPfm3ValueFromExternal()` can be removed
  ([Preenfm3EngineMidi.cpp:84-97](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L84-L97)).
  It is a thin wrapper around `setPfm3ValueFromMidi()`
  ([Preenfm3EngineMidi.cpp:29](../firmware/src/app/engine/pfm3/Preenfm3EngineMidi.cpp#L29))
  used by the USB console; check whether the console can use the existing
  flat-index path directly.

- TEST framework !!!

- SIMULATE UI: remove from NRPN and add to the console.
- verify BACK button behaviour and code
- improve encoder code (get rid of HALL and more...)

## For the preenFM3 with 32 MB of SDRAM

- PreenWave: give the 256-harmonic level (48 KB per table, `lowTable` in
  [PreenWaveDsp.h](../firmware/src/app/engine/preenwave/PreenWaveDsp.h)) back to the
  .wav tables. It was removed to save 96 KB of RAM: on a bright file with the filter
  open, the notes below C2 have less treble. To do in `writeFrame()` and `loadFrame()` of
  [PreenWaveTables.cpp](../firmware/src/app/engine/preenwave/PreenWaveTables.cpp), and
  `lowTable` in
  [PreenWaveEngine.cpp](../firmware/src/app/engine/preenwave/PreenWaveEngine.cpp).
  Measure the CPU: the SDRAM is slower to read than the internal RAM.
