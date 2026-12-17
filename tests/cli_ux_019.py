#!/usr/bin/env python3
"""The command line's findings from the 0.19.0 UX review:

- 4: drives says copies never read back are never read back, and dates
  "read back" only by a real read-back.
- 5: a passphrase or recovery key needed with no terminal says what to set,
  prints no prompt, and what a command needs is checked before it is asked.
- 6: a recovery sheet with no key on it says so, and gives one piece of
  advice on where to keep it.
And the smaller command-line findings (8, 18, 19, 21, 22, 32-38), each
marked below. Finding 20 (a drive that goes away during a backup) is checked
in test_core's test_drive_gone, where the drive can be made to go away at the
right moment.

Run as  cli_ux_019.py <brodalf-cli> <empty work folder>  (POSIX only).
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


def run(*args, env=None, stdin=subprocess.DEVNULL):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=stdin, capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, stdin=subprocess.DEVNULL):
    rc, o, e = run(*args, env=env, stdin=stdin)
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


src = os.path.join(WORK, "src")
write(os.path.join(src, "docs", "a.txt"), "a" * 100)
write(os.path.join(src, "docs", "b.txt"), "b" * 100)
cat = os.path.join(WORK, "c.brodalf")
drive = os.path.join(WORK, "drive-a")
os.makedirs(drive)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)
expect(0, "set up a drive", "drive", cat, drive, "Alpha")
expect(0, "backup", "backup", cat, drive)

# ---- 4: never read back is never read back ----------------------------------
o, _ = expect(0, "4: drives before any check", "drives", cat, out="never read back yet", no_out="last read back")
o, _ = expect(0, "4: drives --json", "drives", cat, "--json")
try:
    d = json.loads(o)
    rows = d if isinstance(d, list) else d.get("drives", [d])
    row = [r for r in rows if r.get("label") == "Alpha"][0]
    if row.get("copies_never_read_back") != 2 or row.get("oldest_read_back_ms") != 0:
        bad("4: drives --json: %r" % row)
except Exception as ex:  # noqa: BLE001
    bad("4: drives --json is not what was expected (%s): %r" % (ex, o))
expect(0, "4: check", "check", cat, drive)
expect(0, "4: drives after a check", "drives", cat, out="was read back", no_out="never read back yet")

# ---- 6: a sheet with no key says so -------------------------------------------
sheet = os.path.join(WORK, "sheet-plain.html")
expect(0, "6: set a passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
o, _ = expect(0, "6: a sheet with no recovery key", "sheet", cat, sheet, env={"BRODALF_PASSPHRASE": PASS},
              out=["NO recovery key", "There is no recovery key yet", "away from the drives"], no_out="keep it with your drives")
with open(sheet) as f:
    if "NO recovery key" not in f.read():
        bad("6: the sheet itself does not say it has NO recovery key")
keyed = os.path.join(WORK, "sheet-key.html")
expect(0, "6: make a recovery key", "recovery-key", cat, "--sheet", keyed, env={"BRODALF_PASSPHRASE": PASS},
       out="recovery key:")
expect(0, "6: encrypt the catalog file", "encrypt-catalog", cat, "on", env={"BRODALF_PASSPHRASE": PASS})
sheet3 = os.path.join(WORK, "sheet3.html")
o, _ = expect(0, "6: a sheet after the file was encrypted", "sheet", cat, sheet3, env={"BRODALF_PASSPHRASE": PASS},
              out=["NO recovery key", "only on the sheet printed when the key was made"], no_out="keep it with your drives")

# ---- 5: no terminal, no passphrase ---------------------------------------------
_, e = expect(1, "5: roots of an encrypted catalog with no terminal", "roots", cat,
              err=["no terminal to ask for it on", "BRODALF_PASSPHRASE"], no_err="Passphrase:")
expect(1, "5: recovery key with no terminal", "roots", cat, "--recovery-key",
       err=["no terminal to ask for it on", "BRODALF_RECOVERY_KEY"], no_err="Recovery key:")
expect(1, "5: encrypt-catalog with nothing after it asks for no passphrase", "encrypt-catalog", cat,
       err="It takes:", no_err=["Passphrase:", "no passphrase"])
expect(1, "5: a new passphrase with no terminal", "passphrase", cat, env={"BRODALF_PASSPHRASE": PASS},
       err=["no terminal to ask for it on", "BRODALF_NEW_PASSPHRASE"], no_err="New passphrase")
expect(0, "5: a passphrase piped in", "roots", cat, env={"BRODALF_PASSPHRASE": PASS})
p = subprocess.run([CLI, "roots", cat], cwd=WORK, env=ENV, input=PASS + "\n", capture_output=True, text=True, timeout=120)
if p.returncode != 0 or "Passphrase:" in p.stderr:
    bad("5: a passphrase piped in: exit %d\n%s%s" % (p.returncode, p.stdout, p.stderr))

# ---- the smaller findings, on a database without a passphrase ------------------
psrc = os.path.join(WORK, "s1")
qsrc = os.path.join(WORK, "s2")
write(os.path.join(psrc, "docs", "big.txt"), "x" * 1500)
write(os.path.join(psrc, "docs", "Résumé.txt"), "r")
write(os.path.join(psrc, "x.txt"), "one")
write(os.path.join(qsrc, "x.txt"), "two")
pcat = os.path.join(WORK, "p.brodalf")
dA = os.path.join(WORK, "dA")
dB = os.path.join(WORK, "dB")
os.makedirs(dA)
os.makedirs(dB)
expect(0, "p: new", "new", pcat, psrc, qsrc)
expect(0, "p: scan", "scan", pcat)
expect(0, "p: drive Beta", "drive", pcat, dA, "Beta")

# 22: options may come before the database; --help anywhere; typos.
expect(0, "22: an option before the database", "backup", "--plugged", pcat)
expect(0, "22: --help after a command", "backup", pcat, "--help", out="--scan", no_out="restore  ")
expect(0, "22: -h before the database", "backup", "-h", pcat, out="--scan")
expect(1, "22: a command mistyped", "bakup", pcat, err='did you mean "backup"?')
expect(1, "22: an option mistyped", "backup", pcat, dA, "--paralel",
       err=["there is no option --paralel (did you mean --parallel?)", "backup takes --plugged"])
expect(1, "22: an option of another command", "status", pcat, "--parallel", err="status takes")

# 8: nothing new says since when, and --scan scans first.
expect(0, "8: backup with nothing new", "backup", pcat, "Beta",
       out=["nothing new since the scan of", "brodalf-cli scan " + pcat, "--scan"])
write(os.path.join(psrc, "new.txt"), "new")
expect(0, "8: backup --scan", "backup", pcat, "Beta", "--scan", out=["scanned 5 files", "backup: 1 copied"])
o, _ = expect(0, "8: backup --scan --json", "backup", "--scan", pcat, "Beta", "--json")
try:
    d = json.loads(o)
    if "files_seen" not in d["scan"] or "files_copied" not in d["backup"]:
        bad("8: backup --scan --json: %r" % d)
except (ValueError, KeyError, TypeError):
    bad("8: backup --scan --json is not one object with scan and backup: %r" % o)
expect(0, "8: backup right after --scan", "backup", pcat, "Beta", "--scan", out="it holds every file as the scan just now found it")

# 18: the command line says database.
o, _ = expect(0, "18: help", "help")
if "catalog" in o.replace("encrypt-catalog", ""):
    bad("18: help still says catalog")
write(os.path.join(WORK, "notes.txt"), "notes")
expect(1, "18: a file that is not a database", "status", os.path.join(WORK, "notes.txt"),
       err="is not a BRODALF database", no_err="catalog")
expect(1, "18: a file not in the database", "star", pcat, "s1", "nosuch.txt", err="in the database", no_err="catalog")

# 38: decimal sizes with no ".0", and search folds accents.
expect(0, "38: decimal sizes", "status", pcat, out=["1.5 KB", "5 files"], no_out=[".0 ", "KiB", "1 files"])
expect(0, "38: search folds accents", "search", pcat, "resume", out="s1/docs/Résumé.txt")
expect(0, "38: search folds accents in a pattern", "search", pcat, "RÉSU*", out="Résumé.txt")
o, _ = expect(0, "38: search --json", "search", pcat, "resume", "--json")
try:
    if json.loads(o)[0]["drives"] != ["Beta"]:
        bad("38: search --json drives is not a list of names: %r" % o)
except (ValueError, KeyError, IndexError, TypeError):
    bad("38: search --json: %r" % o)
expect(1, "38: a folder given as the database", "status", psrc, err=["is a folder, not a database", "brodalf-cli new"])

# 19: restore --path as search prints it; one in two roots restores nothing.
out1 = os.path.join(WORK, "out1")
expect(1, "19: a path in two roots", "restore", pcat, out1, "--path", "x.txt",
       err=["is in 2 backup roots, so nothing was restored", '--path "s1/x.txt"', '--path "s2/x.txt"'])
if os.path.exists(out1):
    bad("19: a restore that restored nothing left its folder")
out2 = os.path.join(WORK, "out2")
expect(0, "19: ROOT/PATH as search prints it", "restore", pcat, out2, "--path", "s2/x.txt",
       out=["the folder a restore of every backup root puts it in", "1 restored"])
# Where a restore of every root puts it (UX review 0.20.0, 13).
if not os.path.isfile(os.path.join(out2, "s2", "x.txt")):
    bad("19: s2/x.txt was not restored to out2/s2/x.txt")
expect(0, "19: --root with a bare path", "restore", pcat, os.path.join(WORK, "out3"), "--root", "s1", "--path", "x.txt",
       out="1 restored")
expect(1, "19: a path in no root", "restore", pcat, os.path.join(WORK, "out4"), "--path", "nosuch.txt",
       err="as search prints it (ROOT/PATH)")
if os.path.exists(os.path.join(WORK, "out4")):
    bad("19: a restore of nothing left its folder")

# 33: reading from a drive that does not count says nothing about counting.
expect(0, "33: search says nothing of counting", "search", pcat, "big", no_err="do not count")
expect(0, "33: restore says nothing of counting", "restore", pcat, os.path.join(WORK, "out5"), "--path", "s1/docs",
       no_err="do not count")

# 32: at-risk and need say why and what to do next.
# Whether the drive folder counts depends on whether this machine tells its
# disk from the files' disk (a CI runner may not), so either reason will do.
o, _ = expect(2, "32: at-risk", "at-risk", pcat, out="5 of 5 files are short of it")
if "with copies only on drives that do not count (drives says why)" not in o and "1 copy in 1 place: s1/x.txt" not in o:
    bad("32: at-risk says neither why the copies do not count nor where they are:\n" + o)
expect(2, "32: need", "need", pcat, out=["set up another drive", "which files: brodalf-cli at-risk " + pcat])

# 21: pending exits 2 for files short, as need does; a JSON error for every failure.
expect(2, "21: pending with files short", "pending", pcat)
o, _ = expect(1, "21: a mistake with --json", "status", pcat, "--parallel", "--json")
try:
    if json.loads(o)["error"]["exit_code"] != 1:
        bad("21: wrong exit_code in %r" % o)
except (ValueError, KeyError, TypeError):
    bad("21: no JSON error object for a mistake: %r" % o)

# 35: drive commands given a folder name the drive.
expect(0, "35: drive-lost by folder", "drive-lost", pcat, dA, "lost", "--yes", out='"Beta" is marked lost', no_out=dA + '"')
# Beta is on the files' disk here: back, but said not to count (critique
# 0.23.0, U13).
expect(0, "35: drive-found by folder", "drive-found", pcat, dA, out=['"Beta" is no longer marked lost', 'brodalf-cli check %s "Beta"' % pcat])

# 37: a drive's name where its folder is wanted.
expect(0, "37: a drive by its name", "check", pcat, "Beta", out="read back")
moved = dA + "-moved"
os.rename(dA, moved)
expect(4, "37: a drive not where it was last seen", "check", pcat, "Beta",
       err='"Beta" is not plugged in where it was last seen')
os.rename(moved, dA)

# 36: one, not "1 files".
os.remove(os.path.join(psrc, "x.txt"))
expect(0, "36: scan a deletion", "scan", pcat)
expect(0, "36: deleted", "deleted", pcat, out="s1/x.txt")
expect(0, "36: status", "status", pcat, no_out=[" 1 files", " 1 copies"])

# 35a (recover): a newer copy on a drive not given, or one not plugged in, is said.
expect(0, "35a: drive Delta", "drive", pcat, dB, "Delta")
expect(0, "35a: back up to both", "backup", pcat, "Beta", "Delta")
write(os.path.join(qsrc, "m.txt"), "more")
expect(0, "35a: back up to Delta alone", "backup", pcat, "Delta", "--scan")
r1 = os.path.join(WORK, "r1.brodalf")
expect(0, "35a: recover from the older drive", "recover", dA, r1,
       out=["A newer copy of the database is on %s, which was not given" % dB, "brodalf-cli recover %s %s" % (dB, r1)])
os.rename(dB, dB + "-away")
expect(0, "35a: recover with a drive not plugged in", "recover", dA, os.path.join(WORK, "r2.brodalf"),
       out='Not looked at, as it is not plugged in: "Delta"')
os.rename(dB + "-away", dB)


# ---- typed answers, on a terminal --------------------------------------------
def on_terminal(args, steps, env=None):
    """Run args on a terminal; for each (prompt, text) in steps, type text once
    prompt shows (after what was answered before). Exit code, all it wrote."""
    import pty
    import select
    import time
    e = dict(ENV)
    if env:
        e.update(env)
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(WORK)
        os.execve(CLI, [CLI] + list(args), e)
    out, seen, step = b"", 0, 0
    deadline = time.time() + 60
    while time.time() < deadline:
        r, _, _ = select.select([fd], [], [], 0.2)
        if r:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                chunk = b""
            if not chunk:
                _, status = os.waitpid(pid, 0)
                return os.waitstatus_to_exitcode(status), out.decode(errors="replace")
            out += chunk
        if step < len(steps) and steps[step][0].encode() in out[seen:]:
            seen = out.index(steps[step][0].encode(), seen) + len(steps[step][0])
            time.sleep(0.2)
            os.write(fd, steps[step][1].encode() + b"\r")
            step += 1
        wpid, status = os.waitpid(pid, os.WNOHANG)
        if wpid:
            try:
                while True:
                    chunk = os.read(fd, 4096)
                    if not chunk:
                        break
                    out += chunk
            except OSError:
                pass
            return os.waitstatus_to_exitcode(status), out.decode(errors="replace")
    os.kill(pid, 9)
    os.waitpid(pid, 0)
    return None, out.decode(errors="replace")


# 34: a step that cannot be undone wants yes typed.
rc, t = on_terminal(["deleted-forget", pcat, "--all"], [("Type yes to go ahead:", "y")])
if rc != 1 or "nothing was changed (type yes to go ahead)" not in t:
    bad("34: y is not yes: exit %r\n%s" % (rc, t))
rc, t = on_terminal(["deleted-forget", pcat, "--all"], [("Type yes to go ahead:", " YES ")])
if rc != 0 or "stopped tracking 1 deleted file;" not in t or "Stop tracking the 1 deleted file?" not in t:
    bad("34/36: yes typed: exit %r\n%s" % (rc, t))
expect(0, "34: nothing left to forget", "deleted-forget", pcat, "--all", out="no deleted files are tracked")

# 35a (restore): the passphrase is asked before anything is restored, more than once.
ecat = os.path.join(WORK, "e.brodalf")
dE = os.path.join(WORK, "dE")
os.makedirs(dE)
EP = {"BRODALF_PASSPHRASE": PASS}
expect(0, "35a: new e", "new", ecat, qsrc)
expect(0, "35a: scan e", "scan", ecat)
expect(0, "35a: passphrase e", "passphrase", ecat, env={"BRODALF_NEW_PASSPHRASE": PASS})
expect(0, "35a: encrypted drive", "drive", ecat, dE, "Enc", "--encrypt", env=EP)
expect(0, "35a: backup e", "backup", ecat, "Enc", env=EP)
eout = os.path.join(WORK, "e-out")
rc, t = on_terminal(["restore", ecat, eout],
                    [("leave them out): ", "wrong one"), ("leave them out): ", "wrong two"), ("leave them out): ", PASS)])
if rc != 0 or "restoring into" not in t or "try again" not in t or t.find("Passphrase") > t.find("restoring into") \
        or not os.path.isfile(os.path.join(eout, "x.txt")):
    bad("35a: restore asks the passphrase first, three times: exit %r\n%s" % (rc, t))

# 21: a wrong passphrase is exit 1, no passphrase leaves encrypted drives out (exit 2).
o, _ = expect(1, "21: backup with a wrong passphrase", "backup", ecat, "Enc", "--json",
              env={"BRODALF_PASSPHRASE": "not it at all"}, err="wrong passphrase, so nothing was backed up")
try:
    if json.loads(o)["error"]["kind"] != "wrong_passphrase":
        bad("21: wrong passphrase kind: %r" % o)
except (ValueError, KeyError, TypeError):
    bad("21: wrong passphrase: no JSON error object: %r" % o)
expect(2, "21: backup with no passphrase", "backup", ecat, "Enc",
       err=['"Enc" is encrypted and needs the passphrase', "BRODALF_PASSPHRASE"])

# 35a (recover): a wrong passphrase does not name the new database.
rec = os.path.join(WORK, "rec.brodalf")
expect(1, "35a: recover with a wrong passphrase", "recover", dE, rec, env={"BRODALF_PASSPHRASE": "not it at all"},
       err="does not open with that passphrase", no_err=rec)
expect(0, "35a: recover with the passphrase", "recover", dE, rec, env=EP, out="recovered the database to")

# ---- end ---------------------------------------------------------------------
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all 0.19.0 command-line review checks passed")
shutil.rmtree(WORK, ignore_errors=True)
