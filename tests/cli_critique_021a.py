#!/usr/bin/env python3
"""The command line's findings from the critique of 0.21.0 (part A):

- 6: one drive's many-files-changed stop leaves only that drive out of a
  backup to several (exit 2); edits already backed up to another drive do
  not trip it on a drive kept away.
- 7: after recover --recovery-key, the passphrase hint names the new
  database, not the drive.
- 8: after a drive is wiped and set up again with --wiped, the current
  version is written at its own plain path.
- 11: a backup ends with the full-copy bars.
- 12: need and at-risk say when files wait for the passphrase, not for a
  drive; a restore plan takes plain copies first and counts only what
  needs the passphrase.
- 13: a restore into a backup root that is not the file's own place
  warns, also with a relative destination, and gives the command that
  puts the file back at its own place.
- 16: a folder where a drive was last seen points to --wiped "<name>";
  so does the refusal of a name already taken.
- 17: a misspelt drive name says "did you mean", exit 1, not 4.
- 18: recover from one copy file reads its revision and time from it, and
  says no "newer copy" of the same revision.

The files backed up are put on another file system than the drives
(/dev/shm, where it is one of its own), so the drives' copies count; the
checks that need that are skipped otherwise.

Run as  cli_critique_021a.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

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
                       timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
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


def read(path):
    with open(path) as f:
        return f.read()


def plain_copies(drive, name):
    """The copies of a file called name on a drive, not under .versions."""
    found = []
    for top, dirs, files in os.walk(drive):
        dirs[:] = [d for d in dirs if d != ".versions"]
        if name in files:
            found.append(os.path.join(top, name))
    return found


def mkdrive(name):
    d = os.path.join(WORK, name)
    os.makedirs(d)
    return d


shm = "/dev/shm" if os.path.isdir("/dev/shm") else None
away_ok = bool(shm) and os.stat(shm).st_dev != os.stat(WORK).st_dev
away_dirs = []


def files_folder(tag):
    """A folder for files to back up, on another disk than the drives where one can be had."""
    if away_ok:
        d = tempfile.mkdtemp(prefix="brodalf-c021a-%s-" % tag, dir=shm)
        away_dirs.append(d)
        return d
    d = os.path.join(WORK, "files-" + tag)
    os.makedirs(d)
    return d


try:
    # ---- 6: the many-files-changed stop, one drive of several -----------------------
    if away_ok:
        src = files_folder("six")
        for i in range(60):
            write(os.path.join(src, "f%02d.txt" % i), "first %d\n" % i)
        cat = os.path.join(WORK, "six.brodalf")
        expect(0, "6: new", "new", cat, src)
        expect(0, "6: one copy is enough", "target", cat, "1", "1")
        expect(0, "6: scan", "scan", cat)
        red, blue = mkdrive("d6red"), mkdrive("d6blue")
        expect(0, "6: Red", "drive", cat, red, "Red")
        expect(0, "6: Blue", "drive", cat, blue, "Blue")
        expect(0, "6: back up to both", "backup", cat, "Red", "Blue")
        # Edits backed up to Red: Blue, kept away meanwhile, is not stopped for them.
        for i in range(20):
            write(os.path.join(src, "f%02d.txt" % i), "second %d\n" % i)
        expect(None, "6: scan the edits", "scan", cat)
        expect(0, "6: Red takes the edits", "backup", cat, "Red", "--accept-changes")
        expect(0, "6: Blue is not stopped for edits Red holds", "backup", cat, "Blue",
               no_out="many files", no_err="was not backed up")
        # A second root, backed up to Red only, while Green holds the first
        # root alone: when all of the second root changes, Red stops, and
        # so does Green, which holds none of it and would take the changed
        # files in as new ones (U162 of the 0.23.0 full pass; this was
        # "Green is still backed up" before).
        green = mkdrive("d6green")
        expect(0, "6: Green", "drive", cat, green, "Green")
        expect(0, "6: back up to Green", "backup", cat, "Green")
        src_b = files_folder("six-b")
        for i in range(40):
            write(os.path.join(src_b, "g%02d.txt" % i), "first %d\n" % i)
        expect(0, "6: a second root", "add", cat, src_b)
        expect(None, "6: scan it", "scan", cat)
        expect(0, "6: Red and Blue take it", "backup", cat, "Red", "Blue")
        for i in range(40):
            write(os.path.join(src_b, "g%02d.txt" % i), "changed %d\n" % i)
        expect(None, "6: scan the second root's change", "scan", cat)
        write(os.path.join(src, "f50.txt"), "new for Green\n")
        expect(None, "6: scan a change Green takes", "scan", cat)
        expect(5, "6: every drive stops: exit 5", "backup", cat, "Red", "Blue", err="many files changed")
        o, e = expect(5, "6: Green, which would take the changed files as new ones, stops too", "backup", cat, "Red", "Green",
                      err=["many files changed", "--accept-changes"])
        # By the file's own name: the folder's, of random letters, may have "g0" in it too.
        found = [os.path.join(t, f) for t, _, fs in os.walk(green) for f in fs if re.match(r"g\d\d\.txt", f)]
        if found:
            bad("6: Green took the changed files: %r" % found[:3])
    else:
        print("6: skipped: no file system of its own at /dev/shm")

    # ---- 8 and 16: a wiped drive, set up again --------------------------------------
    src = files_folder("eight")
    write(os.path.join(src, "letter.txt"), "one\n")
    cat = os.path.join(WORK, "eight.brodalf")
    expect(0, "8: new", "new", cat, src)
    expect(0, "8: scan", "scan", cat)
    d1 = mkdrive("d8")
    expect(0, "8: drive", "drive", cat, d1, "Blue WD")
    expect(0, "8: back up v1", "backup", cat, "Blue WD")
    write(os.path.join(src, "letter.txt"), "two, changed\n")
    expect(0, "8: scan v2", "scan", cat)
    expect(0, "8: back up v2", "backup", cat, "Blue WD")
    # Wiped: the old contents go away (kept aside here), the folder is empty.
    shutil.move(d1, d1 + "-old")
    os.makedirs(d1)
    expect(1, "16: a folder where the drive was last seen points to --wiped", "backup", cat, d1,
           err=['"Blue WD" was last seen there', '--wiped "Blue WD"'])
    # The name taken (or, where the disk is recognised, the drive it may
    # be): either way the refusal points to --wiped.
    expect(1, "16: the name taken points to --wiped", "drive", cat, d1, "Blue WD", err=["--wiped", "Blue WD"])
    expect(0, "8: set up again as the wiped drive", "drive", cat, d1, "--wiped", "Blue WD", "--yes")
    expect(None, "8: back up after the wipe", "backup", cat, "Blue WD")
    plain = plain_copies(d1, "letter.txt")
    if len(plain) != 1 or read(plain[0]) != "two, changed\n":
        bad("8: the current version is not at its plain path: %r" % [(p, read(p)) for p in plain])
    # The current copy reads back; v1 went with the wipe and stays missing.
    expect(None, "8: the current copy reads back", "verify", cat, "Blue WD", out="1 read back ok")

    # ---- 11: a backup ends with the full-copy bars ----------------------------------
    write(os.path.join(src, "more.txt"), "more\n")
    expect(0, "11: scan", "scan", cat)
    expect(0, "11: the full copies after a backup", "backup", cat, "Blue WD", out="the full copies now:")

    # ---- 17: a misspelt drive name --------------------------------------------------
    expect(1, "17: did you mean, exit 1", "backup", cat, "Blue WE", err=['did you mean "Blue WD"'])
    expect(1, "17: no such drive at all, exit 1", "backup", cat, "Zebra", err=["drives lists"])
    expect(4, "17: a drive folder not there is still exit 4", "backup", cat, os.path.join(WORK, "no-such-folder"))

    # ---- 18: recover from one copy file ---------------------------------------------
    copies = sorted(p for p in (os.path.join(t, f) for t, _, fs in os.walk(d1) for f in fs)
                    if re.search(r"catalog-r(\d+)-[0-9a-f]{8}\.brodalf$", p))
    if not copies:
        bad("18: no database copy on the drive")
    else:
        newest = copies[-1]
        rev = int(re.search(r"catalog-r(\d+)-[0-9a-f]{8}\.brodalf$", newest).group(1))
        expect(0, "18: recover from the newest copy file", "recover", newest, os.path.join(WORK, "r18.brodalf"),
               no_out=["1970", "newer copy"], no_err=["1970", "newer copy"])
        if len(copies) > 1:
            older = copies[0]
            orev = int(re.search(r"catalog-r(\d+)-[0-9a-f]{8}\.brodalf$", older).group(1))
            o, e = expect(None, "18: recover from an older copy file", "recover", older,
                          os.path.join(WORK, "r18-old.brodalf"), no_out="1970", no_err="1970")
            if "revision %d" % orev not in o + e or "revision %d" % rev not in o + e:
                bad("18: an older copy is not told by its revision (%d, newer %d):\n%s%s" % (orev, rev, o, e))

    # ---- 7: recover with the recovery key -------------------------------------------
    src7 = files_folder("seven")
    write(os.path.join(src7, "a.txt"), "a\n")
    kc = os.path.join(WORK, "k.brodalf")
    expect(0, "7: new", "new", kc, src7)
    expect(0, "7: scan", "scan", kc)
    expect(0, "7: passphrase", "passphrase", kc, env={"BRODALF_NEW_PASSPHRASE": PASS})
    o, _ = expect(0, "7: recovery key", "recovery-key", kc, env=P)
    m = re.search(r"([A-Z0-9]{5}(?:-[A-Z0-9]{5}){3,})", o)
    d7 = mkdrive("d7")
    expect(0, "7: drive", "drive", kc, d7, "Green", env=P)
    expect(0, "7: back up", "backup", kc, "Green", env=P)
    if not m:
        bad("7: no recovery key printed:\n%s" % o)
    else:
        new7 = os.path.join(WORK, "new7.brodalf")
        o, e = expect(0, "7: recover with the key", "recover", d7, new7, "--recovery-key",
                      env={"BRODALF_RECOVERY_KEY": m.group(1)})
        if "passphrase %s --recovery-key" % new7 not in o + e:
            bad("7: the hint does not name the new database:\n%s%s" % (o, e))
        if "passphrase %s" % d7 in o + e:
            bad("7: the hint names the drive:\n%s%s" % (o, e))

    # ---- 12: files that wait for the passphrase -------------------------------------
    if away_ok:
        src12 = files_folder("twelve")
        for i in range(3):
            write(os.path.join(src12, "sec", "s%d.txt" % i), "secret %d\n" % i)
            write(os.path.join(src12, "pub", "p%d.txt" % i), "public %d\n" % i)
        c12 = os.path.join(WORK, "twelve.brodalf")
        root12 = os.path.basename(src12)
        expect(0, "12: new", "new", c12, src12)
        expect(0, "12: one copy is enough", "target", c12, "1", "1")
        expect(0, "12: scan", "scan", c12)
        expect(0, "12: passphrase", "passphrase", c12, env={"BRODALF_NEW_PASSPHRASE": PASS})
        expect(0, "12: encrypt a folder", "encrypt-folder", c12, root12, "sec", env=P)
        d12 = mkdrive("d12")
        expect(0, "12: drive", "drive", c12, d12, "Plain")
        expect(0, "12: back up", "backup", c12, "Plain", env=P)
        write(os.path.join(src12, "sec", "s0.txt"), "secret, changed\n")
        expect(0, "12: scan the change", "scan", c12)
        expect(2, "12: need says the passphrase is what is missing", "need", c12,
               out=["set to be encrypted", "plugging in a drive alone backs nothing up", "passphrase"],
               no_out="plug in next")
        o, _ = expect(2, "12: need --json", "need", c12, "--json")
        try:
            if json.loads(o).get("files_need_passphrase") != 1:
                bad("12: need --json: %r" % o)
        except Exception as ex:  # noqa: BLE001
            bad("12: need --json is not JSON (%s): %r" % (ex, o))
        expect(2, "12: at-risk says so too", "at-risk", c12, out=["waits for the passphrase"])
        # A plain and an encrypted drive with the same files: the plan
        # takes the plain one, and nothing needs the passphrase.
        src12b = files_folder("twelve-b")
        for i in range(4):
            write(os.path.join(src12b, "p%d.txt" % i), "p%d\n" % i)
        cb = os.path.join(WORK, "twelve-b.brodalf")
        expect(0, "12: new b", "new", cb, src12b)
        expect(0, "12: scan b", "scan", cb)
        expect(0, "12: passphrase b", "passphrase", cb, env={"BRODALF_NEW_PASSPHRASE": PASS})
        de, dp = mkdrive("d12enc"), mkdrive("d12plain")
        expect(0, "12: encrypted drive", "drive", cb, de, "Enc", "--encrypt", env=P)
        expect(0, "12: plain drive", "drive", cb, dp, "Plainly")
        expect(0, "12: back up to the encrypted drive", "backup", cb, "Enc", env=P)
        expect(0, "12: back up to the plain drive", "backup", cb, "Plainly")
        o, _ = expect(0, "12: the plan takes the plain drive", "restore-plan", cb, out="1. Plainly",
                      no_out=["Enc:", "need the passphrase", "needs the passphrase"])
        expect(0, "12: restore without the passphrase", "restore", cb, os.path.join(WORK, "out12"),
               out="4 restored", no_err="only on encrypted copies")
    else:
        print("12: skipped: no file system of its own at /dev/shm")

    # ---- 13: a restore into a backup root -------------------------------------------
    src13 = files_folder("thirteen")
    write(os.path.join(src13, "me", "a.txt"), "a\n")
    write(os.path.join(src13, "archive", "scan-2.txt"), "scan two\n")
    c13 = os.path.join(WORK, "thirteen.brodalf")
    expect(0, "13: new", "new", c13, os.path.join(src13, "me"), os.path.join(src13, "archive"))
    expect(0, "13: scan", "scan", c13)
    d13 = mkdrive("d13")
    expect(0, "13: drive", "drive", c13, d13, "Red")
    expect(None, "13: back up", "backup", c13, "Red")
    # A relative destination inside a root, as the critique typed it.
    rel_root = os.path.relpath(os.path.join(src13, "archive"), WORK)
    expect(0, "13: warned, with the command for its own place", "restore", c13, rel_root, "--path",
           "archive/scan-2.txt",
           err=["is in the backup root", "to put it back at its own place",
                '--root "archive" --path "scan-2.txt"'])
finally:
    for d in away_dirs:
        shutil.rmtree(d, ignore_errors=True)

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
