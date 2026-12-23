#!/usr/bin/env python3
"""What is alike does not make a restore, a list or a repair take a time that
grows with the square of the files.

12,000 empty files, 4,000 of them copied under other names and not backed up
yet. For each file a restore used to look at every other with the same
contents: planning alone took some two minutes here. Then a drive whose
copies are all damaged: restored from the other, and put right. The time is
the processor's, not the clock's; each limit is several times what it takes.

Run as  r3_m5_many.py <brodalf-cli-hw> <empty work folder>  (POSIX only).
"""
import os
import resource
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
N, PER = 12000, 100
shutil.rmtree(WORK, ignore_errors=True)
root, state = os.path.join(WORK, "Files"), os.path.join(WORK, "state")
drives = [os.path.join(WORK, d) for d in ("Red", "Blue")]
for d in [state] + drives:
    os.makedirs(d)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
ENV.update(BRODALF_LOG=os.path.join(state, "log"), BRODALF_STATE=state, XDG_STATE_HOME=state, HOME=WORK,
           BRODALF_TEST_HW=";".join("%s=Disk|S-%d|1000000000|V-%d|%d" % (p, i, i, i) for i, p in enumerate([root] + drives)))
db = os.path.join(WORK, "m.brodalf")
bad = 0


def fail(text):
    global bad
    bad = 1
    print("FAIL: " + text)


def run(*args, ok=(0,), limit=8.0, says=""):
    a = resource.getrusage(resource.RUSAGE_CHILDREN).ru_utime
    p = subprocess.run([CLI, args[0], db] + list(args[1:]), env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, timeout=900)
    took = resource.getrusage(resource.RUSAGE_CHILDREN).ru_utime - a
    print("%-60s %.2f" % (" ".join(args).replace(WORK + "/", "")[:60], took))
    if p.returncode not in ok or says not in p.stdout:
        fail("%s: exit %d\n%s" % (" ".join(args), p.returncode, p.stdout[-1500:]))
    if took > limit:
        fail("%s took %.1f s of processor time, more than %.1f" % (" ".join(args)[:80], took, limit))
    return p.stdout


def files(folder):
    return sorted(os.path.relpath(os.path.join(d, f), folder) for d, _, fs in os.walk(folder) for f in fs)


def same(folder, want=None):
    want = want or files(root)
    got = files(folder)
    if got != want:
        fail("%s holds %d files, not %d" % (folder, len(got), len(want)))
    elif any(os.path.getsize(os.path.join(folder, f)) != os.path.getsize(os.path.join(root, f)) for f in got):
        fail("%s: a file of another size" % folder)


for i in range(N):
    d = os.path.join(root, "f%03d" % (i // PER))
    if i % PER == 0:
        os.makedirs(d)
    open(os.path.join(d, "__init__%05d.py" % i), "w").close()
run("new", root)
run("scan")
for d, name in zip(drives, ("Red", "Blue")):
    run("drive", d, name)
    run("backup", name)

to = [os.path.join(WORK, "to%d" % i) for i in range(6)]
run("restore-plan", "--dest", to[0], says="%d files to restore" % N)
run("restore", to[0])
same(to[0])

# Copied under other names, not backed up yet: they come from the others' copies.
for i in range(N // PER // 3):
    shutil.copytree(os.path.join(root, "f%03d" % i), os.path.join(root, "copy%03d" % i))
run("scan")
run("restore-plan", "--dest", to[1], says="%d files to restore" % len(files(root)))
run("tree", says="copy000")
run("search", "__init__00001", says="copy000")
run("restore", to[1])
same(to[1])
run("restore", to[2], "--path", "Files/copy001/__init__00150.py", limit=2.0)
if len(files(to[2])) != 1:
    fail("one file asked for, %d restored" % len(files(to[2])))

# Ctrl+C stops the plan: with its first file it is asked for.
p = subprocess.Popen([CLI, "restore", db, to[3]], env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
time.sleep(0.15)
p.send_signal(signal.SIGINT)
t = time.time()
p.communicate()
if p.returncode not in (0, 3, -signal.SIGINT) or time.time() - t > 10:
    fail("Ctrl+C: exit %d after %.1f s" % (p.returncode, time.time() - t))

# Every copy on one drive damaged, all the same way: the other drive has them.
for i in range(N):
    p = os.path.join(root, "f%03d" % (i // PER), "__init__%05d.py" % i)
    with open(p, "w") as f:
        f.write("all alike")
shutil.rmtree(root + "/copy000")
run("scan")
run("backup", "Red", "Blue", "--accept-changes")
k = 0
for d, _, fs in os.walk(os.path.join(drives[0], "BRODALF")):
    for f in fs:
        p = os.path.join(d, f)
        if f.startswith("__init__") and os.path.getsize(p) == 9:
            k += 1
            with open(p, "w") as g:
                g.write("all alikE")
if k < N:
    fail("only %d copies found to damage" % k)
run("restore", to[4], limit=15.0)
same(to[4])
run("check", "Red", ok=(2,), limit=15.0)
run("backup", "Red", limit=25.0)
run("check", "Red", limit=15.0)
sys.exit(bad)
