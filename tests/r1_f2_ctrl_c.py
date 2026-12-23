#!/usr/bin/env python3
"""Ctrl+C right after a question is printed, before the read of the answer
has begun, ends the command as one a moment later does: it was lost, and the
command waited on. The question of yes, and a passphrase.

Run as  r1_f2_ctrl_c.py <brodalf-cli> <r1_f2_ctrl_c library> <empty work folder>  (Linux only).
"""
import os
import pty
import select
import shutil
import subprocess
import sys

CLI, SHIM, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
shutil.rmtree(WORK, ignore_errors=True)
src, drive, state = (os.path.join(WORK, d) for d in ("Docs", "stick", "state"))
for d in (src, drive, state):
    os.makedirs(d)
with open(os.path.join(src, "a.txt"), "w") as f:
    f.write("alpha")
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
ENV.update(BRODALF_LOG=os.path.join(state, "log"), BRODALF_STATE=state, XDG_STATE_HOME=state, HOME=WORK)
db = os.path.join(WORK, "c.brodalf")
failures = 0


def run(*args):
    p = subprocess.run([CLI] + list(args), env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, timeout=300)
    if p.returncode:
        sys.exit("FAIL: %s: exit %d\n%s" % (" ".join(args), p.returncode, p.stdout))
    return p.stdout


def interrupted(prompt, *args):
    global failures
    pid, fd = pty.fork()
    if pid == 0:
        os.execve(CLI, [CLI] + list(args), dict(ENV, LD_PRELOAD=SHIM))
    said = b""
    while True:
        # Long after it had to end: it waits for an answer nobody gives.
        if not select.select([fd], [], [], 30)[0]:
            os.kill(pid, 9)
            break
        try:
            chunk = os.read(fd, 4096)
        except OSError:
            break
        if not chunk:
            break
        said += chunk
    code = os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
    os.close(fd)
    said = said.decode("utf-8", "replace")
    if code != 130 or prompt not in said or "cancelled" not in said:
        failures += 1
        print("FAIL: Ctrl+C right after the question of %s: exit %d, expected 130\n%s" % (args[0], code, said))


run("new", db, src)
run("scan", db)
run("drive", db, drive, "Stick")
interrupted("Type yes", "drive-lost", db, "Stick", "lost")
if "Stick" not in run("drives", db) or "lost" in run("drives", db):
    failures += 1
    print("FAIL: the drive was marked lost\n" + run("drives", db))
interrupted("assphrase", "passphrase", db)
print("%d check(s) failed" % failures if failures else "all checks passed")
sys.exit(1 if failures else 0)
