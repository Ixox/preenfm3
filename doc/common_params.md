# Common parameters (Arp / Fx1 / Fx2)

Arp, Fx1, Fx2 and the preset name are **engine-neutral**: every engine shows the
same shared pages next to its own, so the data must not live in any engine's
structure.

## Ownership

| Layer | Owner | Addressed by |
|---|---|---|
| Runtime | `TimbreSharedParams`, one per timbre, in `Timbre` ([TimbreParams.h](../firmware/src/app/synth/TimbreParams.h)) | `CommonParamId` → `commonOffset()` ([CommonParamTable.cpp](../firmware/src/app/engine/common/CommonParamTable.cpp)) |
| Flash | embedded in each engine's preset blob | the engine's own storage path |

`Timbre::sharedParams()` is the single source of truth for every engine. The
`Pfm3Preset` struct embeds the same fields only because they are part of the
1048-byte flash layout: they are filled by `pfm3SerializePreset()` on save and
consumed by `pfm3DeserializePreset()` on load. Nothing else reads or writes them
— the engine is blind to Arp/Fx, exactly like DX7.

## Access

| Need | Use |
|---|---|
| read a value | `commonGetParam(timbre->sharedParams(), cid)` |
| write a value | propagate — see below |
| name / range / display type | `commonDesc(cid)` / `commonFullDesc(cid)` |
| MIDI CC or NRPN | `Timbre::setSharedParamFromMidi(cid, value)` |

The write is always performed by the propagation, never twice:

```
propagateNewEngineParamValue(cid, CONTEXT_COMMON, old, new)
  → Synth                        (model listener)
  → Timbre::engineParamChanged   CONTEXT_COMMON branch
  → Timbre::setCommonParamValue(cid, new)
      commonSetParam(sharedParams(), cid, new)   write the owner
      applyCommonSideEffects(cid, new)           arp clock/BPM/direction/latch, Fx1 re-apply
  → ScreenCoordinator            (defers the repaint to the main loop)
  → MidiDecoder                  (NRPN feedback to the host)
```

Callers must **not** write and propagate: that would run the side effects
twice. `setCommonParamValue()` takes a `CommonParamId` directly, so no flat
`Pfm3Preset` index is involved.

The flat index returned by `commonFlatIndex()` is PFM3-internal: it exists only
so PFM3 can serialise the shared block into its own preset layout. Nothing
outside `engine/pfm3/` uses it.

## The shared page

Every engine reaches the same page:

```
EngineEditor::getCommonPage()  →  COMMON_PAGE_ARP_FX
  →  ScreenEditor::activeEditor()  returns commonEditorInstance
  →  EditorCommon : EditorParamPage
```

`EditorCommon`'s slots are `commonParam(block, element, field)` with
`CONTEXT_COMMON` as the context, and `EditorParamPage` reads its values from
`TimbreSharedParams`, so the page behaves identically on PFM3, DX7, 909, FMini,
TB303, BYOS and PreenSamp.

`Timbre::engineParamChanged()` routes `CONTEXT_COMMON` to
`setCommonParamValue()` and returns; engine parameters go to
`engineImpl_->engineParamChanged()`. A DX7 timbre therefore applies Arp/Fx
changes without touching its own program.

## Preset storage

`TimbreSharedParams` is written into every engine's blob, so switching a timbre
from PFM3 to DX7 keeps its Arp/Fx settings:

| Engine | Where the shared block sits in its blob |
|---|---|
| PFM3 | inside the 1048-byte preset, rebuilt from `TimbreSharedParams` on save |
| DX7 | `out + 176`, after the 160-byte program |
| others | `SynthEngine::getStorageBlob(out, maxSize, shared)` |

See [dx7_engine.md](dx7_engine.md) and [preensamp.md](preensamp.md) for the two
other blob layouts.
