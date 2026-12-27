#!/usr/bin/env python3
"""A file is edited after the scan, the backup reads it again and is cut off;
then the person goes on with the file. Which contents are its last?

What a finished scan has seen after that backup began. What the backup had
read is an older version then, of the file it was read from, whatever name
that has now. Only where nothing saw the file since is it the last one.

Each order of scan, read again, cut, rename, move, delete, undo, another file
under the old name, scan or no scan, a second cut, another drive, recover and
take-in, on drives that are plain, encrypted, and with hidden names. After the
backup that says so, every file is on the drive byte for byte, and no command
but catch-up changes a file on the PC.

r10_y2_orders.py <brodalf-cli-hw> <empty work folder> [--all]   (Linux: it uses
libkill_at_rename.so and libr10_y2_shut.so, from beside the program)
"""
import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r7_u1_cut as lab  # noqa: E402  (the same drives, PC and cuts)

from r7_u1_cut import KINDS, check, new_bytes, p, pc_files, put, start, story, tree  # noqa: E402

SHUT = os.path.join(os.path.dirname(os.path.abspath(sys.argv[1])), "libr10_y2_shut.so")
lab.HALVE = False
lab.CUT_ENV = {"KILL_AT_RENAME": "*/BRODALF/", "KILL_AT_RENAME_NOT": "-r0"}
DB = "a.brodalf"
F = "Docs/report.txt"
WHAT = ""


def run(*args, **kw):
    before = pc_files() if os.path.isdir(p("Docs")) else None
    code, out = lab.run(*args, **kw)
    check(code >= 0 or "cut_after" in kw, "%s: %s left the database wrong" % (WHAT, args[0]), out)
    if before is not None and args[0] not in ("catch-up", "restore"):
        check(pc_files() == before, "%s: %s changed the PC" % (WHAT, args[0]), out)
    return code, out


def versions(name):
    root, rel = name.split("/", 1)
    code, out = lab.run("versions", DB, root, rel, "--json")
    v = {}
    for x in json.loads(out[out.index("["):]) if code == 0 and "[" in out else []:
        v[x["version"]] = x
    return v


def bytes_of(name, no):
    root, rel = name.split("/", 1)
    shutil.rmtree(p("one"), ignore_errors=True)
    os.makedirs(p("one"))
    lab.run("restore-version", DB, root, rel, str(no), p("one"))
    got = list(tree("one").values())
    return got[0] if got else None


def holds(name, last, older=()):
    """Its last contents, and those that can be had as another version."""
    v = versions(name)
    now = [n for n, x in v.items() if x["current"]]
    check(len(now) == 1 and bytes_of(name, now[0]) == last, "%s: %s has other last contents" % (WHAT, name), json.dumps(v, indent=1))
    rest = [bytes_of(name, n) for n in v if n not in now]
    for b in older:
        check(b in rest, "%s: %s lacks the version read again" % (WHAT, name), json.dumps(v, indent=1))


def safe(goal_met=True):
    """What the program calls backed up is: a restore gives the PC's files."""
    code, out = lab.run("tree", DB, "--json")
    states = {}

    def go(pre, ch):
        for c in ch:
            if c["folder"]:
                go(pre + c["name"] + "/", c["children"])
            else:
                states[pre + c["name"]] = c["state"]
    for t in json.loads(out[out.index("["):]):
        go(t["root"] + "/", t["children"])
    here = pc_files()
    shutil.rmtree(p("all"), ignore_errors=True)
    lab.run("restore", DB, p("all"))
    got = tree("all") if os.path.isdir(p("all")) else {}
    for k, v in here.items():
        if goal_met:
            check(states.get(k) == "available", "%s: %s is not backed up (%s)" % (WHAT, k, states.get(k)))
        if states.get(k) == "available":
            check(got.get(k) == v, "%s: %s is called backed up, and the drives give other contents" % (WHAT, k))


def cut(drive="d0", after=0):
    run("backup", DB, p(drive), cut_after=after)


def begin(what, kind, backed_up, drives=2):
    """W is scanned and on no drive, H is what the cut backup reads."""
    global WHAT
    WHAT = "%s, %s%s" % (what, kind, ", backed up before" if backed_up else "")
    story(WHAT.replace(", ", "-").replace(" ", "_"), drives)
    lab.ENV["BRODALF_AUDIT"] = "1"
    w, h = new_bytes(), new_bytes()
    if backed_up:
        put(F, new_bytes())
    start(kind)
    if drives > 1:
        run("drive", DB, p("d1"), "Blue", *KINDS[kind])
    if backed_up:
        run("backup", DB, p("d0"), "--scan")
    put(F, w)
    run("scan", DB)
    return w, h


def backup(*drives):
    code, out = run("backup", DB, *[p(d) for d in drives or ("d0",)])
    check(code == 0, "%s: the backup" % WHAT, out)
    return out


def goes_on(kind, backed_up, after):
    """With the PC there: what is done to the file between the cut and the scan."""
    w, h = begin("renamed, a new one", kind, backed_up)
    os.rename(p(F), p("Docs/report-old.txt"))
    put(F, h)
    cut(after=after)
    os.makedirs(p("Docs/Done"))
    os.rename(p(F), p("Docs/Done/report.txt"))
    run("scan", DB)
    out = backup()
    check("100%" in out, "%s: all of it" % WHAT, out)
    holds("Docs/report-old.txt", w, [h])
    holds("Docs/Done/report.txt", h)
    safe()

    w, h = begin("undone", kind, backed_up)
    put(F, h)
    cut(after=after)
    put(F, w)
    run("scan", DB)
    run("status", DB)
    backup()
    holds(F, w, [h])
    safe()
    code, out = run("scan", DB)
    check(" 0 new, 0 changed" in out, "%s: the scan after it finds nothing" % WHAT, out)

    w, h = begin("undone, cut again", kind, backed_up)
    put(F, h)
    cut(after=after)
    put(F, w)
    put("Docs/o1.txt", new_bytes())
    run("scan", DB)
    h1 = new_bytes()
    put("Docs/o2.txt", new_bytes())
    run("scan", DB)
    put("Docs/o2.txt", h1)
    cut()
    backup()
    holds(F, w, [h])
    holds("Docs/o2.txt", h1)
    safe()

    w, h = begin("deleted", kind, backed_up)
    put(F, h)
    cut(after=after)
    os.unlink(p(F))
    run("scan", DB)
    backup()
    v = versions(F)
    check(h in [bytes_of(F, n) for n in v], "%s: what was read again can be had" % WHAT, json.dumps(v))
    code, out = lab.run("restore", DB, p("gone"), "--deleted")
    check(tree("gone").get(F) == h, "%s: the deleted file comes back" % WHAT, out)
    safe()

    w, h = begin("another file", kind, backed_up)
    x = new_bytes()
    put(F, h)
    cut(after=after)
    os.unlink(p(F))
    put(F, x)
    run("scan", DB)
    backup()
    holds(F, x, [h])
    safe()

    w, h = begin("another beside", kind, backed_up)
    os.rename(p(F), p("Docs/report-old.txt"))
    put(F, h)
    cut(after=after)
    run("scan", DB)
    backup()
    holds(F, h)
    holds("Docs/report-old.txt", w)
    safe()

    w, h = begin("moved", kind, backed_up)
    put(F, h)
    cut(after=after)
    os.makedirs(p("Pics/b"))
    os.rename(p(F), p("Pics/b/r.txt"))
    run("scan", DB)
    backup()
    holds("Pics/b/r.txt", h)
    safe()

    w, h = begin("not scanned", kind, backed_up)
    put(F, h)
    cut(after=after)
    backup()
    holds(F, h)
    safe()
    h2 = new_bytes()
    put(F, h2)
    run("scan", DB)
    backup()
    holds(F, h2, [h])

    w, h = begin("undone, not scanned", kind, backed_up)
    put(F, h)
    cut(after=after)
    put(F, w)
    backup()
    holds(F, h)  # nothing saw it since
    run("scan", DB)
    backup()
    holds(F, w, [h])
    safe()


def drives(kind):
    """Read again for one drive, and otherwise for another."""
    for first in ("d0", "d1"):
        other = "d1" if first == "d0" else "d0"
        for scanned in (0, 1):
            w, h = begin("two drives, %s first%s" % (first, ", scanned" if scanned else ""), kind, 0)
            h2 = new_bytes()
            put(F, h)
            cut("d0")
            os.rename(p("d0"), p("away0"))
            if scanned:
                put(F, w)
                run("scan", DB)
            put(F, h2)
            cut("d1")
            os.rename(p("d1"), p("away1"))
            os.rename(p("away" + first[1]), p(first))
            run("status", DB)
            os.rename(p("away" + other[1]), p(other))
            backup("d0", "d1")
            holds(F, h2, [h])
            safe()
            put(F, w)
            run("scan", DB)
            backup("d0", "d1")
            holds(F, w, [h, h2])
            safe()

    # Read again for both at once.
    w, h = begin("both at once", kind, 0)
    put(F, h)
    run("backup", DB, p("d0"), p("d1"), cut_after=0)
    put(F, w)
    run("scan", DB)
    backup("d0", "d1")
    holds(F, w, [h])
    safe()


def lost(kind):
    """The database is recovered, or what a drive knows is taken in."""
    for how in ("rename", "undo"):
        # The drive's own copy, from the backup after it or from a second cut one.
        for second_cut in (0, 1):
            w, h = begin("recovered, %s%s" % (how, ", cut again" if second_cut else ""), kind, 0)
            if how == "rename":
                os.rename(p(F), p("Docs/report-old.txt"))
            put(F, h)
            cut()
            if how == "rename":
                os.makedirs(p("Docs/Done"))
                os.rename(p(F), p("Docs/Done/report.txt"))
            else:
                put(F, w)
            run("scan", DB)
            if second_cut:
                cut(after=13)  # those of the first one get their names, and then
            else:
                backup()
            os.unlink(p(DB))
            code, out = lab.run("recover", p("d0"), DB)
            check(code == 0, "%s: recover" % WHAT, out)
            run("scan", DB)
            before = pc_files()
            lab.run("catch-up", DB)
            check(pc_files() == before, "%s: catch-up brings nothing older" % WHAT)
            backup()
            holds("Docs/report-old.txt" if how == "rename" else F, w, [h])
            safe()

        # The other drive knows of the scan after it, and is the one at hand.
        w, h = begin("other drive first, %s" % how, kind, 0)
        if how == "rename":
            os.rename(p(F), p("Docs/report-old.txt"))
        put(F, h)
        cut()
        os.rename(p("d0"), p("away"))
        if how == "rename":
            os.makedirs(p("Docs/Done"))
            os.rename(p(F), p("Docs/Done/report.txt"))
        else:
            put(F, w)
        run("scan", DB)
        backup("d1")
        state = pc_files()
        lab.lose_pc()
        lab.run("recover", p("d1"), DB)
        lab.restore_all()
        check(pc_files() == state, "%s: the restore" % WHAT)
        run("scan", DB)
        os.rename(p("away"), p("d0"))
        run("take-in", DB, p("d0"))
        run("scan", DB)
        lab.run("catch-up", DB)
        check(pc_files() == state, "%s: catch-up brings nothing older" % WHAT)
        backup("d0", "d1")
        holds("Docs/report-old.txt" if how == "rename" else F, w, [h])
        safe()

        # The drive that was cut first: what it has came later than the scan it
        # knows, and before the one that the other drive knows.
        for scan in (0, 1):
            w, h = begin("cut drive first, %s%s" % (how, ", scanned" if scan else ""), kind, 1)
            if how == "rename":
                os.rename(p(F), p("Docs/report-old.txt"))
            put(F, h)
            cut()
            os.rename(p("d0"), p("away"))
            if how == "rename":
                os.makedirs(p("Docs/Done"))
                os.rename(p(F), p("Docs/Done/report.txt"))
            else:
                put(F, w)
            run("scan", DB)
            backup("d1")
            state = pc_files()
            lab.lose_pc()
            os.rename(p("d1"), p("away1"))
            os.rename(p("away"), p("d0"))
            lab.run("recover", p("d0"), DB)
            lab.restore_all()
            check(pc_files().get(F) == h, "%s: it comes back as it was read" % WHAT)
            if scan:
                run("scan", DB)
            os.rename(p("away1"), p("d1"))
            code, out = run("take-in", DB, p("d1"))
            check(code == 0, "%s: take-in" % WHAT, out)
            run("scan", DB)
            code, out = lab.run("catch-up", DB)
            now = pc_files()
            check(all(now.get(k) == v for k, v in state.items()), "%s: catch-up brings each as the lost PC had it last" % WHAT,
                  out + str([k for k in state if now.get(k) != state[k]]))


def moved_root():
    """The root is pointed at an older copy of the folder, which says nothing of
    what the file held last."""
    w, h = begin("root moved", "plain", 1)
    shutil.copytree(p("Docs"), p("Old"))
    w1 = new_bytes()
    put(F, w1)
    run("scan", DB)
    put(F, h)
    cut()
    os.rename(p("Docs"), p("Docs-was"))
    os.rename(p("Old"), p("Docs2"))
    lab.run("root-move", DB, "Docs", p("Docs2"))
    lab.run("scan", DB)
    code, out = lab.run("backup", DB, p("d0"))
    code, out = lab.run("scan", DB)
    code, out = lab.run("catch-up", DB)
    check(tree("Docs2").get("report.txt") == h, "%s: catch-up brings what the backup read" % WHAT, out)


def left_out():
    """A skip rule since: no scan saw what the file holds."""
    w, h = begin("left out", "plain", 1)
    put(F, h)
    cut()
    run("skip", DB, "--root", "Docs", "--add", "/report.txt")
    run("scan", DB)
    backup()
    shutil.rmtree(p("all"), ignore_errors=True)
    code, out = lab.run("restore", DB, p("all"))
    check(tree("all").get(F) == h, "%s: it comes back as the backup read it" % WHAT, out)


def not_read():
    """A scan after it that could not read the file, or list its folder, says
    nothing of what it holds."""
    for what in ("file", "folder"):
        w, h = begin("%s shut" % what, "plain", 1)
        name = "Docs/a shut one/report.txt"
        put(name, w)
        run("scan", DB)
        put(name, h)
        cut()
        x = new_bytes()
        put(name, x)
        code, out = run("scan", DB, env={"LD_PRELOAD": SHUT, "SHUT": "a shut one" + ("/report.txt" if what == "file" else "")})
        check(code == 2, "%s: the scan says so" % WHAT, out)
        run("backup", DB, p("d0"))
        gives = [n for n, v in versions(name).items() if v["restore_gives"]]
        check(len(gives) == 1 and bytes_of(name, gives[0]) == h, "%s: a restore gives what was read last" % WHAT, str(versions(name)))
        code, out = run("need", DB, "--json")
        n = json.loads(out[out.index("{"):])
        check(n["files_could_not_read" if what == "file" else "folders_could_not_read"] == 1, "%s: need still says so" % WHAT, out)
        run("scan", DB)
        backup()
        holds(name, x, [h])
        safe()


def main():
    os.makedirs(lab.WORK, exist_ok=True)
    # All of it with a drive that anyone can read; the ones that need the
    # passphrase take many times as long.
    for kind in KINDS if "--all" in sys.argv else ("plain",):
        for backed_up in (0, 1):
            goes_on(kind, backed_up, 0)
        goes_on(kind, 0, 5)
        drives(kind)
        lost(kind)
    if "--all" not in sys.argv:
        goes_on("hide", 0, 0)
        lost("enc")
    not_read()
    moved_root()
    left_out()
    if lab.failures:
        print("%d failed" % len(lab.failures))
        sys.exit(1)
    print("all passed")


if __name__ == "__main__":
    main()
