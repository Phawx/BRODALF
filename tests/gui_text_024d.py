#!/usr/bin/env python3
"""Group D of the 0.24.0 fix check: the window app's side, checked in the
source (MinGW and Wine are not used here; the window app is checked under
Wine and on Windows separately). The engine's side of the same findings is
in cli_fixes_024d.py. Usage: gui_text_024d.py <source folder>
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


# U189: a check cut short by an unplug says to run the check again. The
# engine's own drive-gone status keeps the 2 that the caller passes for a
# check, and that status alone (the drive back by the end) counts as gone.
rs = body("report_status")
m = re.search(r"case BD_ERR_DRIVE_GONE:(.*?)break;", rs, re.S)
if not m or "if (!drive_gone) drive_gone = 1;" not in m.group(1):
    bad("U189: report_status's BD_ERR_DRIVE_GONE writes over the 2 a check passes")
if re.search(r"case BD_ERR_DRIVE_GONE:\s*drive_gone = 1;", rs):
    bad("U189: report_status still sets drive_gone = 1 for every job")
has(main, "job_drive_gone(j) || j->status == BD_ERR_DRIVE_GONE\n                                  ? (j->kind == JOB_CHECK || j->kind == JOB_VERIFY ? 2 : j->kind == JOB_TEST ? 3 : 1)",
    "the job's end", "U189")
has(rs, 'drive_gone == 2 ? T(L"What was read back until then is kept. Plug the drive back in and run the check again.")',
    "report_status", "U189")

# U214: with a backup root waiting for its disk (or not there), the Back up
# menu and the Next backup tab say "up to date with what the scan could
# read", as the cards and the verdict do, not "up to date as of the scan".
menu = body("drive_menu_cb")
has(menu, "if ((g_figs && g_figs->not_read > 0) || roots_unread_now())", "drive_menu_cb", "U214")
m = re.search(r"if \(\(g_figs && g_figs->not_read > 0\) \|\| roots_unread_now\(\)\)\s*swprintf\(what, 400, T\(L\"up to date with what the scan %ls could read", menu)
if not m:
    bad("U214: the Back up menu's line for a waiting root is not 'up to date with what the scan could read'")
nb = body("fill_next")
has(nb, "if ((g_figs && g_figs->not_read > 0) || roots_unread_now()) {", "fill_next", "U214")
has(nb, 'T(L"This drive holds everything the scan %ls could read: the next backup to it copies nothing."), when);', "fill_next", "U214")
i, j = nb.find("if ((g_figs && g_figs->not_read > 0) || roots_unread_now()) {"), nb.find('T(L"This drive is up to date as of the scan %ls')
if i < 0 or j < 0 or j < i:
    bad("U214: the Next backup tab says 'up to date as of the scan' before looking at the roots not read")
for po in ("de", "es"):
    text = read("gui", "lang", po + ".po")
    if 'msgid ""\n"This drive holds everything the scan %ls could read: the next backup to it copies nothing."\nmsgstr ""\n"' not in text:
        bad("U214: gui/lang/%s.po does not translate the Next backup tab's line" % po)

# U121: the engine's line for a root left as an empty folder is in the
# window's language (the logic is the engine's: cli_fixes_024d.py U121).
has(main, '{"the folder of backup root \\"%s\\", %p, is empty now (its disk unplugged?), so the files in it were not backed up: plug "',
    "core lines", "U121")

# U08: the room of half-written files is counted by the engine's preview
# (cli_fixes_024d.py U08), which the Back up menu and the cards read; the
# removal line names one file as one, with its size, not a byte count.
for pat in ('{"removed a half-written file of a copy that stopped from \\"%s\\" (%s), to make room",',
            '{"removed %n half-written files of copies that stopped from \\"%s\\" (%s), to make room",',
            '{"removed a half-written file of a copy that stopped from the drive (%s), to make room",',
            '{"removed %n half-written files of copies that stopped from the drive (%s), to make room",'):
    has(main, pat, "core lines", "U08")
lacks(main, "(%n bytes), to make room", "core lines", "U08")
has(body("drive_menu_cb"), "g->pv.nothing_fits", "drive_menu_cb", "U08")
has(body("card_state"), "g->pv.files_to_copy > 0 && g->pv.nothing_fits", "card_state", "U08")

# U36, U206: a copy of the database to a drive that a cut left behind is
# kept with the drive as the database opens (cli_fixes_024d.py U36, U206);
# the window saves that before it forgets the cut, so the drive's details
# go on saying it until a backup to it.
cc = body("cut_check")
i, j = cc.find("bd_catalog_save(g_cat)"), cc.rfind("bd_catalog_job_cut_seen(g_cat);")
if i < 0 or j < 0 or j < i:
    bad("U36: cut_check forgets the cut before what it left on a drive is saved")
has(cc, "if (!bd_catalog_read_only(g_cat) && bd_catalog_unsaved(g_cat)) {", "cut_check", "U36")

# U83: the bar's count and percent leave out files known not to fit (the
# engine's progress: cli_fixes_024d.py U83); Stop says what is not copied
# yet beside what was, in the window's languages.
has(main, 'say(j, TN(left, L" %lld file is not copied yet.", L" %lld files are not copied yet."), (long long)left);',
    "the stopped backup's line", "U83")
has(main, "left += pv.files_to_copy;", "the stopped backup's line", "U83")
for po in ("de", "es"):
    text = read("gui", "lang", po + ".po")
    m = re.search(r'msgid " %lld file is not copied yet\."\nmsgid_plural " %lld files are not copied yet\."\n'
                  r'msgstr\[0\] "(.+)"\nmsgstr\[1\] "(.+)"', text)
    if not m:
        bad("U83: gui/lang/%s.po does not translate the not-copied count" % po)

if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
