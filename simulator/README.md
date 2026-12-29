# preenFM3 simulator

The preenFM3 in a window of your computer: the screen, the 13 buttons, the 6
encoders, the LEDs and the sound. It runs the real firmware code, with all the
engines. You do not need a preenFM3.

## Install

Linux only. The synth is built in 32 bits, like the device, so it needs 32-bit
libraries: those of [the tests](../tests/README.md#run-the-tests), SDL3 (3.4 or
later) and ALSA. On Arch:

```sh
sudo pacman -S lib32-gcc-libs lib32-glibc lib32-sdl3 lib32-alsa-lib
```

## Start

From the root of the repository, with `build/` already configured
([how to build](../doc/compilation.md)):

```sh
cmake --build build --target simulator
```

This builds the simulator and starts it. To start it again without building, or
with options:

```sh
build/host-simulator/simulator/preenfm3_simulator --sd ~/my_sd_card
```

## Use

| Action | How |
|---|---|
| Turn an encoder | Mouse wheel over it, or drag up and down |
| Press a button | Left click on it, or on its label at the bottom of the screen for the buttons 1 to 6. Keep it down for a long press |
| Button + encoder, or two buttons | Right click on the first button, on the panel or on the screen: it stays down (orange border) until the next right click |
| Press a button or play a note with the keyboard | See [Keyboard](#keyboard) |
| MIDI | Connect a keyboard or a DAW to the ALSA port `preenFM3 simulator`, for example with `aconnect` |

### Keyboard

The position of the keys counts, not their letter, so they are at the same place on
any keyboard. They follow the panel: the letters are the left block of buttons, the
numpad is the right one.

| Buttons | QWERTY | AZERTY |
|---|---|---|
| 1 2 3 | `A` `S` `D` | `Q` `S` `D` |
| 4 5 6 | `Z` `X` `C` | `W` `X` `C` |
| Menu, `<`, `>` | Numpad `4` `5` `6` | Same |
| Mixer, Edit, Seq | Numpad `1` `2` `3` | Same |
| Back | `Q`, or Backspace | `A`, or Backspace |

The digits above the letters, `1` to `6`, also press buttons 1 to 6.

F1 to F12 press the first 12 buttons, in the order of the table: useful without a
numpad. Keep a key down as you would keep the
button down. Keys pressed with Ctrl, Alt or Super do nothing here.

The keys on the right play the selected instrument, from C to C. Page Up and Page
Down change the octave.

```
QWERTY   black     T   Y       I   O   P
         white   F   G   H   J   K   L   ;   '

AZERTY   black     T   Y       I   O   P
         white   F   G   H   J   K   L   M   ù
```

You hear the sum of the three stereo
outputs.

### SD card

The simulator uses the folder `simulator/sdcard/`, created at the first start and
ignored by git, or the folder given with `--sd`. Copy the content of your SD card
there to find your banks and samples.

**Save really writes in this folder.** Use a copy, not your only card.

## Without window

`--headless` runs a list of actions, in order, with no window and no sound. This is
useful for scripts, or to look at one page:

```sh
build/host-simulator/simulator/preenfm3_simulator --headless \
    --press 11 --press 1 --turn 1:5 --wait 300 --screenshot algo.png
```

`--help` lists the actions. The numbers of the buttons and the way to each page are in
[navigation_page_tree.md](../doc/navigation_page_tree.md). Every run starts from the
boot page.

## How it works

The simulator compiles the firmware unchanged, including
[preenfm3.cpp](../firmware/src/app/preenfm3.cpp) (start, main loop, 1 ms timer, audio
interrupt) and the drawing code in
[TftDisplay.cpp](../preen_lib/src/display/TftDisplay.cpp). Only the chips are
replaced:

| File | Replaces |
|---|---|
| [sim_hardware.cpp](sim_hardware.cpp) | The DMA2D that draws in memory, the SPI link to the screen, the shift register of the buttons and encoders, the LEDs, the DAC and the DIN MIDI |
| [sim_fatfs.cpp](sim_fatfs.cpp) | FatFs, on a folder of the computer |
| [AlsaMidi.cpp](AlsaMidi.cpp) | The MIDI cable |
| [FrontPanel.cpp](FrontPanel.cpp) | The front panel: drawing and mouse |
| [main.cpp](main.cpp) | The window, the sound, the keyboard, the options |

The front panel is two pictures, twice the size of the window:
[panel.svg](panel.svg), and [panel_sprites.svg](panel_sprites.svg) for what changes: the
pressed buttons, the marks of the encoders, the LEDs. After a change in one of them, make
the PNG again. If something moves, change its place in [FrontPanel.cpp](FrontPanel.cpp)
too.

```sh
cd simulator
rsvg-convert -z 2 panel.svg -o panel.png
rsvg-convert -z 2 panel_sprites.svg -o panel_sprites.png
```

The rest (HAL, engines list, build of the synth) is shared with
[the tests](../tests/README.md).

The window shows only what the firmware sent to the screen, so an area that the
firmware forgets to refresh is wrong here too. Time follows the sound: one block of 32
samples, then the 1 ms timer and the main loop.

## Limits

- The CPU load is always 0%. A slow page or an overloaded synth does not show here.
- No USB audio, no USB console, no MIDI thru, no firmware update.
- The SD card has no access time.
- The push buttons of the encoders are not there.
- The "Back button" and "RGB leds" settings are turned on at each start.
