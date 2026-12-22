#!/usr/bin/env python3
"""Second round of the fixes for the 0.26.0 critique, helper h: the window
app's side. Each block is named by the round's number.

h1   a wiped drive whose disk was set up as a new one is said so, once, and
     "set it up again" is not offered at a place where another drive is now.
h3   the question before a drive is marked lost counts copies that count.
h5   a restore says when the drive its files are only on looks wiped, and the
     engine's line for it has words in the window.

New texts have a German and a Spanish translation.
Usage: gui_text_026h.py <source folder>
"""
import json
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def c_strings(text):
    """The C string literals in text, adjacent ones joined, unescaped."""
    def one(s):
        return json.loads('"%s"' % re.sub(r"\\x([0-9A-Fa-f]{4})", r"\\u\1", s).replace("\\'", "'"))
    return "".join(one(s) for s in re.findall(r'L?"((?:[^"\\]|\\.)*)"', text))


main = read("gui", "main.c")
backup = read("src", "backup.c")


def table(name):
    block = main[main.index(name + "[] = {"):]
    block = block[:block.index("\n};")]
    out = []
    for m in re.finditer(r'\{\s*((?:"(?:[^"\\]|\\.)*"\s*)+),\s*(NULL|N_\(\s*((?:L"(?:[^"\\]|\\.)*"\s*)+)\))', block):
        out.append((c_strings(m.group(1)), c_strings(m.group(3)) if m.group(3) else None))
    return out


lines = table("g_core_lines")


def core_match(pat, msg):
    """gui/main.c core_match: %p %s %n %e take one or more characters."""
    if not pat:
        return not msg
    if pat[0] == "%" and len(pat) > 1 and pat[1] in "psne":
        for n in range(1, len(msg) + 1):
            if pat[1] == "n" and not msg[n - 1].isdigit():
                break
            if core_match(pat[2:], msg[n:]):
                return True
        return False
    return bool(msg) and pat[0] == msg[0] and core_match(pat[1:], msg[1:])


def po_entries(po):
    """msgid (or msgid, msgid_plural) -> list of translations."""
    text = read("gui", "lang", po)
    out = {}
    for block in text.split("\n\n"):
        m = re.search(r'^msgid ((?:".*"\n?)+)', block, re.M)
        if not m:
            continue
        mid = c_strings(m.group(1))
        p = re.search(r'^msgid_plural ((?:".*"\n?)+)', block, re.M)
        if p:
            mid = (mid, c_strings(p.group(1)))
        out[mid] = [c_strings(t) for t in re.findall(r'^msgstr(?:\[\d\])? ((?:".*"\n?)+)', block, re.M)]
    return out


PO = {po: po_entries(po) for po in ("de.po", "es.po")}


def translated(what, msgid):
    for po, entries in PO.items():
        tr = entries.get(msgid)
        if not tr or not all(tr):
            bad("%s: %s has no translation of %r" % (what, po, msgid))


def check(what, msg, entries, word, lacks=None):
    hit = next(((p, say) for p, say in entries if core_match(p, msg)), None)
    if not hit:
        bad("%s: the window app has no words for %r" % (what, msg))
        return
    if not hit[1] or word not in hit[1] or (lacks and lacks in hit[1]):
        bad("%s: %r is matched by %r" % (what, msg, hit))
        return
    translated(what, hit[1])


def tn_pairs(text):
    return [(c_strings(m.group(1)), c_strings(m.group(2)))
            for m in re.finditer(r'TN\([^,]+,\s*((?:L"(?:[^"\\]|\\.)*"\s*)+),\s*((?:L"(?:[^"\\]|\\.)*"\s*)+)\)', text)]


TN = tn_pairs(main)
TEXTS = set(c_strings(m.group(1)) for m in re.finditer(r'\b(?:T|N_)\(\s*((?:L"(?:[^"\\]|\\.)*"\s*)+)\)', main))


def func(name):
    """The body of the function name in gui/main.c."""
    m = re.search(r"^static [^\n;]*\b%s\([^;{]*\)\n\{\n(.*?)^\}" % re.escape(name), main, re.M | re.S)
    if not m:
        bad("no function %s in gui/main.c" % name)
        return ""
    return m.group(1)


def text(what, msgid):
    if (msgid not in TN) if isinstance(msgid, tuple) else msgid not in TEXTS:
        bad("%s: the window app does not say %r" % (what, msgid))
    else:
        translated(what, msgid)


def has(what, code, where, why):
    if code not in where:
        bad("%s: %s" % (what, why))


# ---- h1
text("h1", "Its copies are gone: its disk was wiped and is your drive %ls now. Mark this one lost in Drives... to have it out of the way.")
text("h1", "it was wiped, and its disk is your drive %ls now: mark this one lost")
has("h1", "if (d->uncounted == 5 && d->wiped_new) {", func("drive_problems"), "the Drives list still says to set it up again")
has("h1", "|| d->uncounted != 5 || *d->wiped_place ||", func("wiped_here"), "the first page offers to set up a disk that is another drive now")

# ---- h3
text("h3", ("%ls file will have no copy that counts on any other drive until then.\n",
            "%ls files will have no copy that counts on any other drive until then.\n"))

# ---- h5
for m, words in (("R/a.txt: restored the version from before; the newer one is only on drives marked lost or broken, or found wiped",
                  "found wiped"),
                 ("R/a.txt: restored the version from 2026-12-01 10:00; the newer one is only on drives marked lost or broken, or found wiped",
                  "found wiped")):
    check("h5", m, lines, words)
# Without a wiped drive the words are the ones from before.
check("h5", "R/a.txt: restored the version from before; the newer one is only on drives marked lost or broken", lines,
      "only on drives marked lost", "wiped")
has("h5", "or found wiped", backup, "the engine does not say so")
text("h5", "A drive that looks wiped counts among them: nothing comes back from it.")
if main.count("wiped_among()") < 3 or "bd_drives_wiped(g_cat)" not in func("wiped_among"):
    bad("h5: the restore, or the question before it, does not name a drive that looks wiped")
text("h5", "Drive looks wiped: this copy is gone")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all good")
