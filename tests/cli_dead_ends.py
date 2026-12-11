#!/usr/bin/env python3
"""The command line's dead ends from the 0.18.0 UX review (finding 11):

- Ctrl+C at a passphrase prompt ends the command (exit 130) and lets the
  catalog go; a command that was killed leaves a lock file that the next
  command takes over.
- --help, -h, help and --version exit 0; help <command> prints that
  command's lines; an unknown command is named (with the nearest one)
  before the catalog is opened, so no passphrase is asked for it.
- A missing catalog points to recover as well as new.
- Mistakes (a wrong passphrase, a drive set up twice) save no error report.
- A folder that is not a drive, a drive's name where its folder is wanted,
  and a folder that is not there are told apart.
- A drive that is plugged in where it was last seen is used by tree and
  restore without --drive.

And the smaller items (UX review D): numbers that are not numbers are
refused, a failed new leaves no file, a wrong argument count says what was
wrong, a drive is taken by its name or its folder, ROOT/PATH is taken where
the root and the path are separate, drive-found and encrypt-catalog say when
there is nothing to do, a recovery key is replaced only when asked, and the
recovery sheet has the whole path and the command line's steps.

Run as  cli_dead_ends.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import os
import pty
import select
import shutil
import signal
import subprocess
import sys
import time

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
REPORTS = os.path.join(STATE, "reports")


def run(*args, env=None, stdin=subprocess.DEVNULL):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=stdin, capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None):
    rc, o, e = run(*args, env=env)
    if rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        if want and want not in got:
            bad("%s: %s lacks %r\n%s" % (what, name, want, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr")):
        if lack and lack in got:
            bad("%s: %s has %r\n%s" % (what, name, lack, got))
    return o, e


def reports():
    return sorted(os.listdir(REPORTS)) if os.path.isdir(REPORTS) else []


# ---- Help, version, unknown commands ----------------------------------------
expect(0, "--help", "--help", out="usage: brodalf-cli")
expect(0, "-h", "-h", out="usage: brodalf-cli")
expect(0, "help", "help", out="usage: brodalf-cli")
o, _ = expect(0, "--version", "--version", out="brodalf-cli ")
if len(o.splitlines()) != 1:
    bad("--version printed more than one line: %r" % o)
expect(0, "help scan", "help", "scan", out="  scan ", no_out="  backup ")
expect(1, "help with a typo", "help", "scna", err='did you mean "scan"')
expect(1, "a typo", "scna", "x.brodalf", err='there is no command "scna"', no_err="there is no catalog")
expect(1, "a command with nothing after it", "scan", err="It takes:")
o, e = expect(1, "an unknown command with --json", "nosuch", "x.brodalf", "--json")
if o.strip():
    bad("an unknown command with --json wrote to stdout: %r" % o)

# ---- A catalog that is not there ---------------------------------------------
expect(1, "no catalog", "scan", "gone.brodalf", err="brodalf-cli recover")

# ---- A catalog with a drive ----------------------------------------------------
src = os.path.join(WORK, "src")
os.makedirs(os.path.join(src, "docs"))
for name in ("a.txt", "b.txt"):
    with open(os.path.join(src, "docs", name), "w") as f:
        f.write(name * 100)
cat = os.path.join(WORK, "c.brodalf")
drive = os.path.join(WORK, "drive-a")
os.makedirs(drive)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)
expect(0, "set up a drive", "drive", cat, drive, "Alpha")
expect(0, "backup", "backup", cat, drive)
before = reports()
expect(1, "the same drive set up twice", "drive", cat, drive, "Alpha2", err="already set up")
if reports() != before:
    bad("setting up a drive twice saved an error report")

# A folder that is not a drive, a drive's name, a folder not there.
plain = os.path.join(WORK, "plain")
os.makedirs(plain)
expect(1, "a plain folder", "check", cat, plain, err="is not a backup drive of this catalog", no_err="plugged in?")
expect(1, "a drive's name", "check", cat, "Alpha", err="is the name of a drive", no_err="plugged in?")
expect(4, "a folder not there", "check", cat, os.path.join(WORK, "nowhere"), err="is not there")
# This catalog's folder without its drive ID file.
moved = os.path.join(WORK, "Alpha-copy")
shutil.copytree(drive, moved)
for root, dirs, files in os.walk(moved):
    for f in files:
        if f == "BRODALF.media":
            os.remove(os.path.join(root, f))
expect(1, "a drive whose ID file went", "backup", cat, moved, err="--same NAME")
shutil.rmtree(moved)

# Plugged in where it was last seen: tree and restore use it unasked.
o, _ = expect(0, "tree", "tree", cat, no_out="offline")
dest = os.path.join(WORK, "restored")
os.makedirs(dest)
expect(0, "restore without --drive", "restore", cat, dest)
got = [f for _, _, fs in os.walk(dest) for f in fs]
if sorted(got) != ["a.txt", "b.txt"]:
    bad("restore without --drive restored %r" % got)

# An encrypted drive: a wrong passphrase is a mistake, not a crash.
edrive = os.path.join(WORK, "Enc")
os.makedirs(edrive)
with open(os.path.join(src, "docs", "c.txt"), "w") as f:
    f.write("c" * 100)
expect(0, "scan again", "scan", cat)
expect(0, "an encrypted drive", "drive", cat, edrive, "Enc", "--encrypt",
       env={"BRODALF_NEW_PASSPHRASE": "a good passphrase"})
expect(0, "back up to it", "backup", cat, edrive, env={"BRODALF_PASSPHRASE": "a good passphrase"})
before = reports()
o, e = expect(1, "a wrong passphrase", "check", cat, edrive, env={"BRODALF_PASSPHRASE": "not the passphrase"})
if reports() != before:
    bad("a wrong passphrase saved an error report")
if "GitHub" in e or "issue" in e:
    bad("a wrong passphrase said to post an issue: %s" % e)
o, e = expect(1, "no passphrase", "check", cat, edrive, err="BRODALF_PASSPHRASE")
if reports() != before:
    bad("no passphrase saved an error report")



def at_prompt(args, prompt, then):
    """Run args on a terminal; once prompt shows, do then(pid). Exit code,
    everything it wrote."""
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(WORK)
        os.execve(CLI, [CLI] + args, ENV)
    out = b""
    deadline = time.time() + 30
    done = False
    while time.time() < deadline:
        r, _, _ = select.select([fd], [], [], 0.5)
        if r:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                break
            if not chunk:
                break
            out += chunk
            if not done and prompt.encode() in out:
                done = True
                time.sleep(0.3)
                then(pid, fd)
        wpid, status = os.waitpid(pid, os.WNOHANG)
        if wpid:
            return os.waitstatus_to_exitcode(status), out.decode(errors="replace")
    try:
        _, status = os.waitpid(pid, 0)
    except ChildProcessError:
        return None, out.decode(errors="replace")
    return os.waitstatus_to_exitcode(status), out.decode(errors="replace")



# Ctrl+C at the passphrase prompt (the catalog open) ends it.
rc, out = at_prompt(["check", cat, edrive], "Passphrase:", lambda pid, fd: os.write(fd, b"\x03"))
if rc != 130:
    bad("Ctrl+C at the passphrase prompt: exit %r, expected 130\n%s" % (rc, out))
if os.path.exists(cat + ".lock"):
    bad("Ctrl+C at the passphrase prompt left the lock file")
expect(0, "a command after Ctrl+C", "roots", cat, env={"BRODALF_PASSPHRASE": "a good passphrase"})

# Killed at the prompt: the lock file stays, and the next command takes it over.
rc, out = at_prompt(["check", cat, edrive], "Passphrase:", lambda pid, fd: os.kill(pid, signal.SIGKILL))
if not os.path.exists(cat + ".lock"):
    print("note: no lock file was left by the killed command")
expect(0, "a command after one was killed", "roots", cat, env={"BRODALF_PASSPHRASE": "a good passphrase"},
       no_err="in use")
if os.path.exists(cat + ".lock"):
    bad("the lock file taken over was not removed")

# The catalog encrypted: an unknown command asks for nothing.
expect(0, "encrypt the catalog", "encrypt-catalog", cat, "on", env={"BRODALF_PASSPHRASE": "a good passphrase"})

rc, out = at_prompt(["stauts", cat], "Passphrase:", lambda pid, fd: os.kill(pid, signal.SIGKILL))
if "Passphrase:" in out:
    bad("an unknown command asked for the passphrase first:\n" + out)
if 'there is no command "stauts"' not in out:
    bad("an unknown command on an encrypted catalog was not named:\n" + out)

# ---- The smaller command-line items (UX review D) ------------------------------
dcat = os.path.join(WORK, "d.brodalf")
# A failed new leaves no catalog, so the same command put right works.
expect(1, "new with a folder not there", "new", dcat, os.path.join(WORK, "nowhere"), err="No catalog was made")
if os.path.exists(dcat):
    bad("a failed new left a catalog file")
expect(0, "new again", "new", dcat)
expect(0, "roots of a new catalog", "roots", dcat, out="no backup roots yet")
expect(0, "add the folder", "add", dcat, src)
expect(0, "scan d", "scan", dcat)
# Numbers: a mistake is refused, never saved as another number.
expect(1, "verify_days abc", "option", dcat, "verify_days", "abc", err="whole number")
expect(0, "reserve_mb as a size", "option", dcat, "reserve_mb", "1GB", out="1024")
o, _ = expect(0, "one option", "option", dcat, "reserve_mb", out="reserve_mb")
if "verify_days" in o:
    bad("option NAME listed the other options too:\n" + o)
expect(1, "largest abc", "largest", dcat, "abc", err="whole number")
expect(1, "target with letters", "target", dcat, "2", "x", err="two whole numbers")
# A wrong count says what was wrong, on stderr, with only that command.
o, e = expect(1, "drive-lost with a wrong word", "drive-lost", dcat, "Alpha", "stolen", err="say lost or broken")
if o.strip() or "usage: brodalf-cli" in e:
    bad("a wrong argument printed the whole help or wrote to stdout:\n" + o + e)
expect(1, "deleted-ack with one argument", "deleted-ack", dcat, "nothing-here", err="was given 1 thing")
# A drive: by its name or by its folder, everywhere.
ddrive = os.path.join(WORK, "drive-d")
os.makedirs(ddrive)
expect(0, "set up drive D", "drive", dcat, ddrive, "Delta")
expect(0, "backup to D", "backup", dcat, ddrive)
expect(0, "changed by the drive's folder", "changed", dcat, ddrive)
expect(0, "drive-found on a drive never lost", "drive-found", dcat, "Delta", out="not marked lost or broken; nothing to do")
expect(0, "encrypt-catalog off when it is not", "encrypt-catalog", dcat, "off", out="nothing to do")
# ROOT/PATH as the lists print it, where root and path are taken apart.
rname = os.path.basename(src)
expect(0, "versions with ROOT/PATH", "versions", dcat, rname + "/docs/a.txt", out="v1")
expect(0, "star with ROOT/PATH", "star", dcat, rname + "/docs")
expect(1, "restore-version with a version that is not a number", "restore-version", dcat, rname + "/docs/a.txt", "vx",
       os.path.join(WORK, "rv"), err="not a version number")
# A recovery key there already is replaced only when asked.
penv = {"BRODALF_NEW_PASSPHRASE": "a good passphrase", "BRODALF_PASSPHRASE": "a good passphrase"}
expect(0, "a passphrase for d", "passphrase", dcat, env=penv)
o, _ = expect(0, "a first recovery key", "recovery-key", dcat, env=penv, out="recovery key:")
expect(1, "a second recovery key unasked", "recovery-key", dcat, env=penv, err="has a recovery key already",
       no_out="recovery key:")
expect(0, "a second recovery key with --yes", "recovery-key", dcat, "--yes", env=penv, out="recovery key:")
# The recovery sheet: the whole path, and the command line's own steps.
sheet = os.path.join(WORK, "d-sheet.html")
expect(0, "the sheet", "sheet", dcat, sheet, env=penv)
with open(sheet, encoding="utf-8") as f:
    html = f.read()
for want in ("kept at " + dcat, "brodalf-cli recover", "BRODALF/"):
    if want not in html:
        bad("the recovery sheet lacks %r" % want)
if ".exe</b>" in html:
    bad("the recovery sheet printed here names .exe files")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all command-line dead-end checks passed")
shutil.rmtree(WORK, ignore_errors=True)
