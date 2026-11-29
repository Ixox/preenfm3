#!/usr/bin/env python3
"""Regenerate preenFM3 fonts from a TTF/OTF.

Targets (one is required):
  -l      large font (Font11x18)
  -s      small font (Font7x10)
  -d      segment digits (segmentFont)
  -all    large, small and digit

--font PATH is required.  Per-font parameters live in a `// font-params: ...`
line at the top of each target file.  The generator reads it, rasterises the
selected glyphs and rewrites the array, the FontDef initialiser and the params
line.

Examples:
  scripts/generate_font.py -s --font scripts/fonts/RobotoMono-Light.ttf
  scripts/generate_font.py -all --font scripts/fonts/DroidSansMono-Regular.ttf
  scripts/generate_font.py -d --font scripts/fonts/RobotoMono-Regular.ttf --threshold 80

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
        "array": "Font11x18",
        "def": "FontDef Font_11x18",
        "decl": "static const uint16_t Font11x18[] = {",
        "data": "Font11x18",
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
    "small": {
        "file": os.path.join("third_party", "fonts", "font_small.c"),
        "array": "Font7x10",
        "def": "FontDef Font_7x10",
        "decl": "static const uint16_t Font7x10[] = {",
        "data": "Font7x10",
        "width": 7,
        "height": 10,
        "count": 96,
        "stepX": 7,
        "stepY": 10,
        "size": 10,
        "xoff": 0,
        "baseline": 8,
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


def find_array(text, name):
    match = re.search(r"%s\s*\[\s*\]\s*=\s*\{(.*?)\n\};" % re.escape(name), text, re.S)
    if not match:
        sys.exit("%s array not found" % name)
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


def rasterize(font, cfg, lut):
    glyphs = []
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
            glyphs.append(rows)
        return glyphs

    for code in range(ASCII_START, ASCII_END + 1):
        img = Image.new("L", (width, height), 0)
        ImageDraw.Draw(img).text(
            (cfg["xoff"], cfg["baseline"]),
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
        glyphs.append(rows)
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


def process_target(target, font_path, threshold):
    cfg = dict(SPECS[target])
    path = os.path.join(ROOT, cfg["file"])
    if not os.path.isfile(path):
        sys.exit("Output not found: %s" % path)

    text = open(path, "r", newline="").read()
    cfg.update(read_params(text))
    custom_count = cfg["count"] - cfg["ascii_count"]
    if custom_count < 0:
        sys.exit("%s: count must be >= ascii_count" % target)

    match = find_array(text, cfg["array"])
    body = match.group(1)
    old_block = match.group(0)
    old_glyphs, old_comments = parse_glyphs(body, cfg["height"])
    if len(old_glyphs) < custom_count:
        sys.exit("%s: not enough glyphs to preserve" % target)

    lut = [255 if value >= threshold else 0 for value in range(256)]
    font = ImageFont.truetype(font_path, cfg["size"])
    generated = rasterize(font, cfg, lut)
    if len(generated) != cfg["ascii_count"]:
        sys.exit(
            "%s: generated %d glyphs, expected %d"
            % (target, len(generated), cfg["ascii_count"])
        )

    generated_comments = [
        old_comments[i] if i < len(old_comments) else ""
        for i in range(cfg["ascii_count"])
    ]
    custom_glyphs = old_glyphs[-custom_count:] if custom_count else []
    custom_comments = old_comments[-custom_count:] if custom_count else []

    new_glyphs = generated + custom_glyphs
    new_comments = generated_comments + custom_comments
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

    text = text.replace(old_block, new_block)
    text = "\n".join(replace_header(text.splitlines(), header)) + "\n"
    text = replace_def(text, cfg)
    open(path, "w", newline="").write(text)
    print("Updated %s (%d glyphs)" % (cfg["file"], cfg["count"]))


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
        "-l", "--large", action="store_true", help="large font (Font11x18)"
    )
    group.add_argument("-s", "--small", action="store_true", help="small font")
    group.add_argument("-d", "--digit", action="store_true", help="segment digits")
    group.add_argument(
        "-all", "--all", dest="all", action="store_true", help="all three fonts"
    )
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
    if not (args.large or args.small or args.digit or args.all) or not args.font:
        parser.print_help()
        return 1
    if not 1 <= args.threshold <= 255:
        parser.error("--threshold must be between 1 and 255")

    if args.all:
        targets = ["large", "small", "digit"]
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
        process_target(target, font_path, args.threshold)


if __name__ == "__main__":
    sys.exit(main())
