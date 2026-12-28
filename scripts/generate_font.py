#!/usr/bin/env python3
"""Regenerate preenFM3 fonts from a TTF/OTF.

Targets (one is required):
  -l      large font (FontLarge)
  -m      medium font (FontLarge, 10x16)
  -s      small font (FontSmall)
  -d      segment digits (segmentFont)
  -all    large, small and digit

Content (optional, default = all characters):
  -n      regenerate only 0-9 . + - * / (other glyphs kept)
  -a      regenerate every glyph except 0-9 . + - * /

--font PATH is required.  Per-font parameters live in a `// font-params: ...`
line at the top of each target file.  The generator reads it, rasterises the
selected glyphs and rewrites the array, the FontDef initialiser and the params
line.

Examples:
  scripts/generate_font.py -s --font scripts/fonts/RobotoMono-Light.ttf
  scripts/generate_font.py -all --font scripts/fonts/DroidSansMono-Regular.ttf
  scripts/generate_font.py -d --font scripts/fonts/RobotoMono-Regular.ttf --threshold 80
  scripts/generate_font.py -m -n --font scripts/fonts/RobotoMono-Light.ttf
  scripts/generate_font.py -m -a --font scripts/fonts/RobotoMono-Light.ttf
  scripts/generate_font.py -m --font /usr/share/fonts/misc/ter-u18b.otb
  scripts/generate_font.py -s --font /usr/share/fonts/misc/ter-u14n.otb

Terminus is a bitmap font: "size" in the font-params line must be its real
height (18 for ter-u18b, 14 for ter-u14n).  In the small font, "~" is a
preenFM3 dot: restore it after a regeneration.

Requires Pillow (python3 -m pip install Pillow).
"""

from __future__ import annotations

import argparse
import os
import re
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("Pillow is required: python3 -m pip install Pillow")

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
THRESHOLD = 96

ASCII_START = 32
ASCII_END = 126
ASCII_COUNT = ASCII_END - ASCII_START + 1

SPECS = {
    "large": {
        "file": os.path.join("third_party", "fonts", "font_large.c"),
        "array": "FontLarge",
        "def": "FontDef Font_Large",
        "decl": "static const uint16_t FontLarge[] = {",
        "data": "FontLarge",
        "width": 11,
        "height": 18,
        "count": 116,
        "stepX": 11,
        "stepY": 20,
        "size": 18,
        "xoff": 1,
        "baseline": 14,
        "shift": 5,
        "ascii_count": 95,
        "kind": "row16",
        "title": "Big font ASCII glyphs",
        "custom_note": "Custom glyphs 127..147 are original preenFM3 glyphs.",
    },
    "medium": {
        "file": os.path.join("third_party", "fonts", "font_large.c"),
        "array": "FontLarge",
        "def": "FontDef Font_Large",
        "decl": "static const uint16_t FontLarge[] = {",
        "data": "FontLarge",
        "width": 10,
        "height": 16,
        "count": 101,
        "stepX": 10,
        "stepY": 16,
        "size": 16,
        "xoff": 0,
        "baseline": 13,
        "shift": 6,
        "ascii_count": 95,
        "kind": "row16",
        "title": "Big font ASCII glyphs",
        "custom_note": "Custom glyphs 127..132 are original preenFM3 glyphs.",
    },
    "small": {
        "file": os.path.join("third_party", "fonts", "font_small.c"),
        "array": "FontSmall",
        "def": "FontDef Font_Small",
        "decl": "static const uint16_t FontSmall[] = {",
        "data": "FontSmall",
        "width": 8,
        "height": 12,
        "count": 96,
        "stepX": 8,
        "stepY": 12,
        "size": 12,
        "xoff": 0,
        "baseline": 10,
        "shift": 8,
        "ascii_count": 95,
        "kind": "row16",
        "title": "Small font ASCII glyphs",
        "custom_note": "Custom glyph 127 is an original preenFM3 glyph.",
    },
    "digit": {
        "file": os.path.join("third_party", "fonts", "font_digit.c"),
        "array": "segmentFont",
        "def": "FontDef Font_digit",
        "decl": "const uint8_t segmentFont[] = {",
        "data": "segmentFont",
        "width": 5,
        "height": 9,
        "count": 12,
        "stepX": 11,
        "stepY": 9,
        "size": 9,
        "xoff": 0,
        "baseline": 7,
        "ascii_count": 10,
        "kind": "digit",
        "title": "Segment digit glyphs",
        "custom_note": None,
    },
}

ATTRIBUTIONS = {
    "Roboto": [
        "// Copyright 2015 Google Inc. All Rights Reserved.",
        "// Licensed under the Apache License, Version 2.0. See LICENSE-RobotoMono.",
    ],
    "Droid": [
        "// Copyright (C) 2008 The Android Open Source Project.",
        "// Licensed under the Apache License, Version 2.0. See LICENSE-DroidSansMono.",
    ],
    "Reddit": [
        "// Copyright (c) 2020-2023, Reddit, Inc.",
        "// Licensed under the SIL Open Font License 1.1. See LICENSE-RedditMono.",
    ],
    "ter": [
        "// Derived from Terminus Font, Copyright (C) 2020 Dimitar Toshkov Zhekov.",
        "// Licensed under the SIL Open Font License 1.1. See LICENSE-Terminus.",
    ],
}

TOKEN_RE = re.compile(r"0[xX][0-9A-Fa-f]+|0[bB][01]+")


def font_label(font_path):
    stem = os.path.splitext(os.path.basename(font_path))[0]
    family, _, weight = stem.partition("-")
    family = re.sub(r"(?<=[a-z])(?=[A-Z])", " ", family)
    return (family + " " + weight).strip()


def read_params(text):
    match = re.search(r"//\s*font-params:\s*(.*)", text)
    if not match:
        return {}
    params = {}
    for key, value in re.findall(r"(\w+)=([0-9]+(?:\.[0-9]+)?)", match.group(1)):
        params[key] = float(value) if "." in value else int(value)
    return params


def format_params(cfg):
    parts = [
        "width=%d" % cfg["width"],
        "height=%d" % cfg["height"],
        "count=%d" % cfg["count"],
        "stepX=%d" % cfg["stepX"],
        "stepY=%d" % cfg["stepY"],
        "size=%d" % cfg["size"],
        "xoff=%d" % cfg["xoff"],
        "baseline=%d" % cfg["baseline"],
    ]
    if cfg["kind"] == "row16":
        parts.append("shift=%d" % cfg["shift"])
    return "// font-params: " + " ".join(parts)


def find_array(text, decl):
    match = re.search(r"%s(.*?)\n\};" % re.escape(decl), text, re.S)
    if not match:
        sys.exit("%s array not found" % decl)
    return match


def parse_glyphs(body, height):
    values = []
    comments = []
    last_comment = ""
    count = 0

    for line in body.splitlines():
        comment = re.search(r"//(.*)$", line)
        if comment:
            last_comment = comment.group(1).strip()
        code = line.split("//", 1)[0]
        tokens = TOKEN_RE.findall(code)
        if not tokens:
            continue
        vals = [int(token, 0) for token in tokens]
        values.extend(vals)
        count += len(vals)
        if count >= height:
            comments.append(last_comment)
            last_comment = ""
            count = 0

    if len(values) % height:
        sys.exit("Array size is not a multiple of the glyph height")
    glyphs = [values[i : i + height] for i in range(0, len(values), height)]
    if len(comments) < len(glyphs):
        comments.extend([""] * (len(glyphs) - len(comments)))
    return glyphs, comments[: len(glyphs)]


def format_glyph(glyph, comment, cfg):
    if cfg["kind"] == "digit":
        lines = []
        if comment:
            lines.append("    // " + comment)
        for row in glyph:
            lines.append("    0b%08b," % row)
        return "\n".join(lines)

    if cfg["height"] == 18:
        first = ", ".join("0x%04X" % value for value in glyph[:12])
        second = ", ".join("0x%04X" % value for value in glyph[12:])
        line = "    %s,\n    %s," % (first, second)
    else:
        line = "    " + ", ".join("0x%04X" % value for value in glyph) + ","
    if comment:
        line += " // " + comment
    return line


# Characters treated as "numbers" by the -n / -a subset modes.
NUMERIC_CHARS = "0123456789.+-*/"
NUMERIC_CODES = frozenset(ord(c) for c in NUMERIC_CHARS)


# Marks moved down when they would be cut by the top of the cell.
TOP_MARKS = "\"'^`~"


def baseline_for(font, cfg, code):
    if chr(code) not in TOP_MARKS:
        return cfg["baseline"]
    return max(cfg["baseline"], -font.getbbox(chr(code), anchor="ls")[1])


def rasterize(font, cfg, lut, codes):
    """Rasterise the given ASCII codes. Returns a dict {code: rows}."""
    glyphs = {}
    width = cfg["width"]
    height = cfg["height"]

    if cfg["kind"] == "digit":
        for digit in range(10):
            img = Image.new("L", (width, height), 0)
            ImageDraw.Draw(img).text(
                (cfg["xoff"], cfg["baseline"]),
                chr(ord("0") + digit),
                font=font,
                fill=255,
                anchor="ls",
            )
            data = img.point(lut).tobytes()
            rows = []
            for y in range(height):
                row = 0
                for x in range(width):
                    if data[y * width + x]:
                        row |= 1 << (7 - x)
                rows.append(row)
            glyphs[digit] = rows
        return glyphs

    for code in codes:
        img = Image.new("L", (width, height), 0)
        ImageDraw.Draw(img).text(
            (cfg["xoff"], baseline_for(font, cfg, code)),
            chr(code),
            font=font,
            fill=255,
            anchor="ls",
        )
        data = img.point(lut).tobytes()
        rows = []
        for y in range(height):
            row = 0
            for x in range(width):
                if data[y * width + x]:
                    row |= 1 << (width - 1 - x)
            rows.append(row << cfg["shift"])
        glyphs[code] = rows
    return glyphs


def replace_header(lines, header):
    start = 1 if lines and lines[0].startswith("/* vim:") else 0
    end = start
    while end < len(lines) and lines[end].startswith("//"):
        end += 1
    return lines[:start] + header + lines[end:]


def replace_def(text, cfg):
    pattern = re.compile(r"^%s\s*=.*$" % re.escape(cfg["def"]), re.M)
    line = "%s = {%d, %d, %d, %d, %d, %s};" % (
        cfg["def"],
        cfg["width"],
        cfg["height"],
        cfg["stepX"],
        cfg["stepY"],
        cfg["count"],
        cfg["data"],
    )
    text, count = pattern.subn(line, text)
    if count == 0:
        sys.exit("%s initialiser not found" % cfg["def"])
    return text


def blank_glyph(cfg):
    return [0] * cfg["height"]


def selected_codes(mode):
    """ASCII codes to regenerate for the given subset mode."""
    all_codes = list(range(ASCII_START, ASCII_END + 1))
    if mode == "numbers":
        return [c for c in all_codes if c in NUMERIC_CODES]
    if mode == "others":
        return [c for c in all_codes if c not in NUMERIC_CODES]
    return all_codes


def process_target(target, font_path, threshold, rebuild=False, mode="both"):
    cfg = dict(SPECS[target])
    path = os.path.join(ROOT, cfg["file"])
    if not os.path.isfile(path):
        sys.exit("Output not found: %s" % path)

    text = open(path, "r", newline="").read()
    if not rebuild:
        cfg.update(read_params(text))
    custom_count = cfg["count"] - cfg["ascii_count"]
    if custom_count < 0:
        sys.exit("%s: count must be >= ascii_count" % target)

    match = find_array(text, cfg["decl"])
    body = match.group(1)

    if rebuild:
        old_glyphs, old_comments = [], []
    else:
        old_glyphs, old_comments = parse_glyphs(body, cfg["height"])
        if len(old_glyphs) < custom_count:
            sys.exit("%s: not enough glyphs to preserve" % target)

    # Which codes to rasterise. The digit font has no letter/number split.
    if cfg["kind"] == "digit":
        codes = list(range(10))
    else:
        codes = selected_codes(mode)

    lut = [255 if value >= threshold else 0 for value in range(256)]
    font = ImageFont.truetype(font_path, cfg["size"])
    generated = rasterize(font, cfg, lut, codes)

    # Build the full glyph block in order, regenerating only `codes` and
    # preserving every other glyph from the existing array. The digit font is
    # keyed by index (0..9); row16 fonts by ASCII code.
    if cfg["kind"] == "digit":
        keys = list(range(cfg["ascii_count"]))
    else:
        keys = list(range(ASCII_START, ASCII_START + cfg["ascii_count"]))
    ascii_glyphs = []
    ascii_comments = []
    for idx, key in enumerate(keys):
        comment = old_comments[idx] if idx < len(old_comments) else ""
        if key in generated:
            ascii_glyphs.append(generated[key])
            ascii_comments.append(comment)
        elif not rebuild and idx < len(old_glyphs):
            ascii_glyphs.append(old_glyphs[idx])
            ascii_comments.append(comment)
        else:
            ascii_glyphs.append(blank_glyph(cfg))
            ascii_comments.append(comment)

    if rebuild:
        custom_glyphs = [blank_glyph(cfg) for _ in range(custom_count)]
        custom_comments = ["*"] * custom_count
    else:
        custom_glyphs = old_glyphs[-custom_count:] if custom_count else []
        custom_comments = old_comments[-custom_count:] if custom_count else []

    new_glyphs = ascii_glyphs + custom_glyphs
    new_comments = ascii_comments + custom_comments
    if len(new_glyphs) != cfg["count"]:
        sys.exit("%s: final glyph count mismatch" % target)

    block_lines = [cfg["decl"]]
    for glyph, comment in zip(new_glyphs, new_comments):
        block_lines.append(format_glyph(glyph, comment, cfg))
    block_lines.append("};")
    new_block = "\n".join(block_lines)

    label = font_label(font_path)
    header = ["// %s: %s." % (cfg["title"], label)]
    header += ATTRIBUTIONS.get(label.split(" ")[0], [])
    if cfg.get("custom_note"):
        header.append("// " + cfg["custom_note"])
    header.append(format_params(cfg))

    text = text.replace(match.group(0), new_block)
    text = "\n".join(replace_header(text.splitlines(), header)) + "\n"
    text = replace_def(text, cfg)

    open(path, "w", newline="").write(text)

    what = {
        "both": "all chars",
        "numbers": "numbers only",
        "others": "all but numbers",
    }[mode]
    print("Updated %s (%d glyphs, %s)" % (cfg["file"], cfg["count"], what))


def build_parser():
    parser = argparse.ArgumentParser(
        formatter_class=argparse.RawDescriptionHelpFormatter,
        description="Regenerate preenFM3 fonts from a TTF/OTF.",
        epilog="Bundled fonts:\n"
        "  scripts/fonts/RobotoMono-Thin.ttf\n"
        "  scripts/fonts/RobotoMono-Light.ttf\n"
        "  scripts/fonts/RobotoMono-Regular.ttf\n"
        "  scripts/fonts/RobotoMono-Medium.ttf\n"
        "  scripts/fonts/DroidSansMono-Regular.ttf\n"
        "  scripts/fonts/RedditMono-Regular.ttf",
    )
    group = parser.add_mutually_exclusive_group()
    group.add_argument(
        "-l", "--large", action="store_true", help="large font (FontLarge)"
    )
    group.add_argument(
        "-m", "--medium", action="store_true", help="medium font (FontLarge 10x16)"
    )
    group.add_argument("-s", "--small", action="store_true", help="small font")
    group.add_argument("-d", "--digit", action="store_true", help="segment digits")
    group.add_argument(
        "-all", "--all", dest="all", action="store_true", help="all three fonts"
    )
    parser.add_argument(
        "--rebuild",
        action="store_true",
        help="do not parse/preserve the old array; custom glyphs become blank",
    )
    content = parser.add_mutually_exclusive_group()
    content.add_argument(
        "-n",
        "--numbers",
        dest="mode",
        action="store_const",
        const="numbers",
        help="regenerate only 0-9 . + - * / (other glyphs kept)",
    )
    content.add_argument(
        "-a",
        "--all-but-numbers",
        dest="mode",
        action="store_const",
        const="others",
        help="regenerate every glyph except 0-9 . + - * /",
    )
    parser.set_defaults(mode="both")
    parser.add_argument(
        "--font",
        metavar="PATH",
        help="TTF/OTF to rasterize (required)",
    )
    parser.add_argument(
        "--threshold",
        metavar="N",
        type=int,
        default=THRESHOLD,
        help="pixel coverage cut-off 1..255; higher = thinner [%(default)s]",
    )
    return parser


def main():
    parser = build_parser()
    args = parser.parse_args()
    if (
        not (args.large or args.medium or args.small or args.digit or args.all)
        or not args.font
    ):
        parser.print_help()
        return 1
    if not 1 <= args.threshold <= 255:
        parser.error("--threshold must be between 1 and 255")

    if args.all:
        targets = ["large", "small", "digit"]
    elif args.medium:
        targets = ["medium"]
    elif args.small:
        targets = ["small"]
    elif args.digit:
        targets = ["digit"]
    else:
        targets = ["large"]

    font_path = args.font
    if not os.path.isabs(font_path) and not os.path.isfile(font_path):
        font_path = os.path.join(ROOT, font_path)
    if not os.path.isfile(font_path):
        sys.exit("Font not found: %s" % font_path)

    for target in targets:
        process_target(target, font_path, args.threshold, args.rebuild, args.mode)


if __name__ == "__main__":
    sys.exit(main())
