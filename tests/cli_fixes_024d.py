#!/usr/bin/env python3
"""The command line's side of group D of the 0.24.0 fix check: interruptions,
full disks and failed writes that the first fixes covered only in part
(U08, U36, U37, U121, U206, U207, U210, and the core side of U83 and U214).

Run as  cli_fixes_024d.py <brodalf-cli> <brodalf-cli-hw> <empty work folder>
            --fail=<fail_io.so> --kill=<kill_at_rename.so> [Uxx ...]
(POSIX only; tests/fail_io.c makes chosen writes fail as on a full or
read-only disk, or makes a folder a small disk with FULL_DIR/FULL_BYTES;
tests/kill_at_rename.c kills a run at a rename, as a power cut.) With U
numbers, only those blocks run.
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[4:] if a.startswith("--") and "=" in a)
FAIL = os.path.abspath(OPTS["fail"]) if "fail" in OPTS else None
KILL = os.path.abspath(OPTS["kill"]) if "kill" in OPTS else None
ONLY = set(a.upper() for a in sys.argv[4:] if not a.startswith("--"))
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
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
REPORTS = os.path.join(STATE, "reports")


def reports():
    return sorted(os.listdir(REPORTS)) if os.path.isdir(REPORTS) else []


def run(*args, env=None, cli=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([cli or CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, cli=None, out=None, err=None, no_out=None, no_err=None, any_=None,
           no_any=None):
    rc, o, e = run(*args, env=env, cli=cli)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def no_report(what, before):
    if reports() != before:
        bad("%s: an error report was written: %s" % (what, sorted(set(reports()) - set(before))))


def write(path, text, mtime=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    if mtime is not None:
        os.utime(path, (mtime, mtime))


def setup(name, files, drives=("Red",), scan=True):
    """A database with one root R holding files (path -> text), scanned, and drives."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "R")
    os.makedirs(src, exist_ok=True)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", cat, src)
    if scan:
        expect(0, name + ": scan", "scan", cat)
    paths = []
    for d in drives:
        p = os.path.join(base, d)
        os.makedirs(p)
        expect(0, name + ": drive " + d, "drive", cat, p, d)
        paths.append(p)
    return base, src, cat, paths


def fail_env(**kw):
    e = {"LD_PRELOAD": FAIL}
    e.update({k: str(v) for k, v in kw.items()})
    return e


def kill_env(at, when="before", skip=0):
    return {"LD_PRELOAD": KILL, "KILL_AT_RENAME": at, "KILL_AT_RENAME_WHEN": when, "KILL_AT_RENAME_SKIP": str(skip)}


def newest_copy(drive):
    got = sorted(glob.glob(os.path.join(drive, "BRODALF", "*", "catalog-r*.brodalf")))
    return got[-1] if got else None


# ---- U210: recover to a disk with a little room -----------------------------
if want("U210") and FAIL:
    files = {"f%02d.txt" % i: "file %d\n" % i * 20 for i in range(40)}
    base, src, cat, (red,) = setup("u210", files)
    expect(0, "U210: back up", "backup", cat, red)
    expect(0, "U210: star a file", "star", cat, "R/f01.txt")
    expect(0, "U210: back up again", "backup", cat, red)
    size = os.path.getsize(newest_copy(red))
    dest = os.path.join(base, "small")
    lost = ["may all be damaged", "may be damaged", "does not open", "trying an older copy", "lock file"]
    # Not even room for the copy: the destination is named, the copies are
    # not blamed, nothing is left.
    for room in (size // 2, size - 1):
        os.makedirs(dest, exist_ok=True)
        before = reports()
        expect(1, "U210: %d bytes, too few for the copy" % room, "recover", red, os.path.join(dest, "rec.brodalf"),
               env=fail_env(FULL_DIR=dest, FULL_BYTES=room),
               err=["cannot write the recovered database at", "the disk is full", "are not damaged"], no_any=lost)
        no_report("U210: %d bytes" % room, before)
        if os.listdir(dest):
            bad("U210: %d bytes: left behind %s" % (room, os.listdir(dest)))
        shutil.rmtree(dest)
    # Room for the recovered database, not for what its scan finds: it is
    # named, with how to finish it. (How much that is, is tried; the scan
    # finds 300 files that the copy does not know.)
    for i in range(300):
        write(os.path.join(src, "later", "g%03d.txt" % i), "later %d\n" % i)
    os.makedirs(dest)
    expect(0, "U210: how large it is", "recover", red, os.path.join(dest, "rec.brodalf"))
    size = os.path.getsize(os.path.join(dest, "rec.brodalf"))
    shutil.rmtree(dest)
    named = 0
    before = reports()
    for more in range(0, 400000, 4096):
        os.makedirs(dest)
        rc, o, e = run("recover", red, os.path.join(dest, "rec.brodalf"), env=fail_env(FULL_DIR=dest, FULL_BYTES=size + more))
        left = sorted(os.listdir(dest))
        if rc == 0:
            shutil.rmtree(dest)
            break
        if any(w in o + e for w in lost + ["An error report"]) or "is full" not in e:
            bad("U210: %d bytes more than it takes: exit %d\n%s%s" % (more, rc, o, e))
        if left in (["rec.brodalf"], ["rec.brodalf", "rec.brodalf-wal"]):  # what could not be folded in stays beside it
            named += 1
            for w in ("the recovered database is at", "what its scan found could not be written", "a scan finishes it"):
                if w not in e:
                    bad("U210: room for it, not for its scan: %r is not said\n%s%s" % (w, o, e))
            expect(0, "U210: once there is room, the scan finishes it", "scan", os.path.join(dest, "rec.brodalf"))
        elif left:
            bad("U210: %d bytes more than it takes: the folder holds %s" % (more, left))
        shutil.rmtree(dest)
    if not named:
        bad("U210: no size with room for the database alone (the test does not test)")
    no_report("U210: room for it, not for its scan", before)
    # The disk says how little room it has: refused before anything is
    # written, with what it needs (brodalf-cli-hw reads the sizes given).
    os.makedirs(dest)
    expect(1, "U210: 8 KB free, said first", "recover", red, os.path.join(dest, "rec.brodalf"), cli=HW,
           env={"BRODALF_TEST_SPACE": "%s=%d" % (dest, 8192)},
           err=["cannot write the recovered database at", "needs about", "only 8 KB", "are not damaged"], no_any=lost)
    if os.listdir(dest):
        bad("U210: 8 KB said first: left behind %s" % os.listdir(dest))
    # Plenty of room: recovered as before.
    expect(0, "U210: room enough", "recover", red, os.path.join(dest, "rec.brodalf"), cli=HW,
           env={"BRODALF_TEST_SPACE": "%s=%d" % (dest, 64 << 20)}, out="recovered the database to")

# ---- U207: a full temp folder is not taken for a problem of the drive -------
if want("U207") and FAIL:
    base, src, cat, (red,) = setup("u207", {"a.txt": "a", "b.txt": "b"})
    full_tmp = fail_env(FAIL_OPEN="*brodalf-list")
    for n in range(2):  # the second run must not repeat a failure either
        write(os.path.join(src, "c%d.txt" % n), "new %d" % n)
        expect(0, "U207: backup %d with a full temp folder" % n, "backup", cat, red, "--scan", env=full_tmp,
               no_any=["could not be written", "cannot write the list", "brodalf-list", "back up to it again"])
        rev = os.path.basename(newest_copy(red))[len("catalog-r"):-len(".brodalf")]
        for kind in ("newest-copies", "checksums"):
            if not os.path.exists(os.path.join(os.path.dirname(newest_copy(red)), "%s-r%s.txt" % (kind, rev))):
                bad("U207: backup %d: no %s list beside revision %s" % (n, kind, rev))
        left = glob.glob(os.path.join(red, "BRODALF", "*", "*brodalf-tmp*"))
        if left:
            bad("U207: backup %d left %s" % (n, left))
    expect(0, "U207: no drive problem", "status", cat, "Red", no_any=["was not written", "misses"])
    expect(0, "U207: drives agree", "drives", cat, no_any=["misses revision"])
    # The temp folder full and the drive refusing the list too: the drive's
    # failure is said, with the drive's path, not the temp folder's.
    write(os.path.join(src, "d.txt"), "d")
    o, e = expect(2, "U207: the drive refuses the list too", "backup", cat, red, "--scan",
                  env=fail_env(FAIL_OPEN="*brodalf-list:*newest-copies-r"),
                  any_=["could not be written to the drive", red], no_any=["brodalf-list"])

# ---- U37: a database file locked against changes ----------------------------
if want("U37") and FAIL:
    base, src, cat, (red,) = setup("u37", {"a.txt": "a", "b.txt": "b"})
    for errno_ in ("EPERM", "EACCES"):
        locked = fail_env(FAIL_OPEN=os.path.basename(cat), FAIL_ERRNO=errno_)
        for args in (("star", cat, "R/a.txt"), ("option", cat, "reserve_mb", "3"), ("drive-rename", cat, "Red", "Rot")):
            before = reports()
            expect(1, "U37: %s, %s" % (args[0], errno_), *args, env=locked,
                   err=["nothing was changed", "cannot save the database", "permission"],
                   no_any=["An error report", "post it as a new issue"])
            no_report("U37: %s, %s" % (args[0], errno_), before)
    expect(0, "U37: nothing was changed", "drives", cat, out="Red", no_out="Rot")

# ---- U121: a root at a mount point, left as an empty folder by an unplug ------
if want("U121"):
    base, src, cat, (red,) = setup("u121", {"f%d.txt" % i: "f%d" % i for i in range(8)})
    other = os.path.join(base, "S")
    write(os.path.join(other, "s.txt"), "s")
    expect(0, "U121: add a second root", "add", cat, other)
    expect(0, "U121: scan", "scan", cat)
    for n in os.listdir(src):  # the disk mounted at R is unplugged: R is left, empty
        os.remove(os.path.join(src, n))
    o, e = expect(2, "U121: backup with R empty", "backup", cat, red,
                  any_=['the folder of backup root "R"', "is empty now", "plug its disk in"],
                  no_any=["source file missing"])
    if (o + e).count("is empty now") != 1:
        bad("U121: the empty root is said more than once\n" + o + e)
    if not glob.glob(os.path.join(red, "**", "s.txt"), recursive=True):
        bad("U121: the other root's file was not backed up")
    # A root that still holds something keeps its line for each missing file.
    base, src, cat, (red,) = setup("u121b", {"a.txt": "a", "b.txt": "b", "c.txt": "c"})
    os.remove(os.path.join(src, "a.txt"))
    expect(None, "U121: one file gone from a root that is there", "backup", cat, red,
           any_="source file missing, scan again", no_any="is empty now")

# ---- U08: the room of half-written files counts before the backup ---------
def held_under(path):
    """What a folder takes on its disk, as brodalf-cli-hw counts it."""
    total = 0
    for d, _, names in os.walk(path):
        for n in names:
            total += os.lstat(os.path.join(d, n)).st_blocks * 512
    return total


if want("U08") and KILL:
    for only_big in (True, False):
        tag = "U08" + ("" if only_big else " (with a small file)")
        base, src, cat, (red,) = setup("u08" + ("a" if only_big else "b"), {} if only_big else {"small.txt": "s"})
        with open(os.path.join(src, "big.bin"), "wb") as f:
            f.write(os.urandom(300000))
        expect(0, tag + ": scan", "scan", cat, cli=HW)
        expect(0, tag + ": reserve", "option", cat, "reserve_mb", "1", cli=HW)
        rc, o, e = run("backup", cat, "Red", cli=HW, env=kill_env("*big.bin"))
        if rc not in (-9, 137):
            bad("%s: the backup was not killed at big.bin's copy (exit %d)\n%s%s" % (tag, rc, o, e))
        if not glob.glob(os.path.join(red, "**", "*.brodalf-tmp"), recursive=True):
            bad(tag + ": no half-written file was left")
        # Not all of it: a whole one is a copy, and gets its name.
        for t in glob.glob(os.path.join(red, "**", "*.brodalf-tmp"), recursive=True):
            os.truncate(t, os.path.getsize(t) - 1)
        o, e = expect(0, tag + ": preview, room enough", "--json", "preview", cat, "Red", cli=HW,
                      env={"BRODALF_TEST_SPACE": "%s=%d" % (red, 1 << 30)})
        keep = json.loads(o)["reserve_bytes"]
        # Room past what is kept free: 10 KB, and 293 KB in the half-written file.
        space = {"BRODALF_TEST_SPACE": "%s=%d" % (red, held_under(red) + keep + 10000)}
        o, e = expect(0, tag + ": preview --json", "--json", "preview", cat, "Red", cli=HW, env=space)
        pv = json.loads(o)
        if pv.get("nothing_fits") or pv.get("files_wont_fit") or pv.get("leftover_bytes", 0) < 299999:
            bad("%s: the preview does not count the half-written file's room: %s" % (tag, o))
        expect(0, tag + ": preview", "preview", cat, "Red", cli=HW, env=space,
               out="half-written files of copies that stopped, which the backup removes first",
               no_out=["nothing will fit", "will not fit", "wait for another drive"])
        o, e = expect(0, tag + ": the backup does it", "backup", cat, "Red", cli=HW, env=space,
                      any_="removed a half-written file of a copy that stopped from the drive (293 KB), to make room",
                      no_any=["half-written files", "bytes), to make room", "did not fit"])
        if glob.glob(os.path.join(red, "**", "*.brodalf-tmp"), recursive=True):
            bad(tag + ": a half-written file is left after the backup")
        if not glob.glob(os.path.join(red, "**", "big.bin"), recursive=True):
            bad(tag + ": big.bin was not copied")

# ---- U36, U206: a copy of the database to a drive cut short stays said --------
def cut_copy(tag, at, drive, other):
    """Back up to drive, killed at the rename named by at; then a changing
    command (a backup to another drive, or star) saves, which forgets the
    cut; the drive's problem must still be said until a backup to it."""
    files = {"a.txt": "a\n" * 50, "b.txt": "b\n" * 50}
    base, src, cat, (d, o) = setup(tag, files, drives=(drive, other))
    expect(0, tag + ": back up", "backup", cat, d)
    expect(0, tag + ": back up the other", "backup", cat, o)
    write(os.path.join(src, "new.txt"), "new " * 500)
    rc, out, err = run("backup", cat, drive, "--scan", env=kill_env(at))
    if rc not in (-9, 137):
        bad("%s: the backup was not killed at %s (exit %d)\n%s%s" % (tag, at, rc, out, err))
    return base, src, cat, d, o


if want("U36") and KILL:
    base, src, cat, moth, wren = cut_copy("u36", "*/catalog-r", "Moth", "Wren")
    failed = "the database could not be copied to it"
    expect(0, "U36: status names the cut", "status", cat, "Moth", any_=["Putting a copy of the database on", failed])
    expect(0, "U36: back up to another drive", "backup", cat, "Wren", "--scan")
    expect(0, "U36: status Moth after it", "status", cat, "Moth", out=failed)
    expect(0, "U36: drives after it", "drives", cat, out="the database could not be copied to it at its last backup")
    o, e = expect(None, "U36: need after it", "need", cat, out=['"Moth": the database could not be copied to it',
                                                               'brodalf-cli backup'], no_out='"Wren"')
    o, e = expect(None, "U36: need --json", "--json", "need", cat)
    try:
        behind = json.loads(o).get("drives_copy_behind")
    except ValueError:
        behind = None
    if behind != [{"drive": "Moth", "database_copy_failed": True, "list_missing_revision": 0, "copies_not_in_database_copy": 0,
                   "opens_with_earlier_passphrase": False, "newest_recovery_key_does_not_open_it": False}]:
        bad("U36: need --json does not name Moth's copy: %s" % o)
    expect(None, "U36: a reading command keeps it", "at-risk", cat)
    expect(0, "U36: status Moth again", "status", cat, "Moth", out=failed)
    expect(0, "U36: back up to Moth", "backup", cat, "Moth")
    expect(0, "U36: status Moth once backed up", "status", cat, "Moth", no_out=[failed, "list of where"])
    expect(None, "U36: need once backed up", "need", cat, no_out='"Moth"')

if want("U206") and KILL:
    base, src, cat, wasp, wren = cut_copy("u206", "*/newest-copies-r", "Wasp", "Wren")
    lst = "list of where each file's newest copy is"
    expect(0, "U206: status names the cut", "status", cat, "Wasp", any_=["Putting a copy of the database on", lst],
           no_out="the database could not be copied to it")
    expect(0, "U206: star (a changing command)", "star", cat, "R/a.txt")
    expect(0, "U206: status Wasp after it", "status", cat, "Wasp", out=lst,
           no_out="the database could not be copied to it")
    expect(0, "U206: drives after it", "drives", cat, out="its list of newest copies misses revision")
    expect(None, "U206: need after it", "need", cat, out=['"Wasp": its list of where each file\'s newest copy is misses'],
           no_out='"Wren"')
    expect(0, "U206: back up to Wasp", "backup", cat, "Wasp")
    expect(0, "U206: status Wasp once backed up", "status", cat, "Wasp", no_out=[lst, "could not be copied"])
    expect(None, "U206: need once backed up", "need", cat, no_out='"Wasp"')

# ---- U83: the progress counts only the files read to be copied ---------------
def tty_run(*args, env=None, cli=None):
    """Run with stderr on a terminal, as the progress line is only shown there."""
    import pty
    e = dict(ENV)
    if env:
        e.update(env)
    master, slave = pty.openpty()
    p = subprocess.Popen([cli or CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=slave)
    os.close(slave)
    got = b""
    while True:
        try:
            chunk = os.read(master, 65536)
        except OSError:
            break
        if not chunk:
            break
        got += chunk
    out = p.stdout.read().decode("utf-8", "replace")
    p.wait()
    os.close(master)
    return p.returncode, out, got.decode("utf-8", "replace")


if want("U83"):
    import re
    files = {"s%d.txt" % i: "%d" % i * 1000 for i in range(5)}
    files["zbig.bin"] = "b" * 300000
    base, src, cat, (red,) = setup("u83", files)
    o, e = expect(0, "U83: preview, room enough", "--json", "preview", cat, "Red", cli=HW,
                  env={"BRODALF_TEST_SPACE": "%s=%d" % (red, 1 << 30)})
    keep = json.loads(o)["reserve_bytes"]
    # Room past what is kept free for the five small files, not the big one.
    space = {"BRODALF_TEST_SPACE": "%s=%d" % (red, held_under(red) + keep + 40000)}
    o, e = expect(0, "U83: preview", "--json", "preview", cat, "Red", cli=HW, env=space)
    pv = json.loads(o)
    if pv.get("files_to_copy") != 6 or pv.get("files_wont_fit") != 1:
        bad("U83: the preview does not say 1 of 6 files will not fit: %s" % o)
    rc, out, err = tty_run("backup", cat, "Red", cli=HW, env=space)
    totals = re.findall(r"backup to [^:]*: (\d+) of (\d+) files?, [^,\r\n]* of ([^,\r\n]+)", err)
    if rc != 2 or not totals:
        bad("U83: no progress line on the terminal (exit %d)\n%s%s" % (rc, out, err))
    for done, total, size in totals:
        if total != "5" or int(done) > 5:
            bad("U83: the progress counts files that do not fit: %s of %s files, of %s" % (done, total, size))
        if "KB" not in size and "B" != size.split()[-1]:
            bad("U83: the progress total is not the small files' size alone: %s" % size)
    if "backup: 5 copied" not in out + err:
        bad("U83: the backup did not copy the five small files\n%s%s" % (out, err))

    # Files that do not fit met first, and many of them: the count never
    # runs past its total, nor counts them (the bar not full early).
    files = {"a%03d.bin" % i: "b" * 300000 for i in range(40)}
    files.update({"s%d.txt" % i: "%d" % i * 1000 for i in range(5)})
    base, src, cat, (red,) = setup("u83b", files)
    space = {"BRODALF_TEST_SPACE": "%s=%d" % (red, held_under(red) + keep + 40000)}
    if FAIL:
        # Each small file read slowly, so a progress line shows as each goes.
        space.update({"LD_PRELOAD": FAIL, "SLOW_AT_OPEN": os.path.join(src, "s"), "SLOW_MS": "300",
                      "BRODALF_TEST_ONE_BY_ONE": "1"})
    rc, out, err = tty_run("backup", cat, "Red", cli=HW, env=space)
    totals = re.findall(r"backup to [^:]*: (\d+) of (\d+) files?", err)
    if FAIL and len(totals) < 3:
        bad("U83b: too few progress lines to tell (%d)\n%s" % (len(totals), err))
    if rc != 2 or not totals:
        bad("U83b: no progress line on the terminal (exit %d)\n%s%s" % (rc, out, err))
    for done, total in totals:
        if int(done) > 5 or int(total) > 45 or int(done) > int(total):
            bad("U83b: the progress counts files that do not fit: %s of %s files" % (done, total))
    if "backup: 5 copied" not in out + err:
        bad("U83b: the backup did not copy the five small files\n%s%s" % (out, err))

    # The same backup to two drives at once: there the files that fit
    # neither are taken out of the total as they come, not ahead, and the
    # count must not count them as read either (U83c). Starred, the big
    # files come first, so the slow small ones show what was counted.
    base, src, cat, (red, blue) = setup("u83c", files, drives=("Red", "Blue"))
    for i in range(40):
        expect(0, "U83c: star", "star", cat, "R/a%03d.bin" % i)
    room = held_under(red) + keep + 40000
    space = {"BRODALF_TEST_SPACE": "%s=%d;%s=%d" % (red, room, blue, room)}
    if FAIL:
        space.update({"LD_PRELOAD": FAIL, "SLOW_AT_OPEN": os.path.join(src, "s"), "SLOW_MS": "300"})
    rc, out, err = tty_run("backup", cat, "Red", "Blue", cli=HW, env=space)
    totals = re.findall(r"backup to [^:]*: (\d+) of (\d+) files?", err)
    if FAIL and len(totals) < 3:
        bad("U83c: too few progress lines to tell (%d)\n%s" % (len(totals), err))
    if not totals:
        bad("U83c: no progress line on the terminal (exit %d)\n%s%s" % (rc, out, err))
    for done, total in totals:
        if int(done) > 5 or int(done) > int(total):
            bad("U83c: the progress counts files that do not fit: %s of %s files" % (done, total))

# ---- end ----------------------------------------------------------------------
if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
