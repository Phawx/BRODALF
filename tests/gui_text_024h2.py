#!/usr/bin/env python3
"""Group h2 of the 0.24.0 fix check, the window app's side, checked in the
source (the window app is built and looked at under Windows in CI).

U99: a plugged-in drive whose encrypted copy of the database the open one
has no record of saving: the window app asks for the passphrase to tell
whose it is, and when it is not given still warns, with the recover offer,
as for a plain drive's copy from another line. German and Spanish too.

Usage: gui_text_024h2.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def has(text, what, where, name):
    if what not in text:
        bad("%s: %s does not have %r" % (name, where, what))


def body(name):
    """The text of one C function in gui/main.c."""
    m = re.search(r"\n(?:static )?[\w \*]+\b%s\([^;{]*\)\s*\{" % re.escape(name), main)
    if not m:
        bad("no function %s" % name)
        return ""
    depth, i = 0, m.end() - 1
    while i < len(main):
        if main[i] == "{":
            depth += 1
        elif main[i] == "}":
            depth -= 1
            if depth == 0:
                return main[m.start():i + 1]
        i += 1
    return ""


def translated(msgid_start, name):
    """Every language has a translation of the text that starts so."""
    for lang in ("de", "es"):
        po = read("gui", "lang", lang + ".po")
        i = po.find('msgid "' + msgid_start)
        if i < 0:
            i = po.find('"' + msgid_start)
        if i < 0:
            bad("%s: gui/lang/%s.po lacks %r" % (name, lang, msgid_start[:60]))
            continue
        j = po.find("msgstr", i)
        k = po.find("\n\n", j)
        if po[j:k].strip() in ('msgstr ""', ""):
            bad("%s: gui/lang/%s.po does not translate %r" % (name, lang, msgid_start[:60]))


# U99: the engine says when an encrypted copy cannot be told yet ...
api = read("include", "brodalf.h")
has(api, "int other_copy_locked;", "include/brodalf.h", "U99")
# ... and the window app acts on it: asks for the passphrase, looks again,
# and warns when it is not given.
offer = body("offer_drive_database")
has(offer, "dc.other_copy_locked", "offer_drive_database", "U99")
has(offer, "unlock_ui(why)", "offer_drive_database", "U99")
has(offer, "bd_media_catalog_compare(g_cat, id, &dc)", "offer_drive_database", "U99")
has(offer, "if (dc.newer || dc.other_copy || maybe)", "offer_drive_database", "U99")
has(offer, "has no record of saving: version", "offer_drive_database", "U99")
has(offer, "This drive may have another copy of this database: recover from it?", "offer_drive_database", "U99")
has(offer, "recover_copy(dc.path, 1)", "offer_drive_database", "U99")
for start in ("%ls holds an encrypted copy of this database that the open one has no record of saving. Enter",
              "%ls holds an encrypted copy of this database that the open one has no record of saving: version",
              "This drive may have another copy of this database: recover from it?"):
    translated(start, "U99")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
