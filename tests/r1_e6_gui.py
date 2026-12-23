#!/usr/bin/env python3
"""The window's painting, layout, scaling and keyboard, checked in the
source (the window app only builds for Windows; each was looked at on real
Windows at 100 to 175 %, on 1920x1080 and 1366x768, in English, German and
Spanish).

a3-2   a tab never filled says it waits while a job has the database
a3-3   every dialog fits the screen, through one function
a3-4   what is clipped to a rounded box is clipped in the device's units
a3-5   a badge is as wide as its words with the margins it is drawn with
a3-6   a drive's name on a striped bar stands on a plain patch
a3-7   Tab reaches the header's, the warnings' and the job panel's buttons
a3-8   Explorer is not given a path it cannot open
a3-9   the folders scroll sideways
a3-10  "keep less free" where that is what helps
a3-11  no box in Settings that can never be changed
a3-12  a page too low for its lists scrolls
a3-13  "1 byte", a name once in its tooltip
a1-9   the Copies on column has room for the drives' names
and: everything that lays the window out moves its parts unseen and then
paints them in one go, so that no pieces of the old layout stay.

Usage: r1_e6_gui.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
main = open(os.path.join(SRC, "gui", "main.c"), encoding="utf-8").read()
rc = open(os.path.join(SRC, "gui", "brodalf.rc"), encoding="utf-8").read()
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def body(name):
    """The text of one C function in gui/main.c."""
    m = re.search(r"\n(?:static )?[\w \*]+\b%s\([^;{]*\)\s*\{" % re.escape(name), main)
    if not m:
        bad("no function %s" % name)
        return ""
    return main[m.start():main.index("\n}\n", m.end()) + 3]


def has(name, *texts):
    b = body(name)
    for t in texts:
        if t not in b:
            bad("%s does not have %r" % (name, t))


# Painting: no control of the window is moved or shown by hand.
for f in ("layout", "layout_pages", "layout_detail", "header_measure", "header_layout", "header_links", "warn_layout", "jobpanel_layout",
          "jp_buttons", "flow", "mv", "fold_mv"):
    b = body(f)
    for no in ("MoveWindow(", "ShowWindow(", "SetWindowPos("):
        if no in b:
            bad("%s calls %s): parts are moved with put_at and put_shown" % (f, no))
for f in ("layout", "layout_pages", "layout_detail", "header_layout", "warn_layout", "jobpanel_layout"):
    b = body(f)
    if b.count("place_begin(") != 1 or b.count("place_end();") != 1:
        bad("%s does not lay out between place_begin and place_end" % f)
    after = b[b.find("place_begin("):b.find("place_end();")]
    if re.search(r"\breturn\b", after):
        bad("%s returns before place_end" % f)
for f in ("layout", "layout_pages", "layout_detail", "header_layout", "warn_layout", "jobpanel_layout"):
    if "layout_held()" not in body(f):
        bad("%s lays out in the middle of a job's end (hold_begin)" % f)
if main.count("hold_begin();") != main.count("hold_end();"):
    bad("hold_begin and hold_end do not pair")
has("put_at", "SWP_NOREDRAW | SWP_NOCOPYBITS")
has("place_end", "RDW_UPDATENOW | RDW_ALLCHILDREN", "g_filling || g_files_filling", "curtain_down(", "curtain_up(")
if "SetWindowRgn(" in body("dlg_scroll_place"):
    bad("a scrolled dialog cuts controls off with a region, which does not hide them")

# Dialogs: every dialog procedure calls theme_dialog, which fits it.
procs = set(re.findall(r"DialogBoxW\(g_inst, MAKEINTRESOURCEW\([\w]+\), \w+, (\w+)\)", main))
if len(procs) < 9:
    bad("only %d dialog procedures found" % len(procs))
for p in sorted(procs):
    has(p, "theme_dialog(dlg, msg, wp, lp, &themed)")
if re.search(r"\b(CreateDialog\w*|DialogBoxParamW?)\(", main):
    bad("a dialog is made in another way than DialogBoxW")
has("theme_dialog", "dialog_fit(dlg);", "dialog_scroll_msg(dlg, msg, wp)")
has("dialog_fit", "rcWork", "dialog_narrow(dlg,", "dialog_lower(dlg,", "fit_dialog_text(dlg);")

# Clipping and badges.
if re.search(r"(?<!Ext)SelectClipRgn\(", main):
    bad("SelectClipRgn takes off the control's own clip: clip_round and clip_end")
has("clip_round", "LPtoDP(", "RGN_AND")
if main.count("CreateRoundRectRgn(") != 1:
    bad("a rounded clip is made outside clip_round")
if re.search(r"text_w\(dc, g_font, (?:s|chip|v->chip)\) \+ S\(12\)", main):
    bad("a badge's width is its words and S(12): at 125 % that is less than twice S(6)")
has("chip_w", "2 * S(6)")
has("paint_bar_row", "fill_stripes(", "if (striped)")

# The keyboard.
has("tab_move", "c == g_header || c == g_warnbar || c == g_jobpanel")
for link in ("g_goal_btn", "g_add_drive_btn", "g_warn_more", "g_warn_x[r]", "g_jp_x"):
    if not re.search(re.escape(link) + r" = panel_button\(", main):
        bad("%s is not a button the keyboard reaches" % link)
if "WS_TABSTOP" not in body("panel_button"):
    bad("the panels' buttons are no tab stops")

# The rest.
has("show_in_explorer", "plen >= MAX_PATH")
if "TVS_NOHSCROLL" in main:
    bad("the folders do not scroll sideways")
has("refresh_page", "g_page_filled[i] = g_cat != NULL;")
has("set_busy", "page_wait_show();")
has("page_area", "ShowScrollBar(")
for i in ("TAB_DB", "TAB_NEXT", "TAB_LOCAL", "TAB_STARRED", "TAB_ENCRYPT", "TAB_RESTORE"):
    has("layout_pages", "page_area(%s, &w, &h);" % i)
    has("page_min_height", "case %s:" % i)
if "IDC_SET_PLACES" in rc or "IDC_SET_PLACES" in main:
    bad("Settings has a box for the places, which follow the copies")
has("format_bytes", 'TN(b, L"%lld byte", L"%lld bytes")')
if main.count("reserve_that_fits(") < 4:
    bad("a drive where only the space kept free is in the way is said to be too small")
has("files_fit_cols", "g_files_want_copies")

print("all checks passed" if not failures else "%d failed" % len(failures))
sys.exit(1 if failures else 0)
