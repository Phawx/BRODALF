#!/usr/bin/env python3
"""Helper d of the fixes to the 0.26.0 critique: the window app's side.
Each block is named by the critique's number ("0.25.0 ..." for its own).

6    a restore waits only for drives not marked lost or broken, says which
     files are on one, and calls no such file damaged or without a copy.
10, 11  the words about many changed files do not say "at once" (the count
     spans several scans), and say that backing up anyway accepts deletions.
13   the changed files' list has a button that restores all of them, as the
     command line's restore --changed does.
14, 32, 33, 64  the engine's new lines have words in the window.
95   the Restore tab and the question before a restore share their lines.
110  a restore with files still waiting is not called finished.
0.25.0 W18  the name of a file put beside another is the engine's.

New texts have a German and a Spanish translation.
Usage: gui_text_026d.py <source folder>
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
errs = table("g_core_errs")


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


def fill(fmt):
    fmt = re.sub(r"%ll[du]|%lld|%d|%zu", "17", fmt)
    return re.sub(r"%(\.\*)?s", "/home/me/Some folder", fmt)


def check(what, msg, entries, word, lacks=None):
    hit = next(((p, say) for p, say in entries if core_match(p, msg)), None)
    if not hit:
        bad("%s: the window app has no words for %r" % (what, msg))
        return
    if not hit[1] or word not in hit[1] or (lacks and lacks in hit[1]):
        bad("%s: %r is matched by %r" % (what, msg, hit))
        return
    translated(what, hit[1])


def logs_in(text):
    return [c_strings(m.group(1)) for m in re.finditer(r'bd_logf\(\s*log,\s*log_ctx,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', text)]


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


def tn(what, start):
    hit = [p for p in TN if p[0].startswith(start)]
    if not hit:
        bad("%s: the window app has no text that starts %r" % (what, start))
    for p in hit:
        translated(what, p)
    return hit


def has(what, code, where, why):
    if code not in where:
        bad("%s: %s" % (what, why))


# ---- 6: a restore after a drive died ends.
has("6", "j->offline = rs.files_offline - rs.files_retired;", main, "files only on lost drives still count as waiting")
has("6", "waits = (s == BD_OK && (j->offline > 0 ||", main, "the restore that waits still waits for lost drives")
tn("6", "    (none: what is left, %lld file, is only on drives marked lost")
if func("waits_for_none") and main.count("waits_for_none(&") != 2:
    bad("6: the Restore tab and the question do not both say why no drive is waited for")
tn("6", " %lld file came back as an older version, because its newest contents are only on drives marked lost")
text("6", "The restore that waited for drives is done, but not every file is back: the line above says which are not, and why.")
for m in ("a/b.txt: restored the version from before; the newer one is only on drives marked lost or broken",
          "a/b.txt: restored the version from 2026-12-01 10:00; the newer one is only on drives marked lost or broken"):
    check("6", m, lines, "only on drives marked lost")

# ---- 10, 11: true words.
for t in list(TEXTS) + [x for p in TN for x in p]:
    if re.search(r"changed at once|deleted at once|many at once|all at once; their", t):
        bad("11: still says %r" % t[:120])
text("11", "Many files changed since the last backup")
if main.count("T(g_accept_deletions)") != 2:
    bad("11: the two questions do not both say that backing up anyway accepts the deletions")
if not [t for t in TEXTS if t.startswith("Backing up anyway also accepts the deletions")]:
    bad("11: no words for it")
for t in TEXTS:
    if t.startswith("Backing up anyway also accepts the deletions"):
        translated("11", t)

# ---- 13: all the changed files in one go.
text("13", "Restore all of these as they were...")
has("13", "IDC_TABLE_RESTORE_ALL", read("gui", "brodalf.rc"), "the table's dialog has no such button")
has("13", "ro.changed_only = j->undo_changes;", main, "the restore job does not take the changed files")
has("13", "ro.changed_only = 1;", func("restore_selection_as"), "the plan before it is not of the changed files")
has("13", "restore_selection_as(1, 0, 1, 0)", func("restore_changed"), "the button restores something else")
has("13", "(!j->undo_changes || j->before_ms) && j->dest", main, "without a date it would be kept as the restore that waits, which cannot tell it from another")

# ---- 14, 32, 33, 64: the engine's lines.
for f in ("damaged on this PC, or changed with its dates kept: not copied (", "repaired: a good copy is back", "the copy found damaged was moved aside"):
    if not any(p.startswith(f) for p, _ in lines):
        bad("14: no words for the line %r" % f)
tn("14", " %lld file was not copied: its contents changed although")
tn("33", " %lld copy found damaged or missing by an earlier check was not read again now.")
engine = [c_strings(m.group(1)) for m in re.finditer(r'bd_fail(?:_io)?\([^;"]*((?:"(?:[^"\\]|\\.)*"\s*)+)', backup)]
for start, end, word in (("%s has no room for", "", "The others were restored"), ("no folder to restore to was given (its", "", "No folder"),
                         ("%s is a file, not a folder to restore to", "", "is a file"), ("%s cannot be a folder", "", "cannot be a folder")):
    f = next((x for x in engine if x.startswith(start)), None)
    if not f:
        bad("32, 64: src/backup.c has no message that starts %r" % start)
    else:
        check("32, 64", fill(f), errs + lines, word)
has("32", "p.bytes - rc.bytes_holes", main, "the room is weighed with the holes of sparse files")

# ---- 95: the same lines in the question and on the Restore tab.
if main.count("add_short_words(&") != 3:
    bad("95: the Restore tab, the question and the message that nothing can be restored do not share their lines")
for s_ in ("\n%lld file comes back only as an older version", "\n%lld file is only on drives marked lost or broken",
           "\n%lld file has no good copy left", "%lld file here cannot be restored now."):
    tn("95", s_)

# ---- 110: files still waiting.
h = func("job_headline")
if h and not 0 <= h.find("Restore not finished") < h.find("Restore finished with"):
    bad("110: what waits is not said first")
tn("110", "Restore not finished: %ls file waits for %ls.")
tn("110", "Restore not finished: %ls file waits for drives")
tn("110", " There was %lld problem too.")
text("110", "Plug in %ls, then continue the restore.")
has("110", "g_jp_act[0] = JA_CONTINUE;", func("jp_result"), "the job panel's main button does not continue the restore")
has("110", "tc.nDefaultButton = waits ? 653 : 650;", func("show_job_problems"), "Continue is not the message's main button")

# ---- 0.25.0 W18: the engine's own name.
has("W18", "bd_restore_beside_name(g_cat, version_id, p8)", func("beside_name"), "the window makes the name up itself")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
