#!/usr/bin/env python3
"""Family I of the 0.23.0 full pass: the window app's words, and the
German and Spanish translations of them, checked in the source.

The window app is checked by hand under Wine as well; these checks keep the
wording from sliding back. Usage: gui_text_023i.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
de = read("gui", "lang", "de.po")
es = read("gui", "lang", "es.po")
readme = read("README.md")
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


def po_str(po, msgid):
    """The msgstr of one msgid ("" if none), the .po's strings joined."""
    entries = po.split("\n\n")
    for e in entries:
        m = re.search(r'^msgid ((?:".*"\n?)+)', e, re.M)
        if not m:
            continue
        mid = "".join(re.findall(r'"(.*)"', m.group(1)))
        if mid == msgid:
            s = re.search(r'^msgstr(?:\[0\])? ((?:".*"\n?)+)', e, re.M)
            return "".join(re.findall(r'"(.*)"', s.group(1))) if s else ""
    return None


# U94: a count and a size are not joined by a comma that reads as a decimal comma.
lacks(main, 'L"%lld, %ls (one more at each backup', "gui/main.c", "U94")
for name, po in (("de", de), ("es", es)):
    t = po_str(po, "%lld (%ls; one more at each backup, none is ever removed)")
    if not t or re.search(r"%lld, %ls", t):
        bad("U94: %s.po has no translation in the new form: %r" % (name, t))

# U96: no database open, no "on the same database".
has(main, "tc.pszContent = can && g_cat ? w[1] : NULL;", "gui/main.c", "U96")

# U144: About names what starts by itself, in every language: the scan on opening, and since the
# window looks for changes when the person comes back to it, that one too.
has(main, "Apart from a scan when a database opens or you come back to the window, it does nothing until you press a button.", "gui/main.c", "U144")
has(readme, "Such\nscans are the one thing BRODALF starts by itself", "README.md", "U144")
has(de, "Abgesehen von einem Scan beim Öffnen einer Datenbank", "de.po", "U144")
has(es, "Aparte de un análisis al abrir una base de datos", "es.po", "U144")

# U150: the tabs are greyed with no database open.
has(main, "EnableWindow(g_tabs, g_cat != NULL);", "gui/main.c", "U150")

# U91: none, not some, when nothing was ever read back.
has(main, 'T(L"None, since they were written (the oldest %ls)%ls")', "gui/main.c", "U91")
has(main, "None of the copies on %ls was checked since it was written", "gui/main.c", "U91")
lacks(main, "Some of its copies were never checked since they were written, the oldest %ls.", "gui/main.c", "U91")

# U189: a check cut short says to check again, not to back up.
# The drive is named, as with several of them "the drive" does not say which.
has(main, '"\n                                 L"and run the check again."), names);', "gui/main.c", "U189")

# U196: a drive with no copies marked lost.
has(main, "holds no copies, so nothing changes in your full copies", "gui/main.c", "U196")

# U231: adding an extra place writes BRODALF's own files at once.
lacks(main, "Nothing is copied until you back up to it.", "gui/main.c", "U231")
for name, po in (("de", de), ("es", es)):
    lacks(po, "Nothing is copied until you back up to it.", name + ".po", "U231")

# U232: the save before closing and the snapshot reason go through the translation table.
m = re.search(r"static int save_before_close\(.*?\n}\n", main, re.S)
if not m or "widen(e8)" in m.group(0) or "core_line(e8" not in m.group(0):
    bad("U232: save_before_close does not put the engine's words through core_line")
lacks(main, "wchar_t *e = widen(err);\n        swprintf(j->summary, SUMMARY_LEN, T(L\"The snapshot did not work", "gui/main.c", "U232")

# U233 and U234: the count of files put back; "from your backup roots" for everything.
has(main, 'L"Where should the %lld deleted files go?"', "gui/main.c", "U233")
has(main, "Where should the deleted folder go? It holds %lld files.", "gui/main.c", "U233")
for name, po in (("de", de), ("es", es)):
    t = po_str(po, "Where should the %lld deleted file go?")
    if not t or "%lld" not in t:
        bad("U233: %s.po does not count the files: %r" % (name, t))
has(main, "were deleted from your backup roots?", "gui/main.c", "U234")

# U88: no full stop of their own before the joined sentence.
has(main, "no full stop of their own before the\n         * comma or the next full stop", "gui/main.c", "U88")

# U97: one German term, a right German menu item, one Spanish quote style.
lacks(de, "verschiedenen Orten", "de.po", "U97")
has(de, 'msgstr "B&eim letzten Scan von anderen Programmen geöffnete Dateien..."', "de.po", "U97")
lacks(de, "(Testdateien: %ls)", "de.po", "U97")
for q in ("«", "»"):
    lacks(es, q, "es.po", "U97")

# U45 and U93: what stays English is listed, and the recovery directions name the menus in German and Spanish.
for what in ("the recovery sheet", "READ ME.txt", "(CSV)", "`(restored <day>)`", "app log's own notes"):
    has(readme, what, "README.md", "U45/U93")
has(read("src", "sheet.c"), "Datei &gt; Datenbank von einem Sicherungslaufwerk zur&uuml;ckholen...", "src/sheet.c", "U45")
has(read("src", "newest.c"), "Wiederherstellung tab", "src/newest.c", "U45")
# The German and Spanish names given are those the menus show.
has(de, 'msgstr "Datenbank von einem Sicherungslaufwerk &zurückholen..."', "de.po", "U45")
has(es, 'msgstr "&Recuperar la base de datos de una unidad de copia de seguridad..."', "es.po", "U45")
has(de, 'msgid "Restore"\nmsgstr "Wiederherstellung"', "de.po", "U45")
has(es, 'msgid "Restore"\nmsgstr "Restaurar"', "es.po", "U45")

# U81: one file "does not" and "was", one deleted file is restored as "it", in every language.
has(main, 'TN(gone, L"Restore it too", L"Restore them too")', "gui/main.c", "U81")
has(main, 'L"%lld of your %lld files (%ls) does not have the %d copies in %d places you want yet"', "gui/main.c", "U81")
has(main, 'L" %lld of the deleted files was never backed up."', "gui/main.c", "U81")
for name, po, one in (("de", de, " %lld der gelöschten Dateien wurde nie gesichert."),
                      ("es", es, " %lld de los archivos eliminados nunca tuvo copia de seguridad.")):
    if po_str(po, " %lld of the deleted files was never backed up.") != one:
        bad("U81: %s.po has no singular for the deleted files never backed up" % name)

# U88: a passed drive test is logged once, by the job's own summary.
has(main, 'static const char passed_line[] = "the drive passed the test: all ";', "gui/main.c", "U88")

# U92: German badges short enough for their chips.
for long_one in ('msgstr "Verloren, jetzt angeschlossen"', 'msgstr "Testdaten noch zurückzulesen"'):
    lacks(de, long_one, "de.po", "U92")

# U194: the log keeps the copies listed in a dialog apart.
has(main, "*w++ = r[1] == L'\\n' ? L'.' : L';';", "gui/main.c", "U194")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
