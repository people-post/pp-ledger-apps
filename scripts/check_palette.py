#!/usr/bin/env python3
"""Every colour in the views and their styles comes from the palette at the top of assets/themes/apps.rcss.

  python3 scripts/check_palette.py

The palette is the comment that starts "/* Palette.": one "<name> #rrggbb <what it is for>" line per colour. The
check fails on a colour written anywhere else in assets/themes/*.rcss or assets/views/*.rml that is not a palette
value (hex, rgb()/rgba()/hsl()/hsla(), or a colour keyword), and on a palette entry nothing uses. Exit 0 when clean.
"""

import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(
    subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True, check=True,
                   cwd=pathlib.Path(__file__).parent).stdout.strip())
PALETTE_FILE = ROOT / "assets/themes/apps.rcss"

ENTRY = re.compile(r"^\s*([a-z][a-z0-9-]*)\s+(#[0-9a-fA-F]{6})\s+\S")
HEX = re.compile(r"#[0-9a-fA-F]{3,8}\b")
FUNCTION = re.compile(r"\b(?:rgba?|hsla?)\s*\(", re.IGNORECASE)
# A colour property given a word: allowed are these words, which name no colour of their own.
COLOUR_WORD = re.compile(r"\b((?:background-|border-(?:top-|right-|bottom-|left-)?|outline-|image-)?color)\s*:\s*"
                         r"([a-zA-Z]+)\s*[;}\"]")
NOT_A_COLOUR = {"transparent", "inherit", "initial", "currentcolor"}
COMMENT = re.compile(r"/\*.*?\*/", re.DOTALL)


def read_palette(text):
    start = text.find("/* Palette.")
    if start < 0:
        sys.exit(f"{PALETTE_FILE.relative_to(ROOT)}: no '/* Palette.' comment")
    block = text[start:text.index("*/", start)]
    palette = {}
    for line in block.splitlines():
        m = ENTRY.match(line)
        if m:
            value = m.group(2).lower()
            if value in palette.values():
                sys.exit(f"palette: {value} is listed twice")
            palette[m.group(1)] = value
    if not palette:
        sys.exit("palette: no entries")
    return palette


def line_of(text, index):
    return text.count("\n", 0, index) + 1


def main():
    palette = read_palette(PALETTE_FILE.read_text())
    values = set(palette.values())
    used = set()
    problems = []
    files = sorted((ROOT / "assets/themes").glob("*.rcss")) + sorted((ROOT / "assets/views").glob("*.rml"))
    for path in files:
        raw = path.read_text()
        # Comments (the palette among them) are blanked, keeping offsets so line numbers stay true.
        text = COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), raw)
        name = path.relative_to(ROOT)
        for m in HEX.finditer(text):
            value = m.group(0).lower()
            if value in values:
                used.add(value)
            else:
                problems.append(f"{name}:{line_of(text, m.start())}: {m.group(0)} is not in the palette")
        for m in FUNCTION.finditer(text):
            problems.append(f"{name}:{line_of(text, m.start())}: write a palette value (#rrggbb), not {m.group(0)}")
        for m in COLOUR_WORD.finditer(text):
            if m.group(2).lower() not in NOT_A_COLOUR:
                problems.append(f"{name}:{line_of(text, m.start())}: {m.group(1)}: {m.group(2)} is not in the palette")
    for entry, value in palette.items():
        if value not in used:
            problems.append(f"palette: {entry} {value} is not used; remove it")
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} problem(s); the palette is the '/* Palette.' comment in "
              f"{PALETTE_FILE.relative_to(ROOT)}")
        return 1
    print(f"palette ok: {len(palette)} colours, {len(files)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
