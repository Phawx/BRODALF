#!/usr/bin/env python3
"""Fix check of 0.24.0, group abi: the window app's side, checked in the
source (the window app is built and looked at on Windows in CI).

Usage: gui_text_024abi.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(SRC, "tools"))
import lang  # noqa: E402


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
failures = []
PO = {}
for code in ("de", "es"):
    PO[code] = {e.msgid: e for e in lang.read_po(os.path.join(SRC, "gui", "lang", code + ".po")) if not e.obsolete}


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


def translated(msgid, name, plural=False):
    """msgid has a German and a Spanish translation (both forms for a plural)."""
    for code, entries in PO.items():
        e = entries.get(msgid)
        if not e or not e.msgstr.get(0) or (plural and (e.plural is None or not e.msgstr.get(1))):
            bad("%s: %s.po lacks %r" % (name, code, msgid[:70]))


# U224, U65: the engine's words for a drive or place that is BRODALF's own
# folder on a drive have the app's words.
for what in ("drive", "place"):
    msg = ("%%ls is BRODALF's own folder on a backup drive, so it cannot be a %s: its copies would be mixed with that "
           "drive's. Nothing was set up." % what)
    has(main.replace('"\n        L"', "").replace('. "\n        L"', ". "), msg, "core lines", "U224")
    translated(msg, "U224")

# U161: a drive folder renamed under any name is neither a new drive nor a
# wiped one (src/media.c: bd_media_init, bd_media_erased and
# bd_media_maybe_erased refuse it, cli_fixes_024abi U161); the app has words
# for the engine's line.
msg = ("%ls holds this database's BRODALF folder under another name, BRODALF\\%ls, and no folder BRODALF\\%ls: its copies "
       "are most likely in it. Rename it back to BRODALF\\%ls and try again. Nothing was done.")
has(main.replace('"\n        L"', ""), msg.replace("\\", "\\\\"), "core lines", "U161")
translated(msg, "U161")
media = read("src", "media.c")
for fn in ("bd_media_maybe_erased", "bd_media_erased", "bd_media_init"):
    m = re.search(r"\n\w[\w \*]*\b%s\([^;{]*\)\s*\{" % fn, media)
    if not m or "renamed" not in media[m.end():media.find("\n}", m.end())]:
        bad("U161: %s does not look for this database's renamed folder" % fn)

# U176: an extra place where no starred file fits: the Starred tab's row and
# the place's details say why, the job's end and the card speak of the place,
# not of the drives' reserve, and the engine's new lines have the app's words
# (the engine side: cli_fixes_024abi U176).
has(main, 'swprintf(nr, 96, T(L"No room: %lld (%ls)"), (long long)ps.no_room_files, a);', "the extra places list", "U176")
has(main, 'kv_row(lv, KV_FACT, T(L"No room"), L"%ls"', "the place's details", "U176")
has(main, "if (full > 0 && bs.nothing_fits && place) {", "worker", "U176")
has(main, "j->nothing_fit_place ? T(L\"Nothing was copied: no starred file fits on the extra place\")", "job_headline", "U176")
has(main, "tip_line(c->tip, 900, d->secondary ? T(L\"No starred file fits on the extra place", "the card's tip", "U176")
# The Next backup tab no longer says a place gets a database copy at every backup
# (a place where no starred file fits gets none).
has(main, "one more at each backup that a starred", "the Next backup tab", "U176")
lacks(main, "(one more at each backup, each naming", "the Next backup tab", "U176")
for msg in ("No room: %lld (%ls)", "No room", "Nothing was copied: no starred file fits on the extra place",
            "No starred file fits on %ls: it has %ls free, and BRODALF's own files there (the next copy of the database) take %ls.",
            "The database was not copied to %ls: no starred file fits there.",
            "The database was not copied to the extra place: no starred file fits there."):
    translated(msg, "U176")
translated(" No starred file fits on this extra place after the room BRODALF's own files take there: %lld file (%ls) waits "
           "until there is room. Make room there.", "U176", plural=True)

# U82: at the least window size the Starred files, Encryption and Restore
# tabs keep three rows in each list. English fits in 730 pixels
# (gui_layout_023k); German and Spanish put the Encryption tab's buttons on
# more rows, which took a list's row. The window's least height is now what
# layout works out the lists need, all folded (g_layout_need_h), and a
# window lower than that is made that high.
lay = body("layout")
has(lay, "int need_client = rc.bottom + target - (body_h + give);", "layout", "U82")
has(lay, "if (pass == 4) {", "layout", "U82 (worked out all folded)")
has(lay, "PostMessageW(g_main, WM_APP_ROOM, 0, 0);", "layout", "U82")
m = re.search(r"case WM_GETMINMAXINFO: \{.*?return 0;", main, re.S)
mm = m.group(0) if m else ""
has(mm, "int need = g_layout_need_h + (wr.bottom - wr.top) - (cr.bottom - cr.top);", "WM_GETMINMAXINFO", "U82")
has(mm, "if (need > mm->ptMinTrackSize.y) mm->ptMinTrackSize.y = need;", "WM_GETMINMAXINFO", "U82")
if mm.find("g_layout_need_h") > mm.find("rcWork") >= 0:
    bad("U82: the least height for the lists is applied after the screen's height caps it")
m = re.search(r"case WM_APP_ROOM: \{.*?return 0;\n    \}", main, re.S)
room = m.group(0) if m else ""
has(room, "SetWindowPos(hwnd, NULL, 0, 0, wr.right - wr.left, want, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);", "WM_APP_ROOM", "U82")
has(room, "mi.rcWork.bottom - mi.rcWork.top", "WM_APP_ROOM", "U82 (never more than the screen)")

# Measured as gui_layout_023k does, in a stand-in font (Liberation Sans
# 12 px, Arial's widths), at the widths a tab's buttons get in a 600-pixel
# window: German and Spanish do take more rows than English, which is what
# the least height above makes room for (shown, not failed).
try:
    from PIL import ImageFont
    font = ImageFont.truetype("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", 12)
except Exception as e:  # no stand-in font here: the rest is checked
    font = None
    print("U82: button rows not measured (%s)" % e)
if font:
    texts = {}
    for m in re.finditer(r'page_(?:button|check|primary)\(TAB_\w+, T\(L"((?:[^"\\]|\\.)*)"\), (ID_\w+)\);', main):
        texts.setdefault(m.group(2), []).append(m.group(1).replace('\\"', '"'))
    for m in re.finditer(r'set_text_if\((ID_\w+), [^;]*?\? T\(L"((?:[^"\\]|\\.)*)"\) : T\(L"((?:[^"\\]|\\.)*)"\)', main):
        texts.setdefault(m.group(1), []).extend([m.group(2), m.group(3)])

    def tr(t, code):
        e = PO[code].get(t) if code != "en" else None
        return e.msgstr.get(0) if e and e.msgstr.get(0) else t

    def rows(ids, code, w):
        cx, n = 0, 1
        for i in ids:
            bw = max(64, max(font.getlength(tr(t, code)) for t in texts.get(i, ["x"])) + 24)
            if cx > 0 and cx + bw > w:
                cx, n = 0, n + 1
            cx += bw + 6
        return n

    more = []
    for name in ("g_star_btns", "g_place_btns", "g_enc_btns", "g_enc_btns2", "g_rest_btns", "g_rest_btns2"):
        m = re.search(r"static const int %s\[\] = \{([^}]*)\};" % name, main)
        ids = [x.strip() for x in m.group(1).split(",")] if m else []
        if not ids or any(i not in texts for i in ids):
            bad("U82: the buttons of %s are not all found" % name)
            continue
        for code in ("de", "es"):
            if rows(ids, code, 544) > rows(ids, "en", 544):
                more.append("%s %s: %d rows, %d in English" % (code, name, rows(ids, code, 544), rows(ids, "en", 544)))
    if more:
        print("U82: buttons on more rows than in English, which the least height makes room for: " + "; ".join(more))

# U64: an extra place is not called a drive. The check question uses words
# that fit both; the engine names a damaged or missing copy on a place as
# being on "the extra place" (cli_fixes_024abi U64), and the app has words
# for that.
chk = body("check_drive")
for w in ("on the drive", "on a big drive"):
    lacks(chk, w, "check_drive (asked for a drive and an extra place)", "U64")
has(chk, "Checking changes nothing there.", "check_drive", "U64")
for m in ("Missing on the extra place: %ls", "Damaged on the extra place: %ls"):
    eng = "missing" if m.startswith("Missing") else "damaged"
    has(main, '{"%s on the extra place: %%p", N_(L"%s")},' % (eng, m), "core lines", "U64")
    translated(m, "U64")
lacks(main, "Check done: every copy on the drive was checked", "the check's summary", "U64")
lacks(main, "It changes nothing on the drive, and starts only", "the read-back tip (extra places too)", "U64")
media = read("src", "media.c")
has(media, 'place ? "damaged on the extra place: %s" : "damaged on drive: %s"', "src/media.c check_copies", "U64")

# U81: every count says its own singular or plural. A sentence with several
# counts is put together from pieces, one TN each, so "1 dañadas",
# "1 ya estaban", "1 gelöschte Dateien" and "1 older versions" are gone; and
# no T() (one form for every count) has a count before a plural word.
for old in ('T(L" Also kept: %lld deleted files', 'T(L" %lld went alongside', 'L"Check done: %lld copy checked, %lld good',
            'L"%ls: %lld file copied (%ls), %lld already there', 'in all, %lld failed', 'T(L" %lld need the passphrase.")',
            'T(L"%ls    %lld older versions kept on it', 'T(L"%ls    %lld deleted from their folders'):
    lacks(main, old, "gui/main.c", "U81")
for m in re.finditer(r'(?<![A-Za-z_])T\(L"((?:[^"\\]|\\.)*)"', main):
    t = m.group(1)
    if re.search(r'%lld (?:\w+ )?(deleted files|older versions|copies|went|need|were|have)\b', t) and "%lld of" not in t:
        bad("U81: one form for every count: T(L\"%s\")" % t[:90])
piece_forms = {
    "%lld good": ("es", "%lld buena", "%lld buenas"),
    "%lld damaged": ("es", "%lld dañada", "%lld dañadas"),
    "%lld missing": ("es", "%lld ausente", "%lld ausentes"),
    "%lld already there": ("es", "%lld ya estaba", "%lld ya estaban"),
    "%lld failed": ("es", "%lld fallido", "%lld fallidos"),
    "%lld deleted file (%lld short of the goal)": ("de", "%lld gelöschte Datei (", "%lld gelöschte Dateien ("),
    " %lld went alongside an older copy (under .versions): nothing there was overwritten.": ("es", " %lld se guardó", " %lld se guardaron"),
}
for msgid, (code, one, many) in piece_forms.items():
    translated(msgid, "U81", plural=True)
    e = PO.get(code, {}).get(msgid)
    if e and not (e.msgstr.get(0, "").startswith(one) and e.msgstr.get(1, "").startswith(many)):
        bad("U81: %s.po %r: %r / %r" % (code, msgid[:40], e.msgstr.get(0), e.msgstr.get(1)))
e = PO.get("de", {}).get("%lld missing")
if e and e.msgstr.get(0) != "%lld fehlt":
    bad("U81: de.po '%%lld missing' for one is %r" % e.msgstr.get(0))
has(body("check_counts"), 'TN(bad, L"%lld damaged", L"%lld damaged")', "check_counts", "U81")
has(main, 'T(L" Also kept: %ls and %ls."), del, old);', "the files-at-risk summary", "U81")

# U92: German text the app's own widths cut. Measured in a stand-in font
# (Liberation Sans, Arial's widths): the extra-place dialog's label (254
# dialog units, two lines, 8 pt) keeps every word on its two lines with
# room to spare, and the card's "Same disk as" chip with a drive's name is
# no wider in German than in Spanish, which is seen to fit.
rc = read("gui", "brodalf.rc")
m = re.search(r'LTEXT "((?:[^"]|"")*)", IDC_PLACE_LABEL_TEXT, \d+, \d+, (\d+), (\d+)', rc)
if not m:
    bad("U92: the extra place dialog's label is not found in brodalf.rc")
else:
    label = m.group(1).replace('""', '"')
    try:
        from PIL import ImageFont
        sans = "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
        f11, f12 = ImageFont.truetype(sans, 11), ImageFont.truetype(sans, 12)
    except Exception as e:
        f11 = None
        print("U92: not measured (%s)" % e)
    if f11:
        def lines(text, width):
            out, cur = [], ""
            for word in text.split(" "):
                c = (cur + " " + word).strip()
                if f11.getlength(c) > width and cur:
                    out.append(cur)
                    cur = word
                else:
                    cur = c
            return out + [cur]
        # 254 dialog units are about 381 pixels; 15% less for the fonts that
        # run wider (the old German label, seen cut, takes three lines here).
        width = int(m.group(2)) * 1.5 * 0.85
        for code in ("en", "de", "es"):
            e = PO[code].get(label) if code != "en" else None
            text = e.msgstr.get(0) if e else label
            if code != "en" and not e:
                bad("U92: %s.po lacks the extra place label" % code)
                continue
            got = lines(text, width)
            if len(got) > 2:
                bad("U92: %s: the extra place label takes %d lines in its two: %r" % (code, len(got), got))
        chips = {}
        for code in ("de", "es"):
            e = PO[code].get("Same disk as %ls")
            chips[code] = f12.getlength((e.msgstr.get(0) if e else "Same disk as %ls").replace("%ls", "Blau Seagate"))
        if chips["de"] > chips["es"] + 2:
            bad("U92: the German chip \"Same disk as Blau Seagate\" is %d pixels, the Spanish one (which fits) %d" %
                (chips["de"], chips["es"]))
        e = PO["de"].get("Same disk as your files")
        if e and f12.getlength(e.msgstr.get(0)) > f12.getlength(PO["es"]["Same disk as your files"].msgstr.get(0)) + 2:
            bad("U92: the German chip \"Same disk as your files\" is wider than the Spanish one")

# U150: with no database open the tabs do not switch by any way in: the
# View menu's tab items are greyed with them, and Ctrl+Tab, Ctrl+Shift+Tab,
# Ctrl+PgUp/PgDn and Ctrl+1..6 (which send those items' commands) do nothing.
um = body("update_menus")
has(um, "for (int i = 0; i < N_TABS; i++) EnableMenuItem(g_menu_view, (UINT)(ID_M_TAB_FIRST + i), tab_how);", "update_menus", "U150")
has(um, "EnableMenuItem(g_menu_view, ID_M_NEXT_TAB, tab_how);", "update_menus", "U150")
has(um, "EnableMenuItem(g_menu_view, ID_M_PREV_TAB, tab_how);", "update_menus", "U150")
has(um, "UINT tab_how = MF_BYCOMMAND | (g_cat ? MF_ENABLED : MF_GRAYED);", "update_menus", "U150")
mp = body("main_proc")
has(mp, "if (g_cat) show_tab((g_tab + (LOWORD(wp) == ID_M_NEXT_TAB ? 1 : N_TABS - 1)) % N_TABS);", "main_proc (next/previous tab)", "U150")
has(mp, "if (g_cat) show_tab(LOWORD(wp) - ID_M_TAB_FIRST);", "main_proc (a tab by its item)", "U150")
readme = read("README.md")
i = readme.find("### Opening a database")
part = readme[i:i + 900]
if "the tabs and the\n**Tools** menu are greyed out" in part:
    bad("U150: README still says the tabs are greyed out")
has(part, "Ctrl+Tab", "README's Opening a database", "U150")

# ---- (new checks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
