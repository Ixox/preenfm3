#!/usr/bin/env python3
"""Edit a preenFM3 bitmap font.

Usage:
  scripts/editfont [-l|-s|-d]

  -l, --large   FontLarge (default)
  -m, --medium  FontLarge medium 10x16
  -s, --small   FontSmall
  -d, --digit   segmentFont

Click a glyph at the top, click/drag pixels in the zoomed view.  Overwrite
writes the array back into its source file; Save exports only the array to a
file you choose; Quit exits.  +/- changes the zoom, Ctrl+S overwrites, Ctrl+Q
quits.
"""

import argparse
import os
import re
import shutil
import sys
import tempfile
import tkinter as tk
import tkinter.font as tkfont
from tkinter import filedialog, messagebox

DEFAULT_ZOOM = 24
MIN_ZOOM = 10
MAX_ZOOM = 48
ZOOM_STEP = 2

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.dirname(SCRIPT_DIR)
FONT_DIR = os.path.join(ROOT_DIR, "third_party", "fonts")

COL_BG = "#101010"
COL_CELL_BG = "#000000"
COL_CELL_EDGE = "#404040"
COL_SEL = "#00d0ff"
COL_DIRTY = "#ff8000"
COL_ON = "#ffffff"
COL_GRID = "#303030"
COL_TEXT = "#d8d8d8"
COL_LABEL = "#909090"

HEX_TOKEN_RE = re.compile(r"0x([0-9A-Fa-f]{4})")
BIN_TOKEN_RE = re.compile(r"0[bB]([01]{8})")

FONT_SPECS = {
    "medium": {
        "path": os.path.join(FONT_DIR, "font_large.c"),
        "decl": "static const uint16_t FontLarge",
        "array_name": "FontLarge",
        "cell_w": 10,
        "cell_h": 16,
        "glyphs": 101,
        "lines_per_glyph": 1,
        "shift": 6,
        "token_re": HEX_TOKEN_RE,
        "base": 16,
        "format": "hex",
        "snippet_decl": "static const uint16_t FontLarge [] = {",
        "title": "FontLarge (medium 10x16)",
        "save_name": "FontLarge.c",
        "sel_cols": 16,
        "sel_cell_w": 26,
        "sel_cell_h": 42,
        "sel_zoom": 2,
        "default_selected": 45,
    },
    "large": {
        "path": os.path.join(FONT_DIR, "font_large.c"),
        "decl": "static const uint16_t FontLarge",
        "array_name": "FontLarge",
        "cell_w": 11,
        "cell_h": 18,
        "glyphs": 101,
        "lines_per_glyph": 1,
        "shift": 5,
        "token_re": HEX_TOKEN_RE,
        "base": 16,
        "format": "hex",
        "snippet_decl": "static const uint16_t FontLarge [] = {",
        "title": "FontLarge",
        "save_name": "FontLarge.c",
        "sel_cols": 16,
        "sel_cell_w": 28,
        "sel_cell_h": 46,
        "sel_zoom": 2,
        "default_selected": 45,
    },
    "small": {
        "path": os.path.join(FONT_DIR, "font_small.c"),
        "decl": "static const uint16_t FontSmall",
        "array_name": "FontSmall",
        "cell_w": 8,
        "cell_h": 12,
        "glyphs": 96,
        "lines_per_glyph": 1,
        "shift": 8,
        "token_re": HEX_TOKEN_RE,
        "base": 16,
        "format": "hex",
        "snippet_decl": "static const uint16_t FontSmall [] = {",
        "title": "FontSmall",
        "save_name": "FontSmall.c",
        "sel_cols": 16,
        "sel_cell_w": 22,
        "sel_cell_h": 32,
        "sel_zoom": 2,
        "default_selected": 45,
    },
    "digit": {
        "path": os.path.join(FONT_DIR, "font_digit.c"),
        "decl": "const uint8_t segmentFont",
        "array_name": "segmentFont",
        "cell_w": 5,
        "cell_h": 9,
        "glyphs": 12,
        "lines_per_glyph": 9,
        "shift": 3,
        "token_re": BIN_TOKEN_RE,
        "base": 2,
        "format": "bin",
        "snippet_decl": "const uint8_t segmentFont [] = {",
        "title": "segmentFont",
        "save_name": "segmentFont.c",
        "sel_cols": 6,
        "sel_cell_w": 50,
        "sel_cell_h": 52,
        "sel_zoom": 4,
        "default_selected": 0,
    },
}


class FontFormatError(Exception):
    pass


def write_atomic(path, text):
    directory = os.path.dirname(os.path.abspath(path)) or "."
    fd, tmp = tempfile.mkstemp(prefix=".editfont-", suffix=".tmp", dir=directory)
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="") as fh:
            fh.write(text)
        if os.path.exists(path):
            shutil.copymode(path, tmp)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


class Glyph:
    def __init__(self, index, line_indices, line_texts, spec, label):
        self.index = index
        self.spec = spec
        self.code = index + 32
        self.line_indices = line_indices
        self.line_texts = line_texts
        self.label = label

        self.tokens = [
            (li, match)
            for li, text in enumerate(line_texts)
            for match in spec["token_re"].finditer(text)
        ]
        if len(self.tokens) != spec["cell_h"]:
            raise FontFormatError(
                "glyph %d: expected %d values, found %d"
                % (index, spec["cell_h"], len(self.tokens))
            )

        values = [int(match.group(1), spec["base"]) for _, match in self.tokens]
        self.hex_cases = [
            "lower" if re.search(r"[a-f]", match.group(1)) else "upper"
            for _, match in self.tokens
        ]
        max_value = 0xFF if spec["format"] == "bin" else 0xFFFF
        glyph_bits = ((1 << spec["cell_w"]) - 1) << spec["shift"]
        self.keep_mask = (~glyph_bits) & max_value
        self.keep_bits = [value & self.keep_mask for value in values]

        self.rows = []
        for value in values:
            bits = value >> spec["shift"]
            self.rows.append(
                [
                    bool((bits >> (spec["cell_w"] - 1 - x)) & 1)
                    for x in range(spec["cell_w"])
                ]
            )
        self.orig_rows = [row[:] for row in self.rows]

    @property
    def dirty(self):
        return self.rows != self.orig_rows

    def values(self):
        out = []
        for row, keep in zip(self.rows, self.keep_bits):
            value = 0
            for x, on in enumerate(row):
                if on:
                    value |= 1 << (self.spec["cell_w"] - 1 - x)
            out.append((value << self.spec["shift"]) | keep)
        return out

    def format_value(self, index, value):
        if self.spec["format"] == "bin":
            return "0b" + format(value & 0xFF, "08b")
        return ("0x%04x" if self.hex_cases[index] == "lower" else "0x%04X") % value

    def render_lines(self):
        new_lines = list(self.line_texts)
        values = self.values()
        for row, (li, match) in enumerate(self.tokens):
            text = new_lines[li]
            new_lines[li] = (
                text[: match.start()]
                + self.format_value(row, values[row])
                + text[match.end() :]
            )
        return new_lines


class FontDocument:
    def __init__(self, path, spec):
        self.path = path
        self.spec = spec
        with open(path, "r", encoding="utf-8", newline="") as fh:
            self.raw = fh.read()
        self.lines = self.raw.split("\n")
        self.start = self.end = None
        self.glyphs = []
        self._parse()

    def _parse(self):
        lines = self.lines
        spec = self.spec
        try:
            self.start = next(i for i, line in enumerate(lines) if spec["decl"] in line)
            self.end = next(
                i for i in range(self.start + 1, len(lines)) if lines[i].strip() == "};"
            )
        except StopIteration:
            raise FontFormatError(
                "%s array not found in %s" % (spec["array_name"], self.path)
            )

        token_lines = [
            i
            for i in range(self.start + 1, self.end)
            if spec["token_re"].search(lines[i])
        ]
        expected = spec["glyphs"] * spec["lines_per_glyph"]
        if len(token_lines) != expected:
            raise FontFormatError(
                "expected %d glyph lines, found %d" % (expected, len(token_lines))
            )

        self.glyphs = []
        for index in range(spec["glyphs"]):
            idxs = token_lines[
                index * spec["lines_per_glyph"] : (index + 1) * spec["lines_per_glyph"]
            ]
            texts = [lines[i] for i in idxs]
            self.glyphs.append(
                Glyph(index, idxs, texts, spec, self._glyph_label(index, idxs, lines))
            )

    def _glyph_label(self, index, idxs, lines):
        spec = self.spec
        if spec["format"] == "bin":
            for i in range(idxs[0] - 1, self.start, -1):
                text = lines[i]
                if spec["token_re"].search(text):
                    break
                pos = text.find("//")
                if pos >= 0:
                    return text[pos + 2 :].strip()
            return str(index)

        for li in reversed(idxs):
            text = lines[li]
            pos = text.find("//")
            if pos >= 0:
                return text[pos + 2 :].strip()
            start = text.find("/*")
            end = text.find("*/", start + 2) if start >= 0 else -1
            if start >= 0 and end >= 0:
                return text[start + 2 : end].strip()
        return str(index + 32)

    def build_overwrite_text(self):
        lines = list(self.lines)
        for glyph in self.glyphs:
            for li, text in zip(glyph.line_indices, glyph.render_lines()):
                lines[li] = text
        return "\n".join(lines)

    def overwrite(self):
        text = self.build_overwrite_text()
        write_atomic(self.path, text)
        self.raw = text
        self.lines = text.split("\n")
        for glyph in self.glyphs:
            glyph.line_texts = [self.lines[i] for i in glyph.line_indices]
            glyph.orig_rows = [row[:] for row in glyph.rows]

    def build_snippet(self):
        spec = self.spec
        out = [spec["snippet_decl"]]
        for glyph in self.glyphs:
            values = glyph.values()
            if spec["format"] == "bin":
                out.append("    // " + glyph.label)
                for row, value in enumerate(values):
                    out.append("    " + glyph.format_value(row, value) + ",")
            else:
                out.append(
                    ", ".join(glyph.format_value(i, v) for i, v in enumerate(values))
                    + ",   // "
                    + glyph.label
                )
        out.append("};")
        return "\n".join(out) + "\n"


class FontEditor:
    def __init__(self, root, doc, spec):
        self.root = root
        self.doc = doc
        self.spec = spec
        self.zoom = DEFAULT_ZOOM
        self.selected = min(spec["default_selected"], len(doc.glyphs) - 1)
        self.paint_value = None

        self.font_info = tkfont.nametofont("TkFixedFont").copy()
        self.font_info.configure(size=9)
        self.font_cell = tkfont.nametofont("TkFixedFont").copy()
        self.font_cell.configure(size=6)
        self.font_status = tkfont.nametofont("TkFixedFont").copy()
        self.font_status.configure(size=8)

        root.configure(bg=COL_BG)
        self.update_title()

        rows = (len(doc.glyphs) + spec["sel_cols"] - 1) // spec["sel_cols"]
        selector_row = tk.Frame(root, bg=COL_BG)
        selector_row.pack(padx=8, pady=(8, 4))
        self.sel_canvas = tk.Canvas(
            selector_row,
            width=spec["sel_cols"] * spec["sel_cell_w"],
            height=rows * spec["sel_cell_h"],
            bg=COL_BG,
            highlightthickness=0,
        )
        self.sel_canvas.pack(side="left")
        self.sel_canvas.bind("<Button-1>", self.on_select)

        self.info = tk.Label(
            root,
            text="",
            bg=COL_BG,
            fg=COL_TEXT,
            font=self.font_info,
            anchor="w",
        )
        self.info.pack(fill="x", padx=14)

        zoom_row = tk.Frame(root, bg=COL_BG)
        zoom_row.pack(pady=6)
        self.zoom_canvas = tk.Canvas(
            zoom_row,
            width=spec["cell_w"] * self.zoom,
            height=spec["cell_h"] * self.zoom,
            bg=COL_BG,
            highlightthickness=0,
        )
        self.zoom_canvas.pack(side="left")
        self.zoom_canvas.bind("<ButtonPress-1>", self.on_paint_start)
        self.zoom_canvas.bind("<B1-Motion>", self.on_paint)
        self.zoom_canvas.bind("<ButtonRelease-1>", self.on_paint_end)

        arrows = tk.Frame(zoom_row, bg=COL_BG)
        arrows.pack(side="left", padx=(8, 0))
        for text, dx, dy, row, col in (
            ("\u2191", 0, -1, 0, 1),
            ("\u2190", -1, 0, 1, 0),
            ("\u2193", 0, 1, 1, 1),
            ("\u2192", 1, 0, 1, 2),
        ):
            tk.Button(
                arrows,
                text=text,
                width=3,
                command=lambda dx=dx, dy=dy: self.shift_glyph(dx, dy),
            ).grid(row=row, column=col, padx=1, pady=1)

        bottom = tk.Frame(root, bg=COL_BG)
        bottom.pack(fill="x", padx=14, pady=(4, 10))
        self.status = tk.Label(
            bottom,
            text="Loaded %s" % doc.path,
            bg=COL_BG,
            fg=COL_LABEL,
            font=self.font_status,
            anchor="w",
        )
        self.status.pack(side="left", fill="x", expand=True)
        tk.Button(bottom, text="Overwrite", command=self.do_overwrite).pack(
            side="right", padx=4
        )
        tk.Button(bottom, text="Save", command=self.do_save).pack(side="right", padx=4)
        tk.Button(bottom, text="Quit", command=self.do_quit).pack(side="right", padx=4)

        root.bind("<plus>", self.on_zoom_in)
        root.bind("<equal>", self.on_zoom_in)
        root.bind("<KP_Add>", self.on_zoom_in)
        root.bind("<minus>", self.on_zoom_out)
        root.bind("<underscore>", self.on_zoom_out)
        root.bind("<KP_Subtract>", self.on_zoom_out)
        root.bind("<Control-s>", lambda event: self.do_overwrite())
        root.bind("<Control-q>", lambda event: self.do_quit())
        root.bind("<Left>", lambda event: self.move_selection(-1))
        root.bind("<Right>", lambda event: self.move_selection(1))
        root.bind("<Up>", lambda event: self.move_selection(-self.spec["sel_cols"]))
        root.bind("<Down>", lambda event: self.move_selection(self.spec["sel_cols"]))
        root.protocol("WM_DELETE_WINDOW", self.do_quit)

        self.redraw_all()
        self.refresh_info()

    @property
    def selected_glyph(self):
        return self.doc.glyphs[self.selected]

    def update_title(self):
        dirty = any(glyph.dirty for glyph in self.doc.glyphs)
        self.root.title(
            "preenFM3 %s editor%s" % (self.spec["title"], " *" if dirty else "")
        )

    def short_label(self, glyph):
        if self.spec["format"] == "bin":
            return glyph.label[:7]
        if glyph.code == 32:
            return "sp"
        if 33 <= glyph.code <= 126:
            return chr(glyph.code)
        return glyph.label[:7]

    def redraw_all(self):
        self.draw_selector()
        self.draw_zoom()

    def draw_selector(self):
        canvas = self.sel_canvas
        spec = self.spec
        canvas.delete("all")
        for i, glyph in enumerate(self.doc.glyphs):
            cx = (i % spec["sel_cols"]) * spec["sel_cell_w"]
            cy = (i // spec["sel_cols"]) * spec["sel_cell_h"]
            outline = (
                COL_SEL
                if i == self.selected
                else (COL_DIRTY if glyph.dirty else COL_CELL_EDGE)
            )
            canvas.create_rectangle(
                cx + 1,
                cy + 1,
                cx + spec["sel_cell_w"] - 2,
                cy + spec["sel_cell_h"] - 2,
                fill=COL_CELL_BG,
                outline=outline,
                width=2 if i == self.selected else 1,
            )
            ox = cx + (spec["sel_cell_w"] - spec["cell_w"] * spec["sel_zoom"]) // 2
            oy = cy + 4
            for y, row in enumerate(glyph.rows):
                for x, on in enumerate(row):
                    if on:
                        px = ox + x * spec["sel_zoom"]
                        py = oy + y * spec["sel_zoom"]
                        canvas.create_rectangle(
                            px,
                            py,
                            px + spec["sel_zoom"] - 1,
                            py + spec["sel_zoom"] - 1,
                            outline="",
                            fill=COL_ON,
                        )
            canvas.create_text(
                cx + spec["sel_cell_w"] // 2,
                cy + spec["sel_cell_h"] - 3,
                text=self.short_label(glyph),
                fill=COL_LABEL,
                font=self.font_cell,
                anchor="s",
            )

    def draw_zoom(self):
        canvas = self.zoom_canvas
        spec = self.spec
        z = self.zoom
        canvas.config(width=spec["cell_w"] * z, height=spec["cell_h"] * z)
        canvas.delete("all")
        for y, row in enumerate(self.selected_glyph.rows):
            for x, on in enumerate(row):
                canvas.create_rectangle(
                    x * z,
                    y * z,
                    x * z + z - 1,
                    y * z + z - 1,
                    outline=COL_GRID,
                    fill=COL_ON if on else COL_CELL_BG,
                )

    def refresh_info(self):
        glyph = self.selected_glyph
        changed = sum(
            1
            for y in range(self.spec["cell_h"])
            for x in range(self.spec["cell_w"])
            if glyph.rows[y][x] != glyph.orig_rows[y][x]
        )
        if self.spec["format"] == "bin":
            text = "glyph %d %r  // %s   modified: %d px" % (
                glyph.index,
                glyph.label,
                glyph.label,
                changed,
            )
        else:
            char = repr(chr(glyph.code)) if 32 <= glyph.code <= 126 else "-"
            text = "code %d %s  // %s   modified: %d px" % (
                glyph.code,
                char,
                glyph.label,
                changed,
            )
        self.info.config(text=text)
        self.update_title()

    def refresh_after_edit(self):
        self.draw_zoom()
        self.draw_selector()
        self.refresh_info()

    def on_select(self, event):
        index = (event.y // self.spec["sel_cell_h"]) * self.spec[
            "sel_cols"
        ] + event.x // self.spec["sel_cell_w"]
        if 0 <= index < len(self.doc.glyphs):
            self.selected = index
            self.redraw_all()
            self.refresh_info()

    def shift_glyph(self, dx, dy):
        glyph = self.selected_glyph
        w = self.spec["cell_w"]
        h = self.spec["cell_h"]
        new_rows = [[False] * w for _ in range(h)]
        for y in range(h):
            for x in range(w):
                nx = x + dx
                ny = y + dy
                if 0 <= nx < w and 0 <= ny < h:
                    new_rows[ny][nx] = glyph.rows[y][x]
        glyph.rows = new_rows
        self.refresh_after_edit()

    def move_selection(self, delta):
        index = self.selected + delta
        if 0 <= index < len(self.doc.glyphs):
            self.selected = index
            self.redraw_all()
            self.refresh_info()

    def on_paint_start(self, event):
        glyph = self.selected_glyph
        x = event.x // self.zoom
        y = event.y // self.zoom
        if 0 <= x < self.spec["cell_w"] and 0 <= y < self.spec["cell_h"]:
            self.paint_value = not glyph.rows[y][x]
            glyph.rows[y][x] = self.paint_value
            self.refresh_after_edit()

    def on_paint(self, event):
        if self.paint_value is None:
            return
        glyph = self.selected_glyph
        x = event.x // self.zoom
        y = event.y // self.zoom
        if (
            0 <= x < self.spec["cell_w"]
            and 0 <= y < self.spec["cell_h"]
            and glyph.rows[y][x] != self.paint_value
        ):
            glyph.rows[y][x] = self.paint_value
            self.refresh_after_edit()

    def on_paint_end(self, event):
        self.paint_value = None

    def set_zoom(self, zoom):
        zoom = max(MIN_ZOOM, min(MAX_ZOOM, zoom))
        if zoom != self.zoom:
            self.zoom = zoom
            self.draw_zoom()

    def on_zoom_in(self, event=None):
        self.set_zoom(self.zoom + ZOOM_STEP)

    def on_zoom_out(self, event=None):
        self.set_zoom(self.zoom - ZOOM_STEP)

    def do_overwrite(self):
        try:
            self.doc.overwrite()
        except (OSError, FontFormatError) as exc:
            messagebox.showerror("Overwrite failed", str(exc), parent=self.root)
            return
        self.draw_selector()
        self.refresh_info()
        self.status.config(text="Overwrote %s" % self.doc.path)

    def do_save(self):
        path = filedialog.asksaveasfilename(
            parent=self.root,
            title="Save %s array" % self.spec["title"],
            initialdir=os.path.dirname(self.doc.path),
            initialfile=self.spec["save_name"],
            defaultextension=".c",
            filetypes=[("C source", "*.c"), ("All files", "*")],
        )
        if not path:
            return
        try:
            write_atomic(path, self.doc.build_snippet())
        except OSError as exc:
            messagebox.showerror("Save failed", str(exc), parent=self.root)
            return
        self.status.config(text="Saved array to %s" % path)

    def do_quit(self):
        if any(glyph.dirty for glyph in self.doc.glyphs):
            if not messagebox.askyesno(
                "Quit", "Discard unsaved changes?", parent=self.root
            ):
                return
        self.root.destroy()


def build_parser():
    parser = argparse.ArgumentParser(
        prog="editfont",
        description="Edit a preenFM3 bitmap font.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="Click a glyph at the top, then click/drag pixels in the zoomed "
        "view.\nOverwrite writes the array back into its source file; Save "
        "exports only the array.",
    )
    group = parser.add_mutually_exclusive_group()
    group.add_argument(
        "-l",
        "--large",
        dest="font",
        action="store_const",
        const="large",
        help="FontLarge (default)",
    )
    group.add_argument(
        "-m",
        "--medium",
        dest="font",
        action="store_const",
        const="medium",
        help="FontLarge medium 10x16",
    )
    group.add_argument(
        "-s",
        "--small",
        dest="font",
        action="store_const",
        const="small",
        help="FontSmall",
    )
    group.add_argument(
        "-d",
        "--digit",
        dest="font",
        action="store_const",
        const="digit",
        help="segmentFont digits",
    )
    parser.set_defaults(font="large")
    return parser


def main():
    args = build_parser().parse_args()
    spec = FONT_SPECS[args.font]
    try:
        doc = FontDocument(spec["path"], spec)
    except (OSError, FontFormatError) as exc:
        root = tk.Tk()
        root.withdraw()
        messagebox.showerror("editfont", str(exc))
        return 1

    root = tk.Tk()
    FontEditor(root, doc, spec)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
