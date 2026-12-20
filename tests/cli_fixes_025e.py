#!/usr/bin/env python3
"""Helper e of the fixes for the 0.25.0 critique, the command line's side:
each block names the critique's finding it checks (9, 10).

Run as  cli_fixes_025e.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [9 10 ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c: what each
folder's disk says about itself, and how big it is (BRODALF_TEST_SPACE),
comes from the environment.
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
ONLY = sys.argv[4:]  # run only these blocks, for working on one
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW", "BRODALF_TEST_SPACE",
          "BRODALF_TEST_FREE"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
SPACE = {}  # folder -> size in bytes: a small disk of its own (BRODALF_TEST_SPACE)
MB = 1024 * 1024


def run(*args, env=None):
    e = dict(ENV)
    e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % (k, v) for k, v in SPACE.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def json_out(*args):
    rc, o, e = run(*args, "--json")
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s%s" % (args, o, e))
        return None


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def want(block):
    return not ONLY or block in ONLY


def held(folder):
    """Bytes the files under folder take, as the space hook counts them."""
    total = 0
    for dirpath, dirs, files in os.walk(folder):
        for n in dirs + files:
            total += os.lstat(os.path.join(dirpath, n)).st_blocks * 512
    return total + os.lstat(folder).st_blocks * 512


def kept_free(db, drive_name):
    j = json_out("preview", db, drive_name)
    return j.get("reserve_bytes", 0) if j else 0


# ---- 9: a drive with no room past what is kept free helps no file, not even an empty one ----------
if want("9"):
    base = os.path.join(WORK, "c9")
    src = os.path.join(base, "src")
    write(os.path.join(src, "big.bin"), os.urandom(98 * 1024))
    write(os.path.join(src, "empty.txt"), b"")
    write(os.path.join(src, "empty2.log"), b"")
    db = os.path.join(base, "c.brodalf")
    expect(0, "9: new", "new", db, src)
    expect(0, "9: scan", "scan", db)
    expect(0, "9: keep 2 MB free", "option", db, "reserve_mb", "2")
    t = os.path.join(base, "tiny")
    os.makedirs(t)
    SPACE[t] = 1 << 40
    expect(0, "9: set up TINY", "drive", db, t, "TINY")
    SPACE[t] = held(t) + MB  # a megabyte free, less than the 2 MB kept free
    j = json_out("preview", db, "TINY")
    if not j or not j.get("nothing_fits"):
        bad("9: preview should say nothing fits on TINY: %r" % j)
    for cmd in ("need", "at-risk"):
        o, e = expect(2, "9: %s" % cmd, cmd, db, no_out=['backup "TINY"', "TINY: would help", "room for only"])
    j = json_out("need", db)
    if j and (j.get("plug_in") or {}).get("drive") == "TINY":
        bad("9: need --json names TINY, where nothing fits: %r" % j)
    expect(None, "9: pending says nothing is copied", "pending", db, "TINY", out='The next backup to "TINY" copies nothing')
    # The backup agrees: it copies nothing there, not even the empty files.
    expect(2, "9: backup to TINY", "backup", db, "TINY", any_="0 copied")
    expect(2, "9: need after it", "need", db, no_out=['backup "TINY"'])
    SPACE.clear()


# ---- 10: a root emptied and refilled: --gone takes the hold, need says so, the new files go on -------
if want("10"):
    base = os.path.join(WORK, "c10")
    src = os.path.join(base, "src")
    for i in range(20):
        write(os.path.join(src, "a", "f%02d.txt" % i), ("old file %d " % i).encode() * 50)
    db = os.path.join(base, "c.brodalf")
    drv = os.path.join(base, "drv")
    os.makedirs(drv)
    expect(0, "10: new", "new", db, src)
    expect(0, "10: target 1", "target", db, "1")
    expect(0, "10: scan", "scan", db)
    expect(0, "10: drive", "drive", db, drv, "One")
    expect(0, "10: backup", "backup", db, "One")
    shutil.rmtree(os.path.join(src, "a"))
    write(os.path.join(src, "new", "n1.txt"), b"a new file\n")
    write(os.path.join(src, "new", "n2.txt"), b"another new file\n")
    expect(2, "10: the scan holds the root", "scan", db, any_="--gone")
    # While the root is held, need does not tell scripts all is well, and
    # says how to go on.
    o, e = expect(2, "10: need while held", "need", db, any_="--gone src")
    j = json_out("need", db)
    if j is not None and not j.get("roots_held"):
        bad("10: need --json lacks roots_held: %r" % j)
    expect(2, "10: at-risk while held", "at-risk", db)
    # The hint the scan gave is taken, though the folder holds files.
    expect(0, "10: scan --gone src", "scan", db, "--gone", "src", no_any="does nothing",
           any_=["20 deleted"])
    expect(None, "10: search finds a new file", "search", db, "n1", out="n1.txt")
    expect(0, "10: backup copies the new files", "backup", db, "One", out="2 copied")
    expect(0, "10: need after", "need", db)
    # A root that is not held still gets the note that --gone does nothing.
    expect(0, "10: --gone on a root that is not held", "scan", db, "--gone", "src", any_="nothing was marked gone")


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
