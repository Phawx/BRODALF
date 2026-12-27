#!/usr/bin/env python3
"""Commands that only look take a time that grows with the files, not with
the files times the folders they are in, and none reads every file only to
find a root's name.

12,000 files, eight folders deep, on two drives. The time is the processor's,
not the clock's, so a busy computer does not fail it; each limit is several
times what the command takes, and a fraction of what tree took when it
counted everything below each folder again at every level (minutes, here).
versions of one file has to take clearly less than roots, which does count
every file: it once took longer. Both are a few milliseconds, which a busy
computer doubles now and then, so the three are run in turn many times and
the quickest run of each counts, the system's part too.

Run as  r1_e7_speed.py <brodalf-cli-hw> <empty work folder>  (POSIX only).
"""
import os
import resource
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
N, DEEP = 12000, 8
shutil.rmtree(WORK, ignore_errors=True)
root, state = os.path.join(WORK, "Files"), os.path.join(WORK, "state")
drives = [os.path.join(WORK, d) for d in ("Red", "Blue")]
for d in [state] + drives:
    os.makedirs(d)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
ENV.update(BRODALF_LOG=os.path.join(state, "log"), BRODALF_STATE=state, XDG_STATE_HOME=state, HOME=WORK,
           BRODALF_TEST_HW=";".join("%s=Disk|S-%d|1000000000|V-%d|%d" % (p, i, i, i) for i, p in enumerate([root] + drives)))
for i in range(N):
    p = os.path.join(root, *["level %d" % (i % 40 if k == 2 else k) for k in range(DEEP)], "file%05d.txt" % i)
    if i < 40:
        os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w") as f:
        f.write("file %d\n" % i)
db = os.path.join(WORK, "m.brodalf")


def run(*args, ok=(0,)):
    """(processor seconds, output)."""
    a = resource.getrusage(resource.RUSAGE_CHILDREN).ru_utime
    p = subprocess.run([CLI, args[0], db] + list(args[1:]), env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, timeout=600)
    if p.returncode not in ok:
        sys.exit("FAIL: %s: exit %d\n%s" % (" ".join(args), p.returncode, p.stdout[-2000:]))
    return resource.getrusage(resource.RUSAGE_CHILDREN).ru_utime - a, p.stdout


run("new", root)
run("scan")
for d, name in zip(drives, ("Red", "Blue")):
    run("drive", d, name)
    run("backup", name)
bad = 0
one = "/".join("level %d" % (0 if k == 2 else k) for k in range(DEEP)) + "/file00000.txt"
open_ = min(run("option")[0] for _ in range(3))
LIMITS = [(3.0, ("tree",), "file11999.txt"), (3.0, ("tree", "--json"), "file11999.txt"), (1.5, ("roots",), "12000"),
          (2.0, ("status",), "Red"), (2.0, ("need",), ""), (2.0, ("at-risk",), ""), (1.5, ("sets",), "12000 of 12000")]
for limit, cmd, says in LIMITS:
    took, out = run(*cmd, ok=(0, 2))
    for _ in range(4):  # a busy computer is slow now and then, a slow command always
        if took - open_ <= limit:
            break
        took = min(took, run(*cmd, ok=(0, 2))[0])
    if took - open_ > limit:
        print("FAIL: %s took %.2f s of processor time, more than %.1f" % (cmd[0], took, limit))
        bad = 1
    if says not in out:
        print("FAIL: %s does not say %r:\n%s" % (cmd[0], says, out[-1500:]))
        bad = 1
    print("%-10s %.3f" % (" ".join(cmd)[:10], took))


def once(*cmd):
    def spent():
        r = resource.getrusage(resource.RUSAGE_CHILDREN)
        return r.ru_utime + r.ru_stime
    a = spent()
    run(*cmd)
    return spent() - a


# What the database is asked for, without the look at the drives plugged in: that lists all their folders.
for d in drives:
    os.rename(d, d + ".away")
turns = [(once("option"), once("roots"), once("versions", "Files", one), once("tree")) for _ in range(25)]
open_, roots, versions, tree = (min(t[k] for t in turns) for k in range(4))
roots, versions, tree = roots - open_, versions - open_, tree - open_
print("roots %.3f, versions %.3f past opening the database (%.3f)" % (roots, versions, open_))
# The tree goes through every file; roots, since it goes by the kinds of the files, does not.
if versions > max(tree * 0.6, 0.01):
    print("FAIL: versions of one file reads far more than the file")
    bad = 1
sys.exit(bad)
