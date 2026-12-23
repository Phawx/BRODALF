#!/usr/bin/env python3
"""Helper b of the fixes for the 0.26.0 critique: recovering a database, its
passphrase and recovery key, and what is said about them. Each block is
named by the critique's finding number (4, 20, 21, 22, 23, 34, 59, 63, 70 to
75), or 40o, 54o, 55o for what was left of those findings of 0.25.0.

Run as  cli_fixes_026b.py <brodalf-cli-hw> <empty work folder>
        [--kill=<kill_at_rename.so>] [N ...]
(POSIX only). With numbers, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c: BRODALF_TEST_HW gives each folder a disk
of its own.
"""
import glob
import json
import os
import pty
import re
import shlex
import select
import shutil
import signal
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[3:] if a.startswith("--") and "=" in a)
FAIL = os.path.abspath(OPTS["fail"]) if "fail" in OPTS else None
KILL = os.path.abspath(OPTS["kill"]) if "kill" in OPTS else None
ONLY = set(a.upper() for a in sys.argv[3:] if not a.startswith("--"))
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u.upper() in ONLY


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW",
          "BRODALF_TEST_SPACE", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}     # folder -> "model|serial|bytes|volume serial|disk now": a disk of its own
SPACE = {}  # folder -> size in bytes: a small disk


def run(*args, env=None):
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    if SPACE:
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % kv for kv in SPACE.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and (rc not in code if isinstance(code, tuple) else rc != code):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def fill(folder, n, prefix="f", size=None):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), ("contents of %s " % name) * (size // 20 + 1) if size else "contents of %s" % name)


def disk(folder, tag):
    """folder becomes a disk of its own (its own serial)."""
    HW[folder] = "Disk|S-%s|1000000000|V-%s|%s" % (tag, tag, tag)


def setup(tag, drives=(), n=6, size=None):
    """A database over a root of n files, with drives (folders, each a
    disk of its own) set up; returns (base, root, db, {name: folder})."""
    b = os.path.join(WORK, tag)
    r = os.path.join(b, "R")
    os.makedirs(r)
    disk(r, tag + "R")
    fill(r, n, size=size)
    db = os.path.join(b, "c.brodalf")
    expect(0, "%s: new" % tag, "new", db, r)
    ds = {}
    for name in drives:
        d = os.path.join(b, name)
        os.makedirs(d)
        disk(d, tag + name)
        expect(0, "%s: drive %s" % (tag, name), "drive", db, d, name)
        ds[name] = d
    return b, r, db, ds


def unplug(d):
    os.rename(d, d + "-away")


def plug(d):
    os.rename(d + "-away", d)


def hint_after(text, start):
    """The command printed after start (up to the end of its line, or a ')'
    that closes the bracket it is in), as the words a shell gives it."""
    i = text.find(start)
    if i < 0:
        return None
    line = text[i:].split("\n", 1)[0]
    words = shlex.split(line.split(" says why")[0].split(" reads them back")[0])
    return words


def run_hint(what, words, code=0):
    """Runs a printed command as printed (brodalf-cli itself is this build)."""
    if words and words[0] == "brodalf-cli":
        words = words[1:]
    rc, o, e = run(*words)
    if rc != code:
        bad("%s: the hint %r exits %d, not %d\n%s%s" % (what, " ".join(words), rc, code, o, e))
    return o, e


def json_of(o):
    try:
        return json.loads(o)
    except ValueError:
        for l in o.splitlines():
            if l.startswith("{") or l.startswith("["):
                try:
                    return json.loads(l)
                except ValueError:
                    pass
    return None



P1, P2, P3 = "first-pass-1", "second-pass-2", "third-pass-3"


def pw(p, new=None):
    e = {"BRODALF_PASSPHRASE": p}
    if new:
        e["BRODALF_NEW_PASSPHRASE"] = new
    return e


def copies(drive):
    """The database copies on a drive, lowest number first."""
    return sorted(glob.glob(os.path.join(drive, "BRODALF", "*", "catalog-r*.brodalf")))


def rev_of(path):
    return int(os.path.basename(path)[9:17])


def lose(db):
    for p in glob.glob(db + "*"):
        os.remove(p)


def damage(path):
    st = os.stat(path)
    with open(path, "r+b") as f:
        f.seek(st.st_size // 2)
        f.write(b"\xff" * 64)
    os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))


def at_terminal(args, answers, env=None, last=None):
    """Runs the command on a terminal, typing each (prompt, answer) in turn;
    last: sent at the prompt after them. (exit code, all it printed)."""
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    e.update(env or {})
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(WORK)
        os.execve(CLI, [CLI] + list(args), e)
    out, todo, at = b"", list(answers), 0
    end = time.time() + 60
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.2)
        if r:
            try:
                got = os.read(fd, 65536)
            except OSError:
                break
            if not got:
                break
            out += got
        if todo and todo[0][0].encode() in out[at:]:
            at = len(out)
            time.sleep(0.2)
            os.write(fd, todo.pop(0)[1].encode())
    else:
        os.kill(pid, signal.SIGKILL)
        bad("%s: did not end; it printed %r" % (" ".join(args), out))
    _, st = os.waitpid(pid, 0)
    os.close(fd)
    return os.WEXITSTATUS(st) if os.WIFEXITED(st) else -1, out.decode("utf-8", "replace").replace("\r\n", "\n")


def forked(tag, encrypt=False, renumber=True):
    """Kilo has an early copy, Lima later ones; the database is lost and
    recovered from Kilo, a new file is backed up to Lima with it, and it is
    lost again. With renumber the line left behind has the higher numbers on
    Lima, as every version before this one leaves it."""
    b, r, db, _ = setup(tag)
    env = {}
    if encrypt:
        expect(0, tag + ": passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
        env = pw(P1)
    kilo, lima = os.path.join(b, "Kilo"), os.path.join(b, "Lima")
    for d, n in ((kilo, "Kilo"), (lima, "Lima")):
        os.makedirs(d)
        disk(d, tag + n)
        expect(0, tag + ": drive " + n, "drive", db, d, n, *(["--encrypt"] if encrypt else []), env=env)
    expect(0, tag + ": back up to both", "backup", db, "Kilo", "Lima", "--scan", env=env)
    for i in range(3):
        write(os.path.join(r, "mid%d.txt" % i), "mid %d" % i)
        expect(0, tag + ": back up to Lima", "backup", db, "Lima", "--scan", env=env)
    old = copies(lima)[-1]
    lose(db)
    unplug(lima)
    expect(0, tag + ": recover from Kilo", "recover", kilo, db, env=env)
    plug(lima)
    return b, r, db, kilo, lima, old, env


def leave_behind(lima, old):
    """The copy of the line left behind gets a number above every other."""
    new = os.path.join(os.path.dirname(old), "catalog-r%08d.brodalf" % 90)
    os.rename(old, new)
    return new


# ---- 4: the copy saved last is the one recovered, whatever its number, in one
# drive's folder too, and the other line of the database is named.
if want("4"):
    b, r, db, kilo, lima, old, _ = forked("f4")
    write(os.path.join(r, "after.txt"), "after")
    were = copies(lima)
    expect(0, "4: back up to Lima with the recovered database", "backup", db, "Lima", "--scan")
    # Named by the line of the database too, its number is its own.
    o, e = expect(0, "4: the drive still is said to hold another line", "preview", db, "Lima",
                  any_=["has a copy of this database that was used apart from this one", "brodalf-cli take-in"])
    now = [c for c in copies(lima) if c not in were][-1]
    old = leave_behind(lima, old)
    for given in ((lima,), (kilo, lima), (lima, kilo)):
        lose(db)
        rec = os.path.join(b, "rec.brodalf")
        lose(rec)
        what = "4: recover from " + " and ".join(os.path.basename(g) for g in given)
        o, e = expect(0, what, "recover", *(given + (rec,)), any_=["holds another copy of this database", os.path.basename(now)],
                      no_any=["did not open", "trying an older copy"])
        expect(0, what + ": the newest file is known", "search", rec, "after.txt", out="after.txt", no_out="nothing matches")
        lose(rec)
        o, e = expect(0, what + " --json", "recover", *(given + (rec, "--json")))
        j = json_of(o) or {}
        if j.get("from") != now or j.get("older_copy") or old not in [x["path"] for x in j.get("other_lines", [])]:
            bad(what + " --json: from %r, other_lines %r" % (j.get("from"), j.get("other_lines")))
    # The PC is gone too: everything comes back, the newest file with it.
    shutil.rmtree(r)
    lose(rec)
    expect(0, "4: recover, the PC's files gone", "recover", lima, rec)
    out = os.path.join(b, "out")
    expect(None, "4: restore", "restore", rec, out, "--drive", lima)
    if not glob.glob(os.path.join(out, "**", "after.txt"), recursive=True):
        bad("4: the file backed up last is not restored")
    # The newest of the line used last is damaged: the one before it, not
    # the line left behind.
    write(os.path.join(r, "x.txt"), "x")

# ---- 4, continued: file dates that say nothing (a drive copied by hand).
if want("4D"):
    b, r, db, kilo, lima, old, _ = forked("f4d")
    were = copies(lima)
    write(os.path.join(r, "after.txt"), "after")
    expect(0, "4D: back up", "backup", db, "Lima", "--scan")
    write(os.path.join(r, "last.txt"), "last")
    expect(0, "4D: back up again", "backup", db, "Lima", "--scan")
    before, newest = [c for c in copies(lima) if c not in were][-2:]
    leave_behind(lima, old)
    day = time.time() + 86400 * 3
    for c in copies(lima):
        os.utime(c, (day, day))
    rec = os.path.join(b, "rec.brodalf")
    o, e = expect(0, "4D: every copy dated the same day", "recover", lima, rec, "--json")
    if (json_of(o) or {}).get("from") != newest:
        bad("4D: recovered from %r, not %r" % ((json_of(o) or {}).get("from"), newest))
    # The newest one damaged: the one before it of the same line.
    damage(newest)
    lose(rec)
    o, e = expect(0, "4D: the newest is damaged", "recover", lima, rec, "--json")
    j = json_of(o) or {}
    if j.get("from") != before:
        bad("4D: with the newest damaged, recovered from %r, not %r" % (j.get("from"), before))

# ---- 4 and 21 with encrypted drives: the secret of the last copy opens it
# though copies with higher numbers have another one.
if want("21"):
    b, r, db, kilo, lima, old, env = forked("f21", encrypt=True)
    were = copies(lima)
    write(os.path.join(r, "after.txt"), "after")
    unplug(kilo)
    expect(0, "21: new passphrase", "passphrase", db, env=pw(P1, P2))
    expect(0, "21: back up", "backup", db, "Lima", "--scan", env=pw(P2))
    o, _ = expect(0, "21: recovery key", "recovery-key", db, env=pw(P2))
    key = re.search(r"([0-9A-Z]{5}(-[0-9A-Z]{5}){5})", o).group(1)
    write(os.path.join(r, "last.txt"), "last")
    expect(0, "21: back up again", "backup", db, "Lima", "--scan", env=pw(P2))
    now = [c for c in copies(lima) if c not in were][-1]
    old = leave_behind(lima, old)
    # Four more left behind, higher still: three tries were all there were.
    for i in range(4):
        shutil.copy2(old, os.path.join(os.path.dirname(old), "catalog-r%08d.brodalf" % (91 + i)))
    plug(kilo)
    for given in ((lima,), (kilo, lima)):
        for words, e in (((), pw(P2)), (("--recovery-key",), {"BRODALF_RECOVERY_KEY": key})):
            lose(db)
            rec = os.path.join(b, "rec.brodalf")
            lose(rec)
            what = "21: recover from %d drive(s) with the newest %s" % (len(given), "recovery key" if words else "passphrase")
            expect(0, what, "recover", *(given + (rec,) + words), env=e, any_=now, no_any=["does not open", "newer"])
            expect(0, what + ": search", "search", rec, "last.txt", env=pw(P2), out="last.txt", no_out="nothing matches")
    # The first passphrase opens only the line left behind: the last copy is named, nothing made.
    lose(rec)
    o, e = expect(1, "21: recover with the first passphrase", "recover", lima, rec, env=pw(P1),
                  err=["newer passphrase", "revision %d (saved" % rev_of(now), "Nothing was made"])
    if os.path.exists(rec):
        bad("21: the first passphrase made a database of the line left behind")
    # Neither: one refusal, which does not say that a newer one is needed.
    expect(1, "21: a wrong passphrase", "recover", lima, rec, env=pw("not that one"),
           err=["does not open the database copies", "different passphrases"], no_err="newer passphrase")

# ---- 22: an earlier passphrase finds the copies it opens, however many newer
# ones there are, from the environment and typed.
if want("22"):
    b, r, db, _ = setup("f22")
    expect(0, "22: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    d = os.path.join(b, "D")
    os.makedirs(d)
    disk(d, "f22D")
    expect(0, "22: drive", "drive", db, d, "D", "--encrypt", env=pw(P1))
    expect(0, "22: back up", "backup", db, "D", "--scan", env=pw(P1))
    first = copies(d)[-1]
    expect(0, "22: change it", "passphrase", db, env=pw(P1, P2))
    for i in range(5):
        write(os.path.join(r, "n%d.txt" % i), "n")
        expect(0, "22: back up again", "backup", db, "D", "--scan", env=pw(P2))
    last = copies(d)[-1]
    rec = os.path.join(b, "rec.brodalf")
    names = ["newer passphrase", "revision %d (saved" % rev_of(last), "Revision %d (saved" % rev_of(first), first]
    o, e = expect(1, "22: with the earlier passphrase", "recover", d, rec, env=pw(P1), err=names)
    words = hint_after(e, "brodalf-cli recover " + first)
    if not words:
        bad("22: no command for the older copy\n" + e)
    else:
        rc, o, e = run(*words[1:], env=pw(P1))
        if rc != 0:
            bad("22: the command for the older copy fails\n" + o + e)
    lose(rec)
    rc, o = at_terminal(["recover", d, rec], [("Passphrase:", P1 + "\n")])
    for w in names:
        if w not in o:
            bad("22: typed at a terminal: lacks %r\n%s" % (w, o))
    if os.path.exists(rec):
        bad("22: a database was made")
    # A wrong one first, then the right one.
    rc, o = at_terminal(["recover", d, rec], [("Passphrase:", "wrong one\n"), ("Passphrase:", P2 + "\n")])
    if rc != 0 or not os.path.exists(rec):
        bad("22: a wrong passphrase typed, then the right one: exit %d\n%s" % (rc, o))

# ---- 59: a mistyped passphrase is called wrong, not an earlier one, when an
# older copy is not encrypted; that copy is named.
if want("59"):
    b, r, db, ds = setup("f59", ("Plain",))
    expect(0, "59: back up", "backup", db, "Plain", "--scan")
    expect(0, "59: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    e_ = os.path.join(b, "Enc")
    os.makedirs(e_)
    disk(e_, "f59E")
    expect(0, "59: drive", "drive", db, e_, "Enc", "--encrypt", env=pw(P1))
    expect(0, "59: back up", "backup", db, "Enc", "--scan", env=pw(P1))
    rec = os.path.join(b, "rec.brodalf")
    for given in ((ds["Plain"], e_), (e_, ds["Plain"])):
        o, e = expect(1, "59: mistyped", "recover", *(given + (rec,)), env=pw("first-pass-l"),
                      err=["does not open the database copies", "is not encrypted and needs no passphrase", "Nothing was made"],
                      no_err=["newer passphrase", "was changed"])
        o, _ = expect(1, "59: mistyped --json", "recover", *(given + (rec, "--json")), env=pw("first-pass-l"))
        if ((json_of(o) or {}).get("error") or {}).get("kind") != "wrong_passphrase":
            bad("59: --json kind\n" + o)

# ---- 63: Ctrl+C (and the end of input) at the passphrase question leaves
# nothing, and the same command then works.
if want("63"):
    b, r, db, _ = setup("f63")
    expect(0, "63: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    d = os.path.join(b, "D")
    os.makedirs(d)
    disk(d, "f63D")
    expect(0, "63: drive", "drive", db, d, "D", "--encrypt", env=pw(P1))
    expect(0, "63: back up", "backup", db, "D", "--scan", env=pw(P1))
    rec = os.path.join(b, "rec.brodalf")
    for given in (d, copies(d)[-1]):
        rc, o = at_terminal(["recover", given, rec], [("Passphrase:", "\x03")])
        if rc != 130 or glob.glob(rec + "*"):
            bad("63: Ctrl+C: exit %d, left %r\n%s" % (rc, glob.glob(rec + "*"), o))
    rc, o = at_terminal(["recover", d, rec], [("Passphrase:", P1 + "\n")])
    if rc != 0 or not os.path.exists(rec):
        bad("63: the same command after Ctrl+C: exit %d\n%s" % (rc, o))

# ---- 34: the copy just recovered is not taken for another database's.
if want("34"):
    b, r, db, _ = setup("f34")
    expect(0, "34: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    ds = {}
    for n in ("Safe", "Desk"):
        ds[n] = os.path.join(b, n)
        os.makedirs(ds[n])
        disk(ds[n], "f34" + n)
        expect(0, "34: drive", "drive", db, ds[n], n, "--encrypt", env=pw(P1))
        expect(0, "34: back up", "backup", db, n, "--scan", env=pw(P1))
    lose(db)
    for given in ((ds["Safe"], ds["Desk"]), (ds["Desk"],), (copies(ds["Desk"])[-1],)):
        lose(db)
        expect(0, "34: recover", "recover", *(given + (db,)), env=pw(P1))
        for cmd in (("status", db), ("search", db, "f000"), ("restore-plan", db)):
            expect(None, "34: %s after it" % cmd[0], *cmd, no_any=["no record of saving", "used apart"])

# ---- 20: recovered from an older copy, as the newest is damaged: later files
# may be on the drive. No promise that a scan catches up without the folders.
if want("20"):
    b, r, db, ds = setup("f20", ("Uno",))
    uno = ds["Uno"]
    expect(0, "20: back up", "backup", db, "Uno", "--scan")
    write(os.path.join(r, "week two.txt"), "two")
    expect(0, "20: back up again", "backup", db, "Uno", "--scan")
    damage(copies(uno)[-1])
    folder = os.path.dirname(copies(uno)[-1])
    lose(db)
    expect(0, "20: the folders are there", "recover", uno, db, any_="the next backup records again",
           no_any="may be on the drive although")
    expect(None, "20: restore then", "restore", db, os.path.join(b, "o1"), no_any="does not list them")
    lose(db)
    shutil.rmtree(r)
    lacks = ["may be on the drive although this database does not list them", folder, "newest-copies-r"]
    o, e = expect(0, "20: the folders are gone", "recover", uno, db, any_=lacks, no_any="copy those files again")
    expect(None, "20: restore-plan says so", "restore-plan", db, any_=lacks)
    out = os.path.join(b, "o2")
    expect(None, "20: restore says so", "restore", db, out, any_=lacks)
    o, _ = expect(None, "20: restore --json", "restore", db, os.path.join(b, "o3"), "--json")
    if (json_of(o) or {}).get("later_files_may_be_in") != folder:
        bad("20: restore --json lacks later_files_may_be_in\n" + o)

# ---- 23: after a passphrase change each drive that still needs the earlier
# one is named, by passphrase, by recovery-key and in --json.
if want("23"):
    b, r, db, ds = setup("f23", ("Offen",))
    expect(0, "23: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    for n in ("Desk", "Tresor", "Dritte"):
        ds[n] = os.path.join(b, n)
        os.makedirs(ds[n])
        disk(ds[n], "f23" + n)
        expect(0, "23: drive", "drive", db, ds[n], n, "--encrypt", env=pw(P1))
    expect(0, "23: back up", "backup", db, "Desk", "Tresor", "Dritte", "Offen", "--scan", env=pw(P1))
    for n in ("Tresor", "Dritte", "Offen"):
        unplug(ds[n])
    o, e = expect(0, "23: change it", "passphrase", db, env=pw(P1, P2),
                  any_=["only with the earlier passphrase", "Keep both passphrases"])
    line = [l for l in (o + e).splitlines() if "only with the earlier passphrase" in l]
    for n, there in (("Tresor", True), ("Dritte", True), ("Desk", False), ("Offen", False)):
        if ('"%s"' % n in line[0]) != there:
            bad("23: passphrase: %s %s named\n%s" % (n, "is not" if there else "is", line[0]))
    o, e = expect(0, "23: recovery-key", "recovery-key", db, env=pw(P2),
                  any_=['"Tresor"', "only with the earlier passphrase", "Keep both passphrases"])
    o, _ = expect(0, "23: recovery-key --json", "recovery-key", db, "--yes", "--json", env=pw(P2))
    if sorted(d["drive"] for d in (json_of(o) or {}).get("drives_open_with_earlier_passphrase", [])) != ["Dritte", "Tresor"]:
        bad("23: --json does not name the drives\n" + o)
    for n in ("Tresor", "Dritte", "Offen"):
        plug(ds[n])
    # As said: Tresor opens with the earlier one only, until its next backup.
    rec = os.path.join(b, "rec.brodalf")
    expect(1, "23: Tresor with the new one", "recover", ds["Tresor"], rec, env=pw(P2))
    expect(0, "23: Tresor with the earlier one", "recover", ds["Tresor"], rec, env=pw(P1))
    expect(0, "23: back up", "backup", db, "Tresor", "Dritte", "--scan", env=pw(P2))
    expect(0, "23: none left", "recovery-key", db, "--yes", env=pw(P2), no_any="only with the earlier passphrase")

    # A copy that is not encrypted opens with no passphrase: not one of
    # them, from before the first passphrase or before the file's encryption.
    b, r, db, ds = setup("f23b", ("Early", "Mid"))
    expect(0, "23: back up", "backup", db, "Early", "--scan")
    unplug(ds["Early"])
    expect(0, "23: first passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    write(os.path.join(r, "later.txt"), "later")
    expect(0, "23: back up", "backup", db, "Mid", "--scan")
    unplug(ds["Mid"])
    expect(0, "23: encrypt the database", "encrypt-database", db, "on", env=pw(P1), no_any="only with the earlier passphrase")
    expect(0, "23: change it", "passphrase", db, env=pw(P1, P2), no_any="only with the earlier passphrase")

# ---- 33: a verify that reads nothing records no check, and one on a drive
# with known damaged copies exits 2.
if want("33"):
    b, r, db, ds = setup("f33", ("D",))
    expect(0, "33: back up", "backup", db, "D", "--scan")
    copy = glob.glob(os.path.join(ds["D"], "BRODALF", "*", "R", "f000.txt"))[0]
    with open(copy, "r+b") as f:
        f.write(b"XX")
    expect(2, "33: check", "check", db, "D")
    o1, _ = expect(None, "33: status", "status", db, out="found damaged or missing copies")
    for extra in ((), ("--unread",)):
        o, _ = expect(2, "33: verify with nothing due", "verify", db, "D", *extra, out=["nothing was read", "1 copy found damaged"])
        expect(None, "33: status after", "status", db, out="found damaged or missing copies", no_out="nothing wrong found")
    o, _ = expect(2, "33: verify --json", "verify", db, "D", "--json")
    if (json_of(o) or {}).get("damaged_or_missing_before") != 1 or (json_of(o) or {}).get("read_back") != 0:
        bad("33: --json\n" + o)
    b, r, db, ds = setup("f33b", ("D",))
    expect(0, "33: back up", "backup", db, "D", "--scan")
    expect(0, "33: read back", "verify", db, "D", "--unread")
    o1, _ = expect(None, "33: status", "status", db)
    expect(0, "33: nothing due, nothing wrong", "verify", db, "D", out="nothing was read")

# ---- 70: an empty file name for the sheet changes nothing.
if want("70"):
    b, r, db, _ = setup("f70")
    expect(0, "70: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    o, _ = expect(0, "70: a key", "recovery-key", db, env=pw(P1))
    key = re.search(r"([0-9A-Z]{5}(-[0-9A-Z]{5}){5})", o).group(1)
    for args in (("recovery-key", db, "--yes", "--sheet", ""), ("sheet", db, ""), ("export", db, "")):
        expect(1, "70: %s with an empty name" % args[0], *args, env=pw(P1), err="file name", no_any=["error report", "wrote the"])
    expect(0, "70: the key still works", "passphrase", db, "--recovery-key",
           env={"BRODALF_RECOVERY_KEY": key, "BRODALF_NEW_PASSPHRASE": P2})
    if glob.glob(os.path.join(WORK, "*brodalf-tmp*")) or glob.glob(os.path.join(WORK, ".brodalf-tmp*")):
        bad("70: a sheet is left in a temp file")

# ---- 71: encrypt-database off says that the kept recovery key goes.
if want("71"):
    b, r, db, _ = setup("f71")
    expect(0, "71: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    expect(0, "71: on", "encrypt-database", db, "on", env=pw(P1))
    expect(0, "71: off, no key kept", "encrypt-database", db, "off", env=pw(P1), no_any="kept its recovery key")
    expect(0, "71: on", "encrypt-database", db, "on", env=pw(P1))
    expect(0, "71: a key", "recovery-key", db, env=pw(P1))
    o, e = expect(0, "71: off", "encrypt-database", db, "off", env=pw(P1), any_=["kept its recovery key", "make a new one"])
    expect(0, "71: on", "encrypt-database", db, "on", env=pw(P1))
    expect(0, "71: a key", "recovery-key", db, "--yes", env=pw(P1))
    o, _ = expect(0, "71: off --json", "encrypt-database", db, "off", "--json", env=pw(P1))
    if (json_of(o) or {}).get("recovery_key_no_longer_kept") is not True:
        bad("71: --json\n" + o)

# ---- 72: printed commands quote a folder with a space.
if want("72"):
    b = os.path.join(WORK, "f 72")
    os.makedirs(b)
    db, d, r = os.path.join(b, "mein db.brodalf"), os.path.join(b, "dr 3"), os.path.join(b, "R R")
    os.makedirs(d)
    disk(d, "f72")
    disk(r, "f72R")
    fill(r, 3)
    expect(0, "72: new", "new", db)
    o, _ = expect(0, "72: roots", "roots", db)
    words = hint_after(o, "brodalf-cli add ")
    if not words or words[2] != db:
        bad("72: roots: %r" % o)
    expect(0, "72: add", "add", db, r)
    expect(0, "72: drive", "drive", db, d, "D 3")
    expect(0, "72: back up", "backup", db, "D 3", "--scan")
    o, _ = expect(0, "72: sheet", "sheet", db, os.path.join(b, "s.html"))
    words = hint_after(o, "brodalf-cli recovery-key ")
    if not words or words[2] != db:
        bad("72: sheet: %r" % o)
    rec = os.path.join(b, "rec db.brodalf")
    o, e = expect(0, "72: recover", "recover", d, rec)
    words = hint_after(o + e, "brodalf-cli check ")
    if not words or words[2:] != [rec, "D 3"]:
        bad("72: recover's check command: %r" % words)
    else:
        run_hint("72: check", words)
    # The recovered line goes on; the drive's copies then are another line's for the first database.
    write(os.path.join(r, "n.txt"), "n")
    expect(0, "72: back up the recovered one", "backup", rec, "D 3", "--scan")
    o, e = expect(None, "72: the first database", "preview", db, "D 3")
    # Not another database to open: what it knows is brought into this one.
    words = hint_after(o + e, "brodalf-cli take-in ")
    if not words or words[2:] != [db, "D 3"]:
        bad("72: the other copy's command: %r\n%s" % (words, o + e))
    else:
        run_hint("72: take-in", words)
        expect(None, "72: it is known now", "preview", db, "D 3", no_any="take-in")

# ---- 73: a set-up that fails suggests no recovery key.
if want("73"):
    b, r, db, _ = setup("f73")
    new = {"BRODALF_NEW_PASSPHRASE": P1}
    f = os.path.join(b, "F")
    os.makedirs(f)
    disk(f, "f73")
    for args in (("drive", db, os.path.join(b, "nodir"), "Foo", "--encrypt"), ("drive", db, f, "a\"b", "--encrypt"),
                 ("place", db, os.path.join(b, "nodir"), "Foo", "--encrypt"), ("place", db, f, "a\"b", "--encrypt"),
                 ("encrypt-folder", db, "R", "no such folder")):
        expect(1, "73: " + " ".join(args[2:]), *args, env=new, no_any="recovery-key")
    expect(0, "73: one that works", "drive", db, f, "Foo", "--encrypt", env=new, any_="recovery-key")

# ---- 74: help and refusals name what the commands take.
if want("74"):
    b, r, db, _ = setup("f74")
    expect(1, "74: --verison", "--verison", err="did you mean --version")
    expect(0, "74: help of two commands", "help", "scan", "backup", out=["  scan ", "  backup "])
    expect(1, "74: help of a command there is not", "help", "scan", "bakcup", err="did you mean")
    expect(0, "74: sheet --help", "sheet", "--help", no_out="go ahead without asking", out="--recovery-key")
    expect(1, "74: roots --bad", "roots", db, "--bad", err="--recovery-key")
    expect(1, "74: the name typed", "encrypt-database", db, "--id", "3", err="encrypt-database does not take", no_err="encrypt-catalog")
    expect(0, "74: no folder set", "encrypted-folders", db, out="no folder is set to be encrypted", no_out="Set to be encrypted:")
    expect(0, "74: nothing starred", "stars", db, out="nothing is starred")

# ---- 75: what is kept of a job cut short names nothing in plain text beside an
# encrypted database, and the job is still told in full.
if want("75") and KILL:
    b, r, db, ds = setup("f75", ("Geheimname",))
    expect(0, "75: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    expect(0, "75: encrypt", "encrypt-database", db, "on", env=pw(P1))
    expect(0, "75: scan", "scan", db, env=pw(P1))

    def killed(tail, *args):
        rc, o, e = run(*args, env=dict(pw(P1), LD_PRELOAD=KILL, KILL_AT_RENAME=tail))
        if rc not in (137, -9):
            bad("75: killed %s: exit %d\n%s%s" % (args[0], rc, o, e))
        held = b""
        for p in glob.glob(db + "*"):
            with open(p, "rb") as f:
                held += p.encode() + f.read()
        return held
    if b"Geheimname" in killed("f002.txt", "backup", db, "Geheimname"):
        bad("75: a backup cut short names its drive in plain text")
    expect(None, "75: told", "status", db, env=pw(P1), any_='"Geheimname"')
    expect(0, "75: backed up", "backup", db, "Geheimname", env=pw(P1))
    out = os.path.join(b, "wohin damit")
    if b"wohin" in killed("f002.txt", "restore", db, out):
        bad("75: a restore cut short names its folder in plain text")
    expect(None, "75: told", "status", db, env=pw(P1), any_=out)

# ---- 40 of 0.25.0: through a link, a new database does not go among a
# drive's copies.
if want("40o"):
    b, r, db, ds = setup("f40", ("D",))
    expect(0, "40o: back up", "backup", db, "D", "--scan")
    copies_in = os.path.dirname(copies(ds["D"])[-1])
    link = os.path.join(b, "link")
    os.symlink(copies_in, link)
    top = os.path.join(b, "top")
    os.symlink(ds["D"], top)
    for dest in (os.path.join(link, "x.brodalf"), os.path.join(link, "sub", "x.brodalf"),
                 os.path.join(top, "BRODALF", os.path.basename(copies_in), "x.brodalf")):
        expect(1, "40o: recover to " + dest, "recover", ds["D"], dest, err="among the database copies")
        expect(1, "40o: new " + dest, "new", dest, r)
        if glob.glob(os.path.join(copies_in, "x*")) or os.path.exists(os.path.join(copies_in, "sub")):
            bad("40o: something was made in the drive's folder")
    expect(1, "40o: open a copy through a link", "scan", os.path.join(link, os.path.basename(copies(ds["D"])[-1])),
           err="copy of a database on a backup drive")

# ---- 54 of 0.25.0: a place below a file, and an empty folder among several.
if want("54o"):
    b, r, db, ds = setup("f54", ("D",))
    expect(0, "54o: back up", "backup", db, "D", "--scan")
    write(os.path.join(b, "file"), "a file")
    _, e = expect(1, "54o: below a file", "recover", ds["D"], os.path.join(b, "file", "x.brodalf"), no_any="error report")
    if e.count("cannot write the recovered database") != 1:
        bad("54o: said %d times\n%s" % (e.count("cannot write the recovered database"), e))
    empty = os.path.join(b, "leer")
    os.makedirs(empty)
    expect(0, "54o: an empty folder among several", "recover", ds["D"], empty, os.path.join(b, "rec.brodalf"),
           any_="no copy of a database there")

# ---- 55 of 0.25.0: --recovery-key is named wherever something waits for the
# passphrase and only BRODALF_RECOVERY_KEY is set.
if want("55o"):
    b, r, db, ds = setup("f55", ("Plain",))
    expect(0, "55o: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
    o, _ = expect(0, "55o: key", "recovery-key", db, env=pw(P1))
    key = re.search(r"([0-9A-Z]{5}(-[0-9A-Z]{5}){5})", o).group(1)
    write(os.path.join(r, "geheim", "g.txt"), "g")
    expect(0, "55o: encrypt a folder", "scan", db)
    expect(0, "55o: encrypt a folder", "encrypt-folder", db, "R", "geheim", env=pw(P1))
    d = os.path.join(b, "Enc")
    os.makedirs(d)
    disk(d, "f55E")
    expect(0, "55o: drive", "drive", db, d, "Enc", "--encrypt", env=pw(P1))
    K = {"BRODALF_RECOVERY_KEY": key}
    hint = "used only with --recovery-key"
    expect(2, "55o: backup, encrypted drive", "backup", db, "Enc", "--scan", env=K, any_=hint)
    expect(None, "55o: backup, both", "backup", db, "Enc", "Plain", env=K, any_=hint)
    expect(None, "55o: backup, files waiting", "backup", db, "Plain", env=K, any_=hint)
    expect(None, "55o: preview", "preview", db, "Plain", env=K, any_=hint)
    expect(0, "55o: backup with the key", "backup", db, "Enc", "Plain", "--recovery-key", env=K, no_any=hint)
    expect(None, "55o: check, copies not read", "check", db, "Plain", env=K, any_=hint)
    expect(None, "55o: verify", "verify", db, "Plain", "--days", "1", "--unread", env=K, no_any="error")
    unplug(ds["Plain"])
    expect(None, "55o: restore", "restore", db, os.path.join(b, "o"), env=K, any_=hint)
    expect(None, "55o: restore-version", "restore-version", db, "R", "geheim/g.txt", "1", os.path.join(b, "o2"), env=K, any_=hint)
    expect(0, "55o: restore with it", "restore", db, os.path.join(b, "o3"), "--recovery-key", env=K, no_any=hint)

if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
