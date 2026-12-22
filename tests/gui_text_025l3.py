#!/usr/bin/env python3
"""Critique of 0.25.0, helper l3: the window app's side of the wording
findings. Each block is named by the critique's number.

31  "1 half-written file", "the one file" and "none of the files" are in the
    window app's words; the extra place's starred files take each count's own
    singular or plural (gui3-8: not "1 of them are there").
33  a folder that holds a backup root: the window app does not say "Stop
    backing up X first", which does not help.
39  files a skip rule leaves out are not called deleted in a drive's details,
    the files-at-risk summary or the question about a lost drive.
42  the restore question says how many files of a folder come back only as
    an older version.
49  a link in a restore's way is called a link in the list of files left
    alone.

The engine's lines are taken from src/, filled in with sample values, and
matched as the window app matches them (core_match). Every new text has a
German and a Spanish translation.
Usage: gui_text_025l3.py <source folder>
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
    return "".join(json.loads('"%s"' % s) for s in re.findall(r'L?"((?:[^"\\]|\\.)*)"', text))


main = read("gui", "main.c")
scan = read("src", "scan.c")
media = read("src", "media.c")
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

# ---- 31: one half-written file, the one file, none of the files; gui3-8.
for f in [f for f in logs_in(media) if f.startswith("1 half-written file from")]:
    check("31 half-written", fill(f), lines, "A half-written file")
if not [f for f in logs_in(media) if f.startswith("1 half-written file from")]:
    bad("31: src/media.c has no line for one half-written file")
one = [f for f in logs_in(scan) if "the one file the catalog knows in it is not" in f]
none = [f for f in logs_in(scan) if "but none of the %lld files the catalog knows in it are" in f]
if not one or not none:
    bad("31: src/scan.c has no line for a root's one file, or for none of its files")
for f in one:
    check("31 one file", fill(f), lines, "the one file")
for f in none:
    check("31 none of them", fill(f), lines, "none of the")
why = re.search(r'case BD_ROOT_HELD: return "([^"]*)"', backup).group(1)
check("31 most or all", "backup root /home/me/Some folder is left out of this backup: " + why, lines, "most or all")
if any("of them are there as they are now" in b for a, b in TN):
    bad("gui3-8: a plural is still picked by the starred files and its verb by the files there")
for pair in (("%lld starred file (%ls) in all; ", "%lld starred files (%ls) in all; "),
             ("%lld is there as it is now.", "%lld are there as they are now.")):
    if pair not in TN:
        bad("gui3-8: no TN(%r, %r)" % pair)
    translated("gui3-8", pair)

# ---- 33: no "Stop backing up X first" where stopping would not help.
fails = [c_strings(m.group(1)) for m in re.finditer(r'bd_fail\(cat, BD_ERR_EXISTS,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', scan)]
held = [f for f in fails if "which is already a backup root%s: a folder can be in only one backup root" in f and "Stop" not in f]
if not held:
    bad("33: src/scan.c has no refusal of a folder holding a root without \"Stop backing up\"")
for f in held:
    for how in ("", ", though by another path (a link or a mapped drive)"):
        msg = f % ("/home/me/A", "/home/me/A/B", how)
        check("33", msg, errs + lines, "only one backup root", lacks="Stop backing up")

# ---- 39: files a skip rule leaves out, not called deleted.
for pair in (("%ls    %lld left out by a skip rule (still in its folder), still kept on it\r\n",
              "%ls    %lld left out by a skip rule (still in their folders), still kept on it\r\n"),
             ("%lld file left out by a skip rule", "%lld files left out by a skip rule"),
             (" %lld file left out by a skip rule is kept too (%lld short of the goal).",
              " %lld files left out by a skip rule are kept too (%lld short of the goal)."),
             (" It also holds %ls file left out by a skip rule, still in its folder.",
              " It also holds %ls files left out by a skip rule, still in their folders.")):
    if pair not in TN:
        bad("39: no TN(%r, ...)" % pair[0])
    translated("39", pair)
translated("39", "Left out, still kept")
for use in ("ms.deleted_kept - ms.left_out_kept", "st.deleted_kept - st.left_out_kept", "li.deleted - li.left_out"):
    if use not in main:
        bad("39: the window app does not take files left out from the deleted ones: %s" % use)

# ---- 42: a folder's files that come back older.
pair = ("\n%lld file comes back only as an older version: its newest contents were never backed up, have no good copy left, or are only on drives marked lost or broken.\n",
        "\n%lld files come back only as an older version: their newest contents were never backed up, have no good copy left, or are only on drives marked lost or broken.\n")
if pair not in TN or "rc.files_older" not in main:
    bad("42: the restore question does not say how many come back as an older version")
translated("42", pair)

# ---- 49: a link in the way.
if main.count('c->have_size == -2) wcscpy') != 2:
    bad("49: the lists of files left alone do not call a link a link")
translated("49", "a link")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
