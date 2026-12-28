#!/usr/bin/env python3
"""Random lives with a person's own work and attacks mixed, and a restore looked at after every step.

The person works, converts, packs and encrypts files of their own, moves, renames and deletes some, gets
others, has caches and a vault. Now and then something else encrypts files (made-up ones: random bytes are
written over them): in place, under an ending of its own behind the name or in the place of the old ending,
or under random names; the whole file, its beginning, or pieces from 16 bytes to 64 KB, with and without
the first bytes left; 1 to 40 of 100 files at a time, in waves, in one of two backup roots or both, while a
drive is away or a backup runs. The backup is refused, or the person says yes, or nobody is asked.

After each step, a plain restore and one with --before-change, and the same from a database recovered from a
drive, as on a new PC:
 - without an attack nothing is said and nothing is taken back;
 - once four files or more were hit at once, of which that can be told, the plain restore says so and ends with 2;
 - --before-change brings each file as the person had it last, or names it;
 - both PCs bring the same and end alike.

Run as  r13_c2_stories.py <brodalf-cli-hw> <empty work folder> [seed or from-to]... [--keep] [-v]
"""
import os
import random
import re
import shutil
import sys

from r9_x3_world import PC, Wrong, contents, tree

ARGS = [a for a in sys.argv[1:] if not a.startswith("-")]
KEEP, LOUD = "--keep" in sys.argv, "-v" in sys.argv
CLI, WORK = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1])
SAYS = re.compile(r"encrypted|ransomware")
NOTE = re.compile(r"[a-f0-9]{8}")
TYPES = ("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv", "xlsx", "mp4", "zip", "sav", "heic")
CAN_TELL = (".txt", ".jpg", ".docx", ".mp3", ".c", ".png", ".csv", ".xlsx", ".zip")


class Life:
    def __init__(self, seed):
        pc = self.pc = PC(CLI, WORK, "s%d" % seed, seed=seed)
        self.r = random.Random("r13_c2 %d" % seed)
        self.seed, self.story, self.n = seed, [], 0
        shutil.rmtree(pc.docs)
        pc.docs = pc.p("pc/all")
        self.hit = {}      # path a file had -> what it holds is encrypted, or it went for one that is
        self.enc = set()   # contents that an attack left
        self.unseen = set() # paths of those of files that no scan had seen before
        self.yes = False   # the person said that a change was right
        self.asked = False # a backup is refused, and nobody has answered
        self.odd = 0       # the person's own encryption that BRODALF speaks of
        self.good = {}
        self.marks = []

    # ---- the person -------------------------------------------------------------
    def begin(self):
        pc, r = self.pc, self.r
        for i in range(r.choice((60, 90, 130))):
            ext = r.choice(TYPES)
            self.new("%s/d%d/f%d.%s" % (("Docs", "Photos")[ext in ("jpg", "png", "heic", "mp4")], r.randrange(6), i, ext))
        for i in range(12):
            pc.write("Docs/Cache/" + pc.r.randbytes(20).hex(), self.web())
        for i in range(8):
            self.new("Docs/Downloads/x%d.%s" % (i, r.choice(TYPES)))
        for d in ("Docs", "Photos"):
            os.makedirs(os.path.join(pc.docs, d), exist_ok=True)
        pc.run("new", pc.db, os.path.join(pc.docs, "Docs"), os.path.join(pc.docs, "Photos"))
        pc.run("option", pc.db, "reserve_mb", "1")
        for d in ("Red", "Blue"):
            pc.run("drive", pc.db, pc.at[d], d, "--new")
        self.good = tree(pc.docs)

    def web(self):
        return self.r.choice((lambda: self.pc.r.randbytes(3000), lambda: contents(self.pc.r, "jpg"), lambda: contents(self.pc.r, "txt"), lambda: contents(self.pc.r, "png")))()

    def new(self, rel):
        r = self.r
        self.pc.write(rel, contents(self.pc.r, rel.rsplit(".", 1)[1], int(r.choice((700, 1500, 1500, 4000, 9000, 40000)) * r.uniform(0.7, 1.4))))

    def gone(self, rel):
        os.remove(os.path.join(self.pc.docs, rel))

    def whole(self, *ends):
        """The files that nothing encrypted."""
        out = [p for p, b in sorted(tree(self.pc.docs).items()) if b not in self.enc and p in self.good and "/Cache/" not in p and (not ends or p.endswith(ends))]
        self.r.shuffle(out)
        return out

    def own(self):
        r, pc = self.r, self.pc
        before = tree(pc.docs)
        what = r.choice(("edit",) * 5 + ("new", "tidy", "convert", "photos", "gpg", "zip", "vault", "cache", "cache", "downloads", "rename", "movefolder", "resave", "app", "tidyfolder"))
        few = r.randrange(3, 9)
        if what == "edit":
            for p in self.whole()[:few]:
                self.new(p)
        elif what == "resave":
            for p in self.whole(*r.choice(((".docx", ".xlsx"), (".jpg", ".png"), (".pdf",))))[:few]:
                self.new(p)
        elif what == "new":
            for i in range(few):
                self.new("Docs/d%d/n%d_%d.%s" % (r.randrange(6), self.n, i, r.choice(TYPES)))
        elif what == "tidy":
            for p in self.whole()[:few]:
                self.gone(p)
        elif what == "tidyfolder":
            top = r.choice(self.whole()).rsplit("/", 1)[0]
            for p in [p for p in self.whole() if p.startswith(top + "/")][:12]:
                self.gone(p)
        elif what in ("convert", "photos"):
            of, to = (".heic", "jpg") if what == "photos" else r.choice(((".jpg", "png"), (".png", "jpg"), (".docx", "pdf"), (".csv", "xlsx"), (".txt", "docx")))
            for p in self.whole(of)[:few]:
                if p.rsplit(".", 1)[0] + "." + to not in before:
                    self.new(p.rsplit(".", 1)[0] + "." + to)
                    self.gone(p)
        elif what == "gpg":  # in the place of the ending
            for p in self.whole()[:few]:
                q = p.rsplit(".", 1)[0] + r.choice((".gpg",))
                if q not in before:
                    pc.write(q, b"\x8c\x0d\x04\x09\x03\x08" + pc.r.randbytes(900))
                    self.gone(p)
        elif what == "zip":
            for p in self.whole()[:few]:
                self.gone(p)
            self.new("Docs/old%d.zip" % self.n)
        elif what == "vault":
            pc.write("Docs/Vault/vault.cryptomator", b"eyJraWQiOiJtYXN0ZXJrZXlmaWxlOm1hc3RlcmtleS5jcnlwdG9tYXRvciJ9")
            for p in self.whole()[:few]:
                pc.write("Docs/Vault/d/%s/%s.c9r" % (pc.r.randbytes(1).hex(), pc.r.randbytes(16).hex()), pc.r.randbytes(2500))
                self.gone(p)
        elif what == "cache":
            old = [p for p in before if "/Cache/" in p and before[p] not in self.enc]
            for p in r.sample(old, min(few, len(old))):
                self.gone(p)
            for _ in range(few):
                pc.write("Docs/Cache/" + pc.r.randbytes(20).hex(), self.web())
        elif what == "downloads":
            for p in [p for p in self.whole() if "/Downloads/" in p][:few]:
                self.gone(p)
            for _ in range(few):
                self.new("Docs/Downloads/%s.%s" % (pc.r.randbytes(5).hex(), r.choice(TYPES)))
        elif what == "rename":
            for i, p in enumerate(self.whole(".jpg", ".mp3")[:few]):
                q = "%s/2026_%d_%d.%s" % (os.path.dirname(p), self.n, i, p.rsplit(".", 1)[1])
                os.rename(os.path.join(pc.docs, p), os.path.join(pc.docs, q))
        elif what == "movefolder":
            top = r.choice(self.whole()).rsplit("/", 1)[0]
            if top.count("/"):
                os.rename(os.path.join(pc.docs, top), os.path.join(pc.docs, "%s_m%d" % (top, self.n)))
                move = lambda p: "%s_m%d%s" % (top, self.n, p[len(top):]) if p.startswith(top + "/") else p
                self.good = {move(p): b for p, b in self.good.items()}
                self.hit = {move(p): b for p, b in self.hit.items()}
                before = {move(p): b for p, b in before.items()}
                self.unseen |= {move(p) for p in self.unseen}
                self.few |= {move(p) for p in self.few}
                self.unsaved = {move(p): b for p, b in self.unsaved.items()}
        elif what == "app":
            for i in range(few):
                pc.write("Docs/App/res%d_%d.pak" % (self.n, i), bytes(120) + pc.r.randbytes(3000))
        now = tree(pc.docs)
        for p in before:
            if p not in now:
                self.good.pop(p, None)
        for p, b in now.items():
            if before.get(p) != b:
                self.good[p] = b
        return what

    # ---- what encrypts ----------------------------------------------------------
    def wave(self, how, piece, keep, share, only):
        pc, r = self.pc, self.r
        files = [p for p in self.whole() if not only or p.startswith(only)]
        files = files[:max(1, int(len(files) * share))]
        sure = 0
        for p in files:
            with open(os.path.join(pc.docs, p), "rb") as f:
                was = f.read()
            if piece < 0:
                data = pc.r.randbytes(len(was) + 16) if len(was) > 32 else pc.r.randbytes(600)
            else:
                data = bytearray(was)
                for i in range(keep, len(was), piece * (3 if piece <= 64 else 2)):
                    data[i:i + piece] = pc.r.randbytes(len(was[i:i + piece]))
                data = bytes(data)
            if data == was:
                continue
            top, name = os.path.split(p)
            q = {"inplace": p, "add": p + self.end, "replace": "%s/%s%s" % (top, name.rsplit(".", 1)[0], self.end), "random": "%s/%s%s" % (top, pc.r.randbytes(8).hex(), self.end),
                 "bare": "%s/%s" % (top, pc.r.randbytes(8).hex()), "kept": "%s/%s.%s" % (top, pc.r.randbytes(8).hex(), name.rsplit(".", 1)[-1])}[how]
            pc.write(q, data)
            if q != p:
                self.gone(p)
            self.enc.add(data)
            # What no scan saw nobody can bring: what the file held at the last one, if it was there.
            if self.seen.get(p) != was:
                self.unseen.add(q)
                self.good.pop(p, None)
                if p in self.seen and self.seen[p] not in self.enc:
                    self.good[p] = self.seen[p]
            self.hit[p] = q
            sure += p.endswith(CAN_TELL) and len(was) > 1000 and piece != 65536 and (keep < 4096 or len(was) > 9000)
            if len(files) < 4 and how in ("inplace", "bare", "kept"):
                self.few |= {p, q}
        self.told |= sure > 3
        return len(files)

    # ---- the looks at it --------------------------------------------------------
    def restore(self, db, *more):
        pc, size = self.pc, os.path.getsize(self.pc.p("log")) if os.path.exists(self.pc.p("log")) else 0
        self.n += 1
        to = pc.p("out%d" % self.n)
        said = pc.run("restore", db, to, *more, ok=(0, 1, 2))
        code = pc.code
        got = tree(to) if os.path.isdir(to) else {}
        shutil.rmtree(to, ignore_errors=True)
        with open(pc.p("log"), "rb") as f:
            f.seek(size)
            log = f.read().decode("utf-8", "replace")
        return got, said, code, log.replace("\\", "/")

    def look(self, known):
        """known: what the last scan found."""
        pc, bad = self.pc, []
        two = [(pc.db, "")]
        if not self.asked and self.on_red:
            other = pc.p("tmp/new%d.brodalf" % self.n)
            os.makedirs(pc.p("tmp"), exist_ok=True)
            pc.run("recover", pc.at["Red"], other, ok=(0, 2))
            two.append((other, "new PC: "))
        ways = []
        for db, where in two:
            plain, said, code, log = self.restore(db)
            back, said2, code2, log2 = self.restore(db, "--before-change")
            ways.append((plain, code, back, code2))
            spoken = bool(SAYS.search(said))
            if not self.hit:
                if (spoken or code) and not self.odd and not self.yes:  # of a change that was asked about it speaks
                    bad.append(where + "the plain restore speaks of the person's own work (exit %d)" % code)
                if back != plain and not self.yes:
                    bad.append(where + "--before-change takes the person's own work back: %s" % ", ".join(sorted(p for p in set(back) | set(plain) if back.get(p) != plain.get(p))[:5]))
                if plain != known:
                    bad.append(where + "the plain restore is not as it was: %s" % ", ".join(sorted(p for p in set(known) | set(plain) if known.get(p) != plain.get(p))[:5]))
                continue
            if not self.told:
                continue
            if any(b in self.enc for b in plain.values()) and not (spoken and (code == 2 or self.yes)):
                bad.append(where + "the plain restore brings %d encrypted files, exit %d, and says %s" % (sum(b in self.enc for b in plain.values()), code, "so" if spoken else "nothing"))
            words = said2 + log2
            brought = set(back.values())  # a folder may have got another name since
            for p, b in sorted(self.good.items()):
                if back.get(p) != b and b not in brought and p not in self.few and not self.named(p, words) and not (p in self.unsaved and self.unsaved[p] == b):
                    bad.append("%s--before-change: %s %s, and not a word (exit %d)" % (where, p, "is encrypted" if back.get(p) in self.enc else "is not in it" if p not in back else "is another version", code2))
            for p, b in sorted(back.items()):
                if b in self.enc and p not in self.unseen and p not in self.few and not self.named(p, words) and not any(self.named(o, words) for o, q in self.hit.items() if q == p):
                    bad.append(where + "--before-change brings %s, which is encrypted, and not a word" % p)
        if len(ways) == 2 and ways[0] != ways[1]:
            bad.append("another PC restores otherwise: plain %s, before the change %s; exits %s and %s" % (ways[0][0] == ways[1][0], ways[0][2] == ways[1][2], ways[0][1::2], ways[1][1::2]))
        if bad:
            raise Wrong("\n     ".join(["after: " + "; ".join(self.story)] + bad[:8]))

    @staticmethod
    def named(path, words):
        # Or by the name its folder had then.
        return any(re.search(re.escape(p) + r"(?![\w.])", words) for p in (path, re.sub(r"_m\d+(?=/)", "", path)))

    def backup(self, yes, scan=True):
        pc = self.pc
        out = pc.run("backup", pc.db, "--plugged", *(["--scan"] if scan else []), ok=(0, 2, 5))
        held = "is there, but" in out
        self.asked = pc.code == 5 or (yes and "--accept-changes" in out)  # or one drive of two is
        if self.asked and yes:
            self.yes = True
            pc.run("backup", pc.db, "--plugged", "--accept-changes", ok=(0, 2, 5))
            self.asked = pc.code == 5
        return held

    def live(self):
        pc, r = self.pc, self.r
        self.begin()
        self.unsaved, self.on_red = {}, True
        self.told = False  # a wave hit more than three files of which it can be told
        self.few = set()   # files of waves of up to three, with nothing in common with others: no word is promised of those
        self.backup(True)
        self.seen = tree(pc.docs)
        attack, waves = None, 0
        for step in range(r.randrange(4, 9)):
            pc.days(r.choice((0.2, 1, 2, 4, 9, 15)))
            self.n += 1
            if waves == 0 and (r.random() < 0.3 or step == 3) and not attack:
                waves = r.choice((1, 1, 2, 3))
                self.end = r.choice((".lk1", ".locked", ".x3f9a", ".WNCR", ".enc", ".crypt"))
                attack = (r.choice(("inplace", "inplace", "add", "replace", "replace", "random", "random", "bare", "kept")), r.choice((-1, -1, 16, 64, 64, 256, 1024, 4096, 65536)), r.choice((0, 0, 128, 512, 4096)),
                          r.choice((None, None, None, "Docs", "Photos")))
            line, meanwhile = [], False
            if waves:
                waves -= 1
                share = r.choice((0.01, 0.03, 0.06, 0.1, 0.15, 0.22, 0.4))
                if r.random() < 0.3:
                    line.append(self.own())
                meanwhile = r.random() < 0.12
                if meanwhile:
                    pc.run("scan", pc.db, ok=(0, 2))
                    self.seen = tree(pc.docs)
                n = self.wave(attack[0], attack[1], attack[2], share, attack[3])
                line.append("ATTACK %s piece %d keep %d on %d%s" % (attack[0], attack[1], attack[2], n, " during a backup" if meanwhile else ""))
                # Pieces of 64 KB in small files leave them as they were; and of the first bytes alone.
            else:
                line.append(self.own())
            if r.random() < 0.2 and os.path.exists(pc.at["Blue"]):
                pc.away("Blue")
                line.append("Blue away")
            elif not os.path.exists(pc.at["Blue"]) and r.random() < 0.6:
                pc.back("Blue")
                line.append("Blue back")
            yes = r.random() < 0.6 or not self.hit
            held = self.backup(yes, scan=not meanwhile)
            if meanwhile:
                pc.days(0.1)
                held |= self.backup(yes)
            if held:
                self.story.append("a folder held back")
                return
            line.append("refused" if self.asked else "backed up")
            self.on_red = not self.asked
            self.story.append(" + ".join(line))
            known = self.seen = tree(pc.docs)
            if self.asked:
                # What no drive has yet, as the person had it.
                for p, b in known.items():
                    if b not in self.enc and self.good.get(p) == b:
                        self.unsaved[p] = b
            else:
                self.unsaved = {}
            self.look(known)
            if self.asked and not yes:
                return


def one(seed):
    life = Life(seed)
    try:
        life.live()
    except Wrong as e:
        with open(life.pc.p("story.log"), "w", encoding="utf-8") as f:
            f.write("\n".join(life.pc.log))
        print("FAIL %d: %s" % (seed, e), flush=True)
        return False
    if LOUD:
        print("ok   %d: %s" % (seed, "; ".join(life.story)), flush=True)
    if not KEEP:
        shutil.rmtree(life.pc.t, ignore_errors=True)
    return True


def main():
    os.makedirs(WORK, exist_ok=True)
    seeds = []
    for a in ARGS[2:] or ["1-24"]:
        lo, _, hi = a.partition("-")
        seeds += range(int(lo), int(hi or lo) + 1)
    wrong = [s for s in seeds if not one(s)]
    print("%d lives, %d wrong%s" % (len(seeds), len(wrong), ": %s" % wrong if wrong else ""))
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
