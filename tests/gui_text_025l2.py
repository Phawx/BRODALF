#!/usr/bin/env python3
"""Helper l2 of the fixes for the 0.25.0 critique's Low findings, the
window app's side, checked in the source. Each block names the critique
finding.

25  an extra place's limit: when BRODALF's own files there fill it, the note
    after a backup says so and does not advise starring less
29  Encryption: files whose only copies are plain ones made before they were
    set are not said to wait for an encrypted copy, and the drives holding
    plain copies are named
47  Recover, picking among databases: a copy's save time is read from inside
    it; one that cannot be read is said as its file's date
57  the engine's line for a copy taken by another backup at the same time
Every new text has German and Spanish.

Usage: gui_text_025l2.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(SRC, "tools"))
import lang  # noqa: E402


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
failures = []
PO = {}
for code in ("de", "es"):
    PO[code] = {e.msgid: e for e in lang.read_po(os.path.join(SRC, "gui", "lang", code + ".po")) if not e.obsolete}


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def has(text, what, where, name):
    if what not in text:
        bad("%s: %s does not have %r" % (name, where, what))


def lacks(text, what, where, name):
    if what in text:
        bad("%s: %s still has %r" % (name, where, what))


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
    """German and Spanish have the text that starts so, translated."""
    for code in ("de", "es"):
        hits = [e for k, e in PO[code].items() if k.startswith(msgid_start)]
        if not hits:
            bad("%s: gui/lang/%s.po lacks %r" % (name, code, msgid_start[:60]))
        elif not all(v for v in hits[0].msgstr.values()) or not hits[0].msgstr:
            bad("%s: gui/lang/%s.po does not translate %r" % (name, code, msgid_start[:60]))



# ---- 25 ----------------------------------------------------------------------------------------------
b = body("over_limit_note")
has(b, "bd_place_status_get", "over_limit_note", "25")
has(b, "ps.own_bytes + ps.next_db_bytes >= ps.limit_bytes", "over_limit_note", "25")
own = b[:b.find("return;")] if "return;" in b else ""
lacks(own, "star less", "over_limit_note's own-files note", "25")
translated(" Note: %lld starred file (%ls) is over the %ls limit you set for %ls, so it was not copied there. BRODALF's own", "25")

# ---- 29 ----------------------------------------------------------------------------------------------
b = body("fill_encrypt")
has(b, "es.files_waiting - es.files_plain_only", "fill_encrypt", "29")
has(b, "bd_encrypt_plain_media", "fill_encrypt", "29")
translated("%lld file has only plain copies, made before you chose to encrypt it", "29")
translated("%lld plain copy made before you chose to encrypt it stays on a drive, readable by anyone who has the drive: %ls. "
           "BRODALF never deletes anything on a drive.", "29")

# ---- 47 ----------------------------------------------------------------------------------------------
b = body("pick_found")
has(b, 'c->known ? T(L"%ls\\nSaved %ls, %ls (%ls), on %ls")', "pick_found", "47")
has(b, 'T(L"%ls\\nFile dated %ls, %ls (%ls), on %ls")', "pick_found", "47")
has(body("found_settle"), "f->known = t->saved_ms > 0;", "found_settle", "47")
translated("%ls\nFile dated %ls, %ls (%ls), on %ls", "47")

# ---- 57 ----------------------------------------------------------------------------------------------
has(main, '"the copy of %p was gone from the drive before it got its name', "g_core_lines", "57")
translated("The copy of %ls was gone from the drive before it got its name", "57")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
