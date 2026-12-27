#!/usr/bin/env python3
"""Families F and G of the 0.24.0 fix check (restore and recover; the
mass-change guard and deleted files): the window app's side, checked in the
source, with the German and Spanish translations of its new words.

The window app is checked by hand under Wine as well; these checks keep the
wording from sliding back. Usage: gui_text_024fg.py <source folder>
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


# U29: a file only on a drive marked broken is said so in the restore's
# summary, not "not plugged in".
has(main, "rs.files_retired += one.files_retired;", "the restore's summary", "U29")
has(main, "if (rs.files_offline > rs.files_retired)", "the restore's summary", "U29")
said(" %lld is only on drives marked lost or broken: if one is back and working, open Drives..., choose it and press Found it.", "U29")

# U33: Recover says checks of copies done after the copy opened are not in it.
said("Checks of copies done after the copy opened was saved are not in it: copies they found damaged count as good again. "
     "Check every copy on each drive to find them again.", "U33")

# U71: a damaged newest copy is not "never backed up", nor "no copy".
has(main, "rs.files_older_damaged += one.files_older_damaged;", "the restore's summary", "U71")
has(main, "none = rc->files_no_copy - rc->files_no_good_copy - rc->files_retired;", "the restore question", "U71")
said(" %lld file came back as an older version, because every copy of its newest contents was found damaged, missing or unreadable "
     "(the log names it).", "U71")
said("\n%lld file has no good copy left: each copy was found damaged, missing or unreadable.\n", "U71")

# U111: the line for a file brought back from before an earlier burst.
said("%ls: brought back as it was before %ls, when a scan found it and many of the other changed files rewritten at once. "
     "What it found then is kept as an older version.", "U111")

# U112, U129: the restore question names files the restore leaves alone on
# the way (a link, or a file where a folder must go), and a folder in the way.
has(main, "- rc.files_in_the_way - rc.files_left_out_there - rc.files_link;", "the restore question", "U112")
said("\n%lld file would be left alone: on the way to where it goes, a folder is a link or junction to another folder, or a "
     "file is where a folder must go.\n", "U112")
said("Left alone, because a folder is already at %ls, where the file must go", "U129")
has(main, 'if (c->have_size < 0) wcscpy(have, T(L"a folder"));', "the conflicts list", "U129")

# U113: drives that failed the drive test are marked in the Deleted files
# dialog and in search results.
has(body("deleted_on_text"), "label_failed(p, len) ? T(L\" (failed the drive test)\")", "deleted_on_text", "U113")
has(body("deleted_fill"), "failed_labels_load();", "deleted_fill", "U113")
has(body("search_cb"), 'mark_failed_w(r->where, "; ", where, 1400);', "search_cb", "U113")
has(body("run_search"), "failed_labels_load();", "run_search", "U113")
has(body("failed_label_cb"), "m->drive_test == BD_DRIVE_TEST_FAILED", "failed_label_cb", "U113")
said(" (failed the drive test)", "U113")

# U142: a file left out by a skip rule shows as left out, on this PC, not
# struck through as deleted.
has(body("ref_of_child"), "r->left_out = c->info.state == BD_STATE_DELETED && c->info.left_out;", "ref_of_child", "U142")
has(body("ref_of_child"), "(c->info.state == BD_STATE_DELETED && !r->left_out)", "ref_of_child", "U142")
has(body("state_suffix"), 'if (n->left_out) return T(L"left out by a skip rule, no longer backed up");', "state_suffix", "U142")
has(body("tree_chip"), 'if (r->state == BD_STATE_DELETED && r->left_out) return T(L"Left out");', "tree_chip", "U142")
has(body("show_detail"), 'T(L"It was in its folder at the last scan; a skip rule leaves it out")', "show_detail", "U142")
has(body("show_detail"), "r->left_out ? T(L\"Left out by a skip rule: still in your folder", "show_detail", "U142")
has(body("files_paint_cells"), "deleted && !r->left_out ? g_font_strike : g_font", "files_paint_cells", "U142")
has(body("tree_custom_draw"), "r->state == BD_STATE_DELETED && !r->left_out) font = g_font_strike;", "tree_custom_draw", "U142")
has(body("node_menu"), "(r->state == BD_STATE_DELETED && !r->left_out) ? MF_GRAYED", "node_menu", "U142")
has(body("search_cb"), 'r->left_out ? T(L"Left out by a skip rule")', "search_cb", "U142")
has(body("deleted_fill"), "g_del_left_out == total && total <= g_del_n", "deleted_fill", "U142")
for m in ("Left out", "Left out by a skip rule", "It was in its folder at the last scan; a skip rule leaves it out",
          "Left out by a skip rule, so no longer backed up. BRODALF keeps its copies, and a restore brings it back as it was then.",
          "Left out by a skip rule: still on this PC, no longer backed up; its copies are kept",
          "%lld file is listed here, though not deleted: it is left out by a skip rule.",
          "A restore of its folder brings it back as it was then. To back it up again, take the rule away in What to leave out."):
    said(m, "U142")
core_h = read("include", "brodalf.h")
has(core_h, "int left_out;\n} bd_node_info;", "include/brodalf.h", "U142")

# U226: Recover says the copy came from a folder renamed from the database's
# ID, and what to name it.
has(body("renamed_folder_note"), "bd_catalog_copy_folder_info(copy_path, id, label, sizeof(label))", "renamed_folder_note", "U226")
if main.count("renamed_folder_note(used->path);") != 1:
    bad("U226: Recover does not say where the copy it opened came from")
said("The copy opened came from a folder renamed from this database's ID, %ls. BRODALF finds drive \"%ls\" only by a folder "
     "named for the ID, so until it is named so again the drive counts as not plugged in: rename the folder to %ls.", "U226")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
