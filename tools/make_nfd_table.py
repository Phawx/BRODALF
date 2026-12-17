#!/usr/bin/env python3
"""Writes src/nfd_table.h: what bd_nfd (src/util.c) needs to give a name in
its decomposed Unicode form (NFD), so a name typed in one form compares
equal to the same name typed in the other (critique 0.23.0, U51 and U218).

    python3 tools/make_nfd_table.py > src/nfd_table.h

Made from Python's unicodedata (no library is added to BRODALF). The tables
cover the Basic Multilingual Plane, where every precomposed letter of a
living script is: Latin with its extended blocks (Vietnamese too), Greek,
Cyrillic, Hebrew presentation forms, Japanese kana with their voicing marks
and so on. Hangul syllables are not listed: bd_nfd splits them by the
formula the Unicode standard gives.
"""
import sys
import unicodedata

HANGUL = range(0xAC00, 0xD7A4)


def full(cp):
    return unicodedata.normalize("NFD", chr(cp))


def main():
    rows = []
    for cp in range(0x80, 0x10000):
        if cp in HANGUL or 0xD800 <= cp <= 0xDFFF:
            continue
        d = full(cp)
        if d == chr(cp):
            continue
        cps = [ord(c) for c in d]
        if any(c > 0xFFFF for c in cps):
            continue  # a few CJK compatibility ideographs: left as they are
        rows.append([cp] + cps)
    width = max(len(r) for r in rows)
    # The widest decomposition (in UTF-8 bytes) for each byte of the letter
    # it comes from: bd_nfd's buffer is sized by it.
    ratio = max(len(full(r[0]).encode()) / len(chr(r[0]).encode()) for r in rows)
    ccc = []
    for cp in range(0x10000):
        if 0xD800 <= cp <= 0xDFFF:
            continue
        c = unicodedata.combining(chr(cp))
        if c:
            if ccc and ccc[-1][1] == cp - 1 and ccc[-1][2] == c:
                ccc[-1][1] = cp
            else:
                ccc.append([cp, cp, c])
    out = sys.stdout
    out.write("/* Made by tools/make_nfd_table.py from Unicode %s (Python's unicodedata);\n"
              " * do not edit by hand. What bd_nfd (util.c) needs to give a name in its\n"
              " * decomposed form (NFD), so a name typed in another Unicode form is found\n"
              " * (critique 0.23.0, U51 and U218). */\n\n" % unicodedata.unidata_version)
    out.write("/* A decomposition is at most %d code points; it is at most %d times as\n"
              " * long in UTF-8 as the letter it comes from. */\n" % (width - 1, int(ratio + 0.999)))
    out.write("#define BD_NFD_WIDTH %d\n#define BD_NFD_GROWTH %d\n\n" % (width - 1, int(ratio + 0.999)))
    out.write("/* Each precomposed letter of the Basic Multilingual Plane (Hangul\n"
              " * syllables aside) and its full canonical decomposition, sorted by\n"
              " * code point. */\n")
    out.write("static const unsigned short BD_NFD_TABLE[][%d] = {\n" % (width + 0))
    cells = ["{" + ", ".join("0x%04X" % v for v in r + [0] * (width - len(r))) + "}" for r in rows]
    for i in range(0, len(cells), 2):
        out.write("    " + ", ".join(cells[i:i + 2]) + ",\n")
    out.write("};\n\n")
    out.write("/* The canonical combining class of every mark that has one (first and\n"
              " * last code point, class), sorted: marks after a letter are put in this\n"
              " * order, so marks typed in another order compare equal. */\n")
    out.write("static const unsigned short BD_CCC_TABLE[][3] = {\n")
    cells = ["{0x%04X, 0x%04X, %d}" % tuple(r) for r in ccc]
    for i in range(0, len(cells), 3):
        out.write("    " + ", ".join(cells[i:i + 3]) + ",\n")
    out.write("};\n")


main()
