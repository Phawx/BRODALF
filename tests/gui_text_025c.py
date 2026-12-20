#!/usr/bin/env python3
"""Group c of the fixes to the 0.25.0 critique (the mass-change guard and
restoring): the window app's side, checked in the source, with the German
and Spanish translations of its new words. Each check is named by the
critique's finding number.

Usage: gui_text_025c.py <source folder>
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



po = {"de": read("gui", "lang", "de.po"), "es": read("gui", "lang", "es.po")}


def po_entries(text):
    """msgid -> list of msgstr (one, or one per plural form)."""
    out = {}
    for e in text.split("\n\n"):
        cur, d = None, {}
        for l in e.split("\n"):
            if l.startswith("#"):
                continue
            m = re.match(r'(msgid_plural|msgid|msgstr(?:\[\d\])?) (".*")$', l)
            if m:
                cur = m.group(1)
                d[cur] = eval(m.group(2))
            elif l.startswith('"') and cur:
                d[cur] += eval(l)
        if d.get("msgid"):
            out[d["msgid"]] = [v for k, v in sorted(d.items()) if k.startswith("msgstr")]
    return out


entries = dict((lang, po_entries(t)) for lang, t in po.items())


def translated(msgid, name):
    for lang, ents in entries.items():
        got = ents.get(msgid)
        if got is None:
            bad("%s: %s.po has no entry for %r" % (name, lang, msgid[:80]))
        elif not all(got) or any(g == msgid for g in got if len(msgid) > 12):
            bad("%s: %s.po does not translate %r" % (name, lang, msgid[:80]))


def said(msgid, name, where=None):
    """The window app says msgid (in a T, TN or N_), and de and es translate it."""
    has(main, msgid.replace("\n", "\\n").replace('"', '\\"')[:60], where or "gui/main.c", name)
    translated(msgid, name)


# 7: a mass change asked about for one drive is held for that drive too,
# not only when it is large over every drive.
has(body("mass_change_said"), "bd_mass_change_hold_drive(g_cat, media_id)", "mass_change_said", "7")
has(main, "mass_change_said(0, b->media_id);", "the backup to one drive", "7")
has(main, "if (pr->st[i] == BD_OK && pr->pv[i].mass_change) mass_change_said(0, ids[i]);", "the backup to every drive", "7")

# 6: the changed files list names the files of an earlier, smaller burst.
has(body("table_changed"), "bd_list_earlier_burst(g_cat, table_changed_cb, &t, &burst);", "table_changed", "6")
said("Rewritten in an earlier burst (version %lld, before it %lld)", "6")
said("%lld more file was rewritten in an earlier burst in the week before, too small to warn about, and backed up as it is "
     "now: it is listed too, and its version from before that burst can be restored.", "6")

# 13, 17: restoring one version names the unplugged drive that holds it, and
# says when no drive holds it at all.
has(main, '{"%p is on a drive that is not connected: plug in %s to restore it",', "g_core_lines", "13")
said("%ls is on a drive that is not plugged in. Plug in %ls to restore it.", "13")
said("%ls: version %ls was never backed up to any drive, so it cannot be restored.", "17")
said("%ls: version %ls has no good copy left on any drive, so it cannot be restored.", "17")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
