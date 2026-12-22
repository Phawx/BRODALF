#!/usr/bin/env python3
"""Helper c of the 0.26.0 critique's fixes, the window app's side, checked in
the source (the window app is built and looked at under Wine). Each block
names the finding.

Usage: gui_text_026c.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
with open(os.path.join(SRC, "gui", "main.c"), encoding="utf-8") as f:
    main = f.read()
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def has(text, what, name):
    if what not in text:
        bad("%s: %r is not there" % (name, what))


def body(name):
    """The text of one C function in gui/main.c."""
    m = re.search(r"\n(?:static )?[\w \*]+\b%s\([^;{]*\)\s*\{" % re.escape(name), main)
    if not m:
        bad("no function %s" % name)
        return ""
    end = main.find("\n}\n", m.end())
    return main[m.start():end]


# 3: a test cut short is neither passed nor failed, and another is offered.
has(main, "else if (j->test.cut_short) {", "3")
after = body("after_test")
cut, failed = after.find("if (j->test.cut_short)"), after.find("if (!j->test.passed)")
if cut < 0 or failed < 0 or cut > failed:
    bad("3: after_test calls a test cut short a failed one")
has(after[cut:failed], "enqueue_test(j->media_id, 1)", "3")
head = body("job_headline")
if "if (j->test.cut_short)" not in head[:head.find("The drive failed the test.")]:
    bad("3: the log calls a test cut short a failed one")
has(main, "ti.bytes_meant > ti.bytes_written", "3")

# 84: no "finished" and no green tick after the writing half.
at = main.find("j->kind == JOB_TEST && j->test_step == 1 && !j->test.write_failed) {")
if at < 0 or "g_jp_state = JP_PROBLEM" not in main[at:at + 500] or "read it back to finish the test" not in main[at:at + 700]:
    bad("84: the end title of the writing half")
elif at > main.find("swprintf(g_jp_title, 600, L\"%ls\", T(g_job_done_title[k]));\n        if (j->kind == JOB_SCAN"):
    bad("84: the title comes after the ordinary one")

# 29: no "Not everything fits" while test data waits.
at = main.find('swprintf(key, 80, L"short:%lld"')
has(main[at - 500:at], "d->drive_test != BD_DRIVE_TEST_WAITING", "29")

# 28: the drive that waits for its test or a check is the step.
has(main, "bd_list_risk_held(g_cat, held_drive_cb, f)", "28")
has(body("risk_fill"), "bd_list_risk_held(g_cat, risk_held_cb", "28")

# 36: an older copy of a drive has its own words.
has(body("offer_suspect_check"), "why == 3", "36")

# 77: what no backup copies again is said so.
if main.count("ms.copies_wiped - ms.copies_wiped_old") < 4:
    bad("77: the promise still counts older versions")

# 47: a file a skip rule no longer leaves out was not deleted.
has(main, "st.files_back_left_out", "47")

# W5 (0.25.0): no amber ending for a drive on another's disk once every file has its copies.
has(main, "j->many_left[0] && !j->left_fine && !j->n_problems", "W5")
if main.count("j->left_fine = j->many_left_same && files_short_now() == 0;") != 2:
    bad("W5: left_fine is not set for one drive and for several")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
