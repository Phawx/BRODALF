#!/usr/bin/env python3
"""A backup is cut off, the PC is lost, and the drive alone gives back all
that is whole on it.

- Drives that are plain, encrypted, and encrypted with hidden names; two
  roots; files that went alongside an older copy (.versions); the first
  backup there is, and a later one, cut twice.
- The backup that is cut has put a copy of the database on the drive before
  its first file; one that ends leaves one copy there, not two.
- What restore, check and the lists say is so: files that are on no drive are
  said to be, those on it are not.
- Files on the drive that no list names are said by recover, restore, check
  and status, with where they are, until catch-up --keep; none is touched.
- Two drives in one backup, and the other one brought in later.
- With the PC there, the next command finds what a cut backup had copied.

r7_u1_cut.py <brodalf-cli-hw> <empty work folder>   (Linux: it uses
libkill_at_rename.so, from beside the program)
"""
import os
import shutil
import signal
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KILL = os.path.join(os.path.dirname(CLI), "libkill_at_rename.so")
PASS = "correct horse"
KINDS = {"plain": [], "enc": ["--encrypt"], "hide": ["--encrypt", "--hide-names"]}
failures = []
T = ENV = None


def check(ok, what, out=""):
    if not ok:
        failures.append(what)
        print("FAILED: %s\n%s" % (what, out[-2500:]))
    return ok


def p(*parts):
    return os.path.join(T, *parts)


def tree(top):
    out = {}
    for d, _, names in os.walk(p(top)):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                out[os.path.relpath(os.path.join(d, n), p(top))] = f.read()
    return out


def put(path, data):
    os.makedirs(os.path.dirname(p(path)), exist_ok=True)
    with open(p(path), "wb") as f:
        f.write(data)


def story(name, drives=2):
    global T, ENV
    T = os.path.join(WORK, name)
    shutil.rmtree(T, ignore_errors=True)
    os.makedirs(T)
    ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
    ENV.update(HOME=T, BRODALF_LOG=p("log"), BRODALF_STATE_DIR=p("state"), BRODALF_PASSPHRASE=PASS, BRODALF_NEW_PASSPHRASE=PASS)
    pc = "%s=PC|S0|500000000000|PV|8:0|pc" % T
    ENV["BRODALF_TEST_HW"] = ";".join([pc] + ["%s=USB|S%d|1000000000000|V%d|%d:1|d%d" % (p("d%d" % i), i + 1, i + 1, i + 9, i) for i in range(drives)])
    for i in range(drives):
        os.makedirs(p("d%d" % i))


HALVE = True  # the files of the group that was cut off are half there (whole ones: r7_u2_cut.py)


CUT_ENV = {}


def halve():
    """As a power cut leaves what had no name yet: not all of it is there."""
    for d, _, names in os.walk(T):
        for n in names:
            if n.endswith(".brodalf-tmp"):
                os.truncate(os.path.join(d, n), os.path.getsize(os.path.join(d, n)) // 2)


def run(*args, cut_after=None, env=None):
    e = dict(ENV, **(env or {}))
    if cut_after is not None:
        e.update(LD_PRELOAD=KILL, KILL_AT_RENAME="*BRODALF", KILL_AT_RENAME_SKIP=str(cut_after))
        e.update(CUT_ENV)
    r = subprocess.run([CLI] + [a for a in args], cwd=T, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    out = r.stdout.decode("utf-8", "replace")
    if cut_after is not None:
        check(r.returncode == -signal.SIGKILL, "%s was to be cut off, and ended with %d" % (" ".join(args), r.returncode), out)
        if HALVE:
            halve()
    return r.returncode, out


def copies_of_db(drive):
    return sorted(k for k in tree(drive) if os.path.basename(k).startswith("catalog-r") and k.endswith(".brodalf"))


def whole_on(drive, state, sealed):
    """Of the files of state, those whose bytes are on the drive under a final
    name. (Each file here has a length of its own, and so has its encrypted copy.)"""
    there = [v for k, v in tree(drive).items() if not k.endswith(".brodalf-tmp") and "/" in k
             and not (os.path.basename(k).startswith("catalog-r") and k.endswith(".brodalf"))]  # (a database copy may be as long as one)
    if not sealed:
        return {k for k, v in state.items() if v in there}
    sizes = {len(v) for v in there}
    return {k for k, v in state.items() if 40 + len(v) + (len(v) // 65536 + 1) * 16 in sizes}


def pc_files():
    out = {}
    for root in ("Docs", "Pics"):
        out.update({root + "/" + k: v for k, v in tree(root).items()})
    return out


sizes = 1000


def new_bytes():
    global sizes
    sizes += 37
    return os.urandom(sizes if sizes % 5 else sizes + 70000)


def lose_pc():
    for x in ("Docs", "Pics"):
        shutil.rmtree(p(x))
    for x in os.listdir(T):
        if x.startswith("a.brodalf"):
            os.unlink(p(x))
    for x in ("state",):
        shutil.rmtree(p(x), ignore_errors=True)
    ENV["BRODALF_TEST_HW"] = ENV["BRODALF_TEST_HW"].replace("|S0|", "|S9|")


def restore_all(db="a.brodalf"):
    code, out = 0, ""
    for root in ("Docs", "Pics"):
        c, o = run("restore", db, p(root), "--root", root)
        code, out = max(code, c), out + o
    return code, out


def start(kind, files=6):
    for i in range(files):
        put("Docs/o%d.txt" % i, new_bytes())
        put("Pics/a/o%d.jpg" % i, new_bytes())
    run("new", "a.brodalf", p("Docs"), p("Pics"))
    code, out = run("drive", "a.brodalf", p("d0"), "Red", *KINDS[kind])
    check(code == 0, "a %s drive is set up" % kind, out)


def came_back(what, state, want):
    now = pc_files()
    for k in sorted(want):
        check(now.get(k) == state[k], "%s: %s is whole on the drive, and does not come back" % (what, k))


def cut_and_lost(kind):
    # The first backup there is.
    story("first-" + kind)
    start(kind, 12)
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=9)
    state = pc_files()
    want = whole_on("d0", state, kind != "plain")
    check(len(want) >= 5, "%s: the first backup had copied some (%d)" % (kind, len(want)))
    check(len(copies_of_db("d0")) == 2, "%s: a copy of the database is on the drive before the first file" % kind, str(copies_of_db("d0")))
    lose_pc()
    code, out = run("recover", p("d0"), "a.brodalf")
    check(code == 0 and "were not in that copy's list" in out, "%s: recover says what it found" % kind, out)
    code, out = restore_all()
    came_back("first backup, " + kind, state, want)
    check(code == 2 and "never backed up" in out and "0 never backed up, 0 failed\nbrodalf" not in out, "%s: what is on no drive is said" % kind, out)
    check(pc_files().keys() == want, "%s: nothing else comes back" % kind)

    # A later one, cut twice, with versions that go alongside older ones.
    story("later-" + kind)
    start(kind)
    code, out = run("backup", "a.brodalf", p("d0"), "--scan")
    check(code == 0 and len(copies_of_db("d0")) == 2, "%s: a backup adds one copy of the database, not two" % kind, out + str(copies_of_db("d0")))
    old = pc_files()
    for i in range(4):
        put("Docs/o%d.txt" % i, new_bytes())
    for i in range(20):
        put("Docs/new/n%d.txt" % i, new_bytes())
        put("Pics/n%d.jpg" % i, new_bytes())
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=12)
    first = whole_on("d0", pc_files(), kind != "plain")
    put("Pics/late.jpg", new_bytes())
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=14)
    state = pc_files()
    want = whole_on("d0", state, kind != "plain")
    check(first < want, "%s: the second backup went on (%d, then %d)" % (kind, len(first), len(want)))
    before = tree("d0")
    lose_pc()
    code, out = run("recover", p("d0"), "a.brodalf")
    check(code == 0, "%s: recover" % kind, out)
    code, out = run("restore-plan", "a.brodalf")
    code, out = restore_all()
    came_back("cut twice, " + kind, state, want)
    lost = len(state) - len(want)
    n = sum(int(x.split()[-1]) for x in out.replace(" never backed up", "\n").split("\n") if x.startswith("restore:"))
    now = pc_files()
    for k in set(state) - want:
        check(now.get(k) in (None, old.get(k)), "%s: %s is on no drive, and something else came back" % (kind, k))
    check(code == 2 and n == lost - sum(1 for k in set(state) - want if k in now), "%s: %d are on no drive, and restore says %d" % (kind, lost, n), out)
    code, out = run("check", "a.brodalf", p("d0"))
    check(code == 0, "%s: every copy found reads back" % kind, out)
    after = tree("d0")
    check(all(after.get(k) == v for k, v in before.items()), "%s: nothing on the drive changed" % kind)


def with_the_pc():
    """The PC is there: the next command knows what the cut backup copied."""
    story("alive")
    start("plain")
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=7)
    want = whole_on("d0", pc_files(), False)
    code, out = run("status", "a.brodalf")
    check("%d whole files" % len(want) in out and "up to date:    %d file" % len(want) in out, "status counts what the cut backup copied (%d)" % len(want), out)
    code, out = run("status", "a.brodalf")
    check("whole files" not in out and "up to date:    %d file" % len(want) in out, "and keeps that", out)
    n = len(copies_of_db("d0"))
    code, out = run("backup", "a.brodalf", p("d0"), "--scan")
    check(code == 0 and "%d copied" % (len(pc_files()) - len(want)) in out, "the next backup copies only the rest", out)
    code, out = run("backup", "a.brodalf", p("d0"), "--scan")
    check(len(copies_of_db("d0")) == n + 2, "a backup with nothing to copy puts no copy of the database first", str(copies_of_db("d0")))


def not_listed():
    story("stranger")
    start("plain")
    run("backup", "a.brodalf", p("d0"), "--scan")
    top = "d0/BRODALF/" + [x for x in os.listdir(p("d0/BRODALF")) if os.path.isdir(p("d0/BRODALF", x))][0]
    put("Docs/n.txt", new_bytes())
    run("backup", "a.brodalf", p("d0"), "--scan", cut_after=1)
    put(top + "/Docs/other.txt", b"of no file that is known")
    lose_pc()
    says = "no version of a file"
    code, out = run("recover", p("d0"), "a.brodalf")
    check(says in out and "other.txt" in out and "/Docs" in out.replace("Docs/other.txt", "/Docs"), "recover says what no list names, and where", out)
    code, out = restore_all()
    check(says in out, "restore says it", out)
    code, out = run("check", "a.brodalf", p("d0"))
    check(says in out, "check says it", out)
    code, out = run("status", "a.brodalf")
    check("other.txt" in out, "status says it", out)
    code, out = run("catch-up", "a.brodalf", "--keep")
    code, out = run("status", "a.brodalf")
    check("other.txt" not in out, "after catch-up --keep it is not said again", out)
    check(tree(top).get("Docs/other.txt") == b"of no file that is known", "the file itself stays")


def two_drives():
    """Both in one backup, cut; the new PC starts from one, the other comes later."""
    for kind in ("plain", "hide"):
        story("two-" + kind)
        start("plain")
        run("drive", "a.brodalf", p("d1"), "Blue", *KINDS[kind])
        run("backup", "a.brodalf", p("d0"), p("d1"), "--scan")
        for i in range(15):
            put("Docs/new/n%d.txt" % i, new_bytes())
        run("backup", "a.brodalf", p("d1"), "--scan", cut_after=9)
        state = pc_files()
        want = whole_on("d0", state, False) | whole_on("d1", state, kind != "plain")
        lose_pc()
        os.rename(p("d1"), p("away"))
        run("recover", p("d0"), "a.brodalf")
        restore_all()
        os.rename(p("away"), p("d1"))
        code, out = run("take-in", "a.brodalf", p("d1"))
        check(code == 0 and "were not in the list there" in out, "%s: the other drive's files are brought in with its list" % kind, out)
        restore_all()
        came_back("the second drive, " + kind, state, want)


def main():
    os.makedirs(WORK, exist_ok=True)
    for kind in KINDS:
        cut_and_lost(kind)
    with_the_pc()
    not_listed()
    two_drives()
    if failures:
        print("%d failed" % len(failures))
        sys.exit(1)
    print("all passed")


if __name__ == "__main__":
    main()
