#!/usr/bin/env python3
"""A backup is cut off, the PC is lost, and part of a folder is on the new PC
again before BRODALF is: what no drive has in its last version.

- A file whose last contents reached no drive, while an older version is on one:
  recover names it, the catch-up brings the older version, says so and ends
  with 2, as a restore does; no scan takes it for deleted, nor does a drive that
  was not looked into yet hide it. So on plain drives and with hidden names, with
  the version that is brought on two drives, and with one of the same size here.
- One that no drive has in any version is named by recover, need, catch-up and
  restore, until it is put there or the person says that it is gone.
- An older one that is here gives way to a later one on a drive, and one that is
  as late as any on a drive stays, whatever its last version was.
- What the person deleted before does not come back, and stays deleted.
- Another copy of the database that is brought in says the same.
- After a power cut the files the drive was sent last are read before they are
  called whole: one that the drive left as zeros, with the right size and date,
  is named, and copied again. What was too much to read is said, with how to.
- A file on a drive with hidden names that the open database does not know is
  no version of a file: it is named, with the copy of the database that knows it.

r7_u3_back.py <brodalf-cli-hw> <empty work folder>   (Linux: it uses
libkill_at_rename.so, from beside the program)
"""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r7_u1_cut as lab  # noqa: E402  (the same drives, PC and cuts)

from r7_u1_cut import KINDS, PASS, check, copies_of_db, lose_pc, p, pc_files, put, run, start, story, tree  # noqa: E402

DB = "a.brodalf"
# The cut comes with the first file of the backup, once the copy of the database
# is there, and its files are half there.
lab.CUT_ENV = {"KILL_AT_RENAME": "*/BRODALF/", "KILL_AT_RENAME_NOT": "-r0"}


def flat(out):
    return " ".join(out.split())


def some_back(state, names):
    for k in names:
        put(k, state[k])


def cut_story(name, kind, both=False, thesis=b"chapters 1 to 9", later=b"chapters 1 to 10, longer"):
    """The state backed up, and then the thesis edited and a video added whose
    backup is cut off at once."""
    story(name)
    start(kind)
    put("Docs/thesis.txt", b"the plan of it")
    put("Docs/gone.txt", b"deleted before the PC was lost")
    if both:
        run("drive", DB, p("d1"), "Blue", *KINDS[kind])
    drives = [p("d0")] + ([p("d1")] if both else [])
    run("backup", DB, *drives, "--scan")
    put("Docs/thesis.txt", thesis)
    os.unlink(p("Docs/gone.txt"))
    code, out = run("backup", DB, *drives, "--scan")
    check(code == 0, "%s: backup" % name, out)
    good = pc_files()
    put("Docs/thesis.txt", later)
    put("Docs/video.mp4", b"v" * 5000)
    run("backup", DB, p("d0"), "--scan", cut_after=0)
    lose_pc()
    return good


def named(what, out, older=True):
    out = flat(out)
    if older:
        check("Docs/thesis.txt: not here; no drive" in out and "v2 from" in out, "%s: the file with an older version is named" % what, out)
    check("Docs/video.mp4: not here, and it was never backed up" in out, "%s: the one that no drive has is named" % what, out)
    check("gone.txt" not in out, "%s: the deleted one is not wanted" % what, out)


def older_version(kind):
    what = "older, " + kind
    good = cut_story("older-" + kind, kind)
    some_back(good, ["Docs/o0.txt", "Docs/o1.txt", "Docs/o2.txt", "Pics/a/o0.jpg"])
    code, out = run("recover", p("d0"), DB)
    check(code == 0 and " 0 deleted" in out, "%s: recover calls nothing deleted" % what, out)
    named(what + ": recover", out)
    for cmd, want in (("scan", 0), ("need", 2), ("scan", 0)):
        code, out = run(cmd, DB)
        check(code == want, "%s: %s ends with %d" % (what, cmd, want), out)
        named("%s: %s" % (what, cmd), out)
    code, out = run("restore", DB, p("out"))
    check(code == 2 and "Docs/thesis.txt: restored the version from" in out and "Docs/video.mp4 was never backed up" in out, "%s: a restore elsewhere names both" % what, out)
    check(tree("out").get("Docs/thesis.txt") == good["Docs/thesis.txt"], "%s: and gives the older version" % what)
    code, out = run("catch-up", DB)
    check(code == 2 and "thesis.txt: restored the version from" in out and "1 file is here now as an older version" in out, "%s: the catch-up says what it brought" % what, out)
    named(what + ": catch-up", out, older=False)
    check(pc_files() == good, "%s: all that the drive has is here" % what, str(sorted(set(good) ^ set(pc_files()))))
    code, out = run("versions", DB, "Docs", "thesis.txt")
    check("v2   current" in out and "v3" in out, "%s: that is the file's version now, and the newer one is known" % what, out)
    code, out = run("need", DB)
    check(code == 2 and "1 file is not here, and no drive has it" in out, "%s: one is still named" % what, out)
    code, out = run("scan", DB)
    check("thesis" not in out and "0 new, 0 changed, 0 moved or renamed, 0 deleted" in out, "%s: a scan finds nothing new" % what, out)
    code, out = run("catch-up", DB, "--keep")
    code, out = run("scan", DB)
    check("1 deleted" in out and "not here" not in out, "%s: what the person says is gone is deleted" % what, out)
    code, out = run("deleted", DB)
    check("video.mp4" in out and "gone.txt" in out, "%s: and listed so" % what, out)
    code, out = run("need", DB)
    check("not here" not in out, "%s: and not asked about again" % what, out)


def two_drives():
    """The older version is on two drives, and one of them was not looked into."""
    good = cut_story("two", "plain", both=True)
    some_back(good, ["Docs/o0.txt", "Docs/o1.txt", "Docs/o2.txt"])
    os.rename(p("d1"), p("away"))
    code, out = run("recover", p("d0"), DB)
    check("Docs/thesis.txt: not here; no drive is known to have its last contents, v2 from" in flat(out) and "Plug in Blue" in flat(out), "two: recover says that the other drive may have it", out)
    code, out = run("catch-up", DB)
    check(code == 2 and tree("Docs").get("thesis.txt") == good["Docs/thesis.txt"], "two: the older version is there meanwhile", out)
    check("Docs/thesis.txt: an older version is here, and no drive is known to have a later one" in flat(out), "two: and the last one still waited for", out)
    code, out = run("catch-up", DB)
    check(code == 2 and "0 files are up to date now" in out, "two: not brought again", out)
    os.rename(p("away"), p("d1"))
    code, out = run("need", DB)
    check("an older version is here, and no drive has a later one" in flat(out) and "the next scan takes it as it is here" in flat(out), "two: once both are known, none has it", out)
    code, out = run("scan", DB)
    check("Docs/thesis.txt: the older one that is here is taken as it is" in out, "two: and the scan says what it takes", out)
    code, out = run("scan", DB)
    check("thesis" not in out, "two: once", out)


def same_size():
    """The older version that a drive has, and the one here, are as big."""
    good = cut_story("size", "plain", thesis=b"the plan of IT", later=b"the plan or it")
    some_back(good, ["Docs/o0.txt", "Docs/o1.txt", "Docs/o2.txt"])
    put("Docs/thesis.txt", b"the plan of it")
    code, out = run("recover", p("d0"), DB)
    check("Docs/thesis.txt: an older version is here; no drive has its last contents, v2 from" in flat(out), "size: a later one is on the drive", out)
    code, out = run("catch-up", DB)
    check(code == 2 and tree("Docs").get("thesis.txt") == b"the plan of IT", "size: it is brought", out)
    # What is here is what the drive has: it stays.
    good = cut_story("same", "plain")
    some_back(good, ["Docs/o0.txt", "Docs/o1.txt", "Docs/o2.txt", "Docs/thesis.txt"])
    code, out = run("recover", p("d0"), DB)
    check("no drive has a good copy of the last version of Docs/thesis.txt: the older one that is here is taken as it is" in out, "same: said by the scan", out)
    check("Docs/thesis.txt: " not in out.replace("version of Docs/thesis.txt: the older", ""), "same: and nothing waits", out)
    # And one that was never backed up, yet is here, is the file's.
    good = cut_story("newest", "plain")
    some_back(good, ["Docs/o0.txt", "Docs/o1.txt", "Docs/o2.txt"])
    code, out = run("recover", p("d0"), DB)
    put("Docs/thesis.txt", b"chapters 1 to 10, longer")
    code, out = run("catch-up", DB)
    check(tree("Docs").get("thesis.txt") == b"chapters 1 to 10, longer", "newest: what is newer than the drive's stays", out)
    code, out = run("scan", DB)
    check("thesis" not in out, "newest: and is the file as it is known", out)


def brought_in():
    """The database comes from the other drive, and what the one whose backup was
    cut off knows is brought in."""
    good = cut_story("brought", "plain", both=True)
    os.rename(p("d0"), p("away"))
    code, out = run("recover", p("d1"), DB)
    os.rename(p("away"), p("d0"))
    code, out = run("take-in", DB, "Red")
    check(code in (0, 2) and "Docs/thesis.txt: what it held last there was never backed up" in out, "brought in: the older one is named", out)
    code, out = run("restore", DB, p("out"))
    check(code == 2 and "Docs/thesis.txt: restored the version from" in out and "Docs/video.mp4 was never backed up" in out, "brought in: a restore names both", out)
    some_back(good, ["Docs/o0.txt", "Docs/o1.txt", "Docs/o2.txt"])
    code, out = run("catch-up", DB)
    check(code == 2 and tree("Docs") == {k[5:]: v for k, v in good.items() if k.startswith("Docs/")}, "brought in: the catch-up brings what there is", out)
    named("brought in: catch-up", out, older=False)


def zeros_in(path):
    st = os.stat(p(path))
    with open(p(path), "r+b") as f:
        f.write(b"\0" * 512)
    os.utime(p(path), ns=(st.st_atime_ns, st.st_mtime_ns))


def not_written():
    """The drive said that it had written its last files, and had not."""
    lab.HALVE = False
    for how in ("alive", "recovered"):
        story("zeros-" + how)
        for i in range(21):
            put("Docs/p%02d.jpg" % i, os.urandom(3000 + i))
        run("new", DB, p("Docs"))
        run("drive", DB, p("d0"), "Red")
        run("backup", DB, p("d0"), "--scan", cut_after=20)
        there = sorted(k for k in tree("d0") if "/Docs/" in k and k.endswith(".jpg"))
        check(len(there) == 20, "zeros: the backup was cut off with its last name (%d)" % len(there))
        for k in there[-3:]:
            zeros_in("d0/" + k)
        state = tree("Docs")
        if how == "recovered":
            shutil.rmtree(p("Docs"))
            for x in os.listdir(p()):
                if x.startswith(DB):
                    os.unlink(p(x))
            code, out = run("recover", p("d0"), DB)
            check("18 whole files on the drive were not in that copy's list" in out and "3 files" in out and "in the place of Docs/p19.jpg" in out, "zeros: recover tells them", out)
            check("not read yet" not in out, "zeros: all of them were read", out)
            code, out = run("restore", DB, p("out"))
            check(code == 2 and len(tree("out")) == 18 and all(state[k] == v for k, v in tree("out").items()), "zeros: no restore gives a damaged one", out)
            continue
        code, out = run("backup", DB, p("d0"), "--scan")
        check("--unread" in out, "zeros: reading back is advised where nothing was recorded", out)
        check("18 whole files on" in out and "3 copied" in out, "zeros: those are copied again", out)
        code, out = run("verify", DB, p("d0"), "--unread")
        check(code == 0 and "0 damaged, 0 missing" in out, "zeros: what counts reads back right", out)
        code, out = run("restore", DB, p("out"))
        check(tree("out") == state, "zeros: every file comes back", out)
    # More than is read: what was not is said.
    story("much")
    for i in range(4):
        put("Docs/film%d.mp4" % i, os.urandom(1000) * 60000)
    run("new", DB, p("Docs"))
    run("drive", DB, p("d0"), "Red")
    run("backup", DB, p("d0"), "--scan", cut_after=3)
    n = sum(1 for k in tree("d0") if k.endswith(".mp4"))
    for x in os.listdir(p()):
        if x.startswith(DB):
            os.unlink(p(x))
    code, out = run("recover", p("d0"), DB)
    check(n > 2 and "%d file%s of them w" % (n - 2, "" if n == 3 else "s") in out and "not read yet" in out and "verify %s Red --unread" % DB in out, "much: what was not read is said (%d there)" % n, out)
    lab.HALVE = True


def unknown_sealed():
    """An older copy of the database opened, with the passphrase of then."""
    for kind in ("enc", "hide"):
        what = "sealed, " + kind
        story("sealed-" + kind)
        start(kind)
        run("backup", DB, p("d0"), "--scan")
        first, old = pc_files(), copies_of_db("d0")[-1]
        lab.ENV["BRODALF_NEW_PASSPHRASE"] = "another horse"
        run("passphrase", DB)
        lab.ENV["BRODALF_PASSPHRASE"] = "another horse"
        for week in range(9):
            put("Docs/o1.txt", b"week %d " % week * (week + 3))
            put("Docs/o2.txt", b"week %d " % week * (week + 30))
            run("backup", DB, p("d0"), "--scan")
        last = pc_files()
        lose_pc()
        lab.ENV["BRODALF_PASSPHRASE"] = PASS
        code, out = run("recover", p("d0", old), DB)
        said = flat(out)
        check("18 files" in said and "First bring that in: brodalf-cli take-in a.brodalf Red" in said, "%s: what the drive has besides is named" % what, out)
        check("in the place of Docs/o1.txt" in said and "cut off" not in said and "edited" not in said, "%s: with its file, and nothing that is not known" % what, out)
        code, out = run("restore", DB, p("out"))
        check(code == 2 and tree("out") == first, "%s: a restore gives what that copy knew, and ends with 2" % what, out)
        code, out = run("take-in", DB, "Red")
        code, out = run("restore", DB, p("out2"))
        check(code == 0 and tree("out2") == last, "%s: with that brought in, the last version of each" % what, out)


def main():
    older_version("plain")
    older_version("hide")
    two_drives()
    same_size()
    brought_in()
    not_written()
    unknown_sealed()
    if lab.failures:
        sys.exit("%d checks failed" % len(lab.failures))
    print("all right")


if __name__ == "__main__":
    main()
