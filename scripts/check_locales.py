#!/usr/bin/env python3
"""The apps' catalogs (assets/locales/*.json) agree with each other and with the views (DESIGN.md, "Languages").

  python3 scripts/check_locales.py

Each catalog is {"schema_version": 1, "locale": <its file's name>, "strings": {key: text}}. The check fails on:
a catalog of another shape; a key one catalog has and another lacks (en.json is the source of the keys, and every
catalog holds them all); a key whose {placeholders} differ between catalogs; a text holding "{{" (a catalog is plain
text: only the view's own bindings bind); a {{i18n:key}} in a view (assets/views/*.rml) that en.json lacks; and a token where it would not read as text: in a
data-* attribute (an expression), in an attribute not in double quotes, or, for a text with {placeholders}, in any
attribute (only element text binds); and a key the C++ asks for (`.text("key"` or `tr("key"`, or `counted("key"` and its .one and .other, in src/, tests aside) that
en.json lacks.
Keys under "op." are pp-ledger's summary phrases: their English is the library's own (summaryKeys()), so en.json holds
none and another catalog may; whether a catalog has every one, with the library's placeholders, is the C++ test
src/core/tests/summary_words_test.cpp, which links the library.
Exit 0 when clean.
"""

import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LOCALES = ROOT / "assets" / "locales"
VIEWS = ROOT / "assets" / "views"
SOURCES = ROOT / "src"
LIBRARY = "op."  # pp-ledger's summary phrases (see above)
CODE_KEY = re.compile(r'(?:\.text|\btr)\(\s*"([A-Za-z0-9_.]+)"')
COUNTED_KEY = re.compile(r'\bcounted\(\s*"([A-Za-z0-9_.]+)"')
PLACEHOLDER = re.compile(r"\{([A-Za-z_][A-Za-z0-9_.]*)\}")
TOKEN = re.compile(r"\{\{i18n:([^}]*)\}\}")
TAG = re.compile(r"""<[^!?/](?:"[^"]*"|'[^']*'|[^>"'])*>""", re.S)  # a ">" in a quoted value ends no tag
ATTRIBUTE = re.compile(r"""([A-Za-z_:][-A-Za-z0-9_:.]*)\s*=\s*("[^"]*"|'[^']*'|[^\s>]+)""")


def read(path, problems):
    try:
        root = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        problems.append(f"{path.relative_to(ROOT)}: does not read: {error}")
        return None
    if not isinstance(root, dict) or root.get("schema_version") != 1 or root.get("locale") != path.stem:
        problems.append(f"{path.relative_to(ROOT)}: not schema 1 with locale \"{path.stem}\"")
        return None
    strings = root.get("strings")
    if not isinstance(strings, dict):
        problems.append(f"{path.relative_to(ROOT)}: no strings")
        return None
    for key, text in strings.items():
        if not key or not isinstance(text, str) or not text:
            problems.append(f"{path.relative_to(ROOT)}: \"{key}\" is not a text")
        elif "{{" in text:
            problems.append(f"{path.relative_to(ROOT)}: \"{key}\" holds \"{{{{\"")
    return {k: v for k, v in strings.items() if isinstance(v, str)}


def main():
    problems = []
    catalogs = {}
    for path in sorted(LOCALES.glob("*.json")):
        strings = read(path, problems)
        if strings is not None:
            catalogs[path.stem] = strings
    english = catalogs.get("en")
    if english is None:
        problems.append("assets/locales/en.json: missing, and it is the source of every key")
        english = {}
    for key in sorted(k for k in english if k.startswith(LIBRARY)):
        problems.append(f"assets/locales/en.json: \"{key}\" is a library phrase, whose English is the library's")
    for tag, strings in catalogs.items():
        if tag == "en":
            continue
        for key in sorted(set(english) - set(strings)):
            problems.append(f"assets/locales/{tag}.json: lacks \"{key}\"")
        for key in sorted(set(strings) - set(english)):
            if key.startswith(LIBRARY):
                continue
            problems.append(f"assets/locales/{tag}.json: \"{key}\" is not in en.json")
        for key in sorted(set(english) & set(strings)):
            if set(PLACEHOLDER.findall(english[key])) != set(PLACEHOLDER.findall(strings[key])):
                problems.append(f"assets/locales/{tag}.json: \"{key}\" has other placeholders than en.json's")
    for view in sorted(VIEWS.glob("*.rml")):
        text = view.read_text(encoding="utf-8")
        for number, line in enumerate(text.splitlines(), 1):
            for key in TOKEN.findall(line):
                if key not in english:
                    problems.append(f"{view.relative_to(ROOT)}:{number}: {{{{i18n:{key}}}}} is not in en.json")
        for tag in TAG.finditer(text):
            number = text.count("\n", 0, tag.start()) + 1
            for name, value in ATTRIBUTE.findall(tag.group(0)):
                for key in TOKEN.findall(value):
                    where = f"{view.relative_to(ROOT)}:{number}: {{{{i18n:{key}}}}} in {name}"
                    if name.startswith("data-"):
                        problems.append(f"{where}: a data-* attribute holds an expression, not text")
                    elif not value.startswith('"'):
                        problems.append(f"{where}: an attribute with a token is in double quotes")
                    elif PLACEHOLDER.search(english.get(key, "")):
                        problems.append(f"{where}: a text with placeholders binds only in element text")
    for source in sorted(SOURCES.rglob("*")):
        if source.suffix not in (".cpp", ".h") or "tests" in source.parts:
            continue
        for number, line in enumerate(source.read_text(encoding="utf-8").splitlines(), 1):
            for key in CODE_KEY.findall(line):
                if key not in english:
                    problems.append(f"{source.relative_to(ROOT)}:{number}: \"{key}\" is not in en.json")
            for key in COUNTED_KEY.findall(line):
                for form in (key + ".one", key + ".other"):
                    if form not in english:
                        problems.append(f"{source.relative_to(ROOT)}:{number}: \"{form}\" is not in en.json")
    if problems:
        print("\n".join(problems))
        return 1
    print(f"locales: ok ({', '.join(sorted(catalogs))}; {len(english)} keys)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
