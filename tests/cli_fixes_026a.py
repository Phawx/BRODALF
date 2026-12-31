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

# ---- 9: what a line leaves out stays left out when it is renamed ------------------------------------
if want("9"):
    for case, root_list, rule, first in (("own path", True, "/Secret/", True), ("list for every root", False, "/Secret/", True),
                                         ("name rule", True, "Secret/", True), ("before the first scan", True, "/Secret/", False),
                                         ("name rule for every root", False, "Secret/", False), ("one file", True, "/my.sec", True),
                                         ("identical files", True, "/Secret/", True)):
        t = "9: %s" % case
        b, db, rs = setup("c9" + re.sub(r"\W", "", case), drives=("One",), copies=1)
        r = rs["R"]
        if case == "one file":
            write(os.path.join(r, "my.sec"), "private diary")
        for n in ("a.txt", "b.txt"):
            write(os.path.join(r, "Secret", n), "the same" if case == "identical files" else "private " + n)
        if first:
            expect(0, t + ": first scan", "scan", db)
        expect(0, t + ": skip", "skip", db, *(["--root", "R"] if root_list else []), "--add", rule)
        expect(0, t + ": back up", "backup", db, "One", "--scan")
        for step, name in enumerate(("Diary", "Other", "sub/Third")):
            if case == "one file":
                was, now = os.path.join(r, "my.sec" if step == 0 else prev), name.replace("/", "_") + ".txt"
            else:
                was, now = os.path.join(r, "Secret" if step == 0 else prev), name
            os.makedirs(os.path.dirname(os.path.join(r, now)), exist_ok=True)
            os.rename(was, os.path.join(r, now))
            prev = now
            o, e = expect((0, 2), t + ": back up after a rename to " + now, "backup", db, "One", "--scan", any_="left out still")
        got = []
        for d, _, fs in os.walk(os.path.join(b, "One")):
            for f in fs:
                p = os.path.join(d, f)
                if f.endswith((".txt", ".sec")) and open(p, "rb").read(8) in (b"private ", b"the same"):
                    got.append(os.path.relpath(p, b))
        want_n = 2 if case == "one file" else 0  # the folder is not left out there
        if len(got) != want_n:
            bad("%s: on the drive: %r" % (t, got))
        expect(0, t + ": the new line is in the root's list", "skip", db, "--root", "R", out=prev)
        # Taken off again, it is backed up like any file.
        keep = [l for l in run("skip", db, "--root", "R")[1].split("\n") if l.strip().startswith(("/", '"/')) and prev in l]
        lst = os.path.join(b, "list.txt")
        write(lst, "")
        expect(0, t + ": the line taken off", "skip", db, "--root", "R", "--set", lst)
        expect((0, 2), t + ": then it is backed up", "backup", db, "One", "--scan", no_any="left out still")
        o, _ = run("search", db, os.path.basename(prev))[1:]
        if prev not in o:
            bad("%s: not backed up once the line was taken off\n%s" % (t, o))
    # A finished download is not one of these: BRODALF's own lines are for temporary files.
    b, db, rs = setup("c9dl", drives=("One",), copies=1)
    f = os.path.join(rs["R"], "film.mp4.part")
    write(f, "a film")
    expect(0, "9: scan during a download", "scan", db)
    os.rename(f, f[:-5])
    expect(0, "9: the finished file is backed up", "backup", db, "One", "--scan", out="copied", no_any="left out still")
    expect(0, "9: the finished file is known", "search", db, "film.mp4", out="film.mp4")

# ---- 38: identical and empty files of a folder moved up or down with root-move ----------------------
if want("38"):
    b, db, rs = setup("c38", roots=("Q",), drives=("One",), copies=1)
    q = rs["Q"]
    docs = os.path.join(q, "Docs")
    os.makedirs(docs)
    d2 = os.path.join(b, "db2.brodalf")
    disk(docs, "c38pc")
    for i in range(20):
        write(os.path.join(docs, "u%02d.txt" % i), "unique %d" % i)
        write(os.path.join(docs, "same%02d.txt" % i), "the same contents")
        write(os.path.join(docs, "empty%02d.txt" % i), "")
    for i in range(3):
        os.unlink(os.path.join(q, "Q%03d.txt" % i))
    f = os.path.join(b, "Two")
    os.makedirs(f)
    disk(f, "c38Two")
    expect(0, "38: new", "new", d2, docs)
    expect(0, "38: goal", "target", d2, "1")
    expect(0, "38: drive", "drive", d2, f, "Two")
    expect(0, "38: back up", "backup", d2, "Two", "--scan")
    expect(0, "38: root-move up", "root-move", d2, "Docs", q)
    expect(0, "38: scan after moving up", "scan", d2, out="60 moved or renamed, 0 deleted", no_out="WARNING")
    expect(0, "38: nothing to copy", "backup", d2, "Two", out="nothing new")
    name = [r["name"] for r in json.loads(run("roots", d2, "--json")[1])][0]
    expect(0, "38: root-move down", "root-move", d2, name, docs)
    expect(0, "38: scan after moving down", "scan", d2, out="60 moved or renamed, 0 deleted", no_out="WARNING")

# ---- 58: a folder with the name of a deleted file is listed with what is in it ----------------------
if want("58"):
    b, db, rs = setup("c58", drives=("One",), copies=1)
    r = rs["R"]
    expect(0, "58: back up", "backup", db, "One", "--scan")
    os.unlink(os.path.join(r, "R000.txt"))
    write(os.path.join(r, "R000.txt", "deep", "inner.txt"), "in the folder")
    expect(0, "58: back up again", "backup", db, "One", "--scan")
    expect(0, "58: tree", "tree", db, out=["R000.txt/", "inner.txt", "[deleted from source]"])
    j = js("58: tree --json", 0, "tree", db)

    def live(n):
        kids = n.get("children", n.get("contents", []))
        return sum(live(k) for k in kids) + (0 if n.get("folder", True) or n.get("state") == "deleted" else 1)
    text = json.dumps(j)
    if text.count("inner.txt") != 1 or text.count('"R000.txt"') != 2:
        bad("58: tree --json: %s" % text)

# ---- 19, 60, 61, 62: what is said of a file that is deleted, damaged or not readable ----------------
if want("19") or want("60"):
    b, db, rs = setup("c19", drives=("One", "Two"), copies=1)
    r = rs["R"]
    fill(r, 12, prefix="stay")
    expect(0, "19: back up", "backup", db, "One", "--scan")
    write(os.path.join(r, "R000.txt"), "a week of work, never backed up")
    write(os.path.join(r, "two.txt"), "only on Two")
    expect(0, "19: scan", "scan", db)
    os.unlink(os.path.join(r, "R000.txt"))
    expect(0, "19: scan after deleting", "scan", db, out="only an older version of it is on a drive", no_out="it has a copy on a drive")
    expect(0, "19: a file on Two alone", "backup", db, "Two")
    expect(0, "19: Two is lost", "drive-lost", db, "Two", "lost", "--yes")
    os.unlink(os.path.join(r, "two.txt"))
    os.unlink(os.path.join(r, "R001.txt"))
    j = None
    o, _ = expect(0, "19: scan again", "scan", db, out="1 of them is only on a drive marked lost or broken", no_out="has a copy on a drive")
    os.unlink(os.path.join(r, "R002.txt"))
    write(os.path.join(r, "new.txt"), "never backed up")
    expect(0, "19: a file with its copy", "scan", db, out="it has a copy on a drive")
    write(os.path.join(r, "bad.txt"), "its copy goes bad")
    expect(0, "60: back up", "backup", db, "One", "--scan")
    copy = [os.path.join(d, "bad.txt") for d, _, fs in os.walk(os.path.join(b, "One")) if "bad.txt" in fs][0]
    os.chmod(copy, 0o644)
    st = os.stat(copy)
    write(copy, "ITS copy goes bad")
    os.utime(copy, ns=(st.st_atime_ns, st.st_mtime_ns))
    expect(2, "60: check", "check", db, "One")
    expect(0, "68: drives counts good copies alone", "drives", db, out="and 1 copy found damaged when last read")
    os.unlink(os.path.join(r, "bad.txt"))
    # The scan reads no drive: that it is gone is said once One was looked through for it.
    expect(0, "60: scan", "scan", db, out=["no good copy of it is known so far", '"One" not looked through for it yet'], no_out="never backed up")
    o, _ = expect(0, "60: deleted", "deleted", db)
    line = [l for l in o.split("\n") if "R/bad.txt" in l]
    if not line or "never backed up" in line[0] or "no good copy left" not in line[0]:
        bad("60: deleted says: %r" % line)

if want("61") or want("62"):
    b, db, rs = setup("c61", drives=("One",), copies=1)
    r = rs["R"]
    NC = {"BRODALF_TEST_NO_CTIME": "still"}
    old = lambda n: os.utime(os.path.join(r, n), (1700000000, 1700000000)) # not just written, or a scan reads it again
    for n in os.listdir(r):
        old(n)
    expect(0, "61: back up", "backup", db, "One", "--scan", env=NC)
    write(os.path.join(r, "none.txt"), "on no drive")
    old("none.txt")
    expect(0, "61: scan", "scan", db, env=NC)
    for n in ("none.txt", "R000.txt"):
        f = os.path.join(r, n)
        st, t = os.stat(f), open(f).read()
        with open(f, "r+") as h:
            h.write(t.swapcase())
        os.utime(f, ns=(st.st_atime_ns, st.st_mtime_ns))
    o, _ = expect(2, "61: bit-rot scan", "scan", db, "--bitrot", env=NC, out=["--path R000.txt", "no drive has a good copy of this one: keep it"],
                  no_out="--path none.txt")
    b, db, rs = setup("c62", drives=("One",), copies=1)
    expect(0, "62: back up", "backup", db, "One", "--scan")
    expect(2, "62: a file that cannot be read", "scan", db, "--bitrot", env=UN("R001.txt"),
           out=["no damaged files found in what could be read; 1 file or folder could not be read", "--path R001.txt"])
    expect(0, "62: all read", "scan", db, "--bitrot", out="no damaged files found\n")

# ---- 68: deleted-ack counts what it marks -----------------------------------------------------------
if want("68"):
    b, db, rs = setup("c68", drives=("One",), copies=1)
    expect(0, "68: scan", "scan", db)
    j = js("68: nothing deleted", 0, "deleted-ack", db, "--all")
    if j != {"marked": 0}:
        bad("68: with none deleted: %r" % j)
    expect(0, "68: nothing deleted, said", "deleted-ack", db, "--all", out="no deleted files; nothing to do")
    write(os.path.join(rs["R"], "keep.txt"), "so the folder is not emptied")
    expect(0, "68: scan the one that stays", "scan", db)
    for i in range(2):
        os.unlink(os.path.join(rs["R"], "R%03d.txt" % i))
    expect(0, "68: scan after deleting", "scan", db)
    j = js("68: two deleted", 0, "deleted-ack", db, "--all")
    if j != {"marked": 2}:
        bad("68: with two deleted: %r" % j)

# ---- 37, 49, 50, 55, 57: need and at-risk ------------------------------------------------------------
MB = 1 << 20
if want("37") or want("o32"):
    b, db, rs = setup("c37", drives=("One",), copies=1)
    r = rs["R"]
    big = os.path.join(r, "disk.img")
    with open(big, "wb") as f:
        f.write(b"head")
        f.truncate(3 << 30)
    expect(0, "37: scan", "scan", db)
    if os.stat(big).st_blocks * 512 < 1 << 30:
        SPACE[os.path.join(b, "One")] = 900 * MB
        expect(2, "o32: need says why it fits", "need", db, out=["room for all of it", "is empty space in files with holes"],
               no_out="no drive of yours has the room for")
        expect(2, "o32: at-risk says why it fits", "at-risk", db, out="is empty space in files with holes")
        j = js("37: need --json", 2, "need", db)
        if j and j["files_no_room"]:
            bad("37: need --json: files_no_room %d" % j["files_no_room"])
        SPACE.clear()
    os.unlink(big)

if want("49"):
    b, db, rs = setup("c49", drives=("Red", "Blue"))
    r = rs["R"]
    fill(r, 300, prefix="x")
    expect(0, "49: Red gets all", "backup", db, "Red", "--scan")
    hide = os.path.join(b, "hidden")
    os.makedirs(hide)
    d2 = [os.path.join(r, "x%03d.txt" % i) for i in range(100)]
    expect(0, "49: rules for the first Blue backup", "skip", db, "--root", "R", *sum((["--add", "/x%s*.txt" % p] for p in ("1", "2")), []))
    expect(0, "49: Blue gets 100 of them", "backup", db, "Blue", "--scan", "--accept-changes")
    empty = os.path.join(b, "empty.txt")
    write(empty, "")
    expect(0, "49: rules off", "skip", db, "--root", "R", "--set", empty)
    expect(0, "49: scan", "scan", db)
    for p in d2[:60]: # over 50 files and a quarter of Blue's, not of Red's
        write(p, "changed on purpose, longer than before")
    expect((0, 2), "49: scan the change, large on Blue alone", "scan", db)
    o, _ = expect(2, "49: need", "need", db)
    m = re.search(r"brodalf-cli backup \S+ (.*Blue.*)", o)
    if m:
        cmd = shlex.split(m.group(1))
        rc, _, e = run("backup", db, *cmd)
        if rc not in (0, 2):
            bad("49: need's command, as printed, exits %d\n%s\n%s" % (rc, o, e))
    else:
        bad("49: need does not suggest Blue\n%s" % o)

if want("50"):
    b, db, rs = setup("c50", drives=("One", "Two"))
    with open(os.path.join(rs["R"], "big.bin"), "wb") as f:
        f.write(os.urandom(MB) * 24)
    for d in ("One", "Two"):
        SPACE[os.path.join(b, d)] = 520 * MB
    expect(0, "50: scan", "scan", db)
    expect((0, 2), "50: back up what fits", "backup", db, "One", "Two")
    for cmd in ("need", "at-risk"):
        expect(2, "50: %s says it is room that is missing" % cmd, cmd, db, out="none of your drives has the room for 1 file (24 MB)",
               no_out="why a drive does not count")
    SPACE.clear()

if want("55") or want("57"):
    b, db, rs = setup("c55")
    expect(0, "57: back up", "backup", db, "One", "Two", "--scan")
    j = js("57: need --json at the goal", 0, "need", db)
    if j and (j["drives_that_count"] != 2 or j["drives_more_needed"] != 0):
        bad("57: need --json: %r" % j)
    expect(0, "55: leave one out", "skip", db, "--root", "R", "--add", "/R000.txt")
    expect(0, "55: scan", "scan", db)
    expect(0, "55: at-risk", "at-risk", db, out="1 file left out by a skip rule is kept on drives")

# ---- 42, o34, o38, o46 -------------------------------------------------------------------------------
if want("42"):
    b, db, rs = setup("c42", roots=("R",), drives=())
    up = os.path.join(b, "up")
    os.makedirs(os.path.join(up, "in"))
    fill(os.path.join(up, "in"), 1)
    d = os.path.join(up, "Drv")
    os.makedirs(d)
    disk(d, "c42d")
    expect(0, "42: a root inside", "add", db, os.path.join(up, "in"))
    expect(0, "42: a drive inside", "drive", db, d, "Drv")
    expect(1, "42: no --take-in for a folder that holds a drive", "add", db, up, err="holds the backup drive", no_err="--take-in")

if want("o34"):
    b, db, rs = setup("o34", drives=())
    for a in ('""', '"/"', " / ", '" "'):
        rc, o, e = run("skip", db, "--add", a)
        if a == '" "':
            continue  # a name that is a space can be there
        if rc != 1 or "leave nothing out" not in e:
            bad("o34: --add %r: exit %d\n%s%s" % (a, rc, o, e))

if want("o38"):
    b, db, rs = setup("o38", drives=("Plugged", "Away1", "Away2"), copies=1)
    for i in range(10):
        with open(os.path.join(rs["R"], "m%d.bin" % i), "wb") as f:
            f.write(os.urandom(1024) * 1024 * 5)
    expect(0, "o38: scan", "scan", db)
    for d in ("Away1", "Away2"):
        SPACE[os.path.join(b, d)] = 900 * MB
    SPACE[os.path.join(b, "Plugged")] = 540 * MB
    expect(0, "o38: their room is read", "drives", db)
    for d in ("Away1", "Away2"):
        os.rename(os.path.join(b, d), os.path.join(b, d) + ".unplugged")
    o, _ = expect(2, "o38: at-risk", "at-risk", db)
    first = o.split("back up to these next:\n")[-1].split("\n")[0]
    if "Away" not in first or "room for all of it" not in first:
        bad("o38: at-risk names first: %r\n%s" % (first, o))
    expect(2, "o38: need names the same", "need", db, out=first.strip())
    SPACE.clear()

if want("o46"):
    b, db, rs = setup("o46", drives=("One",), copies=1)
    r = rs["R"]
    odd = "new\nline\tand\x1b[31m.txt"
    write(os.path.join(r, odd), "odd")
    write(os.path.join(r, "caf\u00e9.txt"), "one form")
    write(os.path.join(r, "cafe\u0301.txt"), "the other form")
    shown = "new\\nline\\tand\\x1b[31m.txt"
    expect(0, "o46: scan", "scan", db)
    for cmd in ("at-risk", "pending", "largest"):
        o, _ = expect(None, "o46: %s" % cmd, cmd, db, out=["R/" + shown, "[looks like another name here"], no_out=["\x1b", "new\nline"])
    expect(0, "o46: back up", "backup", db, "One")
    expect(0, "o46: versions takes the name as printed", "versions", db, "R", shown, no_out=["\x1b", "new\nline"])
    out = os.path.join(b, "out")
    os.makedirs(out)
    expect(0, "o46: --path takes it too", "restore", db, out, "--path", "R/" + shown)
    if not any(odd in fs for _, _, fs in os.walk(out)):
        bad("o46: not restored: %r" % list(os.walk(out)))
    write(os.path.join(r, odd), "odd, changed")
    expect(0, "o46: scan the change", "scan", db)
    expect(0, "o46: changed", "changed", db, out=shown, no_out=["\x1b", "new\nline"])
    os.unlink(os.path.join(r, odd))
    expect(0, "o46: scan the deletion", "scan", db, no_any=["\x1b", "new\nline"])
    expect(0, "o46: deleted", "deleted", db, out=shown, no_out=["\x1b", "new\nline"])

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
