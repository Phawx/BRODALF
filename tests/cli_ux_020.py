#!/usr/bin/env python3
"""The command line's findings from the 0.20.0 UX review:

- 2: a drive with no more free space than BRODALF keeps free on each drive
  is warned about at setup; preview says nothing will fit (and never more
  than there is to copy); backup says why nothing fitted, not "the drive is
  full"; need does not send you to it.
- 3: a first recovery key says nothing of an old key or sheet; the drives
  plugged in get it at once; a recovery with the key from a copy made before
  it says so and what to do.
- 9: "is plugged in at" goes to standard error, never among the results.
- 10: need and status know which drives are plugged in.
- 11: the many-files-changed warning once, with the drive's own name.
- 12: brodalf-cli with nothing after it: a short list, exit 0.
- 19: the scan counts the roots' own folders, "in 1 place", "will back up".
(13 is checked in cli_ux_019.py, with the ROOT/PATH restore.)

Run as  cli_ux_020.py <brodalf-cli> <empty work folder>  (POSIX only).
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


# ---- 12: nothing after brodalf-cli ----------------------------------------------
o, _ = expect(0, "12: no command", out=["brodalf-cli backup", "brodalf-cli help lists every command"])
if len(o.splitlines()) > 20:
    bad("12: no command printed %d lines" % len(o.splitlines()))
expect(0, "12: --help still prints every command", "--help", out="deleted-forget")

# ---- 19 and 10: two roots, two drives -------------------------------------------
src = os.path.join(WORK, "src")
write(os.path.join(src, "docs", "a.txt"), "a" * 100)
write(os.path.join(src, "docs", "sub", "b.txt"), "b" * 100)
write(os.path.join(src, "pics", "c.txt"), "c" * 100)
cat = os.path.join(WORK, "h.brodalf")
expect(0, "19: new says what it will back up", "new", cat, os.path.join(src, "docs"), os.path.join(src, "pics"),
       out="will back up", no_out="backing up")
expect(0, "19: the scan counts the roots' folders", "scan", cat, out="in 3 folders:")
# Since 0.23.0 (U179) the places are always the copies: a smaller second number is refused.
expect(1, "19: goal in 1 place is refused", "target", cat, "2", "1", err="always in 2 places")
expect(0, "19: goal in 2 places", "target", cat, "2", "2", out="in 2 different places")
da, db = os.path.join(WORK, "dA"), os.path.join(WORK, "dB")
os.makedirs(da)
os.makedirs(db)
expect(0, "set up A", "drive", cat, da, "Red")
expect(0, "set up B", "drive", cat, db, "Blue")
expect(0, "back up to A", "backup", cat, da)
o, _ = expect(0, "10: status says which drives are plugged in", "status", cat, out="[plugged in at")
o, _ = expect(0, "10: status --json", "status", cat, "--json")
try:
    rows = json.loads(o)
    if not all(r.get("connected") for r in rows):
        bad("10: status --json says a plugged-in drive is not connected: %r" % rows)
except Exception as ex:  # noqa: BLE001
    bad("10: status --json is not JSON (%s): %r" % (ex, o))
# need: its backup command says "once it is plugged in" only when it is not.
# The files must be on another disk than the drives for these to help:
# /dev/shm where it is its own file system.
shm = "/dev/shm" if os.path.isdir("/dev/shm") else None
if shm and os.stat(shm).st_dev != os.stat(WORK).st_dev:
    import tempfile
    away_src = tempfile.mkdtemp(prefix="brodalf-ux020-", dir=shm)
    try:
        write(os.path.join(away_src, "f.txt"), "f" * 50)
        ncat = os.path.join(WORK, "n.brodalf")
        expect(0, "10: new", "new", ncat, away_src)
        expect(0, "10: scan", "scan", ncat)
        dn = os.path.join(WORK, "dN")
        os.makedirs(dn)
        expect(0, "10: a drive", "drive", ncat, dn, "Navy")
        expect(2, "10: need, Navy plugged in", "need", ncat, out='backup', no_out="once it is plugged in")
        shutil.move(dn, dn + "-away")
        expect(2, "10: need, Navy away", "need", ncat, out="once it is plugged in")
        shutil.move(dn + "-away", dn)
    finally:
        shutil.rmtree(away_src, ignore_errors=True)
else:
    print("10: need skipped: no file system of its own at /dev/shm")

# ---- 9: the drives found are said on standard error ------------------------------
for what, args in (("search", ("search", cat, "a.txt")), ("tree", ("tree", cat)),
                   ("versions", ("versions", cat, "docs/a.txt"))):
    expect(0, "9: " + what, *args, err="is plugged in at", no_out="is plugged in at")

# ---- 11: the warning once, with the drive's name ------------------------------------
many = os.path.join(WORK, "many")
for i in range(60):
    write(os.path.join(many, "f%02d.txt" % i), "x%d" % i)
mcat = os.path.join(WORK, "m.brodalf")
dm = os.path.join(WORK, "dM")
os.makedirs(dm)
expect(0, "11: new", "new", mcat, many)
expect(0, "11: drive", "drive", mcat, dm, "Red2")
expect(0, "11: first backup", "backup", mcat, "Red2", "--scan")
for i in range(60):
    write(os.path.join(many, "f%02d.txt" % i), "changed %d" % i)
o, e = expect(5, "11: many files changed", "backup", mcat, "Red2", "--scan")
if (o + e).count("WARNING:") != 1:
    bad("11: the warning is said %d times\n%s%s" % ((o + e).count("WARNING:"), o, e))
# Since 0.24.0 (U27) the command is restore --changed, which takes only the
# changed files back from whichever drive holds their earlier versions.
if "<where this drive is>" in o + e or "<folder to restore to> --changed" not in o + e:
    bad("11: the restore command is not restore --changed\n%s%s" % (o, e))
o, e = expect(5, "11: without --scan", "backup", mcat, "Red2")
if (o + e).count("WARNING:") != 1:
    bad("11: without --scan the warning is said %d times\n%s%s" % ((o + e).count("WARNING:"), o, e))
expect(0, "11: back them up anyway", "backup", mcat, "Red2", "--accept-changes")

# ---- 2: a drive smaller than what is kept free -----------------------------------
st = os.statvfs(WORK)
if st.f_bavail * st.f_frsize < 1000 * 1024 ** 3:
    small = os.path.join(WORK, "small.brodalf")
    expect(0, "2: new", "new", small, os.path.join(src, "pics"))
    expect(0, "2: keep 1 TB free", "option", small, "reserve_mb", "1048576")
    expect(0, "2: scan", "scan", small)
    dc, dd = os.path.join(WORK, "dC"), os.path.join(WORK, "dD")
    os.makedirs(dc)
    os.makedirs(dd)
    expect(0, "2: setup warns", "drive", small, dc, "Tiny", err=["nothing will fit on it", "reserve_mb"])
    expect(0, "2: a second small drive", "drive", small, dd, "Tiny2")
    o, _ = expect(0, "2: preview", "preview", small, "Tiny", out="so nothing will fit", no_out="of which")
    if "will not fit: those files" in o:
        bad("2: preview still says how much will not fit\n" + o)
    o, e = expect(None, "2: backup", "backup", small, "Tiny", no_out="the drive is full", no_err="the drive is full")
    if "nothing fits on" not in o + e:
        bad("2: backup does not say why nothing fitted\n%s%s" % (o, e))
    expect(2, "2: need does not send you to a drive where nothing fits", "need", small, no_out="Tiny2",
           out="none of your drives has the room for 1 file")
else:
    print("2: skipped: more than 1000 GB free here")

# ---- 3: a first recovery key, and a copy from before it -------------------------
kc = os.path.join(WORK, "k.brodalf")
de = os.path.join(WORK, "dE")
os.makedirs(de)
P = {"BRODALF_PASSPHRASE": PASS}
expect(0, "3: new", "new", kc, os.path.join(src, "pics"))
expect(0, "3: scan", "scan", kc)
expect(0, "3: passphrase", "passphrase", kc, env={"BRODALF_NEW_PASSPHRASE": PASS})
expect(0, "3: encrypt the database file", "encrypt-catalog", kc, "on", env=P)
expect(0, "3: drive", "drive", kc, de, "Green", env=P)
expect(0, "3: back up", "backup", kc, de, env=P)
shutil.move(de, de + "-away")
o, _ = expect(0, "3: a first recovery key", "recovery-key", kc, env=P,
              out=["recovery key:", "get this key at their next backup", "only with your passphrase"],
              no_out=["old sheet", "old one", "ROOT"])
shutil.move(de + "-away", de)
_, e = expect(1, "3: recover with the key from a copy made before it", "recover", de, os.path.join(WORK, "r.brodalf"),
              "--recovery-key", env={"BRODALF_RECOVERY_KEY": "AAAAA-AAAAA-AAAAA-AAAAA-AAAAA-AAAAA"},
              err=["from before you made one", "use your passphrase"], no_err="this database has no recovery key")
f2 = os.path.join(WORK, "dF")
os.makedirs(f2)
expect(0, "3: a second drive", "drive", kc, f2, "Teal", env=P)
o, _ = expect(0, "3: a new key, drives plugged in", "recovery-key", kc, "--yes", env=P,
              out=["wrote a copy of the database with the new recovery key", "old sheet"])

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
