#!/usr/bin/env python3
"""The command line's side of the findings of the 0.22.0 critique.

- 1: a file put back to earlier contents and then changed again: restore
  brings back what was current at the last backup, not a version already
  thrown away (and so does a restore of the whole drive after a mass
  change).

Run as  cli_critique_022.py <brodalf-cli> <empty work folder>  (POSIX only).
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


def read(path):
    with open(path) as f:
        return f.read()


# 1: a file reverted and then changed again.
src = os.path.join(WORK, "src")
letter = os.path.join(src, "letter.txt")
other = os.path.join(src, "other.txt")
write(letter, "ORIGINAL")
write(other, "untouched")
cat = os.path.join(WORK, "c.brodalf")
green = os.path.join(WORK, "green")
os.makedirs(green)
expect(0, "new", "new", cat, src)
expect(0, "drive", "drive", cat, green, "Green")
expect(None, "1: back up ORIGINAL", "backup", cat, "Green", "--scan")
write(letter, "BAD EDIT that I later threw away")
expect(None, "1: back up BAD EDIT", "backup", cat, "Green", "--scan")
write(letter, "ORIGINAL")
expect(None, "1: back up ORIGINAL again", "backup", cat, "Green", "--scan")
write(letter, "NEW WORK not yet backed up")
expect(None, "1: scan", "scan", cat)
out = os.path.join(WORK, "out")
expect(None, "1: restore", "restore", cat, out)
got = read(os.path.join(out, "letter.txt"))
if got != "ORIGINAL":
    bad("1: restore brought back %r, expected 'ORIGINAL'" % got)
if read(os.path.join(out, "other.txt")) != "untouched":
    bad("1: the other file came back wrong")
# The restore plan names the same drive, and restore --path the same contents.
out2 = os.path.join(WORK, "out2")
expect(None, "1: restore --path", "restore", cat, out2, "--path", "letter.txt")
if os.path.exists(os.path.join(out2, "letter.txt")) and read(os.path.join(out2, "letter.txt")) != "ORIGINAL":
    bad("1: restore --path brought back %r" % read(os.path.join(out2, "letter.txt")))

# 1: two attacks, the first one backed up and then undone: the second is
# never backed up; a restore gives the good contents, not the first attack.
write(letter, "ORIGINAL")
expect(None, "1: back up ORIGINAL once more", "backup", cat, "Green", "--scan")
write(letter, "ATTACK ONE garbage")
expect(None, "1: back up attack one", "backup", cat, "Green", "--scan")
write(letter, "ORIGINAL")
expect(None, "1: put back and back up", "backup", cat, "Green", "--scan")
write(letter, "ATTACK TWO garbage")
expect(None, "1: scan attack two", "scan", cat)
out3 = os.path.join(WORK, "out3")
expect(None, "1: restore after attack two", "restore", cat, out3, "--drive", "Green")
got = read(os.path.join(out3, "letter.txt"))
if got != "ORIGINAL":
    bad("1: restore after the second attack brought back %r" % got)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
