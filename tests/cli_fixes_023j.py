#!/usr/bin/env python3
"""Family J of the 0.23.0 full pass (other findings), the command line's
side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_023j.py <brodalf-cli> <empty work folder> <fail_io.so> [Uxx ...]
(POSIX only; tests/fail_io.c makes chosen writes fail as on a full disk;
the U numbers run only those blocks).
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
FAIL = os.path.abspath(sys.argv[3])
ONLY = sys.argv[4:]
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=300)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def read(path, mode="r"):
    with open(path, mode) as f:
        return f.read()


def want(block):
    return not ONLY or block in ONLY


def base_of(name):
    b = os.path.join(WORK, name)
    os.makedirs(b)
    return b


def new_db(base, files=3):
    src = os.path.join(base, "Docs")
    for i in range(files):
        write(os.path.join(src, "f%d.txt" % i), "file %d\n" % i)
    db = os.path.join(base, "c.brodalf")
    expect(0, "%s: new" % base, "new", db, src)
    expect(0, "%s: scan" % base, "scan", db)
    return src, db


# ---- U04: export never writes over the database, nor over a file without --replace ----
if want("U04"):
    b = base_of("u04")
    src, db = new_db(b)
    before = read(db, "rb")
    expect(1, "U04: export over the database", "export", db, db, err="the database or one of its own files")
    if read(db, "rb") != before:
        bad("U04: export over the database changed it")
    expect(0, "U04: the database still opens", "roots", db)
    # The same file by another name, and another database.
    link = os.path.join(b, "link.csv")
    os.symlink(db, link)
    expect(1, "U04: export over a link to the database", "export", db, link, err="the database or one of its own files")
    os.link(db, os.path.join(b, "hard.csv"))
    expect(1, "U04: export over a hard link to the database", "export", db, os.path.join(b, "hard.csv"),
           err="the database or one of its own files")
    os.remove(os.path.join(b, "hard.csv"))
    other = os.path.join(b, "other.brodalf")
    expect(1, "U04: export to a name ending in .brodalf", "export", db, other, err="another name")
    if os.path.exists(other):
        bad("U04: export wrote other.brodalf")
    expect(1, "U04: export over the database's .saving name", "export", db, db + ".saving")
    if os.path.exists(db + ".saving"):
        bad("U04: export wrote the database's .saving file")
    if read(db, "rb") != before:
        bad("U04: the database changed")
    # A file of the user's there: left as it is without --replace.
    notes = os.path.join(b, "notes.csv")
    write(notes, "my own notes\n")
    expect(1, "U04: export over a file", "export", db, notes, err=["already there", "--replace", "nothing was written"])
    if read(notes) != "my own notes\n":
        bad("U04: export changed a file there without --replace")
    j = run("export", db, notes, "--json")
    if j[0] != 1:
        bad("U04: --json export over a file: exit %d\n%s%s" % j)
    # With --replace, on a disk that fills part way: the file there is kept.
    full = {"LD_PRELOAD": FAIL, "FAIL_OPEN": "*.brodalf-tmp"}
    expect(1, "U04: export --replace on a full disk", "export", db, notes, "--replace", env=full, err="cannot write")
    if not os.path.exists(notes) or read(notes) != "my own notes\n":
        bad("U04: a failed export --replace lost the file there")
    if [f for f in os.listdir(b) if f.endswith(".brodalf-tmp")]:
        bad("U04: a failed export left a temporary file: %r" % os.listdir(b))
    expect(0, "U04: export --replace", "export", db, notes, "--replace", out="wrote 3 files")
    if "f1.txt" not in read(notes, "rb").decode("utf-8", "replace"):
        bad("U04: export --replace did not write the list")
    # A new name is written as before.
    expect(0, "U04: export to a new name", "export", db, os.path.join(b, "list.csv"), out="wrote 3 files")
    expect(1, "U04: export to a folder", "export", db, src, err="is a folder")


def holds(drive, name):
    for top, dirs, files in os.walk(os.path.join(drive, "BRODALF")):
        dirs[:] = [d for d in dirs if d != ".versions"]
        if name in files:
            return True
    return False


# ---- U24: backup --plugged backs up every drive plugged in, past 16 too ---------------
if want("U24"):
    b = base_of("u24")
    src, db = new_db(b)
    drives = []
    for i in range(17):
        d = os.path.join(b, "d%02d" % i)
        os.makedirs(d)
        expect(0, "U24: drive %d" % i, "drive", db, d, "D%02d" % i)
        drives.append(d)
    o, e = expect(0, "U24: backup --plugged", "backup", db, "--plugged")
    for i, d in enumerate(drives):
        if not holds(d, "f1.txt"):
            bad("U24: --plugged: D%02d got no copy\n%s%s" % (i, o, e))
    # One after another and all at once, past 16 drives each way.
    write(os.path.join(src, "new.txt"), "new\n")
    expect(0, "U24: scan", "scan", db)
    o, e = expect(0, "U24: backup --plugged --parallel", "backup", db, "--plugged", "--parallel")
    for i, d in enumerate(drives):
        if not holds(d, "new.txt"):
            bad("U24: --parallel: D%02d got no copy\n%s%s" % (i, o, e))
    write(os.path.join(src, "newer.txt"), "newer\n")
    expect(0, "U24: scan again", "scan", db)
    o, e = expect(0, "U24: backup to 17 drives named", "backup", db, *drives)
    for i, d in enumerate(drives):
        if not holds(d, "newer.txt"):
            bad("U24: named: D%02d got no copy\n%s%s" % (i, o, e))


print("%d failure(s)" % len(failures) if failures else "all passed")
sys.exit(1 if failures else 0)
