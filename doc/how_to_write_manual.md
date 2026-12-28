# How to write an engine manual

Audience: an AI agent asked to add a new engine manual to this repository.
This guide captures the style and workflow used for `doc/dx7/dx7_manual.md`.
Read it before writing; it should save most of the back-and-forth.

## Deliverables

- `doc/<engine>/<engine>_manual.md`
- `doc/<engine>/images/<page>.png` — one screenshot per page **state**.
- Use relative image paths: `![...](images/<page>.png)`.
- Start the manual with a `## Contents` table of contents (see §6).
- Do not change source code for a manual task unless the user asks.

## 1. Research the UI

Start from the code, not from guesses.

| What | Where |
|------|-------|
| Page/menu/button/state tables | `firmware/src/app/engine/<engine>/Editor<Engine>.cpp` |
| Menu entry points | `getEngineMenu()`, `getCommonPage()` |
| Button behaviour | `buttonPressed()` in the engine editor |
| Main page selectors | `ScreenEditor::buttonPressedMenuPage()` |
| Generic page cycling | `EditorParamPage::buttonPressed()` |
| Page structs | `firmware/src/app/ui/ScreenTypes.h` |
| Existing map | `doc/navigation_page_tree.md` |
| UI simulation | `doc/preenfm3_usb_console.md` (`ui button`, `ui encoder`) |
| Shared Arp/Fx | `firmware/src/app/ui/EditorCommon.cpp` |
| DSP / sound meaning | engine DSP sources (e.g. `firmware/src/app/engine/msfa/msfa/*.cc`) |

The DSP source is the source of truth for “what does this do to the sound”.
For DX7, `firmware/src/app/engine/msfa/msfa/env.cc`, `pitchenv.cc`, `dx7note.cc`
and `lfo.cc` explain the envelopes, pitch EG and oscillators better than the
original manual.

## 2. Capture screenshots

```sh
scripts/pull_png.sh <page_name>
```

- Reads the 240x320 framebuffer over stlink and writes `images/<page_name>.png`.
- Auto-detects the running image (firmware/bootloader) and the `tftMemory` address.
- Does not reset the target.
- Name files `<engine>_<menu>_<button>_<state>.png`, e.g.
  `dx7_global_lfo_modulation.png`.
- Move the file into the engine folder:
  ```sh
  mkdir -p doc/<engine>/images
  mv images/<page_name>.png doc/<engine>/images/
  ```

Always open the PNG and check it shows the expected page **before** writing the
section. Wrong screenshots are the most common mistake.

## 3. Navigate the device

Use the UI simulation script:

```sh
scripts/ui_simulation.sh <1..12>
```

It sends `ui button <n>` over the USB console (needs pyserial).
Auto-detects the console port; override with `PORT=/dev/ttyACMx`.
Only one program can hold the port, so disconnect the web console first.
Turn an encoder with `scripts/ui_simulation.sh encoder <1-6> <ticks>`.

| # | Button | Internal ID |
|--:|--------|------------:|
| 1..6 | bottom-row buttons | 0..5 |
| 7 | Menu | 6 |
| 8 | Previous instrument | 7 |
| 9 | Next instrument | 8 |
| 10 | Mixer | 9 |
| 11 | Edit | 10 |
| 12 | Sequencer | 11 |

Rules:
- Use `11` (Edit) to return to the engine main page.
- Use `7` (Menu) only to reach the system menu; it also resets the engine page.
- Pressing a page button when it is already selected **cycles its state**
  instead of selecting it. Use this to reach `1/2`, `2/2`, `2/3`, etc.
- If the screenshot shows the wrong state, go back with `11` and re-enter, or
  press the page button again until the page label matches.
- The page label at the top of the screenshot confirms the state.
- If nothing changes, check that the firmware has the `ui` console command
  and that the current timbre uses the target engine.

Example:

```sh
scripts/ui_simulation.sh 11  # engine main page
scripts/ui_simulation.sh 1   # Global
scripts/ui_simulation.sh 2   # LFO (state 0)
scripts/ui_simulation.sh 2   # LFO (state 1)
scripts/pull_png.sh dx7_global_lfo
```

## 4. Writing rules (non-negotiable)

- **Engine introduction first.** Say what the engine is, where it comes from,
  and that the document is a **navigation guide**, not a synthesis tutorial.
  For DX7: MSFA-based, 6 operators, 32 algorithms, opt-in per timbre.
- **No generic button legend.** Do not add a table explaining what buttons
  1..12 are. The reader knows the panel.
- **No internal names.** Never mention `mainPage`, `editPage`, `stateCount`,
  `editPageSelected`, etc. Use user-facing words.
- **Do not restate what is visible.** A table that only maps the visible bottom
  labels to “opens that page” is useless. Explain behaviour instead, such as
  state cycling or operator selection.
- **Group multi-state buttons in one part.**
  - `## Global → LFO` with `### LFO 1/2 — Modulation` and `### LFO 2/2 — LFO`.
  - `## Global → Pitch` with its two states.
  - `## Oper → Level` with its two states, `## Oper → Env` with its two states.
  - Single-state buttons stay one section.
- **Tables:** `| Param | Name | Meaning |`.
  - `Param` = encoder position 1..6.
  - `Name` = the short name shown on screen.
  - `Meaning` = what it changes, the useful range, and the effect on sound.
- **No unused rows.** Do not list empty encoder positions.
- **Short text.** One or two sentences, then the table. Use blank lines,
  short paragraphs and bullets. Never a wall of text.
- **Explain impact, not just the value.** “0..99” alone is not a meaning.
  Say whether it controls pitch, volume, modulation depth, speed, etc.
- **Bold note for key parameters.** Example: `**Out Lvl is the main FM control:**
  for a modulator it sets the modulation depth and therefore the
  brightness/harmonics; for a carrier it sets the volume.`

## 5. Page template

For a multi-state button:

```markdown
## <Menu> → <Button>

### <Button> 1/2 — <State label>

![<Engine> / <Menu> / <State>](images/<file>.png)

One or two sentences: what this page is and what it changes.

| Param | Name | Meaning |
|------:|------|---------|
| 1 | ... | ... |
| 2 | ... | ... |

Optional short note for a key parameter.

### <Button> 2/2 — <State label>

![...](images/<file>.png)

...
```

For a menu with several buttons and shared behaviour (e.g. DX7 `Oper`),
introduce the menu once, then use `###` per button and `####` per state:

```markdown
## Oper

Short explanation of the operator selection.

### Level

#### Level 1/2 — Amp
...
#### Level 2/2 — Scaling
...

### Osc — Frequency
...
```

## 6. Table of contents

Every manual starts with a `## Contents` section, placed after the engine
introduction and before the first screenshot. It replaces a main-page button
table: the reader gets the page structure at a glance instead of re-reading a
legend.

- List the manual title, `Contents`, then every `##`, `###` and `####` heading,
  indented by level, in document order.
- Use GitHub anchors: lowercase, spaces become `-`, and punctuation such as
  `→`, `—`, `/` and `,` is dropped. Examples:
  - `Global → LFO` → `#global--lfo`
  - `LFO 1/2 — Modulation` → `#lfo-12--modulation`
  - `Arp/Fx` → `#arpfx`
- Duplicate headings get `-1`, `-2`, ... appended to the anchor.
- Regenerate the list whenever a heading is added, renamed or moved; keep the
  same order as the document.
- `doc/navigation_page_tree.md` is the reference for the structure: it lists
  every menu, page button, state and encoder slot for DX7, PreenFM3 and 909.
  The headings and the TOC must reflect those pages. If the tree and the
  editor disagree, trust the editor source.

Example:

```markdown
## Contents

- [DX7 manual](#dx7-manual)
  - [Contents](#contents)
  - [Main page](#main-page)
  - [Global → Engine](#global--engine)
  - [Global → LFO](#global--lfo)
    - [LFO 1/2 — Modulation](#lfo-12--modulation)
```

## 7. Parameter explanations that matter

Ask these questions for every parameter:

- What does it change: pitch, volume, modulation depth, speed, waveform?
- What is the range and the neutral/center value?
- Is it global, per-note, or per-operator?
- What happens at the extremes (0, 50, 99)?
- Does it affect carriers, modulators, or both?
- Is the value a **rate** (speed) or a **time**?

### Envelopes

- Each unit has 4 levels and 4 rates.
- At note-on: start → L1 (R1) → L2 (R2) → L3 (R3), hold L3.
- At note-off: L3 → L4 (R4).
- Levels = target; rates = speed. Higher rate = faster ramp; a rate is the
  **opposite of a time**.
- For a carrier the envelope shapes volume; for a modulator it shapes the
  modulation depth and therefore the brightness/harmonics.
- Mention Rate Scaling if the engine has it.

### DX7 specifics

- Operator selection: buttons 4..6 select the operator; pressing again switches
  to the other operator. Do **not** call it an “operator pair”. All parameters
  on the Oper pages apply only to the selected operator.
- Header shows `Op N`. Selected operator is highlighted in the algorithm
  diagram.
- Algorithm diagram: **cyan** = carrier (creates the sound), **blue** =
  modulator (shapes the operator below it).
- The selected operator's envelope is drawn in **yellow** below.
- `Out Lvl` is the main FM control (see the bold note above).
- `Osc`: Ratio vs Fixed; Coarse `0 = 0.5, 1 = 1 ... 31`; Fine `coarse ×
  (1 + fine/100)`; Fixed uses only coarse 0..3 and positive detune.
- `Pitch` envelope is bipolar around 50 (±4 octaves), shared by the whole note;
  starts at L4, goes L1/L2/L3, release to L4. Only ratio-mode operators are
  bent.

## 8. Verify before you finish

```sh
grep -n '^## \|^### \|^#### ' doc/<engine>/<engine>_manual.md

python3 - <<'PY'
import re, os
s = open('doc/<engine>/<engine>_manual.md').read()
bad = [m.group(1) for m in re.finditer(r'!\[[^\]]*\]\(([^)]+)\)', s)
       if not os.path.isfile(os.path.join('doc/<engine>', m.group(1)))]
print('all images ok' if not bad else 'MISSING ' + str(bad))
PY
```

Also check:
- No `mainPage`, `editPage`, `stateCount`, `unused`, `operator pair` in the
  user-facing text.
- No long blocks of text.
- Every multi-state button has its states grouped in one section.
- Every screenshot shows the expected page label.
- The `## Contents` list matches every heading (same entries, same order) and
  every anchor follows the rules in §6.

## 9. Pitfalls seen in practice

- Screenshot captured after forgetting that the page was already selected, so
  the image shows the other state.
- Re-adding a generic button legend after the user asked to remove it.
- Mentioning internal `mainPage` values.
- Listing visible bottom-row labels instead of explaining behaviour.
- Leaving “unused” rows in parameter tables.
- Saying “encoder” instead of “Param” in the table header.
- Saying “operator pair” for DX7 buttons 4..6.
- Describing envelope rates as times instead of speeds.
- Forgetting to update the `## Contents` list after moving or renaming a
  heading, or leaving a main-page button table instead of the TOC.
- One huge paragraph instead of short paragraphs/bullets.
- Adding a link or URL that was not verified. Use the code as the source of
  truth; add a manual reference only if the user asks.
