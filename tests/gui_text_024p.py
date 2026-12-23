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
# verdict ask where it is now, as their buttons do.
has(main, "!l.items[i].files_gone && !l.items[i].disk_there;", "the tree's waiting mark", "U205")
has(main, "int waits = l.items[i].missing && l.items[i].wait_for_disk && !l.items[i].disk_there;", "the root's tip", "U205")
has(body("fig_source_cb"), "!s->files_gone && !s->disk_there) f->n_waiting++;", "fig_source_cb", "U205")
has(body("fig_source_cb"), "f->missing_disk_there[f->n_missing] = s->disk_there;", "fig_source_cb", "U205")
has(body("fig_away_cb"), "f->away_id = r->source_id;", "fig_away_cb", "U205")
has(main, "else if (f->away_disk_there)", "the verdict", "U205")
translated("   - not found, though its disk or share is there: renamed or moved?", "U205")
translated("It waits for its disk, but the disk or share it is on is there: its folder, or one above it, was "
           "renamed or moved, and its new files are not backed up. Say where it is now.", "U205")
# One text for one file and for more: lang.py check --strict looks at both.
for lang, text in po.items():
    has(text, "They are in %ls (%ls), which cannot be found, though the disk or share it is on is there: it, or a "
              "folder above it, was renamed or moved. Say where it is now.", "gui/lang/%s.po" % lang, "U205")

# U164: a star that matches nothing is said with what to do on Starred
# files and extra places, an extra place's details, and after a backup to a
# place, which counts it as a problem.
has(body("star_row_cb"), "Renamed or moved? Star it where it is \"\n", "star_row_cb", "U164")
lacks(body("star_row_cb"), "Not in the last scan: renamed, moved or deleted?", "star_row_cb", "U164")
has(body("fill_starred"), "bd_list_stars_lost(g_cat, NULL, NULL, &lost);", "fill_starred", "U164")
has(body("fill_starred"), 'T(L"None: what you starred is gone")', "fill_starred", "U164")
has(main, 'T(L"Starred, but gone")', "an extra place's details", "U164")
has(main, "j->n_problems += bs.stars_lost; /* U164 */", "a backup's problems", "U164")
has(main, "j->n_problems += stars_lost; /* U164 */", "a backup to several drives", "U164")
for m in ("Starred, but gone", "None: what you starred is gone",
          "Nothing is here now, so it goes to no extra place. Renamed or moved? Star it where it is now, or unstar it.",
          " %lld star matches nothing now, so its files go to no extra place: see its note above.",
          " %lld star matches nothing now, so its files did not come here: see Starred files and extra places."):
    translated(m, "U164")

# U148: a stopped root's files are counted in fig_source_cb, and the
# header's verdict says they are not in its counts; a stopped root's
# Backups row comes before its State row.
has(body("fig_source_cb"), "f->stopped_files += s->files_total;", "fig_source_cb", "U148")
has(body("header_refresh"), "if (f && !alarm && f->has_risk && f->stopped_files > 0) {", "the header's verdict", "U148")
d = main.find('T(L"Backups"), L"%ls",')
st = main.find('kv_row(g_detail, KV_FACT, T(L"State")', d - 3000)
if d < 0 or st < 0 or st < d:
    bad("U148: the Backups row of a stopped root is not above its State row")
for m in ("%ls%ls file in %ls is no longer backed up (its backup root is stopped), so it is not counted here.",
          "%ls%ls file in %d stopped backup roots is no longer backed up, so it is not counted here."):
    translated(m, "U148")

# U208: the window app's new key's sheet removes this database's leftover
# sheets under other names too, and says a leftover in a root in its words.
has(main, "bd_recovery_sheet_tidy(g_cat, p8); /* U208 */", "the new key's sheet", "U208")
has(main, '{"%p is a recovery sheet that a write cut short left under a temporary name', "g_core_lines", "U208")
translated("%ls is a recovery sheet that a write cut short left under a temporary name. It may hold a recovery key, so it "
           "is not backed up. Making the recovery sheet again removes it when it holds the same key; otherwise delete it "
           "once you have a sheet of the key that works now.", "U208")

# U35: a backup root that is the folder itself (Documents) counts as in a
# root, and the sheet's Save dialog starts outside every root, so "Choose
# another folder" does not open it in the root again.
has(body("dir_in_root"), "bd_list_source_rows(g_cat, root_is_cb, &r);", "dir_in_root", "U35")
has(body("root_is_cb"), "bd_folders_overlap(r->dir, s->path) == 1", "root_is_cb", "U35")
has(body("cmd_sheet"), "while ((with_key || same_key) && docs[0] && dir_in_root(docs, NULL, 0)) {", "cmd_sheet", "U35")
has(body("cmd_sheet"), "!dir_in_root(dl, NULL, 0)) /* U35 */", "cmd_sheet", "U35")
cs = body("cmd_sheet")
if cs.find("wcscpy(start, path);") < cs.find("dir_in_root(docs, NULL, 0)"):
    bad("U35: cmd_sheet's start folder is set before it is moved out of the roots")

# U188: a new passphrase set while an encrypted drive or extra place is set
# up leaves the sheet until the drive or place is there, then asks, so the
# sheet lists it.
has(body("set_passphrase_ui"), "if (!changing && g_main && !g_pass_sheet_later) {", "set_passphrase_ui", "U188")
has(main, "j->sheet_after = 1;", "an encrypted drive's setup", "U188")
lacks(main, "j->sheet_after = had;", "an encrypted drive's setup", "U188")
has(main, "if (flags & BD_MEDIA_ENCRYPTED) ask_sheet_again(g_place_label); /* U188 */", "an encrypted extra place", "U188")
if main.count("g_pass_sheet_later = 1;") != 2 or main.count("g_pass_sheet_later = 0;") != 2:
    bad("U188: g_pass_sheet_later is not set and cleared around both setups")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
