#!/usr/bin/env python3
"""Critique of 0.25.0, helper l3: wording, skip lists and small things, the
command line's side. Each block is named by the critique's number.

27  the rule that leaves a file out is shown by the command `deleted` names
    (a root's own list: skip --root), old-versions gives a command to paste,
    and skip --reset says what taking lines away does.
31  plurals and wording: "1 copy", "no copy yet" for a goal of 1, "back up
    to it next" for a drive plugged in, a drive left out of a run with
    others is not "nothing was done" (and named twice is told once), no
    "given 0 things", "1 half-written file", "the one file", places with no
    limit name no limit.
33  adding a folder that holds a backup root leads with --take-in, never
    with "Stop backing up X first", which does not help.
34  skip --add a --add b keeps both, and a line that leaves nothing out is
    refused.
39  a root whose folder holds none of its files is not said to hold "other
    files"; files a skip rule leaves out are not called deleted (status,
    at-risk, drive-lost); drive-location "" clears; need gives its advice
    once; drive-test does not suggest a test that would be refused.
42  restore-plan says how many come back only as an older version.
46  tree and search print a name with a newline on one line, and mark names
    that differ only in how their letters are composed.
49  a link in a restore's way is called a link.
60  a cut just after the newest-copies list took its name: the list is there,
    and is not said to be missing.
61  backup --plugged --scan with a root held back shows the full copies as
    the run before did.

Run as  cli_fixes_025l3.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [--kill=<libkill_at_rename.so>]
[27 31 ...]  (POSIX only; 60 needs --kill).
"""
import glob
import json
import os
import shutil
import subprocess
import sys
import unicodedata

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
KILL = ([os.path.abspath(a.split("=", 1)[1]) for a in sys.argv[4:] if a.startswith("--kill=")] or [None])[0]
ONLY = [a.upper() for a in sys.argv[4:] if not a.startswith("--")]  # run only these blocks, for working on one
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW",
          "BRODALF_TEST_SYSFS", "BRODALF_TEST_SYSDEV"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}  # folder -> (model, serial, bytes, volume serial, disk now)


def want(block):
    return not ONLY or block in ONLY


def run(*args, env=None, hw=False):
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % (k, "|".join(str(x) for x in v)) for k, v in HW.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW if hw else CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, hw=False, out=None, err=None, any_=None, no_out=None, no_err=None, no_any=None):
    rc, o, e = run(*args, env=env, hw=hw)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for w_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([w_] if isinstance(w_, str) else (w_ or [])):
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


def setup(name, files, top="R", drive_name="Red", hw=False):
    """A database with one root `top` holding files (path -> text), scanned, and a drive
    (on a disk of its own when hw)."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, top)
    os.makedirs(src, exist_ok=True)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    if hw:
        HW[drive] = ("", "", 8000000000, "DD%02d-0001" % len(HW), "blk:7:%d" % (16 * (len(HW) + 1)))
    expect(0, name + ": new", "new", cat, src, hw=hw)
    expect(0, name + ": scan", "scan", cat, hw=hw)
    expect(0, name + ": drive", "drive", cat, drive, drive_name, hw=hw)
    return base, src, cat, drive


# ---- 27: the rule that leaves a file out, and skip --reset ----------------------------
if want("27"):
    base, src, cat, drive = setup("c27", {"a.txt": "a" * 1200000, "d1.txt": "one" * 20, "sub/d2.txt": "two" * 20}, top="Docs")
    expect(0, "27: back up", "backup", cat, "Red")
    write(os.path.join(src, "a.txt"), "changed " * 20)
    expect(0, "27: scan the change", "scan", cat)
    expect(0, "27: back up the change", "backup", cat, "Red")
    o, _ = expect(0, "27: old-versions", "old-versions", cat, out="brodalf-cli skip %s --root Docs --add /a.txt" % cat)
    expect(0, "27: a root's own rule", "skip", cat, "--root", "Docs", "--add", "/d1.txt")
    expect(None, "27: scan", "scan", cat)
    o, _ = expect(0, "27: deleted names the root's list", "deleted", cat,
                  out="brodalf-cli skip %s --root Docs shows the rules" % cat)
    expect(0, "27: that command shows the rule", "skip", cat, "--root", "Docs", out="/d1.txt")
    # A line of the list for every root: the plain skip command.
    expect(0, "27: a rule for every root", "skip", cat, "--add", "d2.txt")
    expect(None, "27: scan again", "scan", cat)
    expect(0, "27: deleted names both lists", "deleted", cat,
           out=["brodalf-cli skip %s --root Docs shows the rules; brodalf-cli skip %s shows those for every root" % (cat, cat)])
    o, e = expect(0, "27: --reset", "skip", cat, "--root", "Docs", "--reset", any_="backed up again from the next scan",
                  no_any="are no longer backed up")

# ---- 31: plurals and wording ------------------------------------------------------------
if want("31"):
    base, src, cat, drive = setup("c31", {"a.txt": "a" * 50, "b.txt": "b" * 70}, hw=True)
    expect(0, "31: goal of 1", "target", cat, "1", hw=True, no_any="1 copies")
    expect(2, "31: need with a goal of 1", "need", cat, hw=True, out=["no copy yet", "back up to it next"],
           no_out=["fewer than 1 copy", "plug in next", "1 copies"])
    # No drive at all: one paragraph of advice.
    nb = os.path.join(WORK, "c31n")
    write(os.path.join(nb, "R", "x.txt"), "x" * 40)
    ncat = os.path.join(nb, "c.brodalf")
    expect(0, "31: new without a drive", "new", ncat, os.path.join(nb, "R"))
    expect(0, "31: scan without a drive", "scan", ncat)
    expect(0, "31: goal of 1 without a drive", "target", ncat, "1", any_="1 copy (", no_any="1 copies")
    o, _ = expect(2, "31: need without a drive", "need", ncat, no_out="1 copies")
    if o.count("brodalf-cli drive ") != 1:
        bad("31: need gives the drive advice %d times\n%s" % (o.count("brodalf-cli drive "), o))
    # A drive unplugged, in a run with one plugged in: left out, not "nothing was done";
    # a drive named twice is told once.
    blue = os.path.join(base, "blue")
    os.makedirs(blue)
    HW[blue] = ("", "", 8000000000, "BB00-0001", "blk:7:200")
    expect(0, "31: a second drive", "drive", cat, blue, "Blue", hw=True)
    os.rename(blue, blue + ".away")
    o, e = expect(None, "31: backup to both", "backup", cat, "Red", "Blue", "Blue", hw=True, err="left out of this backup",
                  no_err="nothing was done")
    if e.count("Blue") > 1 and e.count("left out of this backup") > 1:
        bad("31: Blue told twice\n" + e)
    os.rename(blue + ".away", blue)
    expect(1, "31: sheet with nothing", "sheet", cat, err="needs more after the database", no_err="given 0")
    # One half-written file on the drive.
    tops = [d for d, _, fs in os.walk(os.path.join(drive, "BRODALF")) if "a.txt" in fs]
    if not tops:
        bad("31: no copy found on the drive")
    else:
        write(os.path.join(tops[0], "zz-stray.bin.brodalf-tmp"), "half")
        o, e = expect(None, "31: check with one half-written file", "check", cat, "Red", hw=True,
                      any_="1 half-written file from", no_any="1 half-written files")
    # A root whose one file is gone: "the one file", not "1 of the 1 files".
    ob = os.path.join(WORK, "c31o")
    write(os.path.join(ob, "R", "only.txt"), "only " * 10)
    ocat = os.path.join(ob, "c.brodalf")
    expect(0, "31: new with one file", "new", ocat, os.path.join(ob, "R"))
    expect(0, "31: scan one file", "scan", ocat)
    os.remove(os.path.join(ob, "R", "only.txt"))
    expect(None, "31: the one file gone", "scan", ocat, any_="the one file the database knows in it is not",
           no_any="1 of the 1 files")
    expect(None, "31: roots", "roots", ocat, no_any="did not find most of its files")

# ---- 33: a folder holding a backup root ---------------------------------------------------
if want("33"):
    base = os.path.join(WORK, "c33")
    home = os.path.join(base, "home")
    write(os.path.join(home, "Docs", "d.txt"), "doc " * 10)
    write(os.path.join(home, "top.txt"), "top " * 10)
    cat = os.path.join(base, "c.brodalf")
    expect(0, "33: new", "new", cat, os.path.join(home, "Docs"))
    expect(1, "33: add the folder holding it", "add", cat, home, err="Add it with --take-in", no_err="Stop backing up")
    expect(0, "33: stop the root", "root-stop", cat, "Docs")
    expect(1, "33: add it with the root stopped", "add", cat, home, err="--take-in", no_err="Stop backing up")
    expect(0, "33: --take-in adds it", "add", cat, home, "--take-in")

# ---- 34: skip --add twice -----------------------------------------------------------------
if want("34"):
    base, src, cat, drive = setup("c34", {"a.txt": "a" * 50})
    o, _ = expect(0, "34: two --add", "skip", cat, "--root", "R", "--add", "*.aa", "--add", "*.bb")
    if "*.aa" not in o or "*.bb" not in o:
        bad("34: the list does not hold both lines\n" + o)
    for line in ("/", "", "  "):
        expect(1, "34: --add %r is refused" % line, "skip", cat, "--root", "R", "--add", line, err="nothing was changed")
    o, _ = expect(0, "34: the list", "skip", cat, "--root", "R")
    if o.strip().split("\n") != ["*.aa", "*.bb"]:
        bad("34: the list changed\n" + o)

# ---- 39: wording ---------------------------------------------------------------------------
if want("39"):
    base, src, cat, drive = setup("c39", {"a.txt": "a" * 50, "b.txt": "b" * 60, "c.txt": "c" * 70}, hw=True)
    expect(0, "39: back up", "backup", cat, "Red", hw=True)
    expect(0, "39: leave one out", "skip", cat, "--root", "R", "--add", "/b.txt")
    expect(None, "39: scan", "scan", cat, hw=True)
    o, _ = expect(0, "39: status", "status", cat, "Red", hw=True, out="1 file left out by a skip rule",
                  no_out="1 deleted file,")
    expect(None, "39: at-risk", "at-risk", cat, hw=True, no_out="1 deleted file is kept")
    o, _ = expect(None, "39: drive-lost asks", "drive-lost", cat, "Red", "lost", hw=True,
                  any_="1 file left out by a skip rule")
    expect(0, "39: a place it is kept", "drive-location", cat, "Red", "the shelf", hw=True, out="kept in: the shelf")
    expect(0, "39: empty text clears it", "drive-location", cat, "Red", "", hw=True, out="cleared", no_out="kept in: ")
    # A root moved to an empty folder.
    eb = os.path.join(WORK, "c39e")
    write(os.path.join(eb, "R", "one.txt"), "one " * 10)
    write(os.path.join(eb, "R", "two.txt"), "two " * 10)
    ecat = os.path.join(eb, "c.brodalf")
    expect(0, "39: new", "new", ecat, os.path.join(eb, "R"))
    expect(0, "39: scan", "scan", ecat)
    for f in ("one.txt", "two.txt"):
        os.remove(os.path.join(eb, "R", f))
    expect(None, "39: scan the empty folder", "scan", ecat)
    expect(0, "39: roots", "roots", ecat, no_out="holds other files")
    # A drive with no room to test: no test suggested that would be refused.
    tb = os.path.join(WORK, "c39t")
    write(os.path.join(tb, "R", "x.txt"), "x" * 40)
    tcat = os.path.join(tb, "c.brodalf")
    tiny = os.path.join(tb, "tiny")
    os.makedirs(tiny)
    expect(0, "39: new", "new", tcat, os.path.join(tb, "R"))
    expect(0, "39: tiny drive", "drive", tcat, tiny, "Tiny")
    nofree = {"BRODALF_TEST_FREE": "0"}  # what a drive test sees as free (brodalf-cli-hw)
    expect(1, "39: a test is refused", "drive-test", tcat, "Tiny", "write", "--yes", "--anyway", hw=True, env=nofree,
           err="no free space to test")
    expect(0, "39: status names no refused test", "drive-test", tcat, "Tiny", hw=True, env=nofree,
           out="no free space to test", no_out="\"Tiny\" write)")

# ---- 42: restore-plan says which come back older ------------------------------------------
if want("42"):
    base, src, cat, drive = setup("c42", {"a.txt": "first " * 10, "b.txt": "bee " * 10})
    expect(0, "42: back up", "backup", cat, "Red")
    write(os.path.join(src, "a.txt"), "second " * 10)
    expect(0, "42: scan the change", "scan", cat)
    expect(2, "42: restore-plan", "restore-plan", cat, "--dest", os.path.join(base, "out"),
           out="1 of them comes back only as an older version")
    o, _ = expect(2, "42: restore-plan --json", "restore-plan", cat, "--dest", os.path.join(base, "out"), "--json")
    try:
        if json.loads(o).get("files_older_version") != 1:
            bad("42: JSON files_older_version is not 1\n" + o)
    except ValueError:
        bad("42: restore-plan --json is not JSON\n" + o)

# ---- 46: names with a newline, and names that look the same -------------------------------
if want("46"):
    nfc = unicodedata.normalize("NFC", "Résumé.txt")
    nfd = unicodedata.normalize("NFD", "Résumé.txt")
    base, src, cat, drive = setup("c46", {"new\nline.txt": "nl", nfc: "composed", nfd: "apart", "plain.txt": "p"})
    o, _ = expect(0, "46: tree", "tree", cat, out="new\\nline.txt")
    for line in o.split("\n"):
        if line.startswith("line.txt"):
            bad("46: tree breaks a name over two lines\n" + o)
    marks = [l for l in o.split("\n") if "looks like another name" in l]
    if len(marks) != 2 or "separate characters" not in marks[0] + marks[1] or "single characters" not in marks[0] + marks[1]:
        bad("46: tree does not tell the two look-alike names apart\n" + o)
    if "plain.txt  [looks" in o:
        bad("46: tree marks a name with no look-alike\n" + o)
    o, _ = expect(0, "46: search", "search", cat, "line", out="R/new\\nline.txt")
    o, _ = expect(0, "46: search for the look-alikes", "search", cat, "sum")
    if o.count("looks like another name") != 2:
        bad("46: search does not tell the two look-alike names apart\n" + o)

# ---- 49: a link in a restore's way ----------------------------------------------------------
if want("49"):
    base, src, cat, drive = setup("c49", {"p1.jpg": "picture", "p2.jpg": "another"})
    expect(0, "49: back up", "backup", cat, "Red")
    out = os.path.join(base, "out")  # one root: its files go straight in
    os.makedirs(out)
    write(os.path.join(base, "elsewhere.txt"), "nine byte")
    os.symlink(os.path.join(base, "elsewhere.txt"), os.path.join(out, "p1.jpg"))
    expect(None, "49: restore", "restore", cat, out, out="a link is there", no_out="there is 0 bytes")
    o, _ = expect(None, "49: restore --json", "restore", cat, out, "--json")
    try:
        rows = json.loads(o).get("conflicts") or []
        if not rows or rows[0].get("there_is_link") is not True or rows[0].get("there_is_folder") is not False:
            bad("49: JSON does not say a link is there\n" + o)
    except ValueError:
        bad("49: conflicts --json is not JSON\n" + o)
    if os.readlink(os.path.join(out, "p1.jpg")) != os.path.join(base, "elsewhere.txt"):
        bad("49: the link was changed")

# ---- 60: a cut just after the newest-copies list took its name -------------------------------
if want("60") and KILL:
    base, src, cat, drive = setup("c60", {"a.txt": "a" * 30, "b.txt": "b" * 30})
    expect(0, "60: back up", "backup", cat, "Red")
    write(os.path.join(src, "c.txt"), "c" * 30)
    rc, o, e = run("backup", cat, "Red", "--scan", env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*/newest-copies-r",
                                                       "KILL_AT_RENAME_WHEN": "after", "KILL_AT_RENAME_SKIP": "0"})
    if rc != -9:
        bad("60: the backup was not killed (exit %d)\n%s%s" % (rc, o, e))
    lists = [os.path.basename(p) for p in glob.glob(os.path.join(drive, "BRODALF", "*", "newest-copies-r*.txt"))]
    o, e = expect(0, "60: status", "status", cat, "Red", no_out="was not written to it")
    expect(None, "60: drives", "drives", cat, no_out="misses revision")
    expect(None, "60: need", "need", cat, no_out="misses revision")
    if not lists:
        bad("60: no list on the drive after the cut")

# ---- 61: a held root keeps the disk it was on ---------------------------------------------------
if want("61"):
    base = os.path.join(WORK, "c61")
    src = os.path.join(base, "elk")
    for i in range(10):
        write(os.path.join(src, "docs", "f%02d.txt" % i), "file %d " % i * 20)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "Elk")
    os.makedirs(drive)
    HW[src] = ("", "ROOTDISK", 500000000000, "AAAA-0001", "blk:8:0")
    HW[drive] = ("", "ELKDISK", 8000000000, "EEEE-0001", "blk:8:16")
    expect(0, "61: new", "new", cat, src, hw=True)
    expect(0, "61: scan", "scan", cat, hw=True)
    expect(0, "61: drive", "drive", cat, drive, "Elk", hw=True)
    expect(0, "61: back up", "backup", cat, "Elk", hw=True, out="backup 1: [++++++++++++++++++++] 100%")
    # The root's disk unmounted: its folder is empty, on the disk Elk is on.
    shutil.move(os.path.join(src, "docs"), os.path.join(base, "away"))
    HW[src] = HW[drive]
    o, e = expect(2, "61: backup --plugged --scan", "backup", cat, "--plugged", "--scan", hw=True,
                  out="backup 1: [++++++++++++++++++++] 100%", no_out="backup 1: [....................]   0%")
    expect(None, "61: sets", "sets", cat, hw=True, out="100%")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
