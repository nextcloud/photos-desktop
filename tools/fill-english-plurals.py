#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""Fill the English plural forms in i18n/photos_en.ts after `cmake --build build --target update_translations`.

"%n item(s)" becomes "%n item" / "%n items"; "Delete %n Items…" becomes "Delete %n Item…" / "Delete %n Items…".
Messages that already have forms are left alone."""
import re
import sys

path = sys.argv[1] if len(sys.argv) > 1 else "i18n/photos_en.ts"
text = open(path, encoding="utf-8").read()


def forms(source):
    if "(s)" in source:
        return source.replace("(s)", ""), source.replace("(s)", "s")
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
open(path, "w", encoding="utf-8").write(text)
