#!/usr/bin/env python3
"""Critique of 0.25.0, helper b: left-out files and skip lists, the command
line's side. Each block is named by the critique's number.

1   root-move two (or more) folders up: the skip lines follow the files (the
    old root is looked for at any depth), and while it cannot be found the
    root is held, so no left-out file reaches a drive.
5   skip --set with a list over 16 KB is refused with its size, never cut.
19  add --take-in keeps a root's own name rule to the files it matched.
21  a left-out file or folder renamed a second time stays left out.

Run as  cli_fixes_025b.py <brodalf-cli> <empty work folder> [1 5 19 21 ...]  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = [a.upper() for a in sys.argv[3:]]  # run only these blocks, for working on one
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}


def want(block):
    return not ONLY or block in ONLY


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for w_, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        for w in ([w_] if isinstance(w_, str) else (w_ or [])):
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


def all_on_drive(drive):
    """Every file under the drive's BRODALF folder, relative to it."""
    top = os.path.join(drive, "BRODALF")
    return sorted(os.path.relpath(os.path.join(d, f), top).replace(os.sep, "/") for d, _, fs in os.walk(top) for f in fs)


def setup(name, files, top="R"):
    """A database with one root `top` holding files (path -> text), scanned, and a drive."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, top)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, name + ": new", "new", cat, src)
    expect(0, name + ": scan", "scan", cat)
    expect(0, name + ": drive", "drive", cat, drive, "Red")
    return base, src, cat, drive


def left_out_on_drive(drive, names=(".pw", "disk.img")):
    return [c for c in all_on_drive(drive) if any(c.endswith(n) or n + "." in c for n in names)]


# ---- 1: root-move two folders up (U197 again). The critique's steps: the
# root's folder Docs copied to N/a/Docs, the root pointed at N.
if want("1"):
    for depth in (["a"], ["a", "b", "c"]):
        tag = "1-%d" % len(depth)
        base = os.path.join(WORK, "c1-%d" % len(depth))
        src = os.path.join(base, "Docs")
        for rel, text in {"Sub/x.pw": "a password " * 20, "top.pw": "top secret " * 20, "vm/disk.img": "vm disk " * 50,
                          "keep.txt": "keep " * 30, "Priv/s.txt": "private " * 30, "More/m1.txt": "more one " * 30}.items():
            write(os.path.join(src, rel), text)
        cat = os.path.join(base, "c.brodalf")
        drive = os.path.join(base, "drive")
        os.makedirs(drive)
        expect(0, tag + ": new", "new", cat, src)
        for line in ("/Sub/x.pw", "/top.pw", "/vm/"):
            expect(0, tag + ": skip " + line, "skip", cat, "--root", "Docs", "--add", line)
        expect(0, tag + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
        expect(0, tag + ": scan", "scan", cat)
        expect(0, tag + ": encrypt Priv", "encrypt-folder", cat, "Docs", "Priv", env=P)
        expect(0, tag + ": drive", "drive", cat, drive, "Red")
        expect(None, tag + ": back up", "backup", cat, drive, env=P)
        n = os.path.join(base, "N")
        inner = os.path.join(n, *depth, "Docs")
        shutil.copytree(src, inner)
        shutil.rmtree(src)
        write(os.path.join(inner, "top2.pw"), "a new file, not left out " * 10)
        write(os.path.join(inner, "vm", "disk2.img"), "a second disk " * 40)
        write(os.path.join(inner, "Priv", "s2.txt"), "private two " * 30)
        expect(0, tag + ": root-move", "root-move", cat, "Docs", n)
        rel = "/".join(depth) + "/Docs"
        expect(0, tag + ": scan", "scan", cat,
               out=["left out still, where it is now: /%s/Sub/x.pw (was /Sub/x.pw)" % rel,
                    "left out still, where it is now: /%s/top.pw (was /top.pw)" % rel,
                    "left out still, where it is now: /%s/vm/ (was /vm/)" % rel],
               no_out=["no longer there"])
        expect(0, tag + ": skip list", "skip", cat, "--root", "Docs",
               out=["/%s/Sub/x.pw" % rel, "/%s/top.pw" % rel, "/%s/vm/" % rel])
        expect(None, tag + ": back up after the move", "backup", cat, drive, env=P)
        got = all_on_drive(drive)
        leaked = [c for c in got if c.endswith("x.pw") or c.endswith("/top.pw") or "disk" in c]
        if leaked:
            bad("%s: left-out files reached the drive: %r" % (tag, leaked))
        if not [c for c in got if c.endswith("/top2.pw")]:
            bad("%s: the new file that is not left out was not backed up: %r" % (tag, got))
        if [c for c in got if c.endswith("Priv/s2.txt")] or not [c for c in got if c.endswith("Priv/s2.txt.bdenc")]:
            bad("%s: the new file in the encrypted folder has no encrypted copy only: %r" % (tag, got))
        # And back down, by the paths: the lines come back as they were.
        expect(0, tag + ": root-move back down", "root-move", cat, "Docs", inner)
        expect(0, tag + ": scan after moving back down", "scan", cat, out="left out still, where it is now: /Sub/x.pw",
               no_out="outside the backup root now")
        expect(0, tag + ": skip list back down", "skip", cat, "--root", "Docs", out=["/Sub/x.pw", "/top.pw", "/vm/"],
               no_out="../")
        expect(None, tag + ": back up after moving back", "backup", cat, drive, env=P)
        leaked = [c for c in all_on_drive(drive) if c.endswith("x.pw") or c.endswith("/top.pw") or "disk" in c]
        if leaked:
            bad("%s: left-out files reached the drive after moving back: %r" % (tag, leaked))

    # Not found anywhere (the files were rearranged as well as moved): the
    # root is held, and nothing of it is backed up, until the lines can follow.
    base = os.path.join(WORK, "c1-held")
    src = os.path.join(base, "Docs")
    for rel, text in {"Sub/x.pw": "a password " * 20, "top.pw": "top secret " * 20, "keep.txt": "keep " * 30,
                      "k2.txt": "keep two " * 30}.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, "1-held: new", "new", cat, src)
    for line in ("/Sub/x.pw", "/top.pw"):
        expect(0, "1-held: skip " + line, "skip", cat, "--root", "Docs", "--add", line)
    expect(0, "1-held: scan", "scan", cat)
    expect(0, "1-held: drive", "drive", cat, drive, "Red")
    expect(None, "1-held: back up", "backup", cat, drive)
    n = os.path.join(base, "N")
    # Each file in a folder of its own: no one folder holds the root's layout.
    for rel in ("Sub/x.pw", "top.pw", "keep.txt", "k2.txt"):
        write(os.path.join(n, "f-" + rel.replace("/", "-"), "x", rel), open(os.path.join(src, rel)).read())
    write(os.path.join(n, "new.txt"), "a new file " * 10)
    shutil.rmtree(src)
    expect(0, "1-held: root-move", "root-move", cat, "Docs", n)
    expect(2, "1-held: scan holds the root", "scan", cat,
           out=["backup root Docs was pointed at %s, but its files are not there as they were in %s" % (n, src),
                "it is not scanned or backed up until they can"])
    expect(None, "1-held: back up", "backup", cat, drive)
    if left_out_on_drive(drive) or [c for c in all_on_drive(drive) if c.endswith("new.txt")]:
        bad("1-held: files of the held root reached the drive: %r" % all_on_drive(drive))
    expect(2, "1-held: still held at the next scan", "scan", cat, out="is not scanned or backed up until they can")
    # The user leaves them out where they are now: the hold ends.
    lines = "/f-Sub-x.pw/x/Sub/x.pw\n/f-top.pw/x/top.pw\n"
    write(os.path.join(base, "skip.txt"), lines)
    expect(0, "1-held: skip --set", "skip", cat, "--root", "Docs", "--set", os.path.join(base, "skip.txt"))
    expect(0, "1-held: scan after the skip list changed", "scan", cat, no_out="is not scanned")
    expect(None, "1-held: back up after", "backup", cat, drive)
    got = all_on_drive(drive)
    if left_out_on_drive(drive):
        bad("1-held: left-out files reached the drive: %r" % got)
    if not [c for c in got if c.endswith("new.txt")]:
        bad("1-held: the root is not backed up once the hold ended: %r" % got)

# ---- 5: skip --set with a list over 16 KB is refused, never cut.
if want("5"):
    base, src, cat, drive = setup("c5", {"Work/drafts/d.txt": "draft " * 20, "Work/w.txt": "work " * 20,
                                         "Work/x.txt": "x " * 20, "keep.txt": "keep"}, top="home")
    expect(0, "5: back up", "backup", cat, drive)
    filler = "".join("/never-there-%05d.tmp\n" % i for i in range(760))
    text = filler + "/Work/drafts/\n"
    while len(text.encode()) <= 16391:
        text = "# a note to make the list longer\n" + text
    write(os.path.join(base, "long.txt"), text)
    size = len(text.encode())
    for args, name in ((["--root", "home"], "the root's own list"), ([], "the list for every root")):
        o, e = expect(1, "5: %s: a list over 16 KB is refused" % name, "skip", cat, *args, "--set",
                      os.path.join(base, "long.txt"), err=["%d bytes" % size, "16383", "nothing was changed"])
        o, _ = expect(0, "5: %s: the list after" % name, "skip", cat, *args)
        if "/Work/" in o or "never-there" in o:
            bad("5: %s: a list that was refused was saved: %r" % (name, o[-200:]))
    expect(0, "5: scan", "scan", cat, no_out="left out by a skip rule")
    expect(0, "5: deleted lists nothing", "deleted", cat, out="no deleted files")
    # Just under the limit: saved whole, last line and all.
    small = filler[:16000 - len("/Work/drafts/\n")]
    small = small[:small.rindex("\n") + 1] + "/Work/drafts/\n"
    write(os.path.join(base, "fits.txt"), small)
    o, _ = expect(0, "5: a list under 16 KB", "skip", cat, "--root", "home", "--set", os.path.join(base, "fits.txt"))
    if not o.rstrip("\n").endswith("/Work/drafts/"):
        bad("5: the list under 16 KB lost its last line: %r" % o[-80:])
    # --add past the limit: refused with the size too.
    o, e = expect(1, "5: --add past the limit", "skip", cat, "--root", "home", "--add", "/" + "x" * 600 + "/",
                  err=["bytes", "16383", "nothing was changed"])
    # A file with a zero byte (not text) is refused, not cut at it.
    with open(os.path.join(base, "zero.txt"), "wb") as f:
        f.write(b"/a.tmp\n\0/Work/\n")
    expect(1, "5: a file with a zero byte", "skip", cat, "--root", "home", "--set", os.path.join(base, "zero.txt"),
           err="nothing was changed")
    o, _ = expect(0, "5: the list after the zero byte", "skip", cat, "--root", "home")
    if not o.rstrip("\n").endswith("/Work/drafts/"):
        bad("5: the file with a zero byte changed the list: %r" % o[-80:])

# ---- 19: add --take-in keeps a root's own name rule to what it matched.
if want("19"):
    base = os.path.join(WORK, "c19")
    home = os.path.join(base, "home")
    notes = os.path.join(home, "Notes")
    for rel in ("new.md", "misc/n1.md", "notes/todo.md", "notes/sub/list.md", "keep.txt", "a/b/n2.md", "nx/keep.md"):
        write(os.path.join(notes, rel), "text of %s " % rel * 5)
    write(os.path.join(home, "outside/n3.md"), "outside the old root " * 5)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, "19: new", "new", cat, notes)
    expect(0, "19: skip n*.md", "skip", cat, "--root", "Notes", "--add", "n*.md")
    expect(0, "19: scan", "scan", cat)
    expect(0, "19: drive", "drive", cat, drive, "G1")
    expect(None, "19: back up", "backup", cat, drive)
    expect(0, "19: add --take-in", "add", cat, home, "--take-in")
    o, _ = expect(0, "19: skip list", "skip", cat, "--root", "home")
    expect(0, "19: scan", "scan", cat, no_out="left out by a skip rule")
    expect(0, "19: deleted lists nothing", "deleted", cat, out="no deleted files")
    expect(None, "19: back up", "backup", cat, drive)
    got = all_on_drive(drive)
    for name in ("notes/todo.md", "notes/sub/list.md", "nx/keep.md", "outside/n3.md"):
        if not [c for c in got if c.endswith(name)]:
            bad("19: %s, which the rule never matched, is not backed up: %r (list %r)" % (name, got, o))
    for name in ("misc/n1.md", "a/b/n2.md", "Notes/new.md"):
        if [c for c in got if c.endswith(name)]:
            bad("19: %s, which the rule matched, reached the drive: %r" % (name, got))
    # Copied into a folder of its own and the rule there: a name rule still.
    write(os.path.join(notes, "deep/er/n9.md"), "deep " * 5)
    write(os.path.join(notes, "deep/er/note.txt"), "deep note " * 5)
    expect(0, "19: scan with a new file", "scan", cat)
    expect(None, "19: back up again", "backup", cat, drive)
    got = all_on_drive(drive)
    if [c for c in got if c.endswith("n9.md")] or not [c for c in got if c.endswith("deep/er/note.txt")]:
        bad("19: a new file deep in the old root: %r" % got)
    # The root pointed back down at Notes: the rule is the name anywhere in it.
    expect(0, "19: root-move down", "root-move", cat, "home", notes)
    expect(0, "19: scan after moving down", "scan", cat, out="left out still, where it is now: /**/n*.md")
    expect(0, "19: skip list after moving down", "skip", cat, "--root", "home", out="/**/n*.md")
    write(os.path.join(notes, "x/y/n10.md"), "deeper " * 5)
    write(os.path.join(notes, "x/y/other.md"), "deeper other " * 5)
    expect(0, "19: scan with new files", "scan", cat)
    expect(None, "19: back up after moving down", "backup", cat, drive)
    got = all_on_drive(drive)
    if [c for c in got if c.endswith("n10.md")] or not [c for c in got if c.endswith("x/y/other.md")]:
        bad("19: after moving down, the name rule: %r" % got)

# ---- 21: a left-out item renamed a second time (U202 again). The
# critique's steps: Projects -> Projects-2026, a scan, then vm -> vm-old and
# diary.txt -> diary-2026.txt, a scan, and a backup.
if want("21"):
    import random
    rnd = random.Random(21)

    def noise(n):
        return "".join(rnd.choice("abcdefghijklmnopqrstuvwxyz ") for _ in range(n))

    base, src, cat, drive = setup("c21", {"Projects/vm/disk.img": noise(3000), "Projects/vm/disk.vmx": noise(500),
                                          "Projects/diary.txt": noise(400), "Projects/code/main.c": noise(300),
                                          "Projects/notes.txt": noise(200), "Big/movie.mkv": noise(2000),
                                          "Big/readme.txt": noise(100), "keep.txt": noise(200)})
    expect(None, "21: back up", "backup", cat, drive)
    for line in ("/Projects/vm/", "/Projects/diary.txt", "/Big/movie.mkv"):
        expect(0, "21: leave out " + line, "skip", cat, "--root", "R", "--add", line)
    expect(0, "21: scan after leaving out", "scan", cat)
    os.rename(os.path.join(src, "Projects"), os.path.join(src, "Projects-2026"))
    expect(0, "21: scan after the first rename", "scan", cat,
           out=["left out still, where it is now: /Projects-2026/vm/ (was /Projects/vm/)",
                "left out still, where it is now: /Projects-2026/diary.txt (was /Projects/diary.txt)"])
    expect(0, "21: deleted names them where they are now", "deleted", cat,
           out=["R/Projects-2026/vm/disk.img", "R/Projects-2026/diary.txt"])
    os.rename(os.path.join(src, "Projects-2026", "vm"), os.path.join(src, "Projects-2026", "vm-old"))
    os.rename(os.path.join(src, "Projects-2026", "diary.txt"), os.path.join(src, "Projects-2026", "diary-2026.txt"))
    os.rename(os.path.join(src, "Big", "movie.mkv"), os.path.join(src, "Big", "film.mkv"))
    expect(0, "21: scan after the second rename", "scan", cat,
           out=["left out still, where it is now: /Projects-2026/vm-old/ (was /Projects-2026/vm/)",
                "left out still, where it is now: /Projects-2026/diary-2026.txt (was /Projects-2026/diary.txt)",
                "left out still, where it is now: /Big/film.mkv (was /Big/movie.mkv)"],
           no_out="no longer there")
    expect(None, "21: preview copies nothing", "preview", cat, drive, out="to copy: 0 files")
    expect(None, "21: backup", "backup", cat, drive)
    # A third time, the file and its folder at once.
    os.rename(os.path.join(src, "Projects-2026"), os.path.join(src, "P3"))
    os.rename(os.path.join(src, "P3", "vm-old"), os.path.join(src, "P3", "vm-2027"))
    os.rename(os.path.join(src, "Big", "film.mkv"), os.path.join(src, "Big", "film-2027.mkv"))
    expect(0, "21: scan after the third rename", "scan", cat,
           out=["left out still, where it is now: /P3/vm-2027/", "left out still, where it is now: /Big/film-2027.mkv"],
           no_out="no longer there")
    expect(0, "21: skip list", "skip", cat, "--root", "R", out=["/P3/vm-2027/", "/P3/diary-2026.txt", "/Big/film-2027.mkv"])
    expect(None, "21: backup again", "backup", cat, drive)
    got = [c for c in all_on_drive(drive) if "/R/" in c and ("vm-" in c or "diary-" in c or "film" in c)]
    if got:
        bad("21: renamed left-out files were copied: %r" % got)
    # Restoring the deleted files still brings the left-out ones back from
    # their copies (they keep their history).
    expect(0, "21: deleted still lists them with their copy", "deleted", cat, out=["R/P3/vm-2027/disk.img", "Red"])

# ---- (new blocks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
