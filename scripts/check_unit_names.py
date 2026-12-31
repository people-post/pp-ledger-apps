#!/usr/bin/env python3
"""The names of amounts' units are held once, in the catalogs' common.unit.* texts (AD011).

  python3 scripts/check_unit_names.py

Every screen takes the native token's unit ("PP token") and the smallest unit ("base unit") through
src/core/UnitNames.h, which reads them from the catalog, so changing one there changes it everywhere. The check fails
on either name spelled in a string literal of any source under src/ (tests aside: they check what the screens say),
in the text of a view (assets/views/*.rml, its comments aside), or in any English catalog text but common.unit.*'s (a
sentence takes the unit as a placeholder). It also fails on "credit" in any of them: the apps call no unit a credit.
Exit 0 when clean.
"""

import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
ENGLISH = ROOT / "assets" / "locales" / "en.json"
NAMES = re.compile(r"pp\s*tokens?|base\s+units?|(?<![\w_])credits?(?![\w_])", re.IGNORECASE)
LITERAL = re.compile(r'"(?:[^"\\\n]|\\.)*"')
COMMENT = re.compile(r"<!--.*?-->", re.DOTALL)


def source_problems(path):
    problems = []
    in_block = False
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        code = line
        if in_block:
            end = code.find("*/")
            if end < 0:
                continue
            code = code[end + 2 :]
            in_block = False
        # Comments are prose about the units, not text a screen shows.
        code = re.sub(r"/\*.*?\*/", "", code)
        start = code.find("/*")
        if start >= 0:
            code = code[:start]
            in_block = True
        # A "//" outside every literal starts a comment.
        blanked = LITERAL.sub(lambda m: '"' + " " * (len(m.group(0)) - 2) + '"', code)
        cut = blanked.find("//")
        if cut >= 0:
            code = code[:cut]
        for literal in LITERAL.findall(code):
            if NAMES.search(literal):
                problems.append(f"{path.relative_to(ROOT)}:{number}: {literal}")
    return problems


def view_problems(path):
    text = COMMENT.sub(lambda m: "\n" * m.group(0).count("\n"), path.read_text(encoding="utf-8"))
    problems = []
    for number, line in enumerate(text.splitlines(), 1):
        if NAMES.search(line):
            problems.append(f"{path.relative_to(ROOT)}:{number}: {line.strip()}")
    return problems


def main():
    problems = []
    for path in sorted((ROOT / "src").rglob("*")):
        if path.suffix not in (".cpp", ".h") or "tests" in path.relative_to(ROOT).parts:
            continue
        problems += source_problems(path)
    for path in sorted((ROOT / "assets" / "views").glob("*.rml")):
        problems += view_problems(path)
    for key, text in json.loads(ENGLISH.read_text(encoding="utf-8"))["strings"].items():
        if NAMES.search(text) and not (key.startswith("common.unit.") and "credit" not in text.lower()):
            problems.append(f"{ENGLISH.relative_to(ROOT)}: {key}: {text}")
    if problems:
        print("unit names: spelled outside common.unit.* (take kNativeUnit / kBaseUnit from src/core/UnitNames.h):")
        for problem in problems:
            print("  " + problem)
        return 1
    print("unit names: ok (held in the catalogs' common.unit.*)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
