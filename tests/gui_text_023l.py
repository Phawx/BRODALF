#!/usr/bin/env python3
"""Family L of the 0.23.0 full pass (round 2): the window app's counts and
wording, checked in the source.

The window app is checked by hand under Wine as well; these checks keep the
wording from sliding back. Usage: gui_text_023l.py <source folder>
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


# U25: files the scan could not read are counted in the backup's summary and
# log, and no drive or verdict calls everything up to date while there are some.
has(main, "f->not_read = bd_files_unread(g_cat, NULL, NULL);", "read_figures", "U25")
has(body("say_not_read"), "could not be read by the scan", "say_not_read", "U25")
has(main, '"not backed up: the scan could not read %p"', "core lines", "U25")
if body("run_backup_many").count("say_not_read(") != 1:
    bad("U25: a backup to several drives does not say what the scan could not read")
if body("worker").count("say_not_read(j, bs.files_unread)") != 1:
    bad("U25: a backup to one drive does not say what the scan could not read")
has(main, "bs.newest_list_failed + bs.files_unread;", "the backup's problems", "U25")
has(body("card_state"), "g_figs->not_read > 0", "card_state", "U25")
has(main, "} else if (f->risk.files_at_risk == 0 && f->not_read > 0) {", "the verdict", "U25")

# U65: a limit below what the extra place already holds is said, when it is
# set and when the place is added.
has(body("warn_limit_below_used"), "ps.used_bytes <= ps.limit_bytes", "warn_limit_below_used", "U65")
has(body("cmd_place_limit"), "warn_limit_below_used(id, g_place_label);", "cmd_place_limit", "U65")
has(body("cmd_add_place"), "warn_limit_below_used(id, g_place_label);", "cmd_add_place", "U65")

# U83: the header's button is gone while a job stops, and does nothing then
# (the bar's total is the engine's: test_flow_drives test_percent_counts_what_fits).
has(body("next_btn_live"), "g_busy && (g_stopping ||", "next_btn_live", "U83")
if main.count("ShowWindow(g_next_btn, next_btn_live() ? SW_SHOWNA : SW_HIDE);") != 2:
    bad("U83: the header's button is not shown by next_btn_live in set_busy and the header")
has(body("header_next"), "if (!next_btn_live()) return;", "header_next", "U83")

# U84: a restored file the disk did not confirm is back, not "could not be written".
has(main, '"%p is back, but the disk did not confirm that it lasts: a power cut soon could undo it; restore again to make sure"',
    "core lines", "U84")
lacks(main, '"the disk did not confirm that %p was written; restore again to check it"', "core lines", "U84")
has(main, "rs.files_not_confirmed += one.files_not_confirmed;", "the restore's summary", "U84")

# U74: Recover says the copy's version, its file's time as the file's date,
# and once open, the time the copy itself says it was saved.
has(body("ask_recover_found"), "The newest copy there is version %lld; its file is dated %ls (%ls).", "ask_recover_found", "U74")
lacks(main, "The newest copy there was saved %ls (%ls).", "gui/main.c", "U74")
has(main, "if (bd_catalog_saved_ms(nc) > 0) rp.saved[used] = bd_catalog_saved_ms(nc);", "recover_copy", "U74")


# U81: no "0 starred files (0 bytes)", and over the goal not "4 of 2".
has(body("of_goal"), 'L"%d copies, goal %d"', "of_goal", "U81")
for fn in ("risk_file_cb", "table_largest_cb", "next_row_cb"):
    lacks(body(fn), 'T(L"%d of %d")', fn, "U81")
    has(body(fn), "of_goal(copies,", fn, "U81")
has(main, "no file is starred yet%ls", "the extra places label", "U81")
has(main, 'wcscpy(there, T(L"No starred files"));', "the extra places list", "U81")
has(main, 'if (ps.starred_files > 0) /* none: said below (U81) */', "the Next backup tab", "U81")
has(main, 'if (pst.starred_files == 0) kv_row(lv, KV_FACT, T(L"Starred files")', "the place details", "U81")

# U88: a restore that leaves files alone logs its count once, in the job's
# own summary, not the engine's line too.
has(body("job_log"), 'alone_tail[] = " left alone because something else was already there";', "job_log", "U88")
has(body("job_log"), "!strcmp(message + ml - al, alone_tail)) return;", "job_log", "U88")
has(main, 'L" %lld files left alone because another file was already there: nothing was overwritten."', "the restore's summary", "U88")

# U98: a moved-aside ID file's path with backslashes; the Local backups
# tab's main button follows the drive; Mark lost's counts with separators;
# Found it said; same-disk pairs under "Copies on"; a root's disk marked in
# Set up a drive (U190, kept).
has(main, "for (wchar_t *c = a; c && *c; c++) /* as Explorer writes it (U98) */", "the moved-aside ID file's log line", "U98")
has(body("local_btn_role"), "g_local_main == LOCAL_MAIN_CHECK ? ID_LOCAL_CHECK", "local_btn_role", "U98")
has(body("local_view_fill"), "v->main_btn = LOCAL_MAIN_SETUP;", "local_view_fill", "U98")
has(body("local_view_fill"), "v->main_btn = LOCAL_MAIN_CHECK;", "local_view_fill", "U98")
has(body("page_command"), "id = local_btn_role(id);", "page_command", "U98")
has(main, 'set_text_if(ID_LOCAL_CHECK, g_local_main == LOCAL_MAIN_CHECK ? T(L"Back up to it") : T(L"Check every copy"), &changed);',
    "the Local backups buttons", "U98")
has(main, 'T(L"A full copy goes from %ls of %ls files to %ls of %ls.\\n"), count_str(fa, c1)', "mark_lost_ui", "U98")
lacks(main, "A full copy goes from %lld of %lld files", "mark_lost_ui", "U98")
has(body("lost_impact_text"), "count_str(li.old_versions, c1)", "lost_impact_text", "U98")
has(body("mark_found_ui"), "if (d->secondary || !d->connected) MessageBoxW(g_main, line, APP_NAME, MB_ICONINFORMATION);", "mark_found_ui", "U98")
has(body("same_disk_pairs"), "o->id != d->same_disk_id", "same_disk_pairs", "U98")
has(body("show_detail"), "same_disk_pairs(r->copies_on, &dl);", "show_detail", "U98")
has(body("add_disk"), 'T(L"  -  holds your files")', "add_disk", "U98")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
