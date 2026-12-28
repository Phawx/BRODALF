#!/usr/bin/env python3
"""A drive whose folder was renamed on a disk that is still plugged in was
moved, not lost: need and at-risk have it put back, and count it with the
drives there will be then. Nobody is sent to buy a drive in its place; but on
the disk of the files its copies count no more once it is back.

Run as  r12_a2_moved.py <brodalf-cli-hw> <empty work folder>"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import World  # noqa: E402

CLI, WORK = (os.path.abspath(a) for a in sys.argv[1:3])
failures = 0


def says(what, out, has=(), lacks=()):
    global failures
    out = " ".join(out.split())
    for t in has:
        if t not in out:
            failures += 1
            print("FAIL: %s: lacks %r:\n%s\n" % (what, t, out))
    for t in lacks:
        if t in out:
            failures += 1
            print("FAIL: %s: says %r:\n%s\n" % (what, t, out))


class Pc(World):
    """The PC's own disk has a volume number too."""
    def env(self):
        e = super().env()
        return dict(e, BRODALF_TEST_HW=e["BRODALF_TEST_HW"].replace("|VPC|", "|V-PC-1|"))


def made(name, *drives):
    w = Pc(CLI, os.path.join(WORK, name))
    w.write("a.txt", "one\n")
    w.cli("new", w.db, w.p("PC/Home"), code=0)
    w.cli("scan", w.db, code=0)
    for i, d in enumerate(drives):
        w.disk(d, "AB"[i], serial="SERIAL-%d-%s" % (i, d))
        os.makedirs(w.p("mnt", "AB"[i], "Copies"))
        w.cli("drive", w.db, w.p("mnt", "AB"[i], "Copies"), d, code=0)
        w.cli("backup", w.db, d, code=0)
    return w


# The only drive, for a goal of two copies: one more is needed, not two.
w = made("one", "Blue")
w.move("Blue", "Copies", "Old copies")
says("one, need", w.cli("need", w.db, code=2),
     ["was moved or renamed", "put the BRODALF folder back", "once that folder is back, set up 1 drive more"], ["2 drives more"])
says("one, at-risk", w.cli("at-risk", w.db), ["put the BRODALF folder back"], ["set up another drive"])
w.move("Blue", "Old copies", "Copies")
says("one, back", w.cli("need", w.db), ["only 1 of your drives counts: 1 drive more"], ["moved"])

# One of two: with it back there are enough.
w = made("two", "Blue", "Red")
w.cli("need", w.db, code=0)
w.move("Blue", "Copies", "Old copies")
says("two, need", w.cli("need", w.db, code=2), ["put the BRODALF folder back"], ["set up", "drive more"])
# A new file: Red takes it, and Blue once it is back.
w.write("b.txt", "two\n")
w.cli("scan", w.db, code=0)
says("two, a new file", w.cli("need", w.db, code=2), ["Red", "only the drive whose folder was moved can take"], ["set up another drive"])

# On the disk of the files: its copies would not count there either.
w = made("same")
os.makedirs(w.p("Copies"))
w.cli("drive", w.db, w.p("Copies"), "Blue", code=0)
w.cli("backup", w.db, "Blue")
os.rename(w.p("Copies"), w.p("Old copies"))
says("same disk, need", w.cli("need", w.db, code=2), ["was moved or renamed"], ["count again then", "once that folder is back"])

print("%d wrong" % failures)
sys.exit(1 if failures else 0)
