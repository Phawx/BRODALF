#!/usr/bin/env python3
"""The command line's side of finding 30 of the 0.22.0 critique: a deleted
file put back where it was is not counted as a new file at the next scan,
and a "Keep both" copy beside a file is not new either: its contents are on
the drives already, as the other file. (The window app's setup writing one
database copy, 30e, is in tests/test_flow_drives.c.)

Run as  cli_critique_022d.py <brodalf-cli> <empty work folder>  (POSIX only).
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


def scan_json(what):
    o, _ = expect(0, what, "scan", cat, "--json")
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s" % (what, o))
        return {}


src = os.path.join(WORK, "src")
for i in range(3):
    write(os.path.join(src, "docs", "f%d.txt" % i), ("file %d " % i) * 400)
cat = os.path.join(WORK, "c.brodalf")
da = os.path.join(WORK, "A")
os.makedirs(da)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)

expect(0, "set up A", "drive", cat, da, "Red")
expect(None, "back up A", "backup", cat, da)

# 30: a deleted file put back is not new at the next scan.
f0 = os.path.join(src, "docs", "f0.txt")
os.remove(f0)
expect(0, "30: scan after delete", "scan", cat)
expect(0, "30: put it back", "restore", cat, src, "--deleted", "--path", "src/docs/f0.txt")
if not os.path.exists(f0):
    bad("30: f0.txt was not put back")
j = scan_json("30: scan after putting back")
if not (j.get("files_back") == 1 and j.get("files_new", 0) == 0):
    bad("30: put back counted as new\n%r" % j)
os.remove(f0)
expect(0, "30: scan after delete again", "scan", cat)
expect(0, "30: put it back again", "restore", cat, src, "--deleted", "--path", "src/docs/f0.txt")
expect(0, "30: scan text", "scan", cat, out="1 deleted file is back as it was", no_out="1 new")

# 30: a "Keep both" copy beside the file is not new: same contents.
f1 = os.path.join(src, "docs", "f1.txt")
with open(f1, "a") as f:
    f.write("changed\n")
expect(0, "30: keep both", "restore", cat, src, "--path", "src/docs/f1.txt", "--keep-both")
beside = [n for n in os.listdir(os.path.join(src, "docs")) if n.startswith("f1 (restored")]
if len(beside) != 1:
    bad("30: keep both made %r" % beside)
j = scan_json("30: scan after keep both")
if not (j.get("files_same") == 1 and j.get("files_new", 0) == 0):
    bad("30: keep-both copy counted as new\n%r" % j)
with open(os.path.join(src, "docs", "f2.txt"), "a") as f:
    f.write("changed too\n")
expect(0, "30: keep both again", "restore", cat, src, "--path", "src/docs/f2.txt", "--keep-both")
expect(0, "30: scan text after keep both", "scan", cat,
       out="1 file is not new: it is the same as a file already backed up", no_out="1 new")
# Its copy comes at the next backup.
expect(0, "30: back up after keep both", "backup", cat, da, out="copied")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
