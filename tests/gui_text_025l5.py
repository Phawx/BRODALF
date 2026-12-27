#!/usr/bin/env python3
"""Helper l5 of the 0.25.0 critique's Low findings: the window app's text,
layout and translations, and the README. Each block is named by the
critique's number.

The window app only builds for Windows, so these checks read its source,
its German and Spanish translations and the README; each layout change was
also looked at under Wine at 1232x786 and at the smallest size, in en, de
and es (before and after screenshots kept with the fix's evidence).

W11  the drive cards fold before the full-copy bars, which in a wide
     window move up beside the verdict.
W20  the README gives the many-files-changed guard's quarter and its 50
     files, as the backup has them (owner's answer 98).
W21  the README names the drive test question's buttons as the window
     does; the question names the drive by the name just given.
W23  the room kept free on a drive is said in whole sentences; the dialog
     at set-up measures it after BRODALF's own files are on the drive, as
     the warning bar does.
W24  a drive's details say once that its copies were never checked.
W25  a headline that does not fit beside its buttons gets a line of its
     own (the verdict, the job's end), the job's buttons wrap, and a line
     cut short ends in "...".
W26  German and Spanish card states fit a card; the Encryption tab's intro
     starts with the passphrase warning; a list column is never narrower
     than its heading.
W27  the recovery sheet's sizes in the window's language; an extra place
     at its limit.
W28  one translation per label.
W29  the German drive test question.
W30  "never checked" as words of their own.

Usage: gui_text_025l5.py <source folder>
"""
import json
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ONLY = set(a.upper() for a in sys.argv[2:])


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
readme = read("README.md")
sheet = read("src", "sheet.c")
backup = read("src", "backup.c")
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def want(n):
    return not ONLY or n in ONLY


def c_strings(text):
    return "".join(json.loads('"%s"' % s) for s in re.findall(r'L?"((?:[^"\\]|\\.)*)"', text))


def body(name):
    """The text of one C function in gui/main.c (static, at the start of a line)."""
    m = re.search(r"^static [^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\n\{\n", main, re.M)
    if not m:
        bad("no function %s in gui/main.c" % name)
        return ""
    return main[m.start():main.find("\n}\n", m.end())]


def tstrings(text):
    """The T(L"...") texts in text."""
    return [c_strings(m.group(1)) for m in re.finditer(r'\bT\(((?:L"(?:[^"\\]|\\.)*"\s*)+)\)', text)]


def po(lang):
    """msgid -> list of msgstr forms, for one .po file."""
    text = read("gui", "lang", lang + ".po")
    out = {}
    for m in re.finditer(r'(?m)^msgid ((?:".*"\n)+)(?:msgid_plural (?:".*"\n)+)?((?:msgstr(?:\[\d\])? (?:".*"\n)+)+)', text):
        forms = [c_strings(f) for f in re.findall(r'msgstr(?:\[\d\])? ((?:".*"\n)+)', m.group(2))]
        out[c_strings(m.group(1))] = forms
    return out


DE, ES = po("de"), po("es")


def tr(msgid, lang):
    t = (DE if lang == "de" else ES).get(msgid)
    if not t or not t[0]:
        bad("%s.po has no translation of %r" % (lang, msgid))
        return []
    return t


# ---- W11: the full-copy bars go last.
if want("W11"):
    hm = body("header_measure")
    if "w >= S(1000) && g_hd_fold < 1;" not in hm:
        bad("W11: the drive cards beside the verdict do not fold first")
    if "} else if (g_ncards && g_hd_fold < 1) {" not in hm:
        bad("W11: the drive cards under the verdict do not fold first")
    if "if (g_nhbars && g_hd_fold < 2) {" not in hm:
        bad("W11: the full-copy bars fold with the cards, not after them")
    if "bars_side" not in hm:
        bad("W11: in a wide window the bars do not move up beside the verdict when the cards fold")

# ---- W20: the guard's quarter and 50 files, as the backup has them.
if want("W20"):
    n = re.search(r"#define MASS_CHANGE_MIN_FILES (\d+)", backup)
    if not n or "changed * 4 >= held" not in backup:
        bad("W20: src/backup.c's guard is not a quarter of at least MASS_CHANGE_MIN_FILES any more; update the README")
    else:
        para = readme[readme.find("If many of the files whose copies on that drive were up to date"):]
        para = para[:para.find("A backup never fills a drive")]
        flat = " ".join(para.split())
        for w in ("a quarter or more", "at least %s such files" % n.group(1), "Of 10 to %d files it takes nine in ten" % (int(n.group(1)) - 1)):
            if w not in flat:
                bad("W20: the README's mass-change guard does not say %r" % w)

# ---- W21: the drive test question's buttons, and the drive's name.
if want("W21"):
    flat = " ".join(readme.split())
    if "Back up without testing" in flat:
        bad("W21: the README still names a button Back up without testing")
    if "whether to test the drive (below): **Back up now**" not in flat or "or **Test it first**" not in flat:
        bad("W21: the README does not name the buttons Back up now and Test it first")
    q = body("ask_drive_test_first")
    if 'T(L"Back up now\\n' not in q or 'T(L"Test it first\\n' not in q:
        bad("W21: the window's buttons are not Back up now and Test it first")
    if "static int ask_drive_test_first(const char *root, const char *label)" not in main or "ask_drive_test_first(j->root, j->label)" not in main:
        bad("W21: the question does not name the drive by the name just given")
    if any("the drive at %ls" in s for s in tstrings(q)):
        bad("W21: the question still names the drive by its letter alone")

# ---- W23: whole sentences, and one figure for BRODALF's own files.
if want("W23"):
    kf, nf, nr = body("kept_free_words"), body("nothing_fits_words"), body("warn_no_room")
    keep = tstrings(kf)
    hosts = tstrings(nf)
    if len(keep) != 3 or not all(s.startswith("BRODALF ") and s.endswith(".") for s in keep):
        bad("W23: what is kept free is not said in whole sentences: %r" % keep)
    if len(hosts) != 3 or not all(s.startswith("%ls ") for s in hosts):
        bad("W23: the nothing-fits sentences still put the kept-free words mid-sentence: %r" % hosts)
    for s in tstrings(nr):
        if "keeps %ls free" in s:
            bad("W23: the set-up dialog still puts the kept-free words mid-sentence")
    for lang in ("de", "es"):
        for s in keep:
            for t in tr(s, lang):
                if not t.endswith("."):
                    bad("W23: %s: %r is not a whole sentence" % (lang, t))
        for s in hosts:
            for t in tr(s, lang):
                if not t.startswith("%ls "):
                    bad("W23: %s: %r does not start with the kept-free sentence" % (lang, t))
    i = main.find("if (copy_owed) {\n                bd_catalog_copy_to_media(g_cat, id);")
    after = main[i:i + 900] if i >= 0 else ""
    if "bd_backup_preview(g_cat, id, 0, &pv)" not in after or "j->no_room_reserve = pv.reserve_bytes;" not in after:
        bad("W23: the set-up dialog's room is not measured again once BRODALF's own files are on the drive")

# ---- W24: never checked, said once.
if want("W24"):
    if "} else if (!ms.copies_never_read) /* else the count below says it" not in main:
        bad("W24: a drive's details say twice that its copies were never checked")

# ---- W25: headlines that do not fit get a line of their own.
if want("W25"):
    hm = body("header_measure")
    if "if (below) y += S(8) + S(32);" not in hm or "text_w(mdc, g_font_title, head) > tw || sub_lines > 3" not in hm:
        bad("W25: the verdict's button does not move under the words when they do not fit beside it")
    if "DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS" not in body("header_paint"):
        bad("W25: the line under the verdict is cut with no ...")
    if "jp_title_below(w)" not in body("jobpanel_height") or "jp_title_below(pw)" not in body("jobpanel_paint"):
        bad("W25: the job's end title is still cut beside its buttons")
    if "rows++;" not in body("jp_buttons") or "jp_buttons(rc.right, y, 1, NULL);" not in body("jobpanel_layout"):
        bad("W25: the job panel's buttons do not wrap onto a second row")
    if "DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS" not in body("jobpanel_paint"):
        bad("W25: what the job did is cut with no ...")

# ---- W26: German and Spanish text that fits.
if want("W26"):
    a = main.find('swprintf(c->chip, 120, L"%ls", d->connected ? (broken')
    b = main.find('tip_line(c->tip, 900, L"%ls", c->chip);')
    chips = set()
    for line in main[a:b].split("\n"):
        if "c->chip" in line:
            chips.update(c_strings(m.group(1)) for m in re.finditer(r'L"((?:[^"\\]|\\.)*)"', line))
    chips.discard("%ls")
    chips.discard("")
    for lang in ("de", "es"):
        for c in sorted(chips):
            for t in (DE if lang == "de" else ES).get(c, []):
                shown = t.replace("%lld", "12").replace("%ls", "Blue")
                if len(shown) > 27:
                    bad("W26: %s: the card state %r is cut on a drive card (%d characters)" % (lang, t, len(shown)))
    intro = c_strings(re.search(r"set_text_if\(ID_ENC_INTRO,\s*(?:/\*.*?\*/\s*)?T\(((?:L\"(?:[^\"\\]|\\.)*\"\s*)+)\)", main, re.S).group(1))
    if not intro.startswith("Keep your passphrase and your recovery sheet safe"):
        bad("W26: the Encryption tab's intro does not start with the passphrase warning")
    for lang, start in (("de", "Bewahren Sie Ihre Passphrase"), ("es", "Guarda bien tu frase de contraseña")):
        for t in tr(intro, lang):
            if not t.startswith(start):
                bad("W26: %s: the Encryption tab's intro does not start with the passphrase warning" % lang)
    if "Header_GetItem(hd, i, &hi)" not in body("lv_fit_all"):
        bad("W26: a list column can still be narrower than its heading")

# ---- W27: the sheet in the window's language, and an extra place's limit.
if want("W27"):
    pb = sheet[sheet.find("static void put_bytes"):]
    pb = pb[:pb.find("\n}\n")]
    if "bd_size_words(" not in pb:
        bad("W27: the sheet's sizes do not go through the window's words")
    if "bd_set_size_words(drive_size_words);" not in main or "format_bytes(n, w, 64);" not in body("drive_size_words"):
        bad("W27: the window app does not give the sheet its own size words")
    if "m->secondary && m->limit_bytes > 0" not in sheet or 'W("the size limit you set")' not in sheet:
        bad("W27: an extra place's row on the sheet does not give its limit")
    for w in ("the size limit you set", "left under the limit"):
        if 'N_(L"%s")' % w not in main:
            bad("W27: %r is not among the sheet's words in gui/main.c" % w)
        for lang in ("de", "es"):
            tr(w, lang)

# ---- W28: one translation per label.
if want("W28"):
    def stem(s):
        s = s.replace("&", "").strip()
        s = re.sub(r"^%ls\s+", "", s)
        s = re.sub(r"(\.\.\.|…|\.|:)$", "", s.strip())
        return s.strip()

    labels = {"de": ["Status of every drive"],
              "es": ["Status of every drive", "No backup drives yet", "Your changes are saved", "Not plugged in. Last seen %ls"]}
    for lang, ls in labels.items():
        table = DE if lang == "de" else ES
        for label in ls:
            seen = set()
            for k, v in table.items():
                if stem(k) == label and v and v[0]:
                    seen.add(stem(v[0]))
            if len(seen) > 1:
                bad("W28: %s translates %r %d ways: %r" % (lang, label, len(seen), sorted(seen)))
    ex = set()
    for k, v in ES.items():
        if '"Dropbox folder on the laptop"' in k and v and v[0]:
            ex.update(re.findall(r'"(Carpeta de Dropbox[^"]*)"', v[0]))
    if len(ex) != 1:
        bad("W28: es gives the Dropbox example %d ways: %r" % (len(ex), sorted(ex)))

# ---- W29: the German drive test question.
if want("W29"):
    k = [k for k in DE if k.startswith("Some drives say they are bigger than they are")]
    t = DE[k[0]][0] if k else ""
    if "die %ls freien Platz" in t or "Testdaten" not in t:
        bad("W29: the German drive test question is still ungrammatical: %r" % t)

# ---- W30: "never checked" as words of their own.
if want("W30"):
    if 'L"%lld copy, never checked", L"%lld copies, never checked"' not in main:
        bad("W30: the Check drive menu has no words of its own for a drive never checked")
    if 'g->ms.last_check_ms ? when : T(L"never")' in main:
        bad("W30: the Check drive menu still puts \"never\" after \"last checked\"")
    for lang in ("de", "es"):
        for t in tr("%lld copy, never checked", lang):
            if "zuletzt" in t or "última vez" in t:
                bad("W30: %s: %r" % (lang, t))

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
