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
for lst in ("ID_STAR_LIST", "ID_PLACE_LIST", "ID_REST_LIST"):
    if not re.search(r"list_three_rows\(CTL\(" + lst + r"\)\)", lp + body("page_min_height")):
        bad("U82: layout_pages does not keep three rows in %s" % lst)
# The encrypted folders keep as many rows as there are, up to three: the
# words over them do not fold for empty rows.
if "list_few_rows(CTL(ID_ENC_LIST))" not in body("page_min_height") or "list_few_rows(el)" not in lp:
    bad("U82: layout_pages does not keep the encrypted folders' rows")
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

# U64: an extra place in its own words. Damaged files names the drives
# first and the extra places apart; a place's details say found, not
# plugged in, and say its copies never count, not the disk it shares.
dc = body("table_damaged_cb")
has(dc, "m && m->secondary", "table_damaged_cb", "U64 (places apart from drives)")
has(dc, 'TN(n_places, L"extra place: %ls", L"extra places: %ls")', "table_damaged_cb", "U64")
has(body("table_damaged"), "t.dl = load_drives();", "table_damaged", "U64")
cn = body("count_note")
i, j = cn.find("if (d->secondary)"), cn.find("same_disk_all_roots")
if i < 0 or j < 0 or i > j:
    bad("U64: count_note gives the same-disk reason for an extra place")
has(cn, "never counts toward your full copies", "count_note", "U64")
df = body("drive_form")
has(df, 'd->secondary ? T(L"Found at %ls") : T(L"Plugged in now at %ls")', "drive_form", "U64")
has(df, 'T(L"Not found now. Last found %ls at %ls")', "drive_form", "U64")
if not re.search(r'if \(ms\.files_not_here && !place\)', df):
    bad("U64: drive_form counts an extra place against every file")

# U191: roots on one disk that is not plugged in are asked about in one
# dialog, which closes itself when the disk is plugged in; and a disk
# plugged in with no dialog up drops "cannot be found" at once, though a
# job runs (the figures are read again only after it).
am = body("ask_missing_roots")
has(am, "relocate_disk_roots(grp, ng, disk)", "ask_missing_roots", "U191")
has(am, "wcscmp(d2, disk) != 0", "ask_missing_roots", "U191 (the same disk only)")
rd = body("relocate_disk_roots")
has(rd, "roots_wait_cb", "relocate_disk_roots", "U191 (closes when the disk is back)")
has(rd, "bd_source_wait_for_disk(g_cat, g[k]->id, 1)", "relocate_disk_roots", "U191")
has(body("fig_source_cb"), "f->missing_path[f->n_missing]", "fig_source_cb", "U191")
rb = body("roots_back_now")
for what in ('L"missing:%lld"', "is_folder(f->missing_path[i])", "f->n_missing--;", "f->away_why = BD_ROOT_NOT_SCANNED;", "update_drives_label();"):
    has(rb, what, "roots_back_now", "U191")
m = re.search(r"case WM_DEVICECHANGE:.*?return TRUE;", main, re.S)
has(m.group(0) if m else "", "wp == DBT_DEVICEARRIVAL && (((DEV_BROADCAST_VOLUME *)hdr)->dbcv_unitmask & g_root_letters)) roots_back_now();",
    "WM_DEVICECHANGE", "U191")

# U92: German and Spanish text whole in the dialogs' buttons, tick boxes
# and labels. Each text of brodalf.rc, and the button texts set while the
# dialog runs, is measured in English, German and Spanish (the .po files)
# against its control, in dialog units: in a stand-in font (Liberation
# Sans, Arial's widths) whose own average character width gives the unit,
# as Windows does with the dialog's font. What does not fit must be one the
# dialog grows to its text when it opens (fit_button_row, fit_right_button,
# fit_dialog_text).
has(body("fit_dialog_text"), "SetWindowLongW(c[i].h, GWL_STYLE, st | BS_MULTILINE);", "fit_dialog_text", "U92 (one-line tick boxes)")
has(body("place_proc"), "fit_dialog_text(dlg);", "place_proc", "U92")
has(body("deleted_proc"), "lv_fit_all(GetDlgItem(dlg, IDC_DEL_LIST), 1);", "deleted_proc", "U92 (the New column)")


def po_table(text):
    d = {}
    for e in text.split("\n\n"):
        m = re.search(r'^msgid ((?:".*"\n?)+)', e, re.M)
        s = re.search(r'^msgstr(?:\[0\])? ((?:".*"\n?)+)', e, re.M)
        if m and s:
            mid = "".join(re.findall(r'"(.*)"', m.group(1))).replace('\\"', '"')
            d[mid] = "".join(re.findall(r'"(.*)"', s.group(1))).replace('\\"', '"')
    return d


try:
    from PIL import ImageFont
    font = ImageFont.truetype("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", 12)
except Exception as e:  # no stand-in font here: the rest is checked
    font = None
    print("U92: dialog widths not measured (%s)" % e)

if font:
    langs = {"de": po_table(read("gui", "lang", "de.po")), "es": po_table(read("gui", "lang", "es.po"))}

    def width(t):
        return font.getlength(t.replace("&", ""))

    unit = (width("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") / 26 + 1) / 2 / 4
    procs = dict(re.findall(r"MAKEINTRESOURCEW\((IDD_\w+)\), \w+, (\w+_proc)\)", main))

    def fitted(dialog):
        """The controls the dialog sizes to its text when it opens."""
        b = body(procs[dialog]) if dialog in procs else ""
        ids = set(re.findall(r"fit_right_button\(dlg, (\w+),", b))
        for arr in re.findall(r"static const int row\[\] = \{([^}]*)\};\s*fit_button_row\(dlg, row", b):
            ids.update(x.strip() for x in arr.split(","))
        return ids, "fit_dialog_text(dlg)" in b

    def check(dialog, cid, kind, text, w, h, multi):
        ids, texts = fitted(dialog)
        for lang in ("en", "de", "es"):
            t = text if lang == "en" else langs[lang].get(text, text)
            if kind == "button":
                if width(t) / unit + 10 > w and cid not in ids:
                    bad("U92: %s %s cut in %s: %r in %d units" % (dialog, cid, lang, t, w))
            elif kind == "check":
                lines = max(1, h // 9) if multi else 1
                if width(t) / unit + 14 > w * lines and not texts:
                    bad("U92: %s %s cut in %s: %r" % (dialog, cid, lang, t))
            else:
                lines = -(-int(width(t) / unit) // max(1, w - 3))
                if lines * 8 > h + 1 and not texts:
                    bad("U92: %s %s cut in %s: %r needs %d lines" % (dialog, cid, lang, t, lines))

    for dm in re.finditer(r"^(IDD_\w+) DIALOGEX.*?\nBEGIN\n(.*?)\nEND", rc, re.S | re.M):
        dialog = dm.group(1)
        for line in dm.group(2).split("\n"):
            m = re.match(r'\s*(PUSHBUTTON|DEFPUSHBUTTON|AUTOCHECKBOX|LTEXT)\s+"((?:[^"]|"")+)",\s*(-?\w+),\s*\d+,\s*\d+,\s*(\d+),\s*(\d+)(.*)', line)
            if m:
                kind = {"LTEXT": "text", "AUTOCHECKBOX": "check"}.get(m.group(1), "button")
                check(dialog, m.group(3), kind, m.group(2).replace('""', '"'), int(m.group(4)), int(m.group(5)), "BS_MULTILINE" in m.group(6))
                continue
            m = re.match(r'\s*CONTROL\s+"((?:[^"]|"")+)",\s*(-?\w+),\s*"Button",\s*([^,]*),\s*\d+,\s*\d+,\s*(\d+),\s*(\d+)', line)
            if m and "CHECKBOX" in m.group(3):
                check(dialog, m.group(2), "check", m.group(1).replace('""', '"'), int(m.group(4)), int(m.group(5)), "BS_MULTILINE" in m.group(3))
    # Button texts set while a dialog runs, with a drive named as in the report.
    for dialog, cid, text, w in (("IDD_TABLE", "IDC_TABLE_OPEN", "Back up this version", 124),
                                 ("IDD_TABLE", "IDC_TABLE_RESTORE", "Restore the good copy...", 160),
                                 ("IDD_TABLE", "IDC_TABLE_RESTORE", "Restore the drive's copy...", 160),
                                 ("IDD_RISK", "IDC_RISK_BACKUP", "Back up to %ls", 116),
                                 ("IDD_RISK", "IDC_RISK_BACKUP", "Plug it in to back up", 116),
                                 ("IDD_RISK", "IDC_RISK_BACKUP", "Set up another drive...", 116)):
        ids, _ = fitted(dialog)
        for lang in ("en", "de", "es"):
            t = text if lang == "en" else langs[lang].get(text, text)
            if width(t.replace("%ls", "Blau Seagate")) / unit + 10 > w and cid not in ids:
                bad("U92: %s %s cut in %s: %r" % (dialog, cid, lang, t))

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
