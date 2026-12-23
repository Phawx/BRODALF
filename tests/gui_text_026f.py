#!/usr/bin/env python3
"""Helper f of the 0.26.0 critique: the window app in German and Spanish.
The window only builds for Windows, so these checks read its source and its
.po files; each was also looked at under Wine. The one that counts how
numbers are written builds that function on its own with the C compiler.
Each block is named by the critique's finding number.

Usage: gui_text_026f.py <source folder> [C compiler]
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
# String literals split over lines are put together, so a text is found whole.
flat = re.sub(r'"\s*\n\s*L"', "", main)
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def body(name, src=None):
    """The source of a function (its definition, not a declaration)."""
    for m in re.finditer(r"(?m)^[A-Za-z_][^\n;=]*\b%s\([^;{]*\)\s*\n\{" % re.escape(name), src or flat):
        end = (src or flat).find("\n}\n", m.end())
        return (src or flat)[m.start():end]
    bad("no function %s in gui/main.c" % name)
    return ""


def says(tag, *texts):
    for t in texts:
        if t.replace('"', '\\"').replace("\n", "\\n") not in flat:
            bad("%s: the window does not say %r" % (tag, t))


def not_says(tag, *texts):
    for t in texts:
        if t.replace('"', '\\"').replace("\n", "\\n") in flat:
            bad("%s: the window still says %r" % (tag, t))



sys.path.insert(0, os.path.join(SRC, "tools"))
import lang  # noqa: E402

PO = {}
for code in ("de", "es"):
    PO[code] = dict((e.msgid, e.msgstr) for e in lang.read_po(os.path.join(SRC, "gui", "lang", code + ".po"))
                    if e.msgid and not e.obsolete)


def lacks(tag, code, *words):
    """No translation holds the pattern."""
    for w in words:
        for msgid, forms in PO[code].items():
            for v in forms.values():
                if re.search(w, v):
                    bad("%s: %s.po still says %r: %r" % (tag, code, w, v[:90]))


# 98, 107: names in quotes, and one word for one thing, both by lang.py.
if not hasattr(lang, "check_words"):
    bad("98, 107: tools/lang.py has no check_words")
else:
    for p in lang.check_words(lang.po_files()):
        bad("98, 107: " + p)
    # The check itself sees the texts critique 0.26.0 quoted.
    with tempfile.TemporaryDirectory() as d:
        for code, now, other in (("de", "Jetzt nicht", "„Jetzt nicht“ lässt es so. Selbe Platte."), ("es", "Ahora no", "Ahora no la deja así.")):
            with open(os.path.join(d, code + ".po"), "w", encoding="utf-8") as f:
                f.write('msgid ""\nmsgstr "Plural-Forms: nplurals=2; plural=(n != 1);\\n"\n\nmsgid "Not now"\nmsgstr "%s"\n\n'
                        'msgid "Not now leaves it."\nmsgstr "%s"\n' % (now, other))
        got = lang.check_words([os.path.join(d, "de.po"), os.path.join(d, "es.po")])
        if len(got) != 2:
            bad("98, 107: check_words finds %r in a text with two mistakes" % got)

# 99: the hint about a passphrase that opens nothing does not say key only.
hint = "That one opens no copy of the database found, new or old. A copy keeps the passphrase and the recovery key the database had when it was saved: try an earlier one."
if "Passphrase oder" not in PO["de"].get(hint, {}).get(0, ""):
    bad("99: the German hint names only a key: %r" % PO["de"].get(hint))

# 100: the engine's causes are said in the language shown.
got = [p for p in lang.check_engine()[0]]
for p in got:
    bad("100: " + p)
if "cannot read %s: cannot open folder" not in lang.engine_formats()[0]:
    bad("100: lang.py does not see what bd_walk hands its error callback")
if re.search(r"err_cb\(ctx, pattern", read("src", "platform_win32.c")):
    bad("100: a folder that cannot be read is named with \\* after it")
if "core_line_known(message)" not in body("core_err"):
    bad("100: an engine line that is the cause of another stays English")
if "core_line(why)" not in body("setup_again_ok"):
    bad("100: why a disk is not the drive stays English")

# 101: files are backed up to a drive; the drive is not what is backed up.
lacks("101", "de", r"gesicherte[ns]? (Backup-|Sicherungs)?[Ll]aufwerk\b", r"Laufwerk[^.]* (seitdem )?gesichertes\b")

# 102: every count is written the same way: swprintf groups a plain %d or
# %lld, and keys and file names are written with raw_swprintf.
a, b = main.find("static int text_cut("), main.find("#define swprintf bd_swprintf")
cc = sys.argv[2] if len(sys.argv) > 2 else shutil.which("cc")
if a < 0 or b < a:
    bad("102: gui/main.c does not write counts in one place")
elif cc and os.name == "posix":
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "t.c")
        with open(c, "w", encoding="utf-8") as f:
            f.write("#include <stdarg.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <string.h>\n#include <wchar.h>\n" + main[a:b] + r"""
static const wchar_t *count_str(int64_t v, wchar_t *buf)
{
    if (v >= 1000) raw_swprintf(buf, COUNT_CAP, L"%lld.%03lld", (long long)(v / 1000), (long long)(v % 1000));
    else raw_swprintf(buf, COUNT_CAP, L"%lld", (long long)v);
    return buf;
}
static int n;
static void is(int r, const wchar_t *got, const wchar_t *want, int len)
{
    if (wcscmp(got, want) || r != len) { printf("%ls (%d), not %ls\n", got, r, want); n++; }
}
int main(void)
{
    wchar_t b[64], s[8];
    is(bd_swprintf(b, 64, L"%lld of %lld files (%d)", 747LL, 1566LL, 2466), b, L"747 of 1.566 files (2.466)", 26);
    is(bd_swprintf(b, 64, L"%04d-%02d %.*ls|%.1f|%.2ls|%lu|%lc|100%%", 2026, 7, 3, L"abcdef", 1.5, L"xyz", 1234ul, L'c'), b,
       L"2026-07 abc|1.5|xy|1234|c|100%", 30);
    is(bd_swprintf(b, 64, L"0x%08lX +0x%llx", 0xC0000005ul, 0x12345LL), b, L"0xC0000005 +0x12345", 19);
    is(raw_swprintf(b, 64, L"unread:%lld", 1566LL), b, L"unread:1566", 11);
    is(bd_swprintf(s, 8, L"%ls and more", L"abc"), s, L"abc an\x2026", -1);
    is(bd_swprintf(s, 8, L"%ls", L"abcdefghij"), s, L"abcdef\x2026", -1);
    is(bd_swprintf(s, 8, L"%ls", L"abcdefg"), s, L"abcdefg", 7);
    is(bd_swprintf(s, 8, L""), s, L"", 0);
    return n;
}
""")
        r = subprocess.run([cc, "-o", os.path.join(d, "t"), c], capture_output=True, text=True)
        r = r if r.returncode else subprocess.run([os.path.join(d, "t")], capture_output=True, text=True)
        if r.returncode:
            bad("102: " + (r.stdout + r.stderr)[:600])
for m in re.finditer(r'(?<!raw_)swprintf\((?:key|g_cut\.key|digits), [^;]*%(?:lld|d)', main):
    bad("102: a key is written as a count: %s" % m.group(0)[:80])
if "count_str(" not in body("core_piece"):
    bad("102: a count in an engine line is not written as the window's others")

if "n += 8" not in body("wadd"):
    bad("102: wadd leaves no room for the thousands separators, so a text loses its end")

# 103: the recovery sheet has the window's dates and counts.
for call in ("bd_set_time_words(drive_time_words);", "bd_set_count_words(drive_count_words);"):
    if call not in main:
        bad("103: the window does not give the sheet its way to write: " + call)

# 100: the table of texts grows, so that the last ones (the dialogs') are
# not left in English when there are more than it first had room for.
if "size_t cap = g_tr_cap * 2;" not in body("lang_add"):
    bad("100: texts past the size of the window's table stay English (%d in de.po)" % len(PO["de"]))

# 105, 108: sentences said wrong.
lacks("105", "de", r"^Passphrase vergessen")
lacks("105", "es", r"[Cc]ontraseña olvidada")
lacks("108", "de", r"(Stromausfall|Abziehen|Ausfall)[^.:]* (verlöre|es (bald )?noch verlieren|verlieren\.)")
lacks("108", "es", r"(corte de luz|fallo del disco|desconectarla)[^.:]* (perderl[oa]s?|la perdería|perdería las|perder sus)\b")

# 104: the words come before the bar; a long warning goes on two lines; an
# empty list leaves the text above it its room; two numbers stay whole.
if "BAR_LEAST" not in body("header_measure") or "g_hd_right_w" not in body("bars_measure"):
    bad("104: the words beside a full-copy bar do not come before the bar")
if "side_w < need" not in body("header_measure"):
    bad("104: the bars beside the verdict do not get the room their words need")
if "DT_WORDBREAK" not in body("warn_paint"):
    bad("104: a warning too long for one line is cut")
if body("layout_pages").count("list_rows_need(") != 3 or "list_rows_need(lv)" not in body("list_few_rows"):
    bad("104: an empty list still takes the room of the text above it")
if "{FC_STATUS, least_status}" not in body("files_fit_cols"):
    bad("104: a folder's two numbers can be cut in the state column")

# 111: OK and Cancel stay at the right edge; a line that just fits keeps its
# full stop.
if "last_right >= cl.right - side - 2" not in body("fit_button_row"):
    bad("111: a row of buttons at the right edge does not stay there")
if "need > w - pad && need <= w" not in body("fit_dialog_text"):
    bad("111: a line of text that only just fits loses its end")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all f window-app checks passed")
