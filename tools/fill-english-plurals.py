#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""Fill the English plural forms in i18n/photos_en.ts after `cmake --build build --target update_translations`.

"%n item(s)" becomes "%n item" / "%n items"; "Delete %n Items…" becomes "Delete %n Item…" / "Delete %n Items…".
Messages that already have forms are left alone; pass --fix to also correct "-ys" forms written earlier."""
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
path = args[0] if args else "i18n/photos_en.ts"
text = open(path, encoding="utf-8").read()


# Irregular plurals (testdata: "%n person(s)" read "4 persons").
IRREGULAR = {"person(s)": "people"}


def forms(source):
    for word, plural in IRREGULAR.items():
        if word in source:
            return source.replace(word, word[:-3]), source.replace(word, plural)
    if "(s)" in source:
        # "memory(s)" → "memories", "day(s)" → "days".
        plural = re.sub(r"(?<=[^aeiou])y\(s\)", "ies", source).replace("(s)", "s")
        return source.replace("(s)", ""), plural
    return source.replace("Items", "Item").replace("items", "item"), source


def fill(match):
    source = match.group(1)
    comment = match.group(2) or ""
    singular, plural = forms(source)
    return (f'<message numerus="yes">\n        <source>{source}</source>\n{comment}        <translation>\n'
            f'            <numerusform>{singular}</numerusform>\n            <numerusform>{plural}</numerusform>\n'
            f'        </translation>\n    </message>')


text = re.sub(r'<message numerus="yes">\s*<source>([^<]*)</source>\s*(\s*<comment>[^<]*</comment>\n)?\s*<translation type="unfinished">.*?</translation>\s*</message>',
              fill, text, flags=re.S)
if "--fix" in sys.argv:
    text = re.sub(r"(<numerusform>[^<]*?[^aeiou<\s])ys\b", r"\1ies", text)
    text = re.sub(r"(<numerusform>[^<]*?)\bpersons\b", r"\1people", text)
open(path, "w", encoding="utf-8").write(text)
