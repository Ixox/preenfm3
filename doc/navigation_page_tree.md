# Navigation page tree

Scope: **firmware UI** (editor mode). This is a navigation reference, not a
parameter reference: it lists pages, buttons, states and what each button does.
It covers **DX7** (first detailed pass), **PreenFM3** (PFM3), **909**, **PreenSamp**
and **PreenWave**.

Source of truth: `EditorDx7.cpp`, `EditorPfm3.cpp`, `EditorDrum909.cpp`,
`EditorCommon.cpp`, `ScreenEditor.cpp`, `EditorEngine.cpp`,
`EditorParamPage.cpp`, `scripts/ui_simulation.sh`.

---

## 1. Conventions

The front panel buttons can be simulated with the USB console command
`ui button <n>`
([scripts/ui_simulation.sh](../scripts/ui_simulation.sh)
sends it). The number is 1..12, and 19 for Back.

| Script # | Button | Internal ID |
|---------:|--------|------------:|
| 1 | Switch 1 | 0 |
| 2 | Switch 2 | 1 |
| 3 | Switch 3 | 2 |
| 4 | Switch 4 | 3 |
| 5 | Switch 5 | 4 |
| 6 | Switch 6 | 5 |
| 7 | Menu | 6 |
| 8 | Previous instrument | 7 |
| 9 | Next instrument | 8 |
| 10 | Mixer | 9 |
| 11 | Edit | 10 |
| 12 | Sequencer | 11 |
| 19 | Back (control board v2.1) | 18 |

Encoders are turned with `ui encoder <1-6> <ticks>`. Encoder push buttons
(`internal IDs 12..17`) are **not** exposed.

### Button kinds

| Kind | Meaning |
|------|---------|
| `menu` | Main page: opens a menu of page buttons. |
| `page` | Editor page: first press selects that page; pressing it again cycles its states. |
| `state` | The page button state is e.g. `1/2` or `2/3`. |
| `selector` | Selects/toggles an operator or matrix row. |
| `back` | Returns to the engine main page (`mainPage = -1`). |
| `mode` | Switches the global synth mode (Mixer / Sequencer / system Menu). |
| `action` | Immediate global action (previous/next timbre). |
| `inactive` | No effect on this page. |

Only `menu` and `page` load a page (a new set of bottom buttons and encoder
slots). `selector`, `action`, `mode` and `inactive` do not change the page;
they select a target or trigger an action.

### Page title

Every editor page has its title under the header, in white, with a mark and a line in the
colour of the engine. PreenSamp adds the name and the length of the sample on the right.
Each parameter is on a dark tile, except on the matrix page of PreenFM3. PreenWave draws its
own pages.

### Page button behaviour

On an editor page, pressing a page button:

1. If a **different** page is currently selected: selects that page. The state
   is not changed.
2. If the **same** page is already selected: cycles it to the next state
   (`state = (state + 1) % stateCount`).

`editPageSelected[mainPage]` remembers the selected page per main page for the
session, and each page's state is also remembered. So after navigating around,
"press once" may already cycle instead of just selecting. To reach a specific
state deterministically, press the page button until the state label is the one
you want, or return to the main page and check the current label.

### Global buttons (on every engine page)

| # | Button | Behaviour |
|--:|--------|-----------|
| 7 | Menu | opens the system MENU (not the engine menu); the engine `mainPage` is reset to -1 by the editor. |
| 8 | Previous instrument | previous timbre (long press is engine-specific). |
| 9 | Next instrument | next timbre (long press is engine-specific). |
| 10 | Mixer | switches to Mixer mode. |
| 11 | Edit | back to the engine main page (`mainPage = -1`), or to `Sound` from the Arp/Fx page of PreenSamp, and stays in Editor mode. |
| 12 | Sequencer | switches to Sequencer mode. |

---

## 2. Shared pages

### 2.1 Arp/Fx

Reached from **DX7** main page button 3, **PreenFM3** main page button 5 and
**909** main page button 4. In **PreenSamp** it is button 5 of the `Sound` page,
and leaving it returns there. **PreenWave** has its own pages for the same
settings, without `Fx1`: see [PreenWave](#7-preenwave).

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 3 | selects `Arp`; next presses cycle Arp1 -> Arp2 -> Arp Feel |
| 2 | Switch 2 | `page` | 1 | selects `Fx1` (Voice FX) |
| 3 | Switch 3 | `page` | 1 | selects `Fx2` (Paraphonic FX) |
| 4..6 | Switch 4..6 | `inactive` | — | — |
| 7 | Menu | `mode` | — | system MENU |
| 11 | Edit | `back` | — | back to main page |

Page/state labels and slot layout:

- `Arp` state 1/3 `"Arpeggiator"` (Arp1):
  `Arp1 f0, f1, f2, f3, Arp2 f1, Arp2 f2`.
- `Arp` state 2/3 `"Arpeggiator"` (Arp2):
  `Arp2 f0 (Ptrn), Arp2 f3 (Latc), Custom ArpPattern 0..3`.
- `Arp` state 3/3 `"Arp Feel"`:
  `Custom ArpAdvanced 0..2, empty, empty, empty`.
- `Fx1` state 1/1 `"Voice FX"`:
  `Effect1 f0..f3, empty, empty`.
- `Fx2` state 1/1 `"Paraphonic FX"`:
  `Effect2 f0..f3, empty, empty`.

The common editor has its own `editPageSelected`/state memory.

### 2.2 System menu

**Menu** (button 7) reopens the last list page that was on screen, from any mode:
the top level, `Mixer`, `Preset`, `Seq`, `Files` or one of their sub-lists. It
opens at the top after power-on and after `Config`. Back (`Menu`) goes up one
level.

Every list page shows its path under the `MENU` header and one line per
button, numbered 1..5. Button 6 repeats the last choice.

| Page | 1 | 2 | 3 | 4 | 5 |
|------|---|---|---|---|---|
| Top | Mixer | Preset | Seq | Files | Config |
| Mixer | Load | Save | Boot | | |
| Preset | Load | Save | DX7 | Random | New |
| Preset > Random | Preset | Name | | | |
| Seq | Load | Save | Boot | New | |
| Mixer > Boot, Seq > Boot | Reload | Save | Clear | | |
| Files | Create | Rename | | | |
| Files > Create, Files > Rename | Mixer | Preset | Seq | | |

Load and save pages: encoder 1 picks the file, encoder 4 the slot, button 1
confirms. On save pages the slot name is orange: it will be replaced.

Name pages (the last page of a save, `Files > Create`, `Files > Rename`): a keyboard on
the screen. Encoder 2 goes to the key on the left or right, encoder 3 changes the row: the
key is written at the cursor at once. Encoder 1 moves in the name without any change, and
the keyboard goes to the letter found there. On a space it stays on the last key.

| # | Button | Action |
|--:|--------|--------|
| 1 | Save | Saves. Does nothing while the name is empty |
| 2 | ABC/abc | Capitals, small letters, symbols. The letter at the cursor changes too |
| 3 | Clear | Replaces the character at the cursor by a space. **Long press**: empties the name |
| 4 | Delete | Removes the character at the cursor. After the end of the name, the one before |
| 5 | Insert | Adds a space at the cursor; the last character is lost when the name is full |
| 6 | Type | Writes the key and goes to the next character, for the same letter twice |

Back leaves without saving. See `NameEditor` in
[NameEditor.cpp](../firmware/src/app/ui/NameEditor.cpp).

Instrument -/+ only work in the menu on `Preset` and its sub-pages, which show
the instrument and preset name. On `Load`, `DX7` and `Random > Preset`, the
instrument left gets its previous sound back; `Random > Preset` returns to `Random`
if the engine of the new instrument has no random sounds.

`Random > Preset` changes the sound, for PFM3, PreenWave, DX7, 909 and 303. Encoders 1,
2, 4 and 5 set the four fields of the engine, encoder 6 the effects; `--` keeps this part
of the sound. Button 2 (`Shuffle`) makes a new sound, button 1 (`Apply`) keeps it.

`Random > Name` suggests a name, for every engine: button 2 (`Shuffle`) gives another
one, encoder 1 goes back and forward, button 1 (`Apply`) gives it to the preset and
returns to `Preset`. `Save` then proposes this name, also over a used slot.

### 2.3 Config

Reached from the top level with button 5.

| # | Button | Kind | Result |
|--:|--------|------|--------|
| 1 | Switch 1 | `selector` | MIDI settings |
| 2 | Switch 2 | `selector` | Audio settings |
| 3 | Switch 3 | `selector` | Control settings |
| 4 | Switch 4 | `selector` | Other settings |
| 5 | Switch 5 | `action` | Exit: back to the top level |
| 6 | Switch 6 | `action` | Save the settings to SD and leave the menu |
| 7 | Menu | `mode` | back |

Encoder 1 moves through all the settings; the group on screen follows. Encoder 2
or 4 changes the selected value, shown in blue.

| Group | Settings |
|-------|----------|
| MIDI | Usb Midi, Midi in, Midi out, Program Change |
| Audio | Usb Audio, Usb route, Reverb params |
| Control | Encoder Driver, Encoder Push, Back button, Rgb leds |
| Other | TFT backlight, Cpu Usage, Test Note, Test Velocity, Firmware (read only) |

`Back button` (No by default) enables the Back button of control board v2.1. Back
then goes back one level in a menu and to the main page in an editor, and Menu
always jumps to the top level. `Rgb leds` (No by default) drives the 6 RGB LEDs of
that board instead of a simple LED.
USB Midi and USB Audio values are not applied live; they take effect on the next
boot.

---

### 2.4 Mixer

Six buttons: `Mix`, `Inst`, `Strip` / `Midi`, `Scala`, `Global`. The Mixer opens
on `Mix`.

`Strip` lists the six instruments (number, name, engine, value). The row of
the selected instrument is opened in place: it has no value, but the settings it
edits, one per encoder, and a wide meter. Pressing `Strip` again switches between
its two states:

| State | Encoder 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| Mix settings | Volume dB | Pan | - | Comp | Threshold | Output |
| MIDI | Midi ch | - | - | First | Last | Shift |

The value column shows the last setting changed in the current state
(`Volume dB` and `Midi ch` after power-on): its name is yellow in the cells and
written in the header.

Select the instrument with the encoder buttons or instrument +/-. `Menu` +
encoder 1 changes the volume of every instrument on the same output.

`Inst`, `Mix`, `Midi` and `Scala` show the setting's name under the header and
one row per instrument: name, meter and value. Encoder *n* edits instrument *n*
(the `Global` rows work the same way). Pressing
the button again cycles:

| Button | States |
|---|---|
| `Inst` | Engine, Max voices, Color |
| `Mix` | Volume, Pan, Compressor, Threshold, Jack output |
| `Midi` | Channel, First note, Last note, Note shift |
| `Scala` | Enable, Mapping, Scale |
| `Global` | Options, User CC, Reverb pages |

Each value is in a blue box, the colour of what an encoder changes. A small picture
under it shows where it is in its range, in the colour of the instrument (green on
`Global`): a bar, a bar from the centre, one block per choice, the six jacks, the
note range with a white mark on the edited limit, a switch or the colour itself.
Engine, Mapping and Scale have none, nor has `Strip`. A value that is off or not used
is grey. See `drawEditRowValue()` in
[ScreenMixer.cpp](../firmware/src/app/ui/ScreenMixer.cpp).

Changing the engine of an instrument (`Inst` > Engine) shows the logo of the new
engine for about one second, on the three rows just below the instrument (1 to 3)
or just above it (4 to 6). Turning again shows the next logo, a button of the page
removes it. See [showEngineLogo()](../firmware/src/app/ui/ScreenMixer.cpp#L867).

A new engine starts with a `New ...` name and default arpeggiator, effects and
reverb send. The ones of the original engine are remembered and come back with it.
Only one instrument is remembered: changing the engine of another one, or loading
a mixer, forgets it. A preset loaded on the new engine becomes the original. See
[changeEngine()](../firmware/src/app/synth/Timbre.cpp#L437).

## 3. DX7

### 3.1 Main page (`mainPage = -1`)

| # | Button | Kind | Result | Page opened |
|--:|--------|------|--------|-------------|
| 1 | Switch 1 | `menu` | opens Global | `mainPage = 0` |
| 2 | Switch 2 | `menu` | opens Oper | `mainPage = 1` |
| 3 | Switch 3 | `menu` | opens shared Arp/Fx | `mainPage = 2` |
| 4 | Switch 4 | `inactive` | — | — |
| 5 | Switch 5 | `inactive` | — | — |
| 6 | Switch 6 | `inactive` | — | — |
| 7 | Menu | `mode` | system MENU | — |
| 8 | Prev instrument | `action` | previous timbre | — |
| 9 | Next instrument | `action` | next timbre | — |
| 10 | Mixer | `mode` | Mixer mode | — |
| 11 | Edit | `inactive` | no visible change | — |
| 12 | Sequencer | `mode` | Sequencer mode | — |

`mainPage` starts at `-1` after boot. Main page buttons 4..6 have no menu.

### 3.2 Global menu (`mainPage = 0`)

Menu name: `Global`, 3 page buttons.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 1 | selects `Engine` |
| 2 | Switch 2 | `page` | 2 | selects `LFO`; next press cycles Modulation <-> LFO |
| 3 | Switch 3 | `page` | 2 | selects `Pitch`; next press cycles Pitch Rate <-> Pitch Level |
| 4..6 | Switch 4..6 | `inactive` | — | — |
| 7 | Menu | `mode` | — | system MENU |
| 11 | Edit | `back` | — | back to Main page |

Page states and encoder slots:

| Page button | State | Encoder slots |
|-------------|-------|---------------|
| Engine | 1/1 `Engine` | `Algo`, `Fdbk`, `OSync`, empty, empty, empty |
| LFO | 1/2 `Modulation` | `Amp`, `Pitch`, empty, empty, empty, empty |
| LFO | 2/2 `LFO` | `Speed`, `Delay`, `Wave`, `K Sync`, `PitchM`, empty |
| Pitch | 1/2 `Pitch Rate` | `Rate 1`..`Rate 4`, empty, empty |
| Pitch | 2/2 `Pitch Level` | `Lvl 1`..`Lvl 4`, empty, empty |

### 3.3 Oper menu (`mainPage = 1`)

Menu name: `Oper`, 3 page buttons + 3 operator selectors.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 2 | selects `Level`; next press cycles Amp <-> Scaling |
| 2 | Switch 2 | `page` | 1 | selects `Osc` (Frequency) |
| 3 | Switch 3 | `page` | 2 | selects `Env`; next press cycles Rate <-> Level |
| 4 | Switch 4 | `selector` | — | operator pair 1/2: select/toggle Op 1 or Op 2 |
| 5 | Switch 5 | `selector` | — | operator pair 3/4: select/toggle Op 3 or Op 4 |
| 6 | Switch 6 | `selector` | — | operator pair 5/6: select/toggle Op 5 or Op 6 |
| 7 | Menu | `mode` | — | system MENU |
| 8 | Prev instrument | `action` | — | previous timbre; **long press** = Copy Op |
| 9 | Next instrument | `action` | — | next timbre; **long press** = Paste Op |
| 11 | Edit | `back` | — | back to Main page |

All encoder slots edit the **currently selected operator** (`Op 1..6`, shown in
the page header). Operator selection is shared by Level/Osc/Env.

| Page button | State | Encoder slots |
|-------------|-------|---------------|
| Level | 1/2 `Amp` | `Op On`, `Out Lvl`, `K Velo`, `A Mod`, empty, empty |
| Level | 2/2 `Scaling` | `Break`, `Lvl Dp`, `Rt Dep`, `Lv Curv`, `Rt Curv`, `Rt Sc` |
| Osc | 1/1 `Frequency` | `Mode`, `Coarse`, `Fine`, `Detune`, empty, empty |
| Env | 1/2 `Rate` | `Rate 1`..`Rate 4`, empty, empty |
| Env | 2/2 `Level` | `Lvl 1`..`Lvl 4`, empty, empty |

Operator selector:

| Button | Pair | Behaviour |
|-------:|------|-----------|
| 4 | Op 1 / Op 2 | if current op is 1 or 2, toggles 1 <-> 2; otherwise selects Op 1 |
| 5 | Op 3 / Op 4 | if current op is 3 or 4, toggles 3 <-> 4; otherwise selects Op 3 |
| 6 | Op 5 / Op 6 | if current op is 5 or 6, toggles 5 <-> 6; otherwise selects Op 5 |

### 3.4 Arp/Fx (`mainPage = 2`)

See §2.1 Shared pages → Arp/Fx.

---

## 4. PreenFM3

### 4.1 Main page (`mainPage = -1`)

| # | Button | Kind | Result | Page opened |
|--:|--------|------|--------|-------------|
| 1 | Switch 1 | `menu` | opens FM | `mainPage = 0` |
| 2 | Switch 2 | `menu` | opens Oper | `mainPage = 1` |
| 3 | Switch 3 | `menu` | opens Matrix | `mainPage = 2` |
| 4 | Switch 4 | `menu` | opens Modul | `mainPage = 3` |
| 5 | Switch 5 | `menu` | opens shared Arp/Fx | `mainPage = 4` |
| 6 | Switch 6 | `menu` | opens Perf | `mainPage = 5` |
| 7 | Menu | `mode` | system MENU | — |
| 8 | Prev instrument | `action` | previous timbre | — |
| 9 | Next instrument | `action` | next timbre | — |
| 10 | Mixer | `mode` | Mixer mode | — |
| 11 | Edit | `inactive` | no visible change | — |
| 12 | Sequencer | `mode` | Sequencer mode | — |

All six main page buttons are used by PFM3.

### 4.2 FM (`mainPage = 0`)

Menu name: `FM`, 3 page buttons.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 2 | selects `Engine`; next press cycles Engine <-> Mono |
| 2 | Switch 2 | `page` | 2 | selects `MI`; next press cycles Modulation Index <-> Velocity |
| 3 | Switch 3 | `page` | 2 | selects `Mix`; next press cycles Op Mixer 1..3 <-> 4..6 |
| 4..6 | Switch 4..6 | `inactive` | — | — |
| 7 | Menu | `mode` | — | system MENU |
| 11 | Edit | `back` | — | back to Main page |

| Page button | State | Encoder slots |
|-------------|-------|---------------|
| Engine | 1/2 `Engine` | `Algo`, empty, empty, `Velo`, `Mode`, empty |
| Engine | 2/2 `Mono` | `Glide`, `Speed`, empty, `Spread`, `Detune`, empty |
| MI | 1/2 `Modulation Index` | Mod index for operators 1..6 |
| MI | 2/2 `Velocity` | Mod velocity for operators 1..6 |
| Mix | 1/2 `Op Mixer` | OscMix 1..3 field 0, then 1..3 field 1 |
| Mix | 2/2 `Op Mixer` | OscMix 4..6 field 0, then 4..6 field 1 |

### 4.3 Oper (`mainPage = 1`)

Menu name: `Oper`, 6 buttons: 3 page buttons + 3 operator selectors.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 1 | selects `Osc` (Oscillator) |
| 2 | Switch 2 | `page` | 2 | selects `Env`; next press cycles Env Time <-> Env Curve |
| 3 | Switch 3 | `page` | 1 | selects `Level` (Env Level) |
| 4 | Switch 4 | `selector` | 2 | operator pair 1/2: select/toggle Op 1 or Op 2 |
| 5 | Switch 5 | `selector` | 2 | operator pair 3/4: select/toggle Op 3 or Op 4 |
| 6 | Switch 6 | `selector` | 2 | operator pair 5/6: select/toggle Op 5 or Op 6 |
| 7 | Menu | `mode` | — | system MENU |
| 8 | Prev instrument | `action` | — | previous timbre; **long press** = Copy Osc/Env |
| 9 | Next instrument | `action` | — | next timbre; **long press** = Paste Osc/Env |
| 11 | Edit | `back` | — | back to Main page |

The header shows `Op N`. The encoder pages are patched to the selected operator.
The operator pair buttons are only selectable up to the number of operators in
the current algorithm (`selectOperator(button, algoInfo[algo].osc - 1)`).

| Page button | State | Encoder slots |
|-------------|-------|---------------|
| Osc | 1/1 `Oscillator` | Osc f0..f3, empty, empty |
| Env | 1/2 `Env Time` | EnvTime f0, f1, f2, empty, empty, f3 |
| Env | 2/2 `Env Curve` | EnvCurve f0, f1, f2, empty, empty, f3 |
| Level | 1/1 `Env Level` | EnvLevel f0, f1, f2, empty, empty, f3 |

Operator selector: same pair/toggle logic as DX7, but the maximum operator
depends on the algorithm.

### 4.4 Matrix (`mainPage = 2`)

Menu name: `Matrix`, 6 selector buttons. Each button selects a row pair; its
state selects the row inside the pair.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `selector` | 2 | rows 1-2: select/toggle row 1 or 2 |
| 2 | Switch 2 | `selector` | 2 | rows 3-4 |
| 3 | Switch 3 | `selector` | 2 | rows 5-6 |
| 4 | Switch 4 | `selector` | 2 | rows 7-8 |
| 5 | Switch 5 | `selector` | 2 | rows 9-10 |
| 6 | Switch 6 | `selector` | 2 | rows 11-12 |
| 7 | Menu | `mode` | — | system MENU |
| 8 | Prev instrument | `action` | — | previous timbre; **long press** = Copy Mtx |
| 9 | Next instrument | `action` | — | next timbre; **long press** = Paste Mtx |
| 11 | Edit | `back` | — | back to Main page |

Header: `Matrix N`. Encoder slots: `Matrix f0, f1, f2, empty, empty, f3` for the
selected row.

Behaviour details:
- Pressing a button for another pair selects that pair (state unchanged).
- Pressing the already-selected pair cycles the row inside the pair.
- The row selection is shared by the matrix page and is shown in the header.

### 4.5 Modul (`mainPage = 3`)

Menu name: `Modul`, 4 page buttons.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 3 | selects `Lfos`; next presses cycle LFO 1 -> 2 -> 3 |
| 2 | Switch 2 | `page` | 2 | selects `Envs`; next press cycles Free Env 1 <-> 2 |
| 3 | Switch 3 | `page` | 2 | selects `Steps`; next press cycles Step Seq 1 <-> 2 |
| 4 | Switch 4 | `page` | 2 | selects `Midi`; next press cycles Midi Curve 1 <-> 2 |
| 5..6 | Switch 5..6 | `inactive` | — | — |
| 7 | Menu | `mode` | — | system MENU |
| 8 | Prev instrument | `action` | — | previous timbre; **long press** = Copy LFO |
| 9 | Next instrument | `action` | — | next timbre; **long press** = Paste LFO |
| 11 | Edit | `back` | — | back to Main page |

Header labels: `LFO N`, `Free Env N`, `Step Sequencer N`, `Midi note N`.

| Page button | State | Encoder slots |
|-------------|-------|---------------|
| Lfos | 1/3, 2/3, 3/3 | `LfoOsc f0`, `Sync` (action), `LfoOsc f1`, `f3`, `f2`, `LfoPhase f0` |
| Envs | 1/2, 2/2 | `LfoEnv1 f0..f3`, empty, empty |
| Steps | 1/2, 2/2 | `Sync` (action), `LfoSeq f0`, `f1`, `Custom 0`, `Custom 1`, empty |
| Midi | 1/2, 2/2 | `MidiCurve f0`, `f1`, `f2`, empty, empty, empty |

### 4.6 Arp/Fx (`mainPage = 4`)

See §2.1 Shared pages → Arp/Fx.

### 4.7 Perf (`mainPage = 5`)

Menu name: `Perf`, 1 page button.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 1 | selects `Perf` (Performance) |
| 2..6 | Switch 2..6 | `inactive` | — | — |
| 7 | Menu | `mode` | — | system MENU |
| 11 | Edit | `back` | — | back to Main page |

Header/state: `Performance`. Encoder slots:
`Performance f0..f3, Effect1 f1, Effect1 f2` (the last two are common-context 1).

---

## 5. 909

### 5.1 Main page (`mainPage = -1`)

| # | Button | Kind | Result | Page opened |
|--:|--------|------|--------|-------------|
| 1 | Switch 1 | `menu` | opens Parts | `mainPage = 0` |
| 2 | Switch 2 | `menu` | opens Mix | `mainPage = 1` |
| 3 | Switch 3 | `menu` | opens Kit | `mainPage = 2` |
| 4 | Switch 4 | `menu` | opens shared Arp/Fx | `mainPage = 3` |
| 5..6 | Switch 5..6 | `inactive` | — | — |
| 7 | Menu | `mode` | system MENU | — |
| 8 | Prev instrument | `action` | previous timbre | — |
| 9 | Next instrument | `action` | next timbre | — |
| 10 | Mixer | `mode` | Mixer mode | — |
| 11 | Edit | `inactive` | no visible change | — |
| 12 | Sequencer | `mode` | Sequencer mode | — |

`getCommonPage()` maps page 3 (button 4) to `COMMON_PAGE_ARP_FX`.

### 5.2 Parts (`mainPage = 0`)

Menu name: `Parts`, 6 page buttons.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 2 | `BD`: sound <-> drive |
| 2 | Switch 2 | `page` | 2 | `Snare`: sound <-> drive |
| 3 | Switch 3 | `page` | 3 | `Tom`: Low Tom, Mid Tom, High Tom |
| 4 | Switch 4 | `page` | 2 | `Perc`: Rimshot, Clap |
| 5 | Switch 5 | `page` | 2 | `Hat`: Closed Hat, Open Hat |
| 6 | Switch 6 | `page` | 2 | `Cymbal`: Crash, Ride or Cowbell |
| 7 | Menu | `mode` | — | system MENU |
| 11 | Edit | `back` | — | back to Main page |

Encoder 1 is always `Model`: `909` or `808`. It decides the other parameters and
the page label (`Bass Drum 909`, `Bass Drum 808`). Each model keeps its own values.
The toms, the rimshot and the clap have a third model, `Conga`, `Claves` and
`Maracas`, which shares the values of the 808.

| Button | State | Encoders 1..6 with the 909 | with the 808 |
|--------|-------|----------------------------|--------------|
| BD | 1 | Model, Tune, Decay, Attack, P.Dpth, Pitch | Model, Tune, Decay, Tone |
| BD | 2 | Model, Drive, Dist | the same |
| Snare | 1 | Model, Tune, Body (decay of the drum), NzDec (decay of the noise), Snappy | Model, Tune, Tone, Snappy |
| Snare | 2 | Model, Drive, Dist | the same |
| Tom | Low, Mid, High | Model, Tune, Decay, Attack, Drive, Dist | Model, Tune, Decay, Noise, Drive, Dist (no Noise for the congas) |
| Perc | Rimshot / Claves | Model, Tune, Drive, Dist | Model, Tune, Decay, Drive, Dist |
| Perc | Clap / Maracas | Model, Tune, Tail, Drive, Dist | Model, Tune, Decay, Drive, Dist |
| Hat | Closed, Open | Model, Tune, Decay, Drive, Dist | Model, Tune, Decay, Tone, Drive, Dist |
| Cymbal | Crash / Cymbal | Model, Tune, Decay, Drive, Dist | Model, Tune, Decay, Tone, Drive, Dist |
| Cymbal | Ride / Cowbell | Model, Tune, Decay, Drive, Dist | the same |

Level and pan are on the Mix pages.

### 5.3 Arp/Fx (`mainPage = 3`)

See §2.1 Shared pages → Arp/Fx. The page is the same as for DX7 and PreenFM3;
the arpeggiator and FX apply to the 909 timbre.

### 5.4 Kit (`mainPage = 2`)

Menu name: `Kit`, 1 page button.

| # | Button | Kind | States | Result |
|--:|--------|------|-------:|--------|
| 1 | Switch 1 | `page` | 1 | `Kit` (Kit properties) |
| 2..6 | Switch 2..6 | `inactive` | — | — |
| 7 | Menu | `mode` | — | system MENU |
| 11 | Edit | `back` | — | back to Main page |

State `Kit properties`: `Accent`, `Veloc`, empty ×4.

### 5.5 Mix (`mainPage = 1`)

Menu name: `Mix`, 6 page buttons. One drum per row: level, pan, reverb send.

| # | Button | State | Encoders 1..3 | Encoders 4..6 |
|--:|--------|-------|---------------|---------------|
| 1 | Switch 1 | `Bass Drum Mix` | Level, Pan, Rev | — |
| 2 | Switch 2 | `Snare Mix` | Level, Pan, Rev | — |
| 3 | Switch 3 | `Tom Mix 1/2` | LoLvl, LoPan, LoRev | MidLvl, MidPan, MdRev |
| 3 | Switch 3 again | `Tom Mix 2/2` | HiLvl, HiPan, HiRev | — |
| 4 | Switch 4 | `Perc Mix` | RsLvl, RsPan, RsRev | CpLvl, CpPan, CpRev |
| 5 | Switch 5 | `Hat Mix` | ChLvl, ChPan, ChRev | OhLvl, OhPan, OhRev |
| 6 | Switch 6 | `Cymbal Mix` | CrLvl, CrPan, CrRev | RdLvl, RdPan, RdRev (`Cb...` for the cowbell) |

The reverb of the whole kit is in the shared Arp/Fx, `Rev`. It adds to these sends.

---

## 6. PreenSamp (sampler)

Source: [EditorPreenSamp.cpp](../firmware/src/app/engine/preensamp/EditorPreenSamp.cpp).
The PreenSamp engine has two main-menu pages, `Sound` (sample playback) and `Record`
(USB recording and naming). The shared Arp/Fx page is opened from `Sound`.

### 6.1 Main page (`mainPage = -1`)

| # | Button | Kind | Result |
|--:|--------|------|--------|
| 1 | Switch 1 | `menu` | `Sound` |
| 2 | Switch 2 | `menu` | `Record` |
| 3..5 | Switch 3..5 | `inactive` | — |
| 6 | Switch 6 | `action` | `Info` |
| 7 | Menu | `mode` | system MENU |
| 11 | Edit | `back` | back to Main page |

### 6.2 Sound (`mainPage = 0`)

Menu name `Sound`, 5 buttons.

| # | Button | Kind | Result |
|--:|--------|------|--------|
| 1 | Switch 1 | `page` | `Sample` |
| 2 | Switch 2 | `page` | `Trim`: start, end, zoom, press again for `Loop`: loop start, end, loop, crossfade, zoom |
| 3 | Switch 3 | `page` | `Env`: volume of the note |
| 4 | Switch 4 | `page` | `Mod`: `Env2`, press again for `Lfo` |
| 5 | Switch 5 | `menu` | shared Arp/Fx (`mainPage = 6`). `Edit` or `Back` returns to `Sound` |
| 6 | Switch 6 | `action` | on `Sample`: `Find`, sets Root and Fine from the sound, press again for one octave higher. On `Env`: `Norm`, sets Gain from the loudest point, press again for 0 dB. On `Trim`: `Fit`, fits the view to start..end, press again for loop start..end. On `Loop`: `Snap`, moves LoopSt to the best place, press again to put it back |

Encoder slots:

| Page | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| `Sample` | Sample | - | Root | Voices | Stereo | Fine |
| `Trim` | Start | End | - | - | - | Zoom |
| `Loop` | LoopSt | End | Loop | Xfade | - | Zoom |
| `Env` | Attack | Release | Gain | Velo | - | - |
| `Mod`, `Env2` | Attack | Decay | Sust | Release | Fx1 | Amt |
| `Mod`, `Lfo` | Shape | Speed | Sync | Restart | Fx1 | Amt |

See [preensamp.md](preensamp.md) for what they do.

### 6.3 Record (`mainPage = 1`)

Menu name `Record`, 2 page buttons. It always opens on **Record**, never on `Name`.

| # | Button | Kind | Result |
|--:|--------|------|--------|
| 1 | Switch 1 | `page` | `Record`: the recorder (entry page) |
| 2 | Switch 2 | `page` | `Name`: rename the take (only meaningful after one) |
| 3..6 | Switch 3..6 | `inactive` | — |
| 7 | Menu | `back` | stop recording, exit sampler mode |
| 11 | Edit | `back` | stop recording, exit sampler mode |

**Record page.** Playback is muted while the page is open; nothing is captured
until the record action is pressed.

| # | Button | Action |
|--:|--------|--------|
| 1 | Switch 1 | red disc: start a take; press again to stop it. A kept take opens `Name` |
| 2 | Switch 2 | `Cancel`, only visible while a take runs: stop **and delete** the file |
| 3..6 | Switch 3..6 | inactive |

Encoder 1 is `Source`: `USB`, `Inst 1` to `Inst 6`, except the instruments that
use PreenSamp, or `Mix` (all the other instruments, with their pan and the reverb). Encoder 2 is `Bars`: `Off`, `1`, `2`, `4` or `8` bars of the
sequencer, which the disc starts if it is stopped. Encoder 3 is `Chan`: `Mono` or `Ster`. Both are fixed
during a take. The name of the take, or of the next one, is on the right of the page title. The meter and
the waveform show the source, before and during a take.

One status line at the bottom of the box of the waveform: `WAIT USB` / `WAITING` / `WAIT BAR` / `REC m:ss` / `SD ERR`
in green (`Press Record` when idle), then `DROP n` in red when frames were lost
during the current take. Only switches 1 and 2 do anything here; the
`Name` sub-page is reachable **only** through a kept take, never from this row.

**Name page.** The keyboard of the menus (see 2.2), with capitals, digits, space,
`-` and `_` only. It is at the place of the waveform and the level meter. An SD error
or dropped samples are written above the buttons. Button 2 is different:

| # | Button | Action |
|--:|--------|--------|
| 1 | Switch 1 | **Save**: rename the take and open `Sound > Sample` |
| 2 | Switch 2 | **Cancel**: delete the take and return to the Record page |
| 3-6 | Switch 3 to 6 | **Clear**, **Delete**, **Insert**, **Type** |

The page opens with the name of the take already filled in.

**Capture.** The take is written to `0:/samples/RECnnnnn.WAV` (32 kHz, 16-bit,
mono or stereo), with the number after the highest one on the card. It starts at the first
sound, or on a bar with `Bars`; it then ends by itself and opens `Name`. Stopping with the disc keeps it, loads it into
the timbre and opens `Name` with that number pre-filled. `Cancel` on the Record
page deletes it and stays there. Leaving the page during a take finishes and
keeps it.

---

## 7. PreenWave

Source: [EditorPreenWave.cpp](../firmware/src/app/engine/preenwave/EditorPreenWave.cpp).
The first five buttons are tabs, on two rows. Button 6 changes
the row and stays on the same page: it shows two squares, the full one is the row shown. The dots under a tab are its views:
press the button again for the next view.

| # | Button | Kind | Views | `mainPage` |
|--:|--------|------|-------|-----------|
| 1 | Switch 1 | `page` | `OSC A`: waveform, tuning and unison | 0 |
| 2 | Switch 2 | `page` | `OSC B`: the same ones | 1 |
| 3 | Switch 3 | `page` | `FILTER` | 2 |
| 4 | Switch 4 | `page` | `ENV`: envelopes 1 to 3 | 3 |
| 5 | Switch 5 | `page` | `LFO`: LFOs 1 to 3 | 4 |
| 6 | Switch 6 | `action` | `■ □`: second row | — |
| 6, 1 | Switch 1 | `page` | `MIX`: levels | 9 |
| 6, 2 | Switch 2 | `page` | `VOICE`: mono and glide | 8 |
| 6, 3 | Switch 3 | `page` | `MATRIX` | 5 |
| 6, 4 | Switch 4 | `page` | `FX`: effect and reverb send | 7 |
| 6, 5 | Switch 5 | `page` | `ARP`: play, pattern, feel | 6 |
| 6, 6 | Switch 6 | `action` | `□ ■`: first row | — |
| 7 | Menu | `mode` | system MENU | — |
| 11, 19 | Edit, Back | `back` | home page, first row | -1 |

Encoder slots:

| Page | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| Home | Macro 1 | Macro 2 | Macro 3 | Macro 4 | Macro 5 | Macro 6 |
| `OSC`, view 1 | Table | Pos | Level | Warp | Amount | Pan |
| `OSC`, view 2 | Unison | Detune | Width | Octave | Semi | Fine |
| `FILTER` | Type | Cutoff | Reso | Drive | Key trk | Mix |
| `ENV` | Attack | Decay | Sustain | Release | Curve | Velocity |
| `LFO` | Shape | Rate | Mode | Point | Level | Curve |
| `MATRIX` | Slot | Source | Target | Amount | Smooth | Clear |
| `ARP`, view 1 | Clock | BPM | Direction | Octave | Division | Duration |
| `ARP`, view 2 | Pattern | Latch | Cursor | Step | Mode | Length, or Euclid |
| `ARP`, view 3 | Swing | Groove | Humanize | — | — | — |
| `FX` | Type | Parameter 1 | Parameter 2 | Mix | Reverb | — |
| `VOICE` | Mode | Glide | Glide on | — | — | — |
| `MIX` | Level A | Level B | Sub | Noise | Sub wave | Volume |

On `ARP`, view 2, `Step` and `Mode` only change the user patterns. A long press on
Previous instrument copies the pattern, on Next instrument pastes it.

**Held button.** On the first row, hold `ENV` or `LFO` and turn an encoder of the current page: the
envelope or the LFO last shown is connected to this parameter, and the encoder
changes the amount. A connection left at 0 is removed when the button is released.
Hold `ENV` or `LFO` alone to see its connections.

While it is held, button 6 shows a wave and two squares, and changes what the other
buttons do. Each hold starts with the first state.

| State | Switch 1 | Switch 2 | Switch 3 | Switch 4 or 5, the one not held |
|---|---|---|---|---|
| `■ □` | `ENV` or `LFO` 1 | 2 | 3 | — |
| `□ ■` | `OSC A` | `OSC B` | `FILTER` | `MIX` |

The number and the page are kept after the release. As without a held button, pressing
the current page again shows its next view.

See [preenwave_engine.md](preenwave_engine.md) for what the parameters do.

---

## 8. Quick navigation recipes

Assumes a fresh boot (`mainPage = -1`, all page states `0`, operator = Op 1).
If you have already visited a page, add presses on that page button until the
desired state label appears.

### DX7

| Target | Buttons (script numbers) |
|--------|--------------------------|
| Global / Engine | `1`, `1` |
| Global / LFO (Modulation) | `1`, `2` |
| Global / LFO (LFO) | `1`, `2`, `2` |
| Global / Pitch (Pitch Rate) | `1`, `3` |
| Global / Pitch (Pitch Level) | `1`, `3`, `3` |
| Oper / Level (Amp) | `2`, `1` |
| Oper / Level (Scaling) | `2`, `1`, `1` |
| Oper / Osc (Frequency) | `2`, `2` |
| Oper / Env (Rate) | `2`, `3` |
| Oper / Env (Level) | `2`, `3`, `3` |
| Operator pair 1/2, 3/4, 5/6 | on Oper: `4`, `5`, `6` |
| Arp/Fx / Arp1 | `3`, `1` |
| Arp/Fx / Arp2 | `3`, `1`, `1` |
| Arp/Fx / Arp Feel | `3`, `1`, `1`, `1` |
| Arp/Fx / Fx1 | `3`, `2` |
| Arp/Fx / Fx2 | `3`, `3` |

### PreenFM3

| Target | Buttons (script numbers) |
|--------|--------------------------|
| FM / Engine (Engine) | `1`, `1` |
| FM / Engine (Mono) | `1`, `1`, `1` |
| FM / MI (Modulation Index) | `1`, `2` |
| FM / MI (Velocity) | `1`, `2`, `2` |
| FM / Mix (1..3) | `1`, `3` |
| FM / Mix (4..6) | `1`, `3`, `3` |
| Oper / Osc | `2`, `1` |
| Oper / Env (Env Time) | `2`, `2` |
| Oper / Env (Env Curve) | `2`, `2`, `2` |
| Oper / Level (Env Level) | `2`, `3` |
| Operator pair 1/2, 3/4, 5/6 | on Oper: `4`, `5`, `6` |
| Matrix / rows 1-2 | `3`, `1` |
| Matrix / rows 3-4 | `3`, `2` |
| Matrix / rows 5-6 | `3`, `3` |
| Matrix / rows 7-8 | `3`, `4` |
| Matrix / rows 9-10 | `3`, `5` |
| Matrix / rows 11-12 | `3`, `6` |
| Matrix / toggle row in a pair | press that pair button again |
| Modul / LFO 1, 2, 3 | `4`, `1`; `4`, `1`, `1`; `4`, `1`, `1`, `1` |
| Modul / Free Env 1, 2 | `4`, `2`; `4`, `2`, `2` |
| Modul / Step Seq 1, 2 | `4`, `3`; `4`, `3`, `3` |
| Modul / Midi Curve 1, 2 | `4`, `4`; `4`, `4`, `4` |
| Arp/Fx / Arp1, Arp2, Arp Feel | `5`, `1`; `5`, `1`, `1`; `5`, `1`, `1`, `1` |
| Arp/Fx / Fx1, Fx2 | `5`, `2`; `5`, `3` |
| Perf | `6`, `1` |

### 909

| Target | Buttons (script numbers) |
|--------|--------------------------|
| Parts / BD, sound and drive | `1`, `1`; `1`, `1`, `1` |
| Parts / Snare, sound and drive | `1`, `2`; press `2` again |
| Parts / Low, Mid, High Tom | `1`, `3`; press `3` again to cycle |
| Parts / Rimshot, Clap | `1`, `4`; press `4` again |
| Parts / Closed Hat, Open Hat | `1`, `5`; press `5` again |
| Parts / Crash, Ride or Cowbell | `1`, `6`; press `6` again |
| Mix / BD, Snare, Tom | `2`, `1`; `2`, `2`; `2`, `3`; press `3` again for the High Tom |
| Mix / Perc, Hat, Cymbal | `2`, `4`; `2`, `5`; `2`, `6` |
| Kit / Kit properties | `3`, `1` |
| Arp/Fx / Arp1, Arp2, Arp Feel | `4`, `1`; `4`, `1`, `1`; `4`, `1`, `1`, `1` |
| Arp/Fx / Fx1, Fx2 | `4`, `2`; `4`, `3` |

### Any engine

| Action | Buttons |
|--------|---------|
| Back to engine main page | `11` (Edit) |
| System menu | `7` (Menu) |
| Mixer mode | `10` |
| Sequencer mode | `12` |
| Previous / next timbre | `8` / `9` |

### Sequencer Steps page

From Sequencer mode, `2` opens the Steps page; `2` again changes its state.

| Input | Result |
|-------|--------|
| Hold `2` + encoder 1 / 2 | move the playhead |
| Hold `2` + `1` / `3` | one bar back / forward |
| Hold `2` + encoder 3 / 4 / 5 / 6 | Vary / Shift / Human / Fill, selected drum |
| Hold `3` + encoder 1 | Bars |
| Hold `3` + encoder 3 / 4 / 5 / 6 | Vary / Shift / Human / Fill a beat, all drums |
| Hold `2` + `5` | undo / redo |
| Long `8` (drums) | copy popup: `1` the selected drum, `2` All, others cancel |
| Long `9` | paste at the cursor |
| `6` | help 1/2, then 2/2, then closed |

Example:

```sh
scripts/ui_simulation.sh 1   # main page: engine menu 1
scripts/ui_simulation.sh 2   # page button 2
scripts/ui_simulation.sh 2   # cycle its state
scripts/ui_simulation.sh 11  # back to main page
scripts/ui_simulation.sh encoder 1 -3  # encoder 1, 3 ticks back
```

---

## 9. Caveats

- **Long press** actions (copy/paste operator, envelope, matrix row, LFO,
  Steps page copy) and buttons held with an encoder are
  not reachable with `ui button`; it only calls
  `SynthState::buttonPressed()`. Long press comes from `buttonLongPressed()` in
  the physical encoder path.
- **Encoder turns** use `ui encoder <1-6> <ticks>`. The slot tables above
  describe what each encoder edits once you are on the page.
- `Menu` (7) from an engine page opens the system MENU and also resets
  `mainPage` to `-1`; `Edit` (11) is the plain "back to engine main page".
- `editPageSelected[]` and page states are RAM-only; a power cycle resets them.
  A warm reset (MCU only) also reinitialises the firmware RAM.
- DX7 `BUTTONID_ENGINE_PAGE_5` and `BUTTONID_ENGINE_PAGE_8` are unused.
- PFM3 operator/matrix selectors are limited by the current algorithm (operator
  count) and by the 12 matrix rows.

## 10. Source references

| What | Where |
|------|-------|
| DX7 page states/buttons/menus | `firmware/src/app/engine/msfa/EditorDx7.cpp:68-240` |
| DX7 button behaviour | `firmware/src/app/engine/msfa/EditorDx7.cpp:496-563` |
| DX7 parameter names | `firmware/src/app/engine/msfa/Dx7Params.cpp:22-105` |
| PFM3 page states/buttons/menus | `firmware/src/app/engine/pfm3/EditorPfm3.cpp:57-500` |
| PFM3 button behaviour | `firmware/src/app/engine/pfm3/EditorPfm3.cpp:595-607,840-862,1040-1051` |
| PFM3 element patching | `firmware/src/app/engine/pfm3/EditorPfm3.cpp:502-571` |
| 909 page states/buttons/menus | [EditorDrum909.cpp:98-381](../firmware/src/app/engine/drum909/EditorDrum909.cpp#L98-L381) |
| 909 button behaviour | [EditorDrum909.cpp:609-644](../firmware/src/app/engine/drum909/EditorDrum909.cpp#L609-L644) |
| 909 shared Arp/Fx entry | [EditorDrum909.cpp:484-489](../firmware/src/app/engine/drum909/EditorDrum909.cpp#L484-L489) |
| Main page selection | `firmware/src/app/ui/ScreenEditor.cpp:368-398` |
| Generic page button behaviour | `firmware/src/app/ui/EditorParamPage.cpp:850-885` |
| Operator selector | `firmware/src/app/ui/EditorEngine.cpp:85-118` |
| Shared Arp/Fx menu | `firmware/src/app/ui/EditorCommon.cpp:20-120` |
| UI simulation | [cmdUi()](../firmware/src/platform/usb/usb_console.cpp#L2875) |
| Button script | `scripts/ui_simulation.sh` |
