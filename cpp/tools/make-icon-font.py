#!/usr/bin/env python3
"""Builds the C++ app's icon font: the Material Design Icons glyphs it uses, as a small subset.

The Java app draws its icons with ikonli's Material Design Icons pack (font version 5.8.55). This script takes the
webfont and the name -> code point table from that same jar, keeps only the glyphs listed in
cpp/src/ui/icons/mdi-names.txt and writes

  cpp/src/ui/icons/materialdesignicons-subset.ttf   the subset font (embedded as a Qt resource)
  cpp/src/ui/icons/mdi_table.inc                     {"mdi2f-folder", 0xF024B}, ... sorted by name (ui/mdi.h)

To add an icon: put its ikonli name ("mdi2x-...", as in the Java code) in mdi-names.txt and run

  python3 -m venv /tmp/venv && /tmp/venv/bin/pip install fonttools
  /tmp/venv/bin/python cpp/tools/make-icon-font.py [--jar path/to/ikonli-materialdesign2-pack-12.3.1.jar]

The jar is looked up in ~/.m2 when --jar is not given (download it from Maven Central:
https://repo1.maven.org/maven2/org/kordamp/ikonli/ikonli-materialdesign2-pack/12.3.1/). Licence: the font is Apache 2.0
(cpp/src/ui/icons/LICENSE-materialdesignicons.txt).
"""

import argparse
import io
import pathlib
import re
import struct
import sys
import zipfile

from fontTools import subset
from fontTools.ttLib import TTFont

FONT = "META-INF/resources/materialdesignicons2/5.8.55/fonts/materialdesignicons-webfont.ttf"
ENUMS = re.compile(r"org/kordamp/ikonli/materialdesign2/MaterialDesign[A-Z]\.class")
NAME = re.compile(r"mdi2[a-z]-[a-z0-9-]+")
FAMILY = "fileEm MDI"  # ui/mdi.cpp asks for it
HEX = re.compile(r"[0-9A-F]{4,6}")

HERE = pathlib.Path(__file__).resolve().parent
ICONS = HERE.parent / "src" / "ui" / "icons"


def find_jar():
    root = pathlib.Path.home() / ".m2" / "repository" / "org" / "kordamp" / "ikonli" / "ikonli-materialdesign2-pack"
    jars = sorted(root.glob("*/ikonli-materialdesign2-pack-*.jar"))
    if not jars:
        sys.exit("ikonli-materialdesign2-pack jar not found in ~/.m2: pass --jar (download it from Maven Central)")
    return jars[-1]


def class_strings(data):
    """The String constants of a class file, in constant pool order."""
    count = struct.unpack_from(">H", data, 8)[0]
    pos, i = 10, 1
    utf8, strings = {}, []
    sizes = {3: 4, 4: 4, 7: 2, 9: 4, 10: 4, 11: 4, 12: 4, 15: 3, 16: 2, 17: 4, 18: 4, 19: 2, 20: 2}
    while i < count:
        tag = data[pos]
        pos += 1
        if tag == 1:
            n = struct.unpack_from(">H", data, pos)[0]
            utf8[i] = data[pos + 2:pos + 2 + n].decode("utf-8", "replace")
            pos += 2 + n
        elif tag == 8:
            strings.append(struct.unpack_from(">H", data, pos)[0])
            pos += 2
        elif tag in (5, 6):
            pos += 8
            i += 1  # longs and doubles take two slots
        elif tag in sizes:
            pos += sizes[tag]
        else:
            raise ValueError(f"unknown constant pool tag {tag}")
        i += 1
    return [utf8[s] for s in strings]


def ikonli_table(jar):
    """ikonli's own name -> code point table: each enum constant is built from ("mdi2a-...", "F004D")."""
    table = {}
    for entry in jar.namelist():
        if ENUMS.fullmatch(entry):
            strings = class_strings(jar.read(entry))
            for name, code in zip(strings, strings[1:]):
                if NAME.fullmatch(name) and HEX.fullmatch(code):
                    table[name] = int(code, 16)
    return table


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--jar", type=pathlib.Path, help="ikonli-materialdesign2-pack jar")
    args = parser.parse_args()
    jar_path = args.jar or find_jar()

    names = []
    for line in (ICONS / "mdi-names.txt").read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            names.append(line)
    names = sorted(set(names))

    with zipfile.ZipFile(jar_path) as jar:
        table = ikonli_table(jar)
        font_bytes = jar.read(FONT)

    font = TTFont(io.BytesIO(font_bytes))
    cmap = font.getBestCmap()
    errors = []
    codes = {}
    for name in names:
        code = table.get(name)
        if code is None:
            errors.append(f"{name}: not in the ikonli pack")
            continue
        glyph = cmap.get(code)
        # the font names its glyphs after the icon: a cross-check of ikonli's table
        if glyph != name[6:]:
            errors.append(f"{name}: U+{code:X} is the glyph {glyph!r} in the font")
            continue
        codes[name] = code
    if errors:
        sys.exit("\n".join(errors))

    options = subset.Options()
    options.layout_features = []
    options.hinting = False
    options.name_IDs = ["*"]
    options.notdef_outline = True
    sub = subset.Subsetter(options)
    sub.populate(unicodes=sorted(codes.values()))
    sub.subset(font)
    # the webfont's hmtx gives every glyph a left side bearing of 0 although its outline starts further right;
    # FreeType trusts hmtx and draws the glyphs shifted left: set each bearing to the outline's left edge
    glyf, hmtx = font["glyf"], font["hmtx"]
    for name in font.getGlyphOrder():
        glyph = glyf[name]
        if glyph.numberOfContours != 0:
            glyph.recalcBounds(glyf)
            hmtx[name] = (hmtx[name][0], glyph.xMin)

    # a family name of its own, so an installed Material Design Icons font of another version is never picked
    for record in font["name"].names:
        if record.nameID in (1, 4, 16):
            record.string = FAMILY
        elif record.nameID == 6:
            record.string = FAMILY.replace(" ", "")
    font.recalcTimestamp = False  # the same input gives the same file
    font.save(ICONS / "materialdesignicons-subset.ttf")

    lines = [
        "// Generated by cpp/tools/make-icon-font.py from mdi-names.txt and the ikonli-materialdesign2 pack: do not edit.",
        "// The Material Design Icons (5.8.55) the app uses, by their ikonli name, sorted; the glyphs are in",
        "// materialdesignicons-subset.ttf.",
    ]
    lines += [f'{{"{name}", 0x{codes[name]:X}}},' for name in names]
    (ICONS / "mdi_table.inc").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{len(names)} icons from {jar_path.name}")


if __name__ == "__main__":
    main()
