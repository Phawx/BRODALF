#!/usr/bin/env python3
"""Group P of the 0.24.0 fix check: the window app's side, checked in the
source (the command line's side is tests/cli_fixes_024p.py).

The window app is checked by hand under Wine as well; these checks keep the
fixes from sliding back. Usage: gui_text_024p.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
po = {lang: read("gui", "lang", lang + ".po") for lang in ("de", "es")}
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


def po_str(text, msgid):
    """The msgstr of one msgid (None if no such msgid), the .po's strings joined."""
    for e in text.split("\n\n"):
        m = re.search(r'^msgid ((?:".*"\n?)+)', e, re.M)
        if not m or e.lstrip().startswith("#~"):
            continue
        mid = "".join(re.findall(r'"(.*)"', m.group(1)))
        if mid == msgid:
            t = re.search(r'^msgstr(?:\[0\])? ((?:".*"\n?)+)', e, re.M)
            return "".join(re.findall(r'"(.*)"', t.group(1))) if t else ""
    return None


def translated(msgid, name):
    """msgid (escaped as in the .po file) has a German and a Spanish translation."""
    for lang, text in po.items():
        t = po_str(text, msgid)
        if t is None:
            bad("%s: gui/lang/%s.po has no %r" % (name, lang, msgid[:60]))
        elif not t:
            bad("%s: gui/lang/%s.po does not translate %r" % (name, lang, msgid[:60]))


# U205: a root set to wait whose disk is there is not shown as waiting, in
# the tree, its tip, the header's count and the verdict; the warning and the
# verdict send to Change where a backup root is.
has(main, "!l.items[i].files_gone && !l.items[i].disk_there;", "the tree's waiting mark", "U205")
has(main, "int waits = l.items[i].missing && l.items[i].wait_for_disk && !l.items[i].disk_there;", "the root's tip", "U205")
has(body("fig_source_cb"), "!s->files_gone && !s->disk_there) f->n_waiting++;", "fig_source_cb", "U205")
has(body("fig_source_cb"), "f->missing_disk_there[f->n_missing] = s->disk_there;", "fig_source_cb", "U205")
has(body("fig_away_cb"), "f->away_id = r->source_id;", "fig_away_cb", "U205")
has(main, "else if (f->away_disk_there)", "the verdict", "U205")
translated("   - not found, though its disk or share is there: renamed or moved?", "U205")
translated("It waits for its disk, but the disk or share it is on is there: its folder, or one above it, was "
           "renamed or moved, and its new files are not backed up. Say where it is now.", "U205")
translated("They are in %ls (%ls), which cannot be found, though the disk or share it is on is there: it, or a "
           "folder above it, was renamed or moved. Say where it is now with Change where a backup root is.", "U205")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
