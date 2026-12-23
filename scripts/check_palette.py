#!/usr/bin/env python3
"""Every colour in the views and their styles comes from the palette at the top of assets/themes/apps.rcss.

  python3 scripts/check_palette.py

The palette is the comment that starts "/* Palette.": one "<name> #rrggbb <what it is for>" line per colour. The
check fails on a colour written anywhere else in assets/themes/*.rcss or assets/views/*.rml that is not a palette
value (hex, rgb()/rgba()/hsl()/hsla(), or a colour keyword), and on a palette entry nothing uses. Exit 0 when clean.

Only declarations are read: the bodies of style rules, and in views their style="..." and data-attr-style="..."
attributes and <style> blocks; and the expressions of data-style-<property>="..." (a hex or a colour function in
them, and for a colour property a quoted word such as 'red'). A selector is never read, so an id such as #add-row or
#fee is not taken for a colour.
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
HEX = re.compile(r"(?<![\w-])#[0-9a-fA-F]{3,8}(?![\w-])")
FUNCTION = re.compile(r"\b(?:rgba?|hsla?)\s*\(", re.IGNORECASE)
# A colour property given a word: allowed are these words, which name no colour of their own.
COLOUR_WORD = re.compile(r"\b((?:background-|border-(?:top-|right-|bottom-|left-)?|outline-|image-)?color)\s*:\s*"
                         r"([a-zA-Z]+)\s*(?:[;\"]|$)")
NOT_A_COLOUR = {"transparent", "inherit", "initial", "currentcolor"}
COMMENT = re.compile(r"/\*.*?\*/", re.DOTALL)
# A rule's body: braces with no brace inside, so an @media block's own braces never count, only its rules'.
RULE_BODY = re.compile(r"\{([^{}]*)\}")
STYLE_ATTRIBUTE = re.compile(r"\bstyle\s*=\s*\"([^\"]*)\"")
# A data-bound property: data-style-color="ok ? '#047857' : '#b91c1c'".
DATA_STYLE = re.compile(r"\bdata-style-([\w-]+)\s*=\s*\"([^\"]*)\"")
QUOTED_WORD = re.compile(r"'([a-zA-Z]+)'")
STYLE_ELEMENT = re.compile(r"<style\b[^>]*>(.*?)</style>", re.DOTALL | re.IGNORECASE)


def declarations(text, is_view):
    """(offset, text) of each run of declarations in a file whose comments are blanked."""
    sheets = [(m.start(1), m.group(1)) for m in STYLE_ELEMENT.finditer(text)] if is_view else [(0, text)]
    for start, sheet in sheets:
        for m in RULE_BODY.finditer(sheet):
            yield start + m.start(1), m.group(1)
    if is_view:
        for m in STYLE_ATTRIBUTE.finditer(text):
            yield m.start(1), m.group(1)


def data_styles(text):
    """(offset, expression, property) of each data-style-<property> attribute in a view."""
    for m in DATA_STYLE.finditer(text):
        yield m.start(2), m.group(2), m.group(1)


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
        def hexes_and_functions(offset, block):
            for m in HEX.finditer(block):
                value = m.group(0).lower()
                if value in values:
                    used.add(value)
                else:
                    problems.append(f"{name}:{line_of(text, offset + m.start())}: {m.group(0)} is not in the palette")
            for m in FUNCTION.finditer(block):
                problems.append(f"{name}:{line_of(text, offset + m.start())}: write a palette value (#rrggbb), "
                                f"not {m.group(0)}")

        is_view = path.suffix == ".rml"
        for offset, block in declarations(text, is_view):
            hexes_and_functions(offset, block)
            for m in COLOUR_WORD.finditer(block):
                if m.group(2).lower() not in NOT_A_COLOUR:
                    problems.append(f"{name}:{line_of(text, offset + m.start())}: {m.group(1)}: {m.group(2)} is not "
                                    f"in the palette")
        for offset, expression, prop in data_styles(text) if is_view else []:
            hexes_and_functions(offset, expression)
            if prop.endswith("color"):
                for m in QUOTED_WORD.finditer(expression):
                    if m.group(1).lower() not in NOT_A_COLOUR:
                        problems.append(f"{name}:{line_of(text, offset + m.start())}: data-style-{prop}: "
                                        f"'{m.group(1)}' is not in the palette")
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
