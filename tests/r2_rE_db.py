#!/usr/bin/env python3
"""The .brodalf used in place, through the command line.

read     commands that only look write nothing, in a folder that cannot be
         written too, and run side by side; one that changes it keeps them out
cut      a command killed: what was recorded stays, the log beside the file is
         taken in, and one missing or from elsewhere is said, never passed over
other    a file of another version is refused with one sentence and left alone
full     a disk that is full: nothing half done, nothing lost on the drive
copies   copies on the drives: one for each change, the same for all drives,
         told apart by the line of the database
encrypt  encryption on and off, a new passphrase: whole or not at all

Run as  r2_rE_db.py <brodalf-cli> <empty work folder> <fail_io.so> <kill_at_rename.so> [names]
"""
import glob
import json
import os
import pty
import select
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK, FAIL, KILL = (os.path.abspath(a) for a in sys.argv[1:5])
ONLY = set(sys.argv[5:])
shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
ENV.update(XDG_STATE_HOME=os.path.join(WORK, "state"), HOME=WORK, TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
failures = 0
P1, P2 = {"BRODALF_PASSPHRASE": "first pass phrase"}, {"BRODALF_PASSPHRASE": "second pass phrase"}


def bad(what):
    global failures
    failures += 1
    print("FAIL:", what)


def tests(name):
    return not ONLY or name in ONLY


def run(*args, **env):
    p = subprocess.run([CLI, *args], cwd=WORK, env=dict(ENV, **env), stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    return p.returncode, p.stdout + p.stderr


def expect(code, what, *args, has=(), lacks=(), env=None):
    rc, o = run(*args, **(env or {}))
    if code is not None and rc != code:
        bad("%s: exit %d, not %s\n%s" % (what, rc, code, o))
    for w in [has] if isinstance(has, str) else has:
        if w not in o:
            bad("%s: lacks %r\n%s" % (what, w, o))
    for w in [lacks] if isinstance(lacks, str) else lacks:
        if w in o:
            bad("%s: has %r\n%s" % (what, w, o))
    return o


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def setup(name, drives=("Red",), n=12):
    b = os.path.join(WORK, name)
    for i in range(n):
        write(os.path.join(b, "Docs", "f%02d.txt" % i), "file %d of %s\n" % (i, name) * 20)
    db = os.path.join(b, "db", "c.brodalf")
    os.makedirs(os.path.dirname(db))
    expect(0, name + ": new", "new", db, os.path.join(b, "Docs"))
    expect(0, name + ": scan", "scan", db)
    for d in drives:
        os.makedirs(os.path.join(b, d))
        expect(0, name + ": drive", "drive", db, os.path.join(b, d), d)
    return b, db


def held(folder):
    """Everything in a folder: names, bytes and times."""
    r = {}
    for p in sorted(glob.glob(os.path.join(folder, "**", "*"), recursive=True) + glob.glob(os.path.join(folder, "**", ".*"), recursive=True)):
        if os.path.isfile(p):
            with open(p, "rb") as f:
                r[p] = (f.read(), os.stat(p).st_mtime_ns)
        else:
            r[p] = os.stat(p).st_mtime_ns
    return r


def copies(drive):
    return sorted(glob.glob(os.path.join(drive, "BRODALF", "*", "catalog-r*.brodalf")), key=os.path.getmtime)


def at_prompt(args, prompt, then):
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(WORK)
        os.execve(CLI, [CLI] + list(args), ENV)
    out, end = b"", time.time() + 60
    while time.time() < end and prompt.encode() not in out:
        if select.select([fd], [], [], 0.5)[0]:
            try:
                out += os.read(fd, 4096)
            except OSError:
                break
    if prompt.encode() in out:
        then()
    else:
        bad("%r: no prompt %r\n%s" % (args, prompt, out.decode(errors="replace")))
    os.kill(pid, signal.SIGINT)
    os.waitpid(pid, 0)
    os.close(fd)


LOOK = ("status", "need", "drives", "sets", "at-risk", "tree", "deleted", "roots", "pending", "stars", "places")

if tests("read"):
    b, db = setup("read")
    expect(0, "read: backup", "backup", db, "Red")
    # Not one file in the database's folder, or on the drive, is opened to be
    # written, made, or touched.
    ro = {"LD_PRELOAD": FAIL, "FAIL_OPEN": "*%s/:*%s/" % (os.path.dirname(db), os.path.join(b, "Red")), "FAIL_ERRNO": "EROFS"}
    was = held(b)
    for cmd in LOOK:
        rc, plain = run(cmd, db)
        o = expect(rc, "read: %s in a folder that cannot be written" % cmd, cmd, db, env=ro)
        if o != plain:
            bad("read: %s says something else there\n%s\n%s" % (cmd, plain, o))
    expect(0, "read: search", "search", db, "f03", has="f03.txt", env=ro)
    expect(0, "read: versions", "versions", db, "Docs", "f03.txt", env=ro)
    if held(b) != was:
        bad("read: a command that only looks changed %s" % [p for p in set(was) | set(held(b)) if was.get(p) != held(b).get(p)])
    ps = [subprocess.Popen([CLI, "status", db], env=ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for _ in range(8)]
    said = {(p.communicate()[0], p.returncode) for p in ps}
    if len(said) != 1 or list(said)[0][1] != 0:
        bad("read: eight at once: %r" % said)
    # One that changes it has it alone.
    at_prompt(["drive-lost", db, "Red", "lost"], "Type yes",
              lambda: (expect(4, "read: beside one that changes it", "status", db, has="in use"),
                       expect(4, "read: two that change it", "option", db, "check_days", "9", has="in use")))
    expect(0, "read: free again", "status", db)

if tests("cut"):
    b, db = setup("cut", n=4700)  # one full group of 4,096 copies, and more
    red = os.path.join(b, "Red")
    # Counted, not one named: which file is copied when is the folder's order.
    # As the first of the second group gets its name: a file that has its name
    # and is not recorded is found by the next look, which then writes that.
    kill = {"LD_PRELOAD": KILL, "KILL_AT_RENAME": ".txt", "KILL_AT_RENAME_SKIP": "4096"}
    rc, o = run("backup", db, "Red", **kill)
    if rc != -9:
        bad("cut: the backup was not killed (exit %d)\n%s" % (rc, o))
    # The others of the group were half there: whole ones are found too.
    for d, _, names in os.walk(red):
        for x in names:
            if x.endswith(".brodalf-tmp"):
                os.truncate(os.path.join(d, x), 1)
    if not os.path.exists(db + "-wal"):
        bad("cut: no log beside the file after a kill")
    was = held(os.path.dirname(db))
    kept = os.path.join(b, "kept")
    shutil.copytree(os.path.dirname(db), kept)
    # A look with the drive away takes the log in without touching it, and
    # tells the job. With the drive there it goes through what is on it,
    # once: that this was done is kept, and so the database is written.
    os.rename(red, red + "-away")
    expect(0, "cut: status, the drive away", "status", db, "Red", has="cut short")
    if held(os.path.dirname(db)) != was:
        bad("cut: status changed the database's folder after a kill")
    os.rename(red + "-away", red)
    expect(0, "cut: status", "status", db, "Red", has="cut short")
    if os.listdir(os.path.dirname(db)) != ["c.brodalf"]:
        bad("cut: status with the drive there did not keep that it was gone through")
    j = json.loads(run("status", db, "Red", "--json")[1].splitlines()[0])[0]
    if not 4096 <= j["files_current"] + j["files_held"] <= 4700:
        bad("cut: the group before the kill are not recorded: %r" % j)
    shutil.rmtree(os.path.dirname(db))
    shutil.move(kept, os.path.dirname(db))
    # The log gone, or that of another database there: said, and left alone.
    side = os.path.join(b, "aside-wal")
    os.rename(db + "-wal", side)
    was = held(os.path.dirname(db))
    expect(1, "cut: the log is gone", "status", db, has=["lacks its newest changes", "c.brodalf-wal"])
    expect(1, "cut: the log is gone, a change", "option", db, "check_days", "9", has="lacks its newest changes")
    b2, db2 = setup("cut2")
    run("backup", db2, "Red", LD_PRELOAD=KILL, KILL_AT_RENAME="/f05.txt")
    shutil.copyfile(db2 + "-wal", db + "-wal")
    was = held(db + "-wal"), open(db, "rb").read()
    expect(1, "cut: another database's log", "status", db, has="is another database's")
    expect(1, "cut: another database's log, a change", "option", db, "check_days", "9", has="is another database's")
    if open(db, "rb").read() != was[1]:
        bad("cut: a database refused was changed")
    shutil.move(side, db + "-wal")
    o = expect(0, "cut: the backup again", "backup", db, "Red", has="604 copied")
    if os.listdir(os.path.dirname(db)) != ["c.brodalf"]:
        bad("cut: after a command ended there is %s" % os.listdir(os.path.dirname(db)))
    expect(0, "cut: check", "check", db, "Red", has="4700 read back ok, 0 damaged, 0 missing")

if tests("other"):
    b, db = setup("other", drives=())
    with open(db, "rb") as f:
        body = f.read()
    # The number of the format in both headers, as a later version writes it;
    # and the packed format before the database was used in place.
    later = bytearray(body)
    for at in (0, 4096):
        later[at + 8:at + 12] = (99).to_bytes(4, "little")
    for name, data in (("later", bytes(later)), ("before", b"BRODALF\x1a" + (1).to_bytes(4, "little") + bytes(4) + os.urandom(5000))):
        p = os.path.join(b, name + ".brodalf")
        with open(p, "wb") as f:
            f.write(data)
        for cmd in (["status", p], ["option", p, "check_days", "9"], ["scan", p]):
            o = expect(1, "other: %s, %s" % (name, cmd[0]), *cmd, has="another version of BRODALF", lacks=["error report", "damaged"])
            if len([l for l in o.splitlines() if l.strip()]) > 2:
                bad("other: more than a sentence\n" + o)
        if open(p, "rb").read() != data or sorted(glob.glob(p + "*")) != [p]:
            bad("other: %s was changed, or something is beside it: %s" % (name, glob.glob(p + "*")))
    p = os.path.join(b, "notes.txt")
    write(p, "my notes\n" * 1000)
    expect(1, "other: not a database", "status", p, has="is not a BRODALF database", lacks="error report")

if tests("full"):
    b, db = setup("full", n=700)
    folder = os.path.dirname(db)
    # The disk of the database fills at every size: the backup stops or ends,
    # the drive keeps every copy it got, and once there is room the next one
    # takes them up.
    size = os.path.getsize(db)
    for more in (4096, 60000, 200000):
        env = {"LD_PRELOAD": FAIL, "FULL_DIR": folder, "FULL_BYTES": str(size + more)}
        rc, o = run("backup", db, "Red", **env)
        if rc == 0 or "is full" not in o or "error report" in o:
            bad("full: %d bytes left: exit %d\n%s" % (more, rc, o))
        expect(0, "full: opens after it", "status", db)
    expect(0, "full: once there is room", "backup", db, "Red")
    expect(0, "full: check", "check", db, "Red", has="700 read back ok, 0 damaged, 0 missing")
    # A small change that cannot be written is not said to be done.
    size = sum(os.path.getsize(p) for p in glob.glob(db + "*"))
    expect(1, "full: option", "option", db, "check_days", "44", lacks="offer a check", has="is full",
           env={"LD_PRELOAD": FAIL, "FULL_DIR": folder, "FULL_BYTES": str(size + 100)})
    expect(0, "full: it was not kept", "option", db, "check_days", lacks="44")

if tests("copies"):
    b, db = setup("copies", ("Red", "Blue"))
    red, blue = os.path.join(b, "Red"), os.path.join(b, "Blue")
    expect(0, "copies: backup", "backup", db, "Red", "Blue", "--parallel")
    a, z = copies(red), copies(blue)
    if os.path.basename(a[-1]) != os.path.basename(z[-1]) or open(a[-1], "rb").read() != open(z[-1], "rb").read():
        bad("copies: two drives got two copies: %s, %s" % (a[-1], z[-1]))
    for cmd in ("status", "need"):
        run(cmd, db)
    expect(0, "copies: nothing changed", "backup", db, "Red", "Blue", "--parallel")
    if copies(red) != a or copies(blue) != z:
        bad("copies: another copy though nothing changed: %s" % copies(red)[len(a):])
    expect(0, "copies: a change", "option", db, "check_days", "44")
    # A setting alone is nothing that another copy lacks: a file too.
    write(os.path.join(b, "Docs", "onred.txt"), "on Red\n")
    expect(0, "copies: backup again", "backup", db, "Red", "--scan")
    if len(copies(red)) != len(a) + 1:
        bad("copies: %d new copies after a change" % (len(copies(red)) - len(a)))
    # Recovered from the older copy on Blue: another line, under other names;
    # what only Red's later copy has is told.
    tag = copies(red)[-1].rsplit("-", 1)[1]
    os.rename(db, db + ".away")
    os.rename(red, red + "-off")
    expect(0, "copies: recover", "recover", blue, db)
    os.rename(red + "-off", red)
    expect(None, "copies: Red's is another line's", "drives", db, has=['"Red" has', "that was used apart from this one"])
    write(os.path.join(b, "Docs", "more.txt"), "more\n")
    expect(0, "copies: on to Blue", "backup", db, "Blue", "--scan")
    if copies(blue)[-1].rsplit("-", 1)[1] == tag:
        bad("copies: a recovered database keeps the letters of the one it came from")
    expect(None, "copies: Red's is another line's", "drives", db, has="that was used apart from this one")
    before = set(copies(red))
    expect(0, "copies: on to Red", "backup", db, "Red")
    if not before < set(copies(red)):
        bad("copies: a copy of the other line went")
    # Dates say nothing: the newest of the line made from the other is taken.
    for c in copies(red):
        os.utime(c, (1, 1))
    os.remove(db)
    o = expect(0, "copies: recover from Red", "recover", red, db, "--json")
    got = os.path.basename(json.loads(o.splitlines()[0])["from"])
    if got.rsplit("-", 1)[1] == tag:
        bad("copies: recovered %s, of the line left behind" % got)
    expect(0, "copies: it has the last file", "search", db, "more.txt", has="more.txt")

if tests("encrypt"):
    b, db = setup("encrypt")
    folder = os.path.dirname(db)
    expect(0, "encrypt: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": "first pass phrase"})
    plain = open(db, "rb").read()
    size = len(plain)
    # No room for the new file beside it: as it was.
    expect(1, "encrypt: no room", "encrypt-database", db, "on", has="is full",
           env=dict(P1, LD_PRELOAD=FAIL, FULL_DIR=folder, FULL_BYTES=str(size + size // 2)))
    if os.listdir(folder) != ["c.brodalf"]:
        bad("encrypt: no room: left %s" % os.listdir(folder))
    expect(0, "encrypt: still plain", "status", db)
    for when in ("before", "after"):
        rc, o = run("encrypt-database", db, "on", LD_PRELOAD=KILL, KILL_AT_RENAME="/c.brodalf", KILL_AT_RENAME_WHEN=when, **P1)
        if rc != -9:
            bad("encrypt: not killed %s the swap (exit %d)\n%s" % (when, rc, o))
        expect(0, "encrypt: killed %s the swap" % when, "status", db, env=P1)
        rc, _ = run("status", db)
        if (rc == 0) != (when == "before"):
            bad("encrypt: killed %s the swap: without the passphrase exit %d" % (when, rc))
    expect(0, "encrypt: on", "encrypt-database", db, "on", env=P1)
    write(os.path.join(b, "Docs", "geheimer-name.txt"), "x")
    rc, o = run("scan", db, LD_PRELOAD=KILL, KILL_AT_FLUSH="c.brodalf-wal", KILL_AT_FLUSH_SKIP="2", **P1)
    everything = b"".join(open(p, "rb").read() for p in glob.glob(db + "*"))
    if b"geheimer" in everything or b"f03.txt" in everything:
        bad("encrypt: a name is in plain text in %s" % glob.glob(db + "*"))
    # Every byte of a page is guarded.
    expect(0, "encrypt: scan", "scan", db, env=P1)
    whole = open(db, "rb").read()
    for at in range(8192 + 100, len(whole), max(1, len(whole) // 7)):
        with open(db, "wb") as f:
            f.write(whole[:at] + bytes([whole[at] ^ 1]) + whole[at + 1:])
        rc, o = run("export", db, os.path.join(b, "x%d.csv" % at), **P1)
        if rc == 0 and len(open(os.path.join(b, "x%d.csv" % at)).readlines()) != 14:
            bad("encrypt: a byte changed at %d, and export gave less with exit 0\n%s" % (at, o))
    with open(db, "wb") as f:
        f.write(whole)
    # A new passphrase, killed at each flush: opens with one of the two, never both.
    for skip in range(12):
        with open(db, "wb") as f:
            f.write(whole)
        for p in glob.glob(db + "-*"):
            os.remove(p)
        rc, o = run("passphrase", db, LD_PRELOAD=KILL, KILL_AT_FLUSH="/c.brodalf", KILL_AT_FLUSH_SKIP=str(skip),
                    BRODALF_NEW_PASSPHRASE="second pass phrase", **P1)
        with1, with2 = run("status", db, **P1)[0] == 0, run("status", db, **P2)[0] == 0
        if with1 == with2:
            bad("encrypt: a new passphrase cut at flush %d: opens with %s" % (skip, "both" if with1 else "neither"))
        if rc == 0:
            if not with2:
                bad("encrypt: the new passphrase does not open it")
            break
    expect(0, "encrypt: off", "encrypt-database", db, "off", env=P2)
    expect(0, "encrypt: plain again", "search", db, "geheimer", has="geheimer-name.txt")

if failures:
    print("%d failure(s)" % failures)
    sys.exit(1)
print("all passed")
