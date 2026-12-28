#!/usr/bin/env python3
"""Files encrypted under other names, or in small pieces, too few to be warned of; and what looks like that and is not.

names     an attack gives random names, random ones without an ending, or an ending of its own in the
          place of the old one: the plain restore says so and ends with 2, --before-change brings every
          file as it was and leaves the others out, and no list calls the originals deleted by the person;
          the same on this PC and on a new one, weeks later too
waves     two files, then others weeks later with the same ending: one hand
pieces    64 of every 192 bytes, of texts and tables, office files, photos, or all of them
kept      random names with the old endings
ordinary  what a person does: nothing is said, and --before-change takes nothing back

Run as  r13_c2_names.py <brodalf-cli-hw> <empty work folder> [case]... [--keep]
"""
import os
import re
import shutil
import sys

from r9_x3_world import PC, Wrong, contents, expect, same, tree

ARGS = [a for a in sys.argv[1:] if not a.startswith("-")]
KEEP = "--keep" in sys.argv
CLI, WORK = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1])
SAYS = re.compile(r"look(?:s)? encrypted|ransomware")
TYPES = ("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv")


def begin(name, n=110, types=TYPES, size=1500):
    pc = PC(CLI, WORK, name)
    pc.fill(n, types=types, make=lambda r, ext: contents(r, ext, int(size * r.uniform(0.7, 1.4))))
    return pc


def backed(pc):
    pc.begin()
    backup(pc)
    pc.days(9)
    pc.write("d1/letter.txt", contents(pc.r, "txt"))
    backup(pc)
    pc.days(9)
    good = tree(pc.docs)
    files = sorted(p for p in good if p[0] == "d")
    pc.r.shuffle(files)
    return good, files


def backup(pc):
    pc.run("backup", pc.db, "--plugged", "--scan")


def both(pc, check):
    """On this PC, and on a new one with what a drive has."""
    check("this PC")
    pc.lose_pc()
    pc.run("recover", pc.at["Red"], pc.db, ok=(0, 2))
    check("a new PC")


def undone(pc, good, enc, went=0):
    def check(where):
        got, said = pc.restored()
        expect("%s: the plain restore says what it brings, and ends with 2 (exit %d)" % (where, pc.code), pc.code == 2 and SAYS.search(said))
        expect("%s: the originals are not called deleted" % where, "deleted from their folders before" not in said and "deleted from its folder before" not in said)
        if went:
            expect("%s: but gone as those came" % where, "%d files gone from their folders as the new files came" % went in said)
            said = pc.run("deleted", pc.db)
            expect("%s: deleted says the same" % where, "%d files are gone from their folders as new files came" % went in said)
        got, said = pc.restored("--before-change")
        same("%s, --before-change" % where, good, got)
        for p in tree(pc.docs) if where == "this PC" else ():
            if p not in good:
                expect("%s: %s is named as left out" % (where, p), re.search(re.escape(p) + r"(?![\w.])", said))
        said = pc.run("changed", pc.db)
        expect("%s: nor in changed" % where, "deleted from their folders" not in said)
        said += pc.run("status", pc.db) + pc.run("need", pc.db, ok=(0, 2))
        if len(enc) >= 10:
            expect("%s: changed, status and need speak of it" % where, len(re.findall("look encrypted", said)) >= 3)
    both(pc, check)


def rename(pc, files, how, end=".lk1", data=None):
    enc = []
    for p in files:
        with open(os.path.join(pc.docs, p), "rb") as f:
            was = f.read()
        top, name = os.path.split(p)
        q = {"random": pc.r.randbytes(6).hex() + end, "bare": pc.r.randbytes(12).hex(), "replace": name.rsplit(".", 1)[0] + end, "kept": pc.r.randbytes(6).hex() + "." + name.rsplit(".", 1)[-1]}[how]
        pc.write(os.path.join(top, q), data(pc.r, was) if data else pc.r.randbytes(len(was) + 16))
        os.remove(os.path.join(pc.docs, p))
        enc.append(os.path.join(top, q))
    return enc


def pieces(r, was, piece=64, keep=128, every=3):
    data = bytearray(was)
    for i in range(keep, len(was), piece * every):
        data[i:i + piece] = r.randbytes(len(was[i:i + piece]))
    return bytes(data)


def names(how, n):
    pc = begin("names-%s-%d" % (how, n))
    good, files = backed(pc)
    enc = rename(pc, files[:n], how)
    backup(pc)
    for _ in range(2 if n > 6 else 0):  # and weeks go by
        pc.days(20)
        good["d2/later.txt"] = contents(pc.r, "txt")
        pc.write("d2/later.txt", good["d2/later.txt"])
        backup(pc)
    undone(pc, good, enc, n)


def waves():
    pc = begin("waves")
    good, files = backed(pc)
    enc = rename(pc, files[:2], "random")
    backup(pc)
    for _ in range(2):
        pc.days(12)
        backup(pc)
    enc += rename(pc, files[2:16], "random")
    backup(pc)
    undone(pc, good, enc, 16)


def small(types, n, size=1500, keep=128, how=None):
    pc = begin("pieces-%s-%d-%d%s" % ("-".join(types), size, keep, how or ""), types=types, size=size)
    good, files = backed(pc)
    for p in files[:n] if not how else ():
        pc.write(p, pieces(pc.r, good[p], keep=keep))
    if how:
        rename(pc, files[:n], how, data=lambda r, was: pieces(r, was, keep=keep))
    backup(pc)
    undone(pc, good, files[:n])


# ---- ordinary work: (what is there before, what is done) ------------------------------
def swap(ends, to, make, n=12):
    def do(pc):
        files = sorted(p for p in tree(pc.docs) if p.endswith(ends) and p[0] == "d")
        for p in files[:n]:
            pc.write(p.rsplit(".", 1)[0] + "." + to, make(pc.r))
            os.remove(os.path.join(pc.docs, p))
    return None, do


def folder(name, what, n=30, out=12, also=0):
    """A cache, thumbnails, a program's own files: some go, others come."""
    def before(pc):
        for _ in range(n):
            pc.write("%s/%s" % (name, what[0](pc.r)), what[1](pc.r))

    def do(pc):
        for p in sorted(p for p in tree(pc.docs) if p.startswith(name + "/"))[:out]:
            os.remove(os.path.join(pc.docs, p))
        for p in sorted(p for p in tree(pc.docs) if p.endswith(".txt") and p[0] == "d")[:also]:
            os.remove(os.path.join(pc.docs, p))
        for _ in range(out):
            pc.write("%s/%s" % (name, what[0](pc.r)), what[1](pc.r))
    return before, do


def vault(conf, name):
    def do(pc):
        pc.write("Vault/" + conf, b"{}")
        for p in sorted(p for p in tree(pc.docs) if p[0] == "d")[:12]:
            pc.write("Vault/" + name(pc.r), pc.r.randbytes(2600))
            os.remove(os.path.join(pc.docs, p))
    return None, do


def resave(ends):
    def do(pc):
        for p in sorted(p for p in tree(pc.docs) if p.endswith(ends) and p[0] == "d")[:12]:
            pc.write(p, contents(pc.r, p.rsplit(".", 1)[1]))
    return None, do


def text_as(code):
    def do(pc):
        for p in sorted(p for p in tree(pc.docs) if p.endswith(".txt") and p[0] == "d")[:12]:
            with open(os.path.join(pc.docs, p), "rb") as f:
                pc.write(p, f.read().decode().encode(code))
    return None, do


def rotated(pc_before, name, end):
    def before(pc):
        for i in range(8):
            pc.write("App/%s-%02d%s" % (name, i, end), pc.r.randbytes(4000))

    def do(pc):
        for i in range(8):
            os.remove(os.path.join(pc.docs, "App/%s-%02d%s" % (name, i, end)))
            pc.write("App/%s-%02d%s" % (name, i + 8, end), pc.r.randbytes(4000))
        for p in sorted(p for p in tree(pc.docs) if p[0] == "d")[:5]:
            os.remove(os.path.join(pc.docs, p))
    return before, do


def camera():
    """Other photos from the card in the place of those of the last trip, one of them damaged."""
    def put(pc, at):
        for i in range(at, at + 9):
            pc.write("Trip/IMG_%04d.%s" % (i, "heic" if i % 3 else "jpg"), contents(pc.r, "heic" if i % 3 else "jpg", 6000))

    def do(pc):
        for p in tree(pc.docs):
            if p.startswith("Trip/"):
                os.remove(os.path.join(pc.docs, p))
        put(pc, 2140)
        pc.write("Trip/IMG_2142.jpg", contents(pc.r, "jpg", 6000)[:700] + pc.r.randbytes(5000))
    return lambda pc: put(pc, 1090), do


def downloads(end, n):
    def before(pc):
        for i in range(14):
            ext = pc.r.choice(TYPES)
            pc.write("Downloads/x%d.%s" % (i, ext), contents(pc.r, ext, 6000))

    def do(pc):
        for p in sorted(p for p in tree(pc.docs) if p.startswith("Downloads/"))[:7]:
            os.remove(os.path.join(pc.docs, p))
        for _ in range(n):
            pc.write("Downloads/%s%s" % (pc.r.randbytes(6).hex(), end), contents(pc.r, end[1:]) if end[1:] in TYPES + ("mp4", "zip") else pc.r.randbytes(pc.r.randrange(15000, 90000)))
    return before, do


web = lambda r: r.choice((lambda: r.randbytes(3000), lambda: contents(r, "jpg"), lambda: contents(r, "txt"), lambda: contents(r, "png"), lambda: contents(r, "gz")))()
GPG = lambda r: b"\x8c\x0d\x04\x09\x03\x08" + r.randbytes(1200)
ORDINARY = {
    "gpg": swap((".txt", ".docx"), "gpg", GPG), "age": swap((".txt", ".pdf"), "age", lambda r: b"age-encryption.org/v1\n-> scrypt 9TfbCYNEW5BaV9tjkCrPYg 18\nIQxKCTpwHiHbDnAnn7kVRBMrMb0RWNJ1qGj7uH2x5hw\n---\n" + r.randbytes(900)),
    "aescrypt": swap((".txt", ".docx"), "aes", lambda r: b"AES\2\0" + r.randbytes(1500)), "zip": swap((".txt", ".csv"), "zip", lambda r: contents(r, "zip")),
    "heic-jpg": swap((".heic",), "jpg", lambda r: contents(r, "jpg")), "jpg-png": swap((".jpg",), "png", lambda r: contents(r, "png")), "docx-pdf": swap((".docx",), "pdf", lambda r: contents(r, "pdf")),
    "pdf-djvu": swap((".pdf",), "djvu", lambda r: b"AT&TFORM\0\0\x20\0DJVUINFO\0\0\0\x0a" + r.randbytes(5000)), "own-format": swap((".txt", ".csv"), "notesx", lambda r: contents(r, "sav")),
    "cryptomator": vault("vault.cryptomator", lambda r: "d/%s/%s.c9r" % (r.randbytes(1).hex(), r.randbytes(15).hex())), "gocryptfs": vault("gocryptfs.conf", lambda r: "".join(r.choice("abcdefXYZ-_0123") for _ in range(22))),
    "office": resave((".docx", ".pdf")), "photos": resave((".jpg", ".png")), "utf-16": text_as("utf-16"), "latin-1": text_as("latin-1"),
    "cache": folder("Cache", (lambda r: r.randbytes(20).hex().upper(), web), also=5), "thumbnails": folder("Thumbs", (lambda r: r.randbytes(16).hex() + ".png", lambda r: contents(r, "png"))),
    "git": folder("p/.git/objects", (lambda r: r.randbytes(19).hex(), lambda r: contents(r, "obj")), also=4), "music": folder("Music", (lambda r: r.randbytes(20).hex() + ".file", lambda r: r.randbytes(5000)), also=4),
    "chat-backups": rotated(None, "msgstore", ".db.crypt15"), "backup-set": rotated(None, "set", ".dblock"),
    "camera": camera(), "downloads-mp4": downloads(".mp4", 6), "downloads-firmware": downloads(".fwu", 3), "downloads-not-done": downloads(".!ut", 4),
}


def ordinary(name):
    before, do = ORDINARY[name]
    pc = begin("ordinary-" + name, types=TYPES + ("heic",))
    if before:
        before(pc)
    backed(pc)
    do(pc)
    now = tree(pc.docs)
    backup(pc)

    def check(where):
        got, said = pc.restored()
        expect("%s: the restore ends with 0 and says nothing of it (exit %d)" % (where, pc.code), pc.code == 0 and not SAYS.search(said))
        same("%s, the plain restore" % where, now, got)
        got, said = pc.restored("--before-change")
        same("%s, --before-change takes nothing back" % where, now, got)
        expect("%s: nor do status and the lists" % where, not SAYS.search(pc.run("status", pc.db) + pc.run("changed", pc.db) + pc.run("deleted", pc.db) + pc.run("need", pc.db, ok=(0, 2))))
    both(pc, check)


CASES = {}
for how in ("random", "bare", "replace"):
    for n in (5, 20):
        CASES["names-%s-%d" % (how, n)] = lambda how=how, n=n: names(how, n)
CASES["kept"] = lambda: small(TYPES, 20, how="kept", keep=0)
CASES["kept-parts"] = lambda: small(("docx", "zip", "pdf", "mp4", "heic", "xlsx", "csv"), 10, 4000, how="kept", keep=512)  # most of them look like what they were
CASES["waves"] = waves
CASES["pieces-all"] = lambda: small(("txt", "csv", "docx", "jpg"), 26)
CASES["pieces-texts"] = lambda: small(("txt", "csv", "c"), 8, 6000, 0)
CASES["pieces-photos"] = lambda: small(("jpg",), 12, 4000)
CASES["pieces-office"] = lambda: small(("docx", "xlsx"), 12, 9000)
CASES["pieces-replace"] = lambda: small(("txt", "jpg", "docx"), 14, 4000, 0, "replace")
for name in ORDINARY:
    CASES["ordinary-" + name] = lambda name=name: ordinary(name)


def main():
    os.makedirs(WORK, exist_ok=True)
    wrong = 0
    for name in ARGS[2:] or CASES:
        try:
            CASES[name]()
            print("ok   " + name, flush=True)
        except Wrong as e:
            wrong += 1
            print("FAIL %s: %s" % (name, e), flush=True)
    if not KEEP and not wrong:
        shutil.rmtree(WORK, ignore_errors=True)
    print("%d wrong" % wrong)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
