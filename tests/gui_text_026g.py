#!/usr/bin/env python3
"""Helper g of the second fix round for 0.26.0, the window's side, by its
source text: what the engine now says and counts reaches the window (g6,
g7, g9, g10).

Run as  gui_text_026g.py <source folder>
"""
import os
import re
import sys

ROOT = sys.argv[1]
main = open(os.path.join(ROOT, "gui/main.c"), encoding="utf-8").read()
flat = re.sub(r'"\s*L?"', "", main)
failures = []


def has(text, u, where=flat):
    if text not in where:
        failures.append(u)
        print("FAIL: %s: gui/main.c lacks %r" % (u, text))


def body(name):
    i = main.index(name)
    return main[i:main.index("\n}\n", i)]


# g6: the list of changed files has the files deleted earlier, as Restore all of these brings them back.
t = body("static void table_changed(HWND lv)")
has("bd_list_gone_before(g_cat, g_table_everywhere ? 0 : g_table_media, table_changed_cb, &t, &before);", "g6", t)
has('if (c->gone_before) swprintf(what, 96, L"%ls", T(L"Deleted earlier"));', "g6", main)

# g7: a file no scan could read comes back as an older version, with its own reason.
has("rs.files_older_unread += one.files_older_unread;", "g7", main)
has("- rs.files_older_retired - rs.files_older_unread;", "g7", main)
has("because no scan could read its newest contents (the log names it).", "g7")
for when in ("before", "%s"):
    has("%p: restored the version from " + when + "; the newer one could not be read by any scan, so it was never backed up", "g7")
has('c->is_current && !c->changed_unread ? T(L"v%d (current)")', "g7", main)

# g9: a test smaller than the failed one is no pass, and not called cut short.
has("%ls still counts as failed: %ls of test data read back as written", "g9")
i = main.rfind("if (j->test.failed_covered) {")
if i < 0 or main.find("if (j->test.cut_short) {", i) < 0:
    failures.append("g9")
    print("FAIL: g9: the question after a test looks at cut_short first")
has("the test this drive failed covered %s: this one is smaller, so it cannot clear that; free up room on the drive first", "g9")
has("%s of test data read back as written, but the test the drive failed covered %s: it still counts as failed", "g9")

# g10: the log's own word on the files it does not name.
has("%n more files did not fit there: only the first %n are named here", "g10")
has("%n more file did not fit there: only the first %n are named here", "g10")

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
