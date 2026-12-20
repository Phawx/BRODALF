#!/usr/bin/env python3
"""Group d of the 0.25.0 critique's fixes (encryption and the recovery key):
the window app's side, checked in the source (the window app is checked
under Wine separately). The engine's side of the same findings is in
cli_fixes_025d.py. Usage: gui_text_025d.py <source folder>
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


def po_entries(text):
    """msgid -> list of msgstr (one, or one per plural form)."""
    out = {}
    for e in text.split("\n\n"):
        cur, d = None, {}
        for l in e.split("\n"):
            if l.startswith("#"):
                continue
            m = re.match(r'(msgid_plural|msgid|msgstr(?:\[\d\])?) (".*")$', l)
            if m:
                cur = m.group(1)
                d[cur] = eval(m.group(2))
            elif l.startswith('"') and cur:
                d[cur] += eval(l)
        if d.get("msgid"):
            out[d["msgid"]] = [v for k, v in sorted(d.items()) if k.startswith("msgstr")]
    return out


entries = dict((lang, po_entries(read("gui", "lang", lang + ".po"))) for lang in ("de", "es"))


def translated(msgid, name):
    for lang, ents in entries.items():
        got = ents.get(msgid)
        if got is None:
            bad("%s: %s.po has no entry for %r" % (name, lang, msgid[:80]))
        elif not all(got) or any(g == msgid for g in got if len(msgid) > 12):
            bad("%s: %s.po does not translate %r" % (name, lang, msgid[:80]))


def said(msgid, name, where=None):
    """The window app says msgid (in a T, TN or N_), and de and es translate it."""
    has(where or main, msgid.replace("\n", "\\n").replace('"', '\\"')[:60], "gui/main.c", name)
    translated(msgid, name)


# 2: the recovery sheet's folder is checked as the file it names (another
# drive letter for a root's folder, a link), and on a backup drive or in an
# extra place too, by the engine's bd_key_sheet_risk (cli_fixes_025d.py C2
# tests the engine's side), not by a text compare with the roots.
sheet_fn = None
for m in re.finditer(r"\nstatic \w+ (\w+)\([^;{]*\)\s*\{", main):
    if "Save the recovery sheet to print" in body(m.group(1)):
        sheet_fn = body(m.group(1))
        break
if not sheet_fn:
    bad("2: no function saves the recovery sheet")
else:
    has(sheet_fn, "bd_key_sheet_risk(g_cat, p8, &where)", "the recovery sheet's save", "2")
    has(sheet_fn, "ask_sheet_in_root(risk, where)", "the recovery sheet's save", "2")
    lacks(sheet_fn, "bd_root_holding(g_cat, p8)", "the recovery sheet's save", "2")
ask = body("ask_sheet_in_root")
for msgid in ("Save the recovery key on a backup drive?", "Save the recovery key in an extra place?",
              "The folder you chose is on the backup drive \"%ls\". Anyone who has the drive could read the recovery key on "
              "the sheet and open your encrypted backups.",
              "The folder you chose is in the extra place \"%ls\". Anyone who can open that folder could read the recovery "
              "key on the sheet and open your encrypted backups.",
              "Save it here anyway\nDelete the file once the sheet is printed."):
    said(msgid, "2", ask)

# W3: "Your backups are encrypted", the sheet's "This database is
# encrypted" and the new-key note's "Your files are encrypted with one key"
# only when something is (bd_catalog_encrypts_any; the sheet's engine side
# is cli_fixes_025d.py W3); else they say nothing is encrypted yet.
if sheet_fn:
    has(sheet_fn, "tc.pszContent = bd_catalog_encrypts_any(g_cat)", "the recovery sheet's question", "W3")
said("A passphrase is set, but nothing is encrypted yet. The sheet lists your drives and what is on them. It never shows "
     "the passphrase.", "W3", sheet_fn)
said("This database has a passphrase, but nothing is encrypted yet: no drive, extra place or folder is set to be "
     "encrypted, and neither is the database file.", "W3")
wos = body("warn_old_secret")
has(wos, "if (!bd_catalog_encrypts_any(g_cat)) {", "warn_old_secret", "W3")
i, j = wos.find("bd_catalog_encrypts_any"), wos.find("Your files are encrypted")
if i < 0 or j < 0 or j < i:
    bad("W3: warn_old_secret says the files are encrypted before it knows any are")
for msgid in ("New copies of the database open only with the new recovery key. The copies already on your drives still "
              "open with the old one, so keep the old sheet until every drive has had a backup since.\n\nNothing is "
              "encrypted yet. Whatever you encrypt later is encrypted with one key that does not change, and every copy "
              "of the database BRODALF put on a drive keeps that key locked with the passphrase and recovery key it had "
              "then. BRODALF never changes or deletes what is on a drive, so whoever has the old recovery key and one of "
              "those drives could read that too.",
              "New copies of the database open only with the new passphrase. The copies already on your drives still "
              "open with the old one.\n\nNothing is encrypted yet. Whatever you encrypt later is encrypted with one key "
              "that does not change, and every copy of the database BRODALF put on a drive keeps that key locked with "
              "the passphrase it had then. BRODALF never changes or deletes what is on a drive, so whoever has the old "
              "passphrase and one of those drives could read that too."):
    said(msgid, "W3", wos)


if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
