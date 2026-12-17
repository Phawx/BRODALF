#!/usr/bin/env python3
"""Family J of the 0.23.0 full pass (other findings), the command line's
side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_023j.py <brodalf-cli> <empty work folder> <fail_io.so> [Uxx ...]
(POSIX only; tests/fail_io.c makes chosen writes fail as on a full disk;
U146 reads gui/main.c beside this folder;
the U numbers run only those blocks).
"""
import csv
import io
import json
import os
import pty
import select
import shutil
import signal
import subprocess
import sys
import time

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
    # (U102: a database with a hard link is not opened at all.)
    expect(1, "U04: export over a hard link to the database", "export", db, os.path.join(b, "hard.csv"))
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


def held_at_prompt(args, prompt, then):
    """Run args on a terminal; once prompt shows (the database open and
    locked), call then(), and then end the command with Ctrl+C."""
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(WORK)
        os.execve(CLI, [CLI] + list(args), ENV)
    out = b""
    deadline = time.time() + 60
    shown = False
    while time.time() < deadline and not shown:
        r, _, _ = select.select([fd], [], [], 0.5)
        if r:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                break
            if not chunk:
                break
            out += chunk
            shown = prompt.encode() in out
    if shown:
        then()
    else:
        bad("%r: no prompt %r\n%s" % (args, prompt, out.decode(errors="replace")))
    os.kill(pid, signal.SIGINT)
    os.waitpid(pid, 0)
    os.close(fd)


# ---- U102: a database reached by a link is the file it leads to -----------------------
if want("U102"):
    b = base_of("u102")
    src, db = new_db(b)
    d = os.path.join(b, "stick")
    os.makedirs(d)
    expect(0, "U102: drive", "drive", db, d, "Stick")
    link = os.path.join(b, "link.brodalf")
    os.symlink("c.brodalf", link)
    expect(0, "U102: rename through the link", "drive-rename", link, "Stick", "Stick Two")
    if not os.path.islink(link):
        bad("U102: the save through the link replaced the link with a file")
    expect(0, "U102: the real file has the new name", "drives", db, out="Stick Two")
    expect(0, "U102: drive-location through the link", "drive-location", link, "Stick Two", "shelf 3")
    if not os.path.islink(link):
        bad("U102: drive-location through the link replaced the link with a file")
    expect(0, "U102: the real file has the place", "drives", db, out="shelf 3")
    # By the link and by the real name at once: the second finds it in use.
    held_at_prompt(["drive-lost", db, "Stick Two", "lost"], "Type yes",
                   lambda: expect(4, "U102: by the link while open by the real name", "drive-location", link, "Stick Two",
                                  "shelf 4", err="in use"))
    held_at_prompt(["drive-lost", link, "Stick Two", "lost"], "Type yes",
                   lambda: expect(4, "U102: by the real name while open by the link", "drive-location", db, "Stick Two",
                                  "shelf 4", err="in use"))
    expect(0, "U102: no change made while in use", "drives", db, out="shelf 3", no_out="shelf 4")
    # A second name (a hard link): not opened, nothing changed.
    hard = os.path.join(b, "hard.brodalf")
    os.link(db, hard)
    before = read(db, "rb")
    expect(1, "U102: by a hard link", "drive-location", hard, "Stick Two", "shelf 5", err="hard link",
           no_err="error report")
    expect(1, "U102: by the first name of a file with a hard link", "status", db, err="hard link")
    if read(db, "rb") != before:
        bad("U102: a database with a hard link was changed")
    os.remove(hard)
    expect(0, "U102: opens once the second name is gone", "status", db)
    # A save or a recovery cut between its two names (link, then the old
    # name removed) leaves BRODALF's own name as the second one: that name
    # is removed as the database opens, and the database is left whole.
    for own in (db + ".saving", db + ".recovering", db + ".recovering.brodalf-tmp"):
        os.link(db, own)
        before = read(db, "rb")
        expect(0, "U102: opens with its own second name %s left by a cut" % os.path.basename(own), "status", db)
        if os.path.exists(own):
            bad("U102: %s, a second name a cut left, is still there" % os.path.basename(own))
        if read(db, "rb") != before:
            bad("U102: opening with %s left by a cut changed the database" % os.path.basename(own))


def files_under(top):
    found = set()
    for d, _, fs in os.walk(top):
        for f in fs:
            found.add(os.path.join(d, f))
    return found


# ---- U165: a backslash in a name is a character, not a folder separator -----------------
if want("U165"):
    b = base_of("u165")
    root = os.path.join(b, "l1", "l2", "Docs")
    write(os.path.join(root, "a", "b.txt"), "with a slash\n")
    write(os.path.join(root, "a\\b.txt"), "with a backslash, longer\n")
    write(os.path.join(root, "..\\..\\esc.txt"), "")
    write(os.path.join(b, "l1", "esc.txt"), "OUTSIDE THE ROOT, NEVER READ\n")
    db = os.path.join(b, "c.brodalf")
    expect(0, "U165: new", "new", db, root)
    expect(0, "U165: scan", "scan", db, out="3 new")
    listed = os.path.join(b, "list.csv")
    expect(0, "U165: export", "export", db, listed)
    text = read(listed, "rb").decode("utf-8-sig")
    rows = {r[1]: r for r in csv.reader(io.StringIO(text))}
    for name, size in (("a/b.txt", 13), ("a\\b.txt", 25), ("..\\..\\esc.txt", 0)):
        if name not in rows or rows[name][2] != str(size):
            bad("U165: %s not recorded with its own size %d:\n%s" % (name, size, text))
    d = os.path.join(b, "drive")
    os.makedirs(d)
    expect(0, "U165: drive", "drive", db, d, "Dee")
    before = files_under(b)
    expect(2, "U165: backup", "backup", db, "Dee", any_="could lead outside its folder", no_any="appeared")
    ids = [x for x in os.listdir(os.path.join(d, "BRODALF")) if os.path.isdir(os.path.join(d, "BRODALF", x))]
    own = os.path.join(d, "BRODALF", ids[0]) if len(ids) == 1 else None
    for f in files_under(b) - before:
        if not own or not f.startswith(own + os.sep):
            if not f.startswith(db):
                bad("U165: the backup wrote %s, outside the database's folder on the drive" % f)
    if own:
        if read(os.path.join(own, "Docs", "a\\b.txt")) != "with a backslash, longer\n":
            bad("U165: the copy of a\\b.txt does not hold its contents")
        if read(os.path.join(own, "Docs", "a", "b.txt")) != "with a slash\n":
            bad("U165: the copy of a/b.txt does not hold its contents")
    expect(2, "U165: the next backup", "backup", db, "Dee", no_any="appeared")
    r = os.path.join(b, "restored")
    os.makedirs(r)
    before = files_under(b)
    expect(2, "U165: restore", "restore", db, r, any_="could lead outside")
    for f in files_under(b) - before:
        if not f.startswith(r + os.sep) and not f.startswith(db):
            bad("U165: the restore wrote %s, outside the folder chosen" % f)
    if read(os.path.join(r, "a\\b.txt")) != "with a backslash, longer\n" or read(os.path.join(r, "a", "b.txt")) != "with a slash\n":
        bad("U165: restored files do not hold their own contents")
    if read(os.path.join(b, "l1", "esc.txt")) != "OUTSIDE THE ROOT, NEVER READ\n":
        bad("U165: the file above the root was changed")


# ---- U135: unstar of a path not there and deleted-ack of a file not deleted are refused ----
# (fixed by families C and G; checked here as the finding asks)
if want("U135"):
    b = base_of("u135")
    src, db = new_db(b)
    write(os.path.join(src, "f1.txt"), "changed\n")
    expect(0, "U135: scan", "scan", db)
    expect(1, "U135: unstar a path not in the database", "unstar", db, "Docs", "Nope", no_out="no longer starred")
    expect(1, "U135: deleted-ack of a live file", "deleted-ack", db, "Docs", "f1.txt", no_out="marked as seen")
    expect(1, "U135: deleted-ack of a typo", "deleted-ack", db, "Docs", "Nope", no_out="marked as seen")


# ---- U184: root and drive names that differ only in case past ASCII are one name ----------
if want("U184"):
    b = base_of("u184")
    one, two = os.path.join(b, "A", "\u00dcber"), os.path.join(b, "B", "\u00fcber")
    write(os.path.join(one, "x.txt"), "one\n")
    write(os.path.join(two, "x.txt"), "two\n")
    db = os.path.join(b, "c.brodalf")
    expect(0, "U184: new", "new", db, one, two)
    o, _ = expect(0, "U184: roots", "roots", db, out="\u00fcber-2")
    # Written decomposed too (NFD), and the other case of a three-letter word.
    three = os.path.join(b, "C", "U\u0308BER")
    write(os.path.join(three, "x.txt"), "three\n")
    expect(0, "U184: add", "add", db, three)
    expect(0, "U184: roots again", "roots", db, out="U\u0308BER-3")
    d1, d2, d3 = os.path.join(b, "d1"), os.path.join(b, "d2"), os.path.join(b, "d3")
    for d in (d1, d2, d3):
        os.makedirs(d)
    expect(0, "U184: drive \u00c4rger", "drive", db, d1, "\u00c4rger")
    expect(1, "U184: drive \u00e4rger", "drive", db, d2, "\u00e4rger", err="already called")
    expect(0, "U184: drive \u00c9t\u00e9", "drive", db, d3, "\u00c9t\u00e9")
    expect(1, "U184: rename to \u00e4RGER", "drive-rename", db, "\u00c9t\u00e9", "\u00e4RGER", err="already called")
    expect(0, "U184: rename to its own name in another case", "drive-rename", db, "\u00c9t\u00e9", "\u00e9T\u00c9")


# ---- U146: the window app's file dialogs show no read-only box it would ignore -------------
if want("U146"):
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gui", "main.c")
    with open(src, encoding="utf-8") as f:
        flags = [l.strip() for l in f if ".Flags" in l and "OFN_" in l]
    if len(flags) < 4:
        bad("U146: expected the four file dialogs' flags, found %d" % len(flags))
    for l in flags:
        if "OFN_HIDEREADONLY" not in l:
            bad("U146: a file dialog without OFN_HIDEREADONLY: " + l)


print("%d failure(s)" % len(failures) if failures else "all passed")
sys.exit(1 if failures else 0)
