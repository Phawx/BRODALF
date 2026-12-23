#!/usr/bin/env python3
"""A file too big for a FAT32 drive is counted once, with the true reason,
also when other drives come after it in the backup; and a drive that is
unplugged while it is compressed ends the command with 4, with no error
report.

Run as  r3_m5_cli.py <brodalf-cli-hw> <empty work folder>  (POSIX only).
"""
import os
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
shutil.rmtree(WORK, ignore_errors=True)
root, state = os.path.join(WORK, "Files"), os.path.join(WORK, "state")
drives = [os.path.join(WORK, d) for d in ("Red", "Blue")]
for d in [root, state] + drives:
    os.makedirs(d)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
ENV.update(BRODALF_LOG=os.path.join(state, "log"), BRODALF_STATE=state, XDG_STATE_HOME=state, HOME=WORK,
           BRODALF_TEST_HW=";".join("%s=Disk|S-%d|1000000000|V-%d|%d" % (p, i, i, i) for i, p in enumerate([root] + drives)))
db = os.path.join(WORK, "m.brodalf")
bad = 0


def check(what, ok, out=""):
    global bad
    if not ok:
        bad = 1
        print("FAIL: %s\n%s" % (what, out))


def run(want, *args, **env):
    p = subprocess.run([CLI, args[0], db] + list(args[1:]), env={**ENV, **env}, stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
    check("%s: exit %d, not %d" % (" ".join(args), p.returncode, want), p.returncode == want, p.stdout)
    return p.stdout


for name, size in (("big.bin", 60000), ("small.txt", 10)):
    with open(os.path.join(root, name), "wb") as f:
        f.write(b"x" * size)
run(0, "new", root)
for d in drives:
    run(0, "drive", d, os.path.basename(d), "--new")

out = run(2, "backup", "Red", "Blue", "--scan", BRODALF_TEST_FAT="50000")
check("the file too big for FAT32 is not said to have no room", "did not fit" not in out, out)
check("... but that it cannot go there, once for each drive", out.count("cannot go on this drive") == 2, out)

reports = lambda: sorted(f for d, _, fs in os.walk(state) for f in fs if "report" in f.lower() or "error" in f.lower())
before = reports()
out = run(4, "compress", "Red", "on", BRODALF_TEST_COMPRESS_GOES=drives[0])
check("the drive that went is named", '"Red" was unplugged or stopped answering' in out, out)
check("no error report", "developers" not in out and reports() == before, out)

print("ok" if not bad else "failed")
sys.exit(bad)
