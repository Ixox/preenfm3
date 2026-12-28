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