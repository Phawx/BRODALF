#!/usr/bin/env python3
"""Family K of the 0.23.0 full pass (round 2): the window app's screens.

The window app only builds for Windows, so these checks read its source;
each change was also looked at under Wine (en, de, es) at the window's
smallest size and at 1280x800. Usage: gui_layout_023k.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
rc = read("gui", "brodalf.rc")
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
    """The body of a C function in gui/main.c, from its definition to the
    closing brace at the start of a line."""
    m = re.search(r"^static [^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\n\{\n", main, re.M)
    if not m:
        bad("no function %s in gui/main.c" % name)
        return ""
    end = main.find("\n}\n", m.end())
    return main[m.start():end]


# U82: at the smallest window every list on Starred files, Encryption and
# Restore keeps three rows: the long texts over them fold (drawn by BRODALF,
# the last line ending in "...", all of it in a tooltip), the header folds,
# and the window is not let lower than that needs.
lp = body("layout_pages")
for lst in ("ID_STAR_LIST", "ID_PLACE_LIST", "ID_ENC_LIST", "ID_REST_LIST"):
    if not re.search(r"list_three_rows\(CTL\(" + lst + r"\)\)", lp + body("pages_min_height")):
        bad("U82: layout_pages does not keep three rows in %s" % lst)
for lab in ("ID_STAR_TEXT", "ID_PLACE_LABEL", "ID_ENC_INTRO", "ID_ENC_LABEL", "ID_REST_TEXT", "ID_REST_LABEL"):
    if not re.search(r"page_fold_label\(TAB_[A-Z]+, " + lab + r",", main):
        bad("U82: %s is not a text that folds" % lab)
    lacks(lp, "text_height(CTL(%s), iw)" % lab, "layout_pages", "U82")
has(body("draw_fold_label"), "DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_END_ELLIPSIS", "draw_fold_label", "U82")
has(body("layout"), "pages_min_height(", "layout", "U82")
m = re.search(r"case WM_GETMINMAXINFO: \{.*?return 0;", main, re.S)
mm = m.group(0) if m else ""
y = re.search(r"ptMinTrackSize\.y = S\((\d+)\);", mm)
if not y or int(y.group(1)) < 730:
    bad("U82: the window may get lower than its tabs' lists need (min height %s)" % (y.group(1) if y else "?"))
has(mm, "rcWork", "WM_GETMINMAXINFO", "U82 (never more than the screen)")

# U230: Stop encrypting it... only for a selected folder that shows, and
# the list keeps the selected folder in sight.
has(body("page_buttons_state"), "lv_sel_in_sight(CTL(ID_ENC_LIST))", "page_buttons_state", "U230")
has(lp, "ListView_EnsureVisible(el, sel, FALSE);", "layout_pages", "U230")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
