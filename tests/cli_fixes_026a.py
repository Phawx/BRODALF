#!/usr/bin/env python3
"""Helper a of the 0.26.0 critique fixes: what the scans could not read,
backup folders that are away, left-out files that are renamed, and the
views that must say the same of them. Each block is named by the critique's
finding number (o32, o34, o38, o46: what was left of those of 0.25.0).

Run as  cli_fixes_026a.py <brodalf-cli-hw> <empty work folder> [N ...]
(POSIX only). With numbers, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c.
"""
import json
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(sys.argv[3:])
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u in ONLY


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


def js(what, code, *args, **kw):
    o, _ = expect(code, what, *args, "--json", **kw)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: no JSON\n%s" % (what, o))
        return None


def setup(tag, roots=("R",), drives=("One", "Two"), copies=None):
    """A database over the folders roots (three files each) with drives,
    each a disk of its own; returns (base, db, {root: folder})."""
    b = os.path.join(WORK, tag)
    os.makedirs(b)
    db = os.path.join(b, "c.brodalf")
    rs = {}
    for r in roots:
        rs[r] = os.path.join(b, r)
        os.makedirs(rs[r])
        disk(rs[r], tag + "pc")
        fill(rs[r], 3, prefix=r)
    expect(0, "%s: new" % tag, "new", db, *rs.values())
    if copies:
        expect(0, "%s: goal" % tag, "target", db, str(copies))
    for d in drives:
        f = os.path.join(b, d)
        os.makedirs(f)
        disk(f, tag + d)
        expect(0, "%s: set up %s" % (tag, d), "drive", db, f, d)
    return b, db, rs


def grown(path):
    """New contents, of another size, in the file at path."""
    with open(path, "a") as f:
        f.write(" and a good deal more")


UN = lambda ext: {"BRODALF_TEST_UNREADABLE": ext}

# ---- 1: a changed file the scan could not read is not backed up, until a scan reads it ----
if want("1"):
    b, db, rs = setup("c1")
    expect(0, "1: back up", "backup", db, "One", "Two", "--scan")
    expect(0, "1: need before", "need", db)
    grown(os.path.join(rs["R"], "R001.txt"))
    expect(2, "1: scan cannot read it", "scan", db, env=UN("R001.txt"))
    for cmd, code in (("need", 2), ("at-risk", 2), ("pending", 2), ("sets", 0), ("status", 0), ("changed", 0),
                      ("preview", None), ("backup", 2)):
        args = [cmd, db] + (["One"] if cmd in ("preview", "backup") else [])
        o, e = expect(code, "1: %s says it" % cmd, *args, out=["R/R001.txt", "the scan could not read it"],
                      no_out=["every file your drives hold is as it is now", "holds every file", "set up another drive", "up to date as of"])
        expect(code, "1: %s says it again, in a new process" % cmd, *args, out="R/R001.txt")
    expect(0, "1: sets below 100%", "sets", db, no_out="100%")
    expect(0, "1: status of a drive: not up to date", "status", db, "One", out=["up to date:    2 files", "changed since: 1 file"])
    expect(None, "1: tree: an older version", "tree", db, out="R001.txt  [older version available]")
    expect(2, "1: backup --scan does not say it holds every file", "backup", db, "One", "--scan", env=UN("R001.txt"),
           no_out="holds every file", out="could not read")
    j = js("1: need --json", 2, "need", db)
    if j and (j["files_at_risk"] != 1 or j.get("files_could_not_read") != 1 or "plug_in" in j):
        bad("1: need --json: %r" % j)
    j = js("1: at-risk --json", 2, "at-risk", db)
    if j and (len(j["files"]) != 1 or j["files"][0].get("unread") != "could_not_read" or not j["files"][0]["changed_since_backup"]
              or j["drives_that_help"]):
        bad("1: at-risk --json: %r" % j)
    j = js("1: pending --json", 2, "pending", db)
    if j and j["files_unread"] != 1:
        bad("1: pending --json: %r" % j)
    j = js("1: sets --json", 0, "sets", db)
    if j and (j[0]["files_done"] != 2 or j[0].get("files_could_not_read") != 1):
        bad("1: sets --json: %r" % j)
    j = js("1: changed --json", 0, "changed", db)
    if not j or j[0]["path"] != "R001.txt" or j[0].get("unread") != "could_not_read":
        bad("1: changed --json: %r" % j)
    out = os.path.join(b, "list.csv")
    expect(0, "1: export", "export", db, out)
    row = [l for l in open(out, encoding="utf-8-sig") if "R001.txt" in l][0]
    if "as it was before it changed" not in row:
        bad("1: export calls the old copies the file as it is now: %s" % row)
    expect(0, "1: a scan that reads it", "scan", db)
    expect(2, "1: now it only waits for a backup", "need", db, out="back up to it next", no_out="could not read")
    expect(0, "1: back up again", "backup", db, "One", "Two")
    expect(0, "1: need after", "need", db, out="0 of 3 files")
    expect(0, "1: sets after", "sets", db, out="100%")
    # Changed back to what it was: as the database has it, nothing to read.
    f = os.path.join(rs["R"], "R002.txt")
    st, old = os.stat(f), open(f).read()
    grown(f)
    expect(2, "1: R002 not read", "scan", db, env=UN("R002.txt"))
    expect(2, "1: R002 short", "need", db)
    write(f, old)
    os.utime(f, ns=(st.st_atime_ns, st.st_mtime_ns))
    expect(0, "1: R002 as it was", "scan", db)
    expect(0, "1: need forgets it", "need", db, no_out="could not read")
    # A new file never read, and one changed: each said as what it is.
    write(os.path.join(rs["R"], "new.mail"), "never read")
    grown(os.path.join(rs["R"], "R000.txt"))
    env = {"BRODALF_TEST_UNREADABLE": ".mail"}
    expect(2, "1: scan with a new file it cannot read", "scan", db, env=env)
    expect(2, "1: need names the new one", "need", db,
           out=["1 file is never backed up: the scan could not read it", "R/new.mail", "back up to it next"])

if want("1") and hasattr(os, "setuid"):
    # A folder that cannot be listed: root reads everything, so as nobody.
    b, db, rs = setup("c1f")
    os.makedirs(os.path.join(rs["R"], "in"))
    fill(os.path.join(rs["R"], "in"), 2, prefix="in")
    expect(0, "1: folder: back up", "backup", db, "One", "Two", "--scan")
    write(os.path.join(rs["R"], "in", "new.txt"), "new in the folder")
    subprocess.check_call(["chmod", "-R", "a+rwX", WORK])
    os.chmod(os.path.join(rs["R"], "in"), 0)
    up = WORK
    reach = True
    while up != "/":
        up = os.path.dirname(up)
        reach = reach and bool(os.stat(up).st_mode & 1)
    if os.getuid() != 0:
        user = {}
    elif reach:
        user = {"user": 65534, "group": 65534, "extra_groups": []}
    else:
        user = None
    if user is not None:
        real = subprocess.run
        subprocess.run = lambda *a, **k: real(*a, **dict(k, **user))
        try:
            expect(2, "1: scan cannot list a folder", "scan", db)
            for cmd, code in (("need", 2), ("at-risk", 2), ("pending", 2), ("sets", 0), ("status", 0), ("changed", 0), ("backup", 2)):
                expect(code, "1: %s names the folder" % cmd, cmd, db, *(["One"] if cmd == "backup" else []),
                       out=["1 folder could not be looked into", "R/in"],
                       no_out=["every file your drives hold is as it is now", "holds every file"])
            os.chmod(os.path.join(rs["R"], "in"), 0o777)
            expect(0, "1: scan can list it", "scan", db)
            expect(2, "1: need forgets the folder", "need", db, no_out="could not be looked into")
        finally:
            subprocess.run = real
            os.chmod(os.path.join(rs["R"], "in"), 0o777)

# ---- 7, 26: a backup folder that is gone, said by every view; no drive helps its files -------------
if want("7") or want("26"):
    b, db, rs = setup("c7", roots=("Docs", "Pics"))
    expect(0, "7: back up", "backup", db, "One", "Two", "--scan")
    os.rename(rs["Pics"], rs["Pics"] + "2")
    write(os.path.join(rs["Pics"] + "2", "new.txt"), "new")
    expect(2, "7: scan", "scan", db)
    for cmd, code in (("need", 2), ("at-risk", 2), ("pending", 2), ("sets", 0), ("changed", 0)):
        expect(code, "7: %s names it" % cmd, cmd, db, out=["Pics", "cannot be found", "root-move"],
               no_out="every file your drives hold is as it is now")
    j = js("7: need --json", 2, "need", db)
    if j and j.get("roots_not_found") != 1:
        bad("7: need --json: %r" % j)
    expect(0, "7: at-risk of the other folder alone", "at-risk", db, "--root", "Docs", no_out="Pics")
    os.rename(rs["Pics"] + "2", rs["Pics"])
    expect(0, "7: found again", "backup", db, "One", "Two", "--scan")
    expect(0, "26: goal", "target", db, "3")
    f = os.path.join(b, "Three")
    os.makedirs(f)
    disk(f, "c7Three")
    expect(0, "26: a third drive", "drive", db, f, "Three")
    os.rename(rs["Docs"], rs["Docs"] + "2")
    expect(2, "26: Pics alone to Three", "backup", db, "Three", "--scan")
    expect(2, "26: only files of the missing folder are short", "at-risk", db,
           out=["3 of 7 files are short", "in Docs wait for it: its folder cannot be found"],
           no_out=["set up another drive", "back up to these next"])
    expect(2, "26: need ends with 2 too", "need", db, out="no drive can take them until then", no_out="set up another drive")
    os.rename(rs["Docs"] + "2", rs["Docs"])

# ---- 8: a backup folder never scanned, named by every view ----------------------------------------
if want("8"):
    b, db, rs = setup("c8")
    expect(0, "8: back up", "backup", db, "One", "Two", "--scan")
    n = os.path.join(b, "New")
    os.makedirs(n)
    disk(n, "c8pc")
    fill(n, 2, prefix="n")
    expect(0, "8: add", "add", db, n)
    for cmd, code in (("need", 2), ("pending", 2), ("sets", 0), ("status", 0), ("changed", 0), ("preview", None), ("backup", 2)):
        expect(code, "8: %s names it" % cmd, cmd, db, *(["One"] if cmd in ("backup", "preview") else []),
               out=["1 backup root has not finished a scan yet", "(New)"],
               no_any=["nothing to back up: scan first", "have not been scanned yet", "is as it is now"])
    j = js("8: pending --json", 2, "pending", db)
    if j and j.get("roots_not_scanned") != 1:
        bad("8: pending --json: %r" % j)
    expect(2, "8: at-risk of the folder scanned before", "at-risk", db)
    expect(0, "8: scan it", "scan", db)
    expect(0, "8: back it up", "backup", db, "One", "Two", no_out="not finished a scan")

# ---- 25: files a stopped scan did not come to are not called unreadable -----------------------------
if want("25"):
    b, db, rs = setup("c25", roots=("Vid",))
    for i in range(48):
        p = os.path.join(rs["Vid"], "v%02d.bin" % i)
        with open(p, "wb") as f:
            f.write(b"%d" % i)
            f.truncate(256 << 20)
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    p = subprocess.Popen([CLI, "scan", db], cwd=WORK, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    time.sleep(0.7)
    p.send_signal(signal.SIGINT)
    p.communicate(timeout=60)
    j = js("25: need --json", 2, "need", db)
    left = j.get("files_not_read_yet", 0) if j else 0
    if p.returncode == 3 and not left:
        bad("25: need --json does not count the files not read yet: %r" % j)
    if p.returncode == 3 and left:
        for step in range(2):
            expect(2, "25: need", "need", db, out=["not read yet", "until a scan is"],
                   no_out=["could not read", "set up another drive", "bigger drive"])
            expect(2, "25: at-risk", "at-risk", db, out="not read yet", no_out=["could not read", "set up another drive"])
            expect(2, "25: pending", "pending", db, out="not read yet", no_out="could not read")
            if step == 0:
                expect(2, "25: backup", "backup", db, "One", "Two", out="not read yet", no_any=["could not read", "no permission"])
        o, _ = expect(0, "25: sets", "sets", db)
        m = re.search(r"\] +(\d+)%", o)
        if not m or int(m.group(1)) >= 95:
            bad("25: sets is nearly full with %d of 51 files not read: %s" % (left, o))
        expect(0, "25: scan to the end", "scan", db)
        expect(2, "25: nothing left unread", "need", db, no_out="not read yet")
    else:
        print("25: the scan was over before it was stopped; not checked")
    shutil.rmtree(b, ignore_errors=True)

# ---- 27: at-risk --root counts that folder's files alone --------------------------------------------
if want("27"):
    b, db, rs = setup("c27", roots=("Docs", "Pics"), drives=("Red", "Blue"))
    fill(rs["Pics"], 9, prefix="more")
    expect(0, "27: scan", "scan", db)
    hid = rs["Docs"] + ".away"
    os.rename(rs["Docs"], hid)
    expect(2, "27: Pics to Blue", "backup", db, "Blue")
    os.rename(hid, rs["Docs"])
    os.rename(rs["Pics"], rs["Pics"] + ".away")
    expect(2, "27: Docs to Red", "backup", db, "Red")
    os.rename(rs["Pics"] + ".away", rs["Pics"])
    expect(0, "27: scan again", "scan", db)
    o, _ = expect(2, "27: at-risk --root Docs", "at-risk", db, "--root", "Docs", out="Blue: would help 3 files", no_out="Red: would help")
    j = js("27: at-risk --root Docs --json", 2, "at-risk", db, "--root", "Docs")
    if j and [d["drive"] for d in j["drives_that_help"]] != ["Blue"]:
        bad("27: drives_that_help: %r" % j["drives_that_help"])
    expect(0, "27: to Blue", "backup", db, "Blue")
    j = js("27: a folder with nothing short", 0, "at-risk", db, "--root", "Docs")
    if j and j["drives_that_help"]:
        bad("27: drives that help a folder with nothing short: %r" % j["drives_that_help"])

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
