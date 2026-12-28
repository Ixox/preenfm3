# GCC 16 UB bug: config save crashed / hung

## Summary

After the CMake migration (commit `8e13ab9`), saving the config (and removing
the default sequence/mixer/MIDI-controller files) hung or crashed on the
device. The same source built with GCC 7.3.1 (the old STM32CubeIDE toolchain)
worked fine.

The cause was **undefined behaviour in `PreenFMFileType.cpp`**, not the SD
driver, DMA, FatFs or the new HAL. GCC 7.3.1 happened to tolerate it; GCC 16
exploits it.

Two functions were affected:

```c
// firmware/src/app/storage/PreenFMFileType.cpp

const char* PreenFMFileType::getFileName(FILE_ENUM file) {
    switch (file) {
    case DEFAULT_MIXER:
        return DEFAULT_MIXER_NAME;
    case DEFAULT_SEQUENCE:
        return DEFAULT_SEQUENCE_NAME;
    case PROPERTIES:
        return PROPERTIES_NAME;
    }   // <-- no default: falls off the end if file is not one of the cases
}

int PreenFMFileType::remove(FILE_ENUM file) {
    f_unlink(getFileName(file));
}       // <-- non-void function falls off the end, no return
```

Both are undefined behaviour:

- `getFileName()` is declared to return `const char*`. If `file` matches none
  of the cases, control reaches the closing brace. The caller then uses an
  indeterminate pointer as a FatFs path.
- `remove()` is declared `int` but never returns a value. Reaching the end of a
  non-void function is undefined behaviour in C.

## Why it showed up with GCC 16

GCC 16 diagnoses this at build time:

```
PreenFMFileType.cpp:70: warning: no return statement in function returning non-void [-Wreturn-type]
PreenFMFileType.cpp:48: warning: control reaches end of non-void function [-Wreturn-type]
```

It also acts on it:

- At `-O0`, GCC 16 emits a trap (`udf #255`) where the non-void function falls
  off the end, so the fault is immediate and deterministic.
- At `-O1`/`-Ofast`, GCC treats the fall-through as unreachable and optimises
  the callers accordingly. The resulting code is still invalid (the compiler is
  allowed to assume the UB never happens), which showed up as stack corruption
  and a wild FatFs `DIR.dir` pointer.

GCC 7.3.1 did not insert a trap and did not exploit the assumption, so the
garbage return value was simply ignored by the callers and everything appeared
to work.

## Debugger evidence

The failure looked different depending on optimisation, which is typical for UB:

- `-O0` (whole firmware):

  ```
  HardFault_Handler
  <signal handler called>
  PreenFMFileType::remove(FILE_ENUM)
  ```

  The faulting instruction was:

  ```
  805c4dc: bl  f_unlink
  805c4e0: udf #255        <-- compiler-inserted trap for falling off remove()
  ```

- `-O1` (whole firmware):

  ```
  HardFault_Handler
  <signal handler called>
  follow_path
  ```

  `follow_path` faulted on `ldrb r3, [r0]` with
  `dp->dir = 0x74754f2f` (`"/Out"`, stack residue). The unwinder also showed a
  return address pointing at a data symbol (`sdCard`), i.e. the stack had been
  corrupted by the miscompiled call.

- `-Ofast` (default `build/`):

  The SD read spun forever in `PFM3_SD_ReadBlocks` waiting for the DMA
  completion, because the miscompiled `remove()` path had corrupted the SPI/DMA
  state.

Per-file `-O0` experiments (SD/FatFs/HAL only) did not help: the bug is in the
caller (`remove()`/`getFileName()`), not in the SD code, and is not a single
file's optimisation level.

> Note: stack traces taken while the debugger still loaded `build/`'s ELF for a
> different build directory are meaningless. Always point the debugger at the
> ELF that matches the flashed binary.

## Fix

```c
const char* PreenFMFileType::getFileName(FILE_ENUM file) {
    switch (file) {
    case DEFAULT_MIXER:
        return DEFAULT_MIXER_NAME;
    case DEFAULT_SEQUENCE:
        return DEFAULT_SEQUENCE_NAME;
    case PROPERTIES:
        return PROPERTIES_NAME;
    default:
        return "";
    }
}

int PreenFMFileType::remove(FILE_ENUM file) {
    return f_unlink(getFileName(file));
}
```

With these two changes the GCC 16 `-Ofast` build saves the config, the
sequence, the mixer and the MIDI-controller state correctly, and the
`-Wreturn-type` warnings are gone.

## Prevention

`-Wall` already reports these, so watch the build log:

```sh
cmake --build build -j"$(nproc)" 2>&1 | grep -n "Wreturn-type"
```

Consider promoting it to an error for the firmware target:

```cmake
target_compile_options(preenfm3_firmware PRIVATE -Werror=return-type)
```

General rule: every non-void function must `return` on every path, and every
`switch` over an enum should either be exhaustive or have a `default`.
