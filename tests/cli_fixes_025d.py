#!/usr/bin/env python3
"""The command line's side of group d of the 0.25.0 critique's fixes:
encryption and the recovery key (findings 2, 8, 11, 18 and W3).

Run as  cli_fixes_025d.py <brodalf-cli> <empty work folder> [C2 ...]
(POSIX only). With finding numbers, only those blocks run.
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(a.upper() for a in sys.argv[3:] if not a.startswith("--"))
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u in ONLY


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
P1 = "the first passphrase"
P2 = "the second passphrase"


def run(*args, env=None, cwd=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=cwd or WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, cwd=None, out=None, err=None, no_out=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env, cwd=cwd)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def setup(name, files, drives=("Red",), encrypt=()):
    """A database with one root R holding files (path -> text), scanned, and
    drives (those in encrypt set up encrypted, with passphrase P1)."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "R")
    os.makedirs(src, exist_ok=True)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", cat, src)
    expect(0, name + ": scan", "scan", cat)
    if encrypt:
        expect(0, name + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": P1})
    paths = []
    for d in drives:
        p = os.path.join(base, d)
        os.makedirs(p)
        args = ["drive", cat, p, d] + (["--encrypt"] if d in encrypt else [])
        expect(0, name + ": drive " + d, *args, env={"BRODALF_PASSPHRASE": P1})
        paths.append(p)
    return base, src, cat, paths


def grep_tree(top, text):
    """Files under top whose bytes hold text."""
    hits = []
    for d, _, fs in os.walk(top):
        for f in fs:
            p = os.path.join(d, f)
            try:
                with open(p, "rb") as h:
                    if text.encode() in h.read():
                        hits.append(p)
            except OSError:
                pass
    return hits


# ---- 2: a recovery sheet inside a backup root, on a drive or in an extra
# place: asked as the file it names (a relative path, a link), and --yes,
# which a replaced key needs, does not answer it.
if want("C2"):
    base, src, cat, (red,) = setup("c2", {"a.txt": "a", "docs/b.txt": "b"})
    place = os.path.join(base, "Place")
    os.makedirs(place)
    expect(0, "C2: extra place", "place", cat, place, "a folder for the test")
    expect(0, "C2: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": P1})
    PE = {"BRODALF_PASSPHRASE": P1}
    os.symlink(os.path.join(src, "docs"), os.path.join(base, "linked"))
    # A relative path into the root, no terminal, no --yes: refused, as an
    # absolute one is (it was written, exit 0).
    expect(1, "C2: relative sheet in the root", "recovery-key", cat, "--sheet", "R/docs/rk1.html", env=PE, cwd=base,
           err=["inside the backup root", "--key-in-backups"])
    if os.path.exists(os.path.join(src, "docs", "rk1.html")):
        bad("C2: a sheet given by a relative path in the root was written")
    # Through a link to a folder of the root.
    expect(1, "C2: sheet through a link into the root", "recovery-key", cat, "--sheet",
           os.path.join(base, "linked", "rk2.html"), env=PE, err="inside the backup root")
    # A key to replace: --yes answers that question only.
    expect(0, "C2: first key", "recovery-key", cat, "--sheet", os.path.join(base, "first.html"), env=PE)
    expect(1, "C2: --yes with the sheet in the root", "recovery-key", cat, "--sheet",
           os.path.join(src, "docs", "rk3.html"), "--yes", env=PE, err=["inside the backup root", "--key-in-backups"])
    if os.path.exists(os.path.join(src, "docs", "rk3.html")):
        bad("C2: --yes put a sheet with the key in the backup root")
    expect(1, "C2: --yes with the sheet on a drive (relative)", "recovery-key", cat, "--sheet", "Red/rk4.html", "--yes",
           env=PE, cwd=base, err=["backup drive \"Red\"", "--key-in-backups"])
    expect(1, "C2: --yes with the sheet in the extra place", "recovery-key", cat, "--sheet",
           os.path.join(place, "rk5.html"), "--yes", env=PE, err=["extra place", "--key-in-backups"])
    for f in ("rk4.html",):
        if os.path.exists(os.path.join(red, f)):
            bad("C2: --yes put a sheet with the key on the drive")
    if os.path.exists(os.path.join(place, "rk5.html")):
        bad("C2: --yes put a sheet with the key in the extra place")
    # Somewhere else, --yes still replaces the key.
    expect(0, "C2: --yes with the sheet elsewhere", "recovery-key", cat, "--sheet", os.path.join(base, "second.html"),
           "--yes", env=PE, any_="recovery key:")
    # The flag that names the risk saves it there.
    expect(0, "C2: --key-in-backups", "recovery-key", cat, "--sheet", "R/docs/rk6.html", "--yes", "--key-in-backups",
           env=PE, cwd=base)
    if not os.path.exists(os.path.join(src, "docs", "rk6.html")):
        bad("C2: --key-in-backups did not write the sheet")
    for f in glob.glob(os.path.join(src, "docs", "rk*.html")):
        os.remove(f)
    # sheet for an encrypted database's kept key: the same.
    expect(0, "C2: encrypt the database file", "encrypt-database", cat, "on", env=PE)
    # The key the encrypted database keeps.
    expect(0, "C2: a kept key", "recovery-key", cat, "--sheet", os.path.join(base, "kept.html"), "--yes", env=PE)
    expect(1, "C2: sheet --yes in the root", "sheet", cat, "R/docs/rk7.html", "--yes", env=PE, cwd=base,
           err=["inside the backup root", "--key-in-backups"])
    if os.path.exists(os.path.join(src, "docs", "rk7.html")):
        bad("C2: sheet --yes put the kept key in the backup root")
    expect(0, "C2: sheet elsewhere", "sheet", cat, os.path.join(base, "third.html"), env=PE)
    # The next backup puts no key on the plain drive.
    expect(0, "C2: backup", "backup", cat, "Red", "--scan", env=PE)
    if grep_tree(os.path.join(red, "BRODALF"), "recovery key") and glob.glob(os.path.join(red, "BRODALF", "*", "R", "docs",
                                                                                            "rk*.html")):
        bad("C2: a sheet reached the plain drive")


# ---- 8: a file (or a folder) moved into a folder set to be encrypted after
# its plain copy was made gets the encrypted copy the scan promises; files
# that were in the folder when it was set keep their plain copies, as the
# mark says.
if want("C8"):
    base, src, cat, (red,) = setup("c8", {"public/p.txt": "PLAIN-P", "public/sub/q.txt": "PLAIN-Q",
                                          "secret/s.txt": "PLAIN-S"})
    PE = {"BRODALF_PASSPHRASE": P1}
    expect(0, "C8: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": P1})
    expect(0, "C8: first backup", "backup", cat, "Red", env=PE)
    expect(0, "C8: mark secret", "encrypt-folder", cat, "R", "secret", env=PE, any_="copies made before stay")
    os.rename(os.path.join(src, "public", "p.txt"), os.path.join(src, "secret", "moved.txt"))
    os.rename(os.path.join(src, "public", "sub"), os.path.join(src, "secret", "sub"))
    expect(0, "C8: scan", "scan", cat, any_="moved into a folder set to be encrypted")
    expect(0, "C8: preview", "preview", cat, "Red", env=PE, any_="to copy: 2 files")
    expect(0, "C8: backup", "backup", cat, "Red", env=PE, any_="2 copied")
    top = glob.glob(os.path.join(red, "BRODALF", "*", "R"))
    top = top[0] if top else red
    for rel in ("secret/moved.txt.bdenc", "secret/sub/q.txt.bdenc"):
        if not os.path.exists(os.path.join(top, rel)):
            bad("C8: no encrypted copy %s on the drive" % rel)
    if os.path.exists(os.path.join(top, "secret", "s.txt.bdenc")):
        bad("C8: a file that was in the folder when it was set got an encrypted copy")
    expect(0, "C8: nothing more to copy", "preview", cat, "Red", env=PE, any_="to copy: 0 files")
    o, _ = expect(0, "C8: versions", "versions", cat, "R", "secret/moved.txt", env=PE)
    if "encrypted" not in o:
        bad("C8: versions does not show the encrypted copy\n" + o)


# ---- W3: the recovery sheet says what is encrypted, not only that a
# passphrase is set (the window app's side is in gui_text_025d.py).
if want("W3"):
    base, src, cat, (red,) = setup("w3", {"a.txt": "a", "secret/s.txt": "s"})
    PE = {"BRODALF_PASSPHRASE": P1}
    expect(0, "W3: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": P1})
    NOTHING = "This database has a passphrase, but nothing is encrypted yet"
    IS = "This database is encrypted."

    def sheet_text(name, *extra):
        out = os.path.join(base, name)
        expect(0, "W3: sheet " + name, *(extra or ("sheet", cat, out)), env=PE)
        with open(out, encoding="utf-8") as f:
            return f.read()
    t = sheet_text("none.html")
    if IS in t or NOTHING not in t:
        bad("W3: with nothing encrypted the sheet does not say so")
    t = sheet_text("key.html", "recovery-key", cat, "--sheet", os.path.join(base, "key.html"))
    if NOTHING not in t:
        bad("W3: the sheet with a key does not say that nothing is encrypted yet")
    expect(0, "W3: mark a folder", "encrypt-folder", cat, "R", "secret", env=PE)
    t = sheet_text("folder.html")
    if IS not in t or NOTHING in t:
        bad("W3: with a folder set to be encrypted the sheet says nothing is")


# ---- 18: recover with an older passphrase does not settle for an older
# database copy (exit 0) while newer copies wait for the newer passphrase:
# it says so and makes nothing; the older copy can still be given by name.
if want("C18"):
    base, src, cat, (drv,) = setup("c18", {"a.txt": "a"}, drives=("Plain1",))
    PE1, PE2 = {"BRODALF_PASSPHRASE": P1}, {"BRODALF_PASSPHRASE": P2}
    expect(0, "C18: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": P1})
    expect(0, "C18: encrypt the database file", "encrypt-database", cat, "on", env=PE1)
    expect(0, "C18: backup 1", "backup", cat, "Plain1", "--scan", env=PE1)
    write(os.path.join(src, "b.txt"), "b")
    expect(0, "C18: backup 2", "backup", cat, "Plain1", "--scan", env=PE1)
    expect(0, "C18: change the passphrase", "passphrase", cat, env={"BRODALF_PASSPHRASE": P1, "BRODALF_NEW_PASSPHRASE": P2})
    write(os.path.join(src, "d.txt"), "d")
    expect(0, "C18: backup 3", "backup", cat, "Plain1", "--scan", env=PE2)
    copies = sorted(glob.glob(os.path.join(drv, "BRODALF", "*", "catalog-r*.brodalf")))
    os.remove(cat)
    rec = os.path.join(base, "rec-old.brodalf")
    _, e = expect(1, "C18: recover with the old passphrase", "recover", drv, rec, env=PE1,
                  err=["newer passphrase", "Nothing was made"])
    if os.path.exists(rec):
        bad("C18: recover with the old passphrase made a database from an older copy")
    old = [c for c in copies if os.path.basename(c) in e]
    if not old:
        bad("C18: the refusal does not name the older copy that opens with that passphrase\n" + e)
    else:
        expect(0, "C18: recover the older copy given by name", "recover", old[0], rec, env=PE1)
    rec2 = os.path.join(base, "rec-new.brodalf")
    expect(0, "C18: recover with the new passphrase", "recover", drv, rec2, env=PE2, no_any="trying an older copy")
    o, _ = expect(0, "C18: search", "search", rec2, "d.txt", env=PE2)
    if "no copy" in o:
        bad("C18: the recovered database lacks the newest backup\n" + o)


# ---- 11: changing the passphrase says plainly that the earlier database
# copies on the drives open every encrypted copy with the old passphrase,
# those made from now on too (the files' key does not change: 0.21.0 #3,
# warn and leave the copies be; answers 41, 67); so does a new recovery key.
if want("C11"):
    base, src, cat, (drv,) = setup("c11", {"a.txt": "SECRET-BEFORE"}, drives=("Enc1",), encrypt=("Enc1",))
    PE1, PE2 = {"BRODALF_PASSPHRASE": P1}, {"BRODALF_PASSPHRASE": P2}
    expect(0, "C11: backup", "backup", cat, "Enc1", "--scan", env=PE1)
    NOW_ON = "those made from now on too"
    o, _ = expect(0, "C11: change the passphrase", "passphrase", cat,
                  env={"BRODALF_PASSPHRASE": P1, "BRODALF_NEW_PASSPHRASE": P2},
                  any_=["Earlier copies of the database", NOW_ON, "Enc1: "])
    expect(0, "C11: first recovery key", "recovery-key", cat, "--sheet", os.path.join(base, "k1.html"), env=PE2)
    expect(0, "C11: new recovery key", "recovery-key", cat, "--sheet", os.path.join(base, "k2.html"), "--yes", env=PE2,
           any_=NOW_ON)
    o, _ = expect(0, "C11: --json", "passphrase", cat, "--json",
                  env={"BRODALF_PASSPHRASE": P2, "BRODALF_NEW_PASSPHRASE": P1})
    if '"earlier_copies_old_passphrase"' not in o:
        bad("C11: --json lacks earlier_copies_old_passphrase\n" + o)


if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
