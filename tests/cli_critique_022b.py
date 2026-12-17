#!/usr/bin/env python3
"""The command line's side of findings 11, 20, 22, 23, 25, 26 and 27 of the
0.22.0 critique:

- 11: the database-copies space warning comes before files stop fitting
  ("almost full"), and says "no files fit" once the free space is below
  what is kept free, not "room for about 8444 more copies".
- 20: help lists exit code 130 (Ctrl+C at a question).
- 22: "files changed since the scan are read again" is said once, with a
  count; the plugged-in drives are listed in one line.
- 23: check and verify say "N copies: N read back ok, N damaged, N
  missing", promise a rewrite "if there is room", and status says what the
  last check found, never "(check, partial)".
- 25: one file that did not fit "waits" for another drive.
- 26: a file a new skip rule leaves out is said as left out, not deleted.
- 27: restore-version into the file's own folder gives no "backed up again
  as new files" warning; into another folder of the root it still does.

Run as  cli_critique_022b.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        for w in ([want] if isinstance(want, str) else (want or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def free_mb(path):
    st = os.statvfs(path)
    return st.f_bavail * st.f_frsize // (1024 * 1024)


src = os.path.join(WORK, "src")
for i in range(3):
    write(os.path.join(src, "docs", "f%d.txt" % i), ("file %d " % i) * 400)
write(os.path.join(src, "Exports", "big.bin"), "export " * 300)
write(os.path.join(src, "Letters", "letter.txt"), "first letter " * 50)
cat = os.path.join(WORK, "c.brodalf")
da = os.path.join(WORK, "A")
os.makedirs(da)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)
expect(0, "set up A", "drive", cat, da, "Red")
expect(None, "back up A", "backup", cat, da)

# ---- 20: help lists exit code 130 --------------------------------------------------
expect(0, "20: help", "help", out=["130", "Ctrl+C while a question waited"])

# ---- 23: the check result, and status after it -----------------------------------------
o, _ = expect(0, "23: check", "check", cat, "Red", out="check: 5 copies: 5 read back ok, 0 damaged, 0 missing",
              no_out="read back 5 of 5")
expect(0, "23: status after a clean check", "status", cat, "Red", out="(every copy: nothing wrong found)",
       no_out="(check, ")
victim = None
for top, dirs, files in os.walk(os.path.join(da, "BRODALF")):
    if "f1.txt" in files and ".versions" not in top:
        victim = os.path.join(top, "f1.txt")
if not victim:
    bad("23: the copy of f1.txt is not on the drive")
else:
    os.chmod(victim, 0o644)
    with open(victim, "r+") as f:
        f.write("XXXX")
    o, _ = expect(2, "23: check finds damage", "check", cat, "Red",
                  out=["check: 5 copies: 4 read back ok, 1 damaged, 0 missing",
                       "that copy no longer counts; the next backup to this drive writes it again, if there is room on it"])
    expect(0, "23: status after the damage", "status", cat, "Red", out="(every copy: found damaged or missing copies)",
           no_out=["partial", "(check, "])
    expect(None, "23: repair it", "backup", cat, da)

# ---- 22: changed files are said once, with a count ----------------------------------------
# Changed after the scan that found them changed: read again by the backup.
for i in range(3):
    write(os.path.join(src, "docs", "f%d.txt" % i), ("changed %d " % i) * 500)
expect(0, "22: scan the changes", "scan", cat)
for i in range(3):
    write(os.path.join(src, "docs", "f%d.txt" % i), ("changed again %d " % i) * 500)
o, e = expect(None, "22: backup after more changes", "backup", cat, da,
              out="3 files had changed since the scan, so they were read again and backed up as they are now")
n = (o + e).count("read again and backed up as they are now")
if n != 1:
    bad("22: the changed files are said %d times, not once\n%s%s" % (n, o, e))
write(os.path.join(src, "docs", "f0.txt"), "changed once more " * 500)
expect(0, "22: scan one change", "scan", cat)
write(os.path.join(src, "docs", "f0.txt"), "and once more after the scan " * 500)
expect(None, "22: one file changed", "backup", cat, da,
       out="1 file had changed since the scan, so it was read again and backed up as it is now")

# ---- 22: the plugged-in drives in one line ------------------------------------------------
dbb = os.path.join(WORK, "B")
os.makedirs(dbb)
expect(0, "set up B", "drive", cat, dbb, "Blue")
expect(None, "back up B", "backup", cat, dbb)
o, e = expect(0, "22: versions", "versions", cat, "src", "docs/f0.txt")
lines = [l for l in e.splitlines() if "plugged in" in l]
if len(lines) != 1 or '"Red"' not in lines[0] or '"Blue"' not in lines[0]:
    bad("22: the plugged-in drives are not one line naming both\n%s" % e)

# ---- 27: restore-version back into the file's own folder ----------------------------------
write(os.path.join(src, "Letters", "letter.txt"), "second letter " * 50)
expect(0, "scan the second letter", "scan", cat)
expect(None, "back up the second letter", "backup", cat, da)
own = os.path.join(src, "Letters")
o, e = expect(None, "27: restore-version into its own folder", "restore-version", cat, "src", "Letters/letter.txt", "1",
              own, "--keep-both", no_err="backed up again as new files")
other = os.path.join(src, "docs")
expect(None, "27: restore-version into another folder of the root", "restore-version", cat, "src", "Letters/letter.txt",
       "1", other, err="backed up again as new files")

# ---- 26: a new skip rule: left out, not deleted ----------------------------------------------
expect(0, "26: add a skip rule", "skip", cat, "--root", "src", "--add", "Exports/")
o, e = expect(None, "26: scan", "scan", cat, out=["1 file now left out by a skip rule", "still in its folder"],
              no_out=["deleted from its folder", "1 deleted"])

# ---- 11 and 25: free space and what is kept free for the database -----------------------------
# Kept free: more than the drive has free. No files fit; one waits.
free = free_mb(da)
if free * 2 <= 1048576:
    expect(None, "bring A up to date", "backup", cat, da)
    write(os.path.join(src, "docs", "new.txt"), "a new file " * 100)
    expect(0, "scan the new file", "scan", cat)
    expect(0, "11: keep more free than there is", "option", cat, "reserve_mb", str(free * 2))
    o, e = expect(2, "25: backup where nothing fits", "backup", cat, da,
                  out=["1 file (", "did not fit", "so it waits for another drive"], no_out="they wait")
    o, _ = expect(None, "11: drives, no files fit", "drives", cat,
                  out=["no files fit on it:", "less than the", "kept free for the database",
                       "use a bigger drive, or, if your database is small, keep less free"],
                  no_out="room for about")
    # Kept free: a little less than is free. Almost full, before no file fits.
    free = free_mb(da)
    expect(0, "11: keep almost all of it free", "option", cat, "reserve_mb", str(free - free // 20))
    expect(None, "11: backup when almost full", "backup", cat, da)
    o, _ = expect(None, "11: drives, almost full", "drives", cat,
                  out=["almost full: only", "free past the", "no more files fit on it"], no_out="room for about")
    expect(0, "11: kept free back to the default", "option", cat, "reserve_mb", "512")
else:
    print("11: skipped: more than 512 GB free here")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
