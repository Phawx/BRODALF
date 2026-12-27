#!/usr/bin/env python3
"""What the command line says of the files is as of the last scan, and it says
so when that is not just now.

r8_w1_cli.py <brodalf-cli-hw> <empty work folder>
"""
import os
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
for d in ("pc/Docs", "red", "blue"):
    os.makedirs(os.path.join(WORK, d))
ENV = dict(os.environ, HOME=WORK, BRODALF_LOG=os.path.join(WORK, "log.txt"),
           BRODALF_TEST_VOLUMES=";".join(os.path.join(WORK, d) for d in ("red", "blue", "pc")),
           BRODALF_TEST_HW=";".join("%s=%s" % (os.path.join(WORK, d), h) for d, h in
                                    (("red", "WD|S1|1000000000|V1|11"), ("blue", "SG|S2|2000000000|V2|12"), ("pc", "NV|S3|3000000000|V3|13"))))


def cli(*a, later=0, want=0):
    r = subprocess.run([CLI, *a], cwd=WORK, env=dict(ENV, BRODALF_TEST_CLOCK=str(later)), stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if r.returncode != want:
        check(False, "%s ended with %d, not %d" % (" ".join(a), r.returncode, want), r.stdout)
    return r.stdout


def check(ok, what, out=""):
    if not ok:
        failures.append(what)
        print("FAILED: %s\n%s" % (what, out[-2500:]))


def put(name, text):
    with open(os.path.join(WORK, "pc", "Docs", name), "w") as f:
        f.write(text)


for i in range(3):
    put("f%d.txt" % i, "file %d" % i)
cli("new", "f.brodalf", "pc/Docs")
cli("option", "f.brodalf", "reserve_mb", "1")
cli("drive", "f.brodalf", "red", "Red")
cli("drive", "f.brodalf", "blue", "Blue")
out = cli("backup", "f.brodalf", "red", "blue", "--scan")
check("as of the scan" not in out, "a backup right after its scan needs no time", out)
put("f1.txt", "a morning's work")
put("new.txt", "new chapter")

LINES = [("need",), ("at-risk",), ("status",), ("sets",), ("pending",), ("pending", "Red"), ("changed",), ("changed", "Red")]
for c in LINES:
    a = (c[0], "f.brodalf") + c[1:]
    out = cli(*a)
    check("as of the scan" not in out, "%s right after the scan" % c[0], out)
    out = cli(*a, later=1800)
    check("this is as of the scan of 2" in out and "files changed since are not counted (scan first)" in out, "%s half an hour later says as of when" % " ".join(c), out)
    out = cli(*a, "--json", later=1800)
    check("this is as of" not in out, "%s --json is JSON alone" % c[0], out)

out = cli("backup", "f.brodalf", "red", later=1800)
check("nothing new since the scan of" in out and "this is as of" not in out, "nothing to copy: said once, as of when", out)

cli("scan", "f.brodalf")
out = cli("backup", "f.brodalf", "red", later=1800)
check("2 copied" in out and "this is as of the scan of 2" in out.strip().split("\n")[-1] and "(backup --scan scans first)" in out,
      "a backup from a scan half an hour old ends with as of when", out)
put("late.txt", "later")
out = cli("backup", "f.brodalf", "red", "blue", "--scan", later=1800)
check("this is as of" not in out, "with --scan it is as of now", out)
for d in ("red", "blue"):
    check(any("late.txt" in f for _, _, f in os.walk(os.path.join(WORK, d))), "the late file is on " + d)

print("%d failure(s)" % len(failures) if failures else "all good")
sys.exit(1 if failures else 0)
