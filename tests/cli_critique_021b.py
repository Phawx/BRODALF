#!/usr/bin/env python3
"""The command line's low findings 30 to 38 of the 0.21.0 critique (39 is in
tests/test_drive_fills.c, as it needs a drive that fills up):

- 30: a folder renamed is one line, with how many files, not one a file.
- 31: status after --wiped: no check from before the wipe, and the copies
  that went with it are not "missing or damaged when last looked at".
- 32: drive-test write says there is no room to test before asking for yes.
- 33: on a terminal a passphrase too short, typed differently or wrong is
  asked for again (three tries); from the environment it fails at once.
- 34: sizes are 1024-based everywhere: the 512 MB kept free reads 512 MB,
  and encrypted-folders gives the same size twice.
- 35: the hints are commands, and true: new, star with no extra place,
  need with no drive.
- 36: deleted --new after deleted-ack --all says the deleted files are still
  tracked.
- 37: with --drive, the other drives plugged in are found too.
- 38: a restore that brings a file back as an older version exits 2.

Run as  cli_critique_021b.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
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
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}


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


def on_terminal(args, steps, env=None):
    """Run args on a terminal; for each (prompt, text) in steps, type text once
    prompt shows (after what was answered before). Exit code, all it wrote."""
    import pty
    import select
    import time
    e = dict(ENV)
    if env:
        e.update(env)
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(WORK)
        os.execve(CLI, [CLI] + list(args), e)
    out, seen, step = b"", 0, 0
    deadline = time.time() + 60
    while time.time() < deadline:
        r, _, _ = select.select([fd], [], [], 0.2)
        if r:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                chunk = b""
            if not chunk:
                _, status = os.waitpid(pid, 0)
                return os.waitstatus_to_exitcode(status), out.decode(errors="replace")
            out += chunk
        if step < len(steps) and steps[step][0].encode() in out[seen:]:
            seen = out.index(steps[step][0].encode(), seen) + len(steps[step][0])
            time.sleep(0.2)
            os.write(fd, steps[step][1].encode() + b"\r")
            step += 1
        wpid, status = os.waitpid(pid, os.WNOHANG)
        if wpid:
            try:
                while True:
                    chunk = os.read(fd, 4096)
                    if not chunk:
                        break
                    out += chunk
            except OSError:
                pass
            return os.waitstatus_to_exitcode(status), out.decode(errors="replace")
    os.kill(pid, 9)
    os.waitpid(pid, 0)
    return None, out.decode(errors="replace")


# ---- 35: new says the command to run next ------------------------------------
src = os.path.join(WORK, "src")
for i in range(6):
    write(os.path.join(src, "Pictures", "Hiking", "IMG_%02d.jpg" % i), "photo %d " % i * 50)
write(os.path.join(src, "Pictures", "Hiking", "day2", "IMG_99.jpg"), "photo 99 " * 50)
write(os.path.join(src, "notes.txt"), "some notes " * 20)
write(os.path.join(src, "letter.txt"), "a letter " * 20)
cat = os.path.join(WORK, "h.brodalf")
expect(0, "35: new with a folder", "new", cat, src, out="scan it next:  brodalf-cli scan %s" % cat)
expect(0, "35: new with no folder", "new", os.path.join(WORK, "empty.brodalf"),
       out="add folders to back up next:  brodalf-cli add %s <folder>" % os.path.join(WORK, "empty.brodalf"))
expect(0, "scan", "scan", cat)

# ---- 35: need and at-risk with no drive at all -----------------------------------
expect(2, "35: need, no drive", "need", cat, out=["no backup drive yet", "brodalf-cli drive %s <drive folder> <name>" % cat],
       no_out=["drives says why", "none of your drives"])
expect(2, "35: at-risk, no drive", "at-risk", cat, out="no backup drive yet", no_out="drives says why")

# ---- 35: star with no extra place --------------------------------------------------
expect(0, "35: star, no extra place", "star", cat, "src", "notes.txt",
       out=["you have none yet", "brodalf-cli place %s <folder> <description>" % cat],
       no_out="it goes to your extra places")
expect(0, "35: unstar, no extra place", "unstar", cat, "src", "notes.txt", no_out="extra places stay")
place = os.path.join(WORK, "cloud")
os.makedirs(place)
expect(0, "35: an extra place", "place", cat, place, "Cloud folder on this PC")
expect(0, "35: star with an extra place", "star", cat, "src", "notes.txt",
       out="it goes to your extra place at its next backup (brodalf-cli places %s lists it)" % cat)

# ---- 30: a folder renamed is one line ----------------------------------------------
os.rename(os.path.join(src, "Pictures", "Hiking"), os.path.join(src, "Pictures", "Hiking-Alps"))
os.rename(os.path.join(src, "letter.txt"), os.path.join(src, "letter-to-Ann.txt"))
o, _ = expect(0, "30: scan after a folder rename", "scan", cat,
              out=["moved or renamed, copies kept: 7 files from src/Pictures/Hiking to src/Pictures/Hiking-Alps",
                   "moved or renamed, copies kept: src/letter.txt -> src/letter-to-Ann.txt",
                   "8 moved or renamed"])
if o.count("moved or renamed, copies kept") != 2:
    bad("30: %d lines for the moves, not 2\n%s" % (o.count("moved or renamed, copies kept"), o))

# ---- 37 and 38: two drives, a file changed and not backed up ------------------------
da, db = os.path.join(WORK, "dA"), os.path.join(WORK, "dB")
os.makedirs(da)
os.makedirs(db)
expect(0, "set up A", "drive", cat, da, "Red")
expect(0, "set up B", "drive", cat, db, "Blue")
expect(None, "back up to B", "backup", cat, db)
# 37: only Blue holds the files; given Red, Blue is plugged in where it
# was last seen and found too, not listed as one to plug in.
o, e = expect(0, "37: restore-plan with --drive", "restore-plan", cat, "--drive", da)
blue = [l for l in o.splitlines() if l.startswith("  1. Blue")]
if not blue or "[connected]" not in blue[0]:
    bad("37: Blue is plugged in but listed to be plugged in\n%s%s" % (o, e))
if '"Blue" is plugged in at' not in e:
    bad("37: Blue is not said to be plugged in\n%s" % e)
expect(None, "back up to A", "backup", cat, da)
o, e = expect(0, "37: search with --drive", "search", cat, "notes", "--drive", da)
if '"Blue" is plugged in at' not in e or '"Red" is plugged in at' in e:
    bad("37: search: the other drive is not found, or the given one is said twice\n%s" % e)

# 38: notes.txt changed and scanned, never backed up: an older version comes back.
write(os.path.join(src, "notes.txt"), "newer notes " * 30)
expect(0, "38: scan the change", "scan", cat)
r1 = os.path.join(WORK, "r1")
expect(2, "38: restore with an older version", "restore", cat, r1, "--path", "src/notes.txt",
       out="came back as an older version")
r2 = os.path.join(WORK, "r2")
expect(0, "38: restore with nothing older", "restore", cat, r2, "--path", "src/letter-to-Ann.txt", no_out="older version")
expect(0, "38: help says so", "help", out="an older version (restore, restore-version)")

# ---- 36: deleted --new after deleted-ack --all ------------------------------------
os.remove(os.path.join(src, "letter-to-Ann.txt"))
expect(0, "36: scan a deletion", "scan", cat)
expect(0, "36: ack every deleted file", "deleted-ack", cat, "--all")
expect(0, "36: deleted --new", "deleted", cat, "--new",
       out="no newly deleted files (1 deleted file is still tracked: brodalf-cli deleted %s lists it)" % cat,
       no_out="no deleted files\n")
expect(0, "36: deleted --json --new stays a list", "deleted", cat, "--new", "--json", out="[]")

# ---- 31: status after --wiped -------------------------------------------------------
expect(0, "31: check Red", "check", cat, "Red")
expect(None, "31: status before", "status", cat, "Red", out="last check:")
shutil.rmtree(da)
os.makedirs(da)
expect(0, "31: set Red up again, wiped", "drive", cat, da, "--wiped", "Red", "--yes")
o, _ = expect(None, "31: status after the wipe", "status", cat, "Red",
              out=["last check:    none since it was set up again as wiped", "went with the wipe"],
              no_out="missing or damaged when last looked at")
o, _ = expect(None, "31: status --json", "status", cat, "Red", "--json")
try:
    row = json.loads(o)[0]
    if not row.get("copies_wiped") or row.get("last_check_ms") or row.get("copies_wiped") != row.get("copies_bad"):
        bad("31: status --json: %r" % row)
except Exception as ex:  # noqa: BLE001
    bad("31: status --json is not JSON (%s): %r" % (ex, o))

# ---- 34: one unit for sizes -----------------------------------------------------------
o, _ = expect(0, "34: preview", "preview", cat, "Blue", out="keeps free 512 MB (reserve_mb)", no_out="537 MB")
big = os.path.join(WORK, "big")
write(os.path.join(big, "docs", "a.bin"), "x" * 2800000)
bcat = os.path.join(WORK, "b.brodalf")
expect(0, "34: new", "new", bcat, big)
expect(0, "34: scan", "scan", bcat)
expect(0, "34: passphrase", "passphrase", bcat, env={"BRODALF_NEW_PASSPHRASE": PASS})
expect(0, "34: encrypt-folder", "encrypt-folder", bcat, "big", "docs", env=P)
o, _ = expect(0, "34: encrypted-folders", "encrypted-folders", bcat, env=P, out=["(2.7 MB)", "the 2.7 MB set to be encrypted in all"])
expect(0, "34: place-limit takes 1024-based sizes", "place", bcat, place, "Cloud folder on this PC", "--limit", "1.5GB",
       env=P)
expect(0, "34: places", "places", bcat, out="1.5 GB", env=P)

# ---- 32: no room to test, said before yes ----------------------------------------------
st = os.statvfs(WORK)
if st.f_bavail * st.f_frsize < 1000 * 1024 ** 3:
    tcat = os.path.join(WORK, "t.brodalf")
    dt = os.path.join(WORK, "dT")
    os.makedirs(dt)
    expect(0, "32: new", "new", tcat, os.path.join(big, "docs"))
    expect(0, "32: keep 1 TB free", "option", tcat, "reserve_mb", "1048576")
    expect(0, "32: drive", "drive", tcat, dt, "Tiny")
    expect(1, "32: drive-test write", "drive-test", tcat, "Tiny", "write", "--anyway", # on the files' own disk here
           err="no free space to test", no_err=["Add --yes", "Test \"Tiny\"?"])
else:
    print("32: skipped: more than 1000 GB free here")

# ---- 33: second chances at a passphrase, on a terminal ---------------------------------
ecat = os.path.join(WORK, "e.brodalf")
de = os.path.join(WORK, "dE")
os.makedirs(de)
expect(0, "33: new", "new", ecat, os.path.join(src, "Pictures"))
expect(0, "33: scan", "scan", ecat)
rc, t = on_terminal(["drive", ecat, de, "Green", "--encrypt"],
                    [("New passphrase", "short"),
                     ("New passphrase", PASS), ("Type it again", "something else"),
                     ("New passphrase", PASS), ("Type it again", PASS)])
if rc != 0 or "at least 8 characters; try again" not in t or "do not match; try again" not in t \
        or 'set up %s as "Green"' % de not in t:
    bad("33: drive --encrypt with a second and third try: exit %r\n%s" % (rc, t))
rc, t = on_terminal(["backup", ecat, "Green"], [("Passphrase:", "the wrong one"), ("Passphrase:", PASS)])
if rc != 0 or "wrong passphrase; try again" not in t:
    bad("33: backup with a wrong passphrase first: exit %r\n%s" % (rc, t))
rc, t = on_terminal(["backup", ecat, "Green"], [("Passphrase:", "wrong 1"), ("Passphrase:", "wrong 2"), ("Passphrase:", "wrong 3")])
if rc != 1 or t.count("try again") != 2:
    bad("33: three wrong passphrases: exit %r\n%s" % (rc, t))
expect(1, "33: from the environment, a wrong one fails at once", "backup", ecat, "Green",
       env={"BRODALF_PASSPHRASE": "the wrong one"}, no_err="try again")
expect(1, "33: a new one too short from the environment", "passphrase", os.path.join(WORK, "empty.brodalf"),
       env={"BRODALF_NEW_PASSPHRASE": "short"}, no_err="try again")
# An encrypted database file: opening it gives three tries too.
expect(0, "33: encrypt the database file", "encrypt-catalog", ecat, "on", env=P)
rc, t = on_terminal(["status", ecat], [("Passphrase:", "the wrong one"), ("Passphrase:", PASS)])
if rc not in (0, 2) or "try again" not in t or "Green" not in t:
    bad("33: opening an encrypted database with a wrong passphrase first: exit %r\n%s" % (rc, t))

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
