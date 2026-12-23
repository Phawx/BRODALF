#!/usr/bin/env python3
"""Helper b of the fixes for the 0.26.0 critique, the window app's side,
checked in the source. Each block names the critique finding (0.25.0's
with "o" after the number).

4    Recover takes the copy the engine picks: the newest of the line saved
     last, not the highest number; the other lines are named in the log
20   a damaged newest copy: which files the older one lacks and where they are;
     a backup root not found is not told as "nothing changed"
21   one passphrase for every copy; an older copy only when the person says so
23   drives that open only with the earlier passphrase are named
24   a save that needs the passphrase asks for it and saves
33   a check that skipped copies found damaged before says that they still are
71   turning the database's encryption off says that the recovery key goes
93   the drives not looked at are named after a recovery
96   the question among several databases says what each is of
40o  the recovered database is not put among a drive's copies

Usage: gui_text_026b.py <source folder>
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


def joined(text):
    """Strings split over lines, whole."""
    return re.sub(r'"\s*\n\s*L?"', "", text)


def has(text, what, where, name):
    if what not in joined(text):
        bad("%s: %s does not have %r" % (name, where, what))


def lacks(text, what, where, name):
    if what in joined(text):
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


def before(text, first, then, where, name):
    a, b = text.find(first), text.find(then)
    if a < 0 or b < 0 or a > b:
        bad("%s: %s does not have %r before %r" % (name, where, first, then))


# ---- 4 -----------------------------------------------------------------------------------------------
rec = body("recover_copy")
has(rec, "bd_catalog_copies_pick(rp.c, rp.n, secret, recovery, &t.pk)", "recover_copy", "4")
has(rec, "bd_catalog_recover(c->path, d8)", "recover_copy", "4")
has(rec, "if (!c->other_line || k == t.pk.best) continue;", "recover_copy", "4")
has(rec, "of another line of it", "recover_copy", "4")
lacks(rec, "from another drive: version", "recover_copy", "4")
has(body("found_settle"), "bd_catalog_copies_pick(rp.c, rp.n, NULL, 0, &pk)", "found_settle", "4")
has(rec, "bd_catalog_copy_is_own(g_cat, c->path, c->revision)", "recover_copy", "34")

has(rec, "copy_named(c->path, 1);", "recover_copy", "4")
has(body("offer_drive_database"), "copy_named(dc.path, 0)", "offer_drive_database", "4")

# ---- 20 ----------------------------------------------------------------------------------------------
has(rec, "bd_recover_lacks_set(g_cat, used_saved, rp.c[lost].path)", "recover_copy", "20")
lacks(main, "The next scan and backup catch up.", "gui/main.c", "20")
later = body("later_files_words")
has(later, "a restore does not bring them back", "later_files_words", "20")
has(later, "names where the newest copy of each file is", "later_files_words", "20")
after = body("after_scan")
has(after, "if (j->roots_missing)", "after_scan", "20")
has(body("recovered_words"), "backup root was not found, so what changed in it since is not known.", "recovered_words", "20")

# ---- 21 ----------------------------------------------------------------------------------------------
has(body("pick_try"), "bd_catalog_copies_pick", "pick_try", "21")
has(rec, "if (t.pk.newer_locked >= 0 && !older_ok)", "recover_copy", "21")
ask = body("ask_older_or_newer")
has(ask, "This opens only an older copy of your database", "ask_older_or_newer", "21")
has(ask, "tc.nDefaultButton = 4300;", "ask_older_or_newer", "21")

# ---- 23 ----------------------------------------------------------------------------------------------
has(body("away_earlier_cb"), "bd_media_opens_with_earlier(g_cat, m->media_id, 0)", "away_earlier_cb", "23")
has(body("db_copies_take_new"), "Keep both passphrases until then", "db_copies_take_new", "23")

# ---- 24 ----------------------------------------------------------------------------------------------
save = body("save_here")
has(save, "if (s != BD_ERR_PASSPHRASE || asked) return s;", "save_here", "24")
has(save, "Enter the passphrase to save what was done.", "save_here", "24")
start = body("start_next_job")
# Asked in one place, for each way a backup starts (second fix round, i9).
has(start, "backup_needs_db_key()", "start_next_job", "24")
has(start, "backup_ask_db_key()", "start_next_job", "24")
has(main, "g_cat && bd_catalog_file_encrypted(g_cat) && !bd_catalog_is_unlocked(g_cat)", "backup_needs_db_key", "24")
has(body("backup_ask_db_key"), "Enter the passphrase to back up.", "backup_ask_db_key", "24")
at = main.find("Passphrase forgotten. BRODALF will ask")
lock = main[max(0, at - 900):at]
before(lock, "save_here(0)", "bd_catalog_lock_key(g_cat)", "forgetting the passphrase", "24")

# ---- 33 ----------------------------------------------------------------------------------------------
has(main, " %lld copy found damaged or missing by an earlier check was not read again now.", "gui/main.c", "33") # said once (second fix round, i5)

# ---- 71 ----------------------------------------------------------------------------------------------
has(body("settings_command"), "A file that is not encrypted never holds it, so the key goes from the database.", "settings_command", "71")

# ---- 93 ----------------------------------------------------------------------------------------------
has(body("away_newer_words"), "Not looked at, as it is not plugged in: %ls.", "away_newer_words", "93")
has(after, "away_newer_words(&a, more, COUNT_OF(more));", "after_scan", "93")
has(body("recovered_words"), "away_newer_words(&a, more, COUNT_OF(more));", "recovered_words", "93")

# ---- 96 ----------------------------------------------------------------------------------------------
pick = body("pick_found")
has(pick, "bd_catalog_copy_about(c->path, roots, sizeof(roots), &nroots, &files)", "pick_found", "96")
has(pick, "copy_where(", "pick_found", "96")

# ---- 40o ---------------------------------------------------------------------------------------------
has(rec, "bd_path_leads_to_drive_copy(to)", "recover_copy", "40o")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
