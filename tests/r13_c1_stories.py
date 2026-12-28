#!/usr/bin/env python3
"""Random stories of drives that a person copies whole to other disks, by hand or
as an image, now or from an older one, and then uses whichever is at hand:
plugged in one at a time, together, at other letters; formatted, lost, copied
again, made a drive of its own, with a BRODALF folder on a drive that has one
(tests/r13_c1_world.py).

After every step the program's word is held against the bytes on all disks:

 - what a disk has that was recorded on it is never called gone, and drives says
   that it is on that disk alone if no drive has it;
 - no file is said to be backed up more often than there are drives that have it
   on the disk that is the drive now;
 - a restore gives back every file that a disk plugged in has, whichever it is;
 - a backup ends with 0 only if every file is on the drive, and that counts;
 - nothing is taken off a disk or written over.

At the end the PC is lost: from one of the disks alone, or with all plugged in,
everything they have comes back.

Run as  r13_c1_stories.py <brodalf-cli-hw> <empty work folder> [first seed, end] [--keep]"""
import os
import random
import re
import shutil
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r13_c1_world import CloneWorld, Wrong  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
SEEDS = range(NUMS[0], NUMS[1]) if len(NUMS) > 1 else range(12)
LETTERS = "ABCDEFGH"


class Story:
    def __init__(self, seed):
        self.r = random.Random(seed)
        kind = self.r.choice(["plain"] * 4 + ["sealed", "sealed", "hidden"])
        self.w = CloneWorld(CLI, os.path.join(WORK, "s%d" % seed), kind)
        self.hist = {}   # path: its contents as scanned, oldest first
        self.main = {}   # drive ID: the disk that is the drive now
        self.was = {}    # drive ID: disks that were the drive once
        self.rec = {}    # (disk, drive ID): the contents recorded there
        self.label = {}  # drive ID: name
        self.away = set()  # disks changed while the program could not see it
        self.lost = set()  # disks marked lost
        self.images = []
        self.over = {}   # drive ID that another one's folder was copied over: what is on record of it still
        self.mixed = {}  # disks with the BRODALF folder of two drives in one: what the ID that is left had
        self.taken = set()  # contents taken off a disk by hand: another version may have their place on record
        self.n = 0

    # ---- the PC and the disks

    def new_file(self):
        self.n += 1
        p = "d%d/f%d.txt" % (self.r.randint(0, 2), self.n)
        self.w.write(p, self.w.text())

    def pc(self):
        return {k: v.decode() for k, v in self.w.pc().items()}

    def on(self, disk):
        """{drive ID: contents} on a disk."""
        base, ids, out = os.path.join(self.w.top(disk), "BRODALF"), {}, {}
        for u in os.listdir(base) if os.path.isdir(base) else ():
            try:
                with open(os.path.join(base, u, "BRODALF.media")) as f:
                    ids[u] = dict(x.split("=", 1) for x in f.read().splitlines() if "=" in x)["media_uuid"]
            except (OSError, KeyError):
                pass
        for t, rel in self.w.contents(disk).items():
            u = rel.split(os.sep)[0]
            if u in ids:
                out.setdefault(ids[u], set()).add(t)
        for u in ids.values():
            out.setdefault(u, set())
        return out

    def add_disk(self, letter=None):
        r, i = self.r, len(self.w.disks)
        name = "disk%d" % i
        serial = "" if self.blank else "S-%d-%04d" % (i, 1000 + 7 * i)
        self.w.disk(name, letter, serial=serial, model="Portable" if self.blank or r.random() < 0.4 else "Model %d" % i, size=1000 * r.choice([1, 1, 2, 4]))
        return name

    def free(self):
        return [x for x in LETTERS if not any(d.at == x for d in self.w.plugged())]

    def set_up(self, disk, name):
        w = self.w
        w.cli("drive", w.db, w.top(disk), name, *{"plain": [], "sealed": ["--encrypt"], "hidden": ["--encrypt", "--hide-names"]}[w.kind], code=0)

    def start(self):
        w, r = self.w, self.r
        self.blank = r.random() < 0.25  # no disk says a serial number
        for _ in range(r.randint(3, 7)):
            self.new_file()
        w.cli("new", w.db, w.p("PC/Home"), code=0)
        if w.kind != "plain":
            w.cli("passphrase", w.db, code=0)
        self.scan()
        self.set_up(self.add_disk("A"), "Red")
        if r.random() < 0.4:
            self.set_up(self.add_disk("B"), "Blue")
        w.cli("backup", w.db, "--plugged", code=0)
        self.look()

    def scan(self):
        self.w.cli("scan", self.w.db, code=0)
        self.scanned()

    def scanned(self):
        pc = self.pc()
        for p, t in pc.items():
            h = self.hist.setdefault(p, [])
            if not h or h[-1] != t:
                h.append(t)
        self.on_pc = pc

    # ---- what is said, against what is there

    def look(self):
        """Which disk is taken for which drive, and what was recorded where."""
        w = self.w
        self.drives = w.js("drives", w.db)
        there = {d.name: self.on(d.name) for d in w.plugged()}
        for d in self.drives:
            if not d["connected"]:
                continue
            disk = w.at(os.path.basename(d["last_seen_at"]))
            if not disk:
                raise Wrong("drives: %s is plugged in at %s, where there is no disk" % (d["label"], d["last_seen_at"]))
            ids = [u for u in there[disk] if self.label.get(u, d["label"]) == d["label"] and not (u not in self.label and d["label"] in self.label.values())]
            if len(ids) != 1:
                raise Wrong("drives: %s is on %s, whose IDs are %s" % (d["label"], disk, ids))
            u = ids[0]
            self.label[u] = d["label"]
            self.main[u] = disk
            self.was.setdefault(u, set()).add(disk)
        # Not plugged in: the disk it was on when the database was saved last.
        for d in self.drives:
            if not d["connected"]:
                k = d["disk"]
                on = [x.name for x in w.disks.values() if x.ident().split("|")[:4] == [k["model"], k["serial"], str(k["disk_bytes"]), k["volume_serial"]] and x.ident().split("|")[5] == k["disk_id"]]
                u = [u for u in self.label if self.label[u] == d["label"]]
                if len(on) == 1 and u and on[0] in self.was[u[0]]:
                    self.main[u[0]] = on[0]
        self.away -= set(there)
        for disk, ids in there.items():
            for u, has in ids.items():
                if u not in self.label:
                    continue
                if disk in self.was.get(u, ()):
                    self.rec[disk, u] = set(has)
                else:
                    m = self.main.get(u)
                    good = there[m].get(u, set()) if m in there else self.rec.get((m, u), set())
                    self.rec[disk, u] = {t for t in has if t not in good}
            for d, u in list(self.rec):
                if d == disk and u not in ids:
                    if self.main.get(u) == d and ids:
                        self.over[u] = self.rec[d, u]
                    del self.rec[d, u]

    def held(self, disk, u):
        """Recorded on the disk, and still there."""
        return self.rec.get((disk, u), set()) & self.on(disk).get(u, set())

    def alike(self, disk):
        """An image of a disk that says no serial number, or the disk itself: nobody
        can tell the two apart when they are not plugged in together, so what went
        from the one is taken to be gone from the other."""
        me = self.w.disks[disk].ident().split("|")
        return any(d.name != disk and [x for i, x in enumerate(d.ident().split("|")) if i != 4] == [x for i, x in enumerate(me) if i != 4] for d in self.w.disks.values())

    def check(self):
        w = self.w
        self.look()
        at = {}
        for d, u in self.rec:
            if d not in self.lost and not self.alike(d):
                for t in self.held(d, u):
                    at.setdefault(t, []).append((d, u))
        # Counts.
        pc = self.pc()
        risk = {f["path"]: f["copies"] for f in w.js("at-risk", w.db, "--all")["files"]}
        for p, t in pc.items():
            if self.on_pc.get(p) != t:
                continue
            true = {m: u for u, m in self.main.items() if m in self.away or t in w.contents(m)}
            says = risk.get(p, 2)
            if says > len(true):
                raise Wrong("at-risk: %s has %d copies, and it is on %s" % (p, says, [(self.label[u], m) for m, u in true.items()] or "no drive"))
        # What was deleted.
        held = {t for m in set(self.main.values()) for t in w.contents(m)}
        gone = set()  # versions that nothing has any more
        for h in self.hist.values():
            gone |= {t for t in h if t not in at}
        listed = w.js("deleted", w.db)
        for f in listed:
            t = self.hist[f["path"]][-1]
            if t in at and (f["no_good_copy_left"] or not f["restorable"]):
                raise Wrong("deleted: %s is gone, and it is on %s" % (f["path"], at[t]))
            if any(d["maybe_wiped"] for d in self.drives):
                continue
            if t in at and t not in held and not f["only_on_another_disk_of_a_drive"]:
                raise Wrong("deleted: %s is on %s alone, and that is not said" % (f["path"], at[t]))
        if not gone:
            forget = any(not f["only_on_another_disk_of_a_drive"] for f in listed)
            for cmd in ("status", "deleted", "drives"):
                w.cli(cmd, w.db)
                for x in ("no good copy", "deleted-forget", "--accept-old"):
                    if x in w.out and not (forget and x == "deleted-forget") and not (x == "--accept-old" and re.search("ha(ve|s) a good copy on another drive", " ".join(w.out.split()))):
                        raise Wrong("%s says \"%s\", and nothing is gone" % (cmd, x))
        # Disks that have what no drive has.
        # A drive whose ID went when another folder was copied over its own is taken
        # to be away until it is found wiped: what is on record of it holds.
        for d in self.drives:
            for u in self.over:
                if self.label.get(u) == d["label"] and not d["connected"] and not d["uncounted"]:
                    held |= self.over[u]
        only = {}
        for t, where in at.items():
            if t not in held:
                for d, u in where:
                    only.setdefault(u, set()).add(d)
        for u, disks in only.items():
            d = [x for x in self.drives if x["label"] == self.label[u]][0]
            if not d["maybe_wiped"] and not any(o["versions_only_there"] for o in d["other_disks"]):
                raise Wrong("drives: %s has files that no drive has, and that is not said of %s" % (sorted(disks), self.label[u]))
        self.at, self.gone = at, gone

    def restores(self, whole=True):
        """What the disks plugged in have comes back."""
        w = self.w
        up = {}
        for d in w.plugged():
            if d.name not in self.lost:
                for u, has in self.on(d.name).items():
                    if u in self.label:
                        for t in has & self.mixed.get(d.name, has):
                            up.setdefault(t, d.name)
        got = w.restored()
        got.update(w.restored("--deleted"))
        got = {k: v.decode() for k, v in got.items()}
        for p, h in self.hist.items():
            if h[-1] in up and got.get(p) != h[-1]:
                raise Wrong("restore: %s is on %s, plugged in, and does not come back" % (p, up[h[-1]]))
            if p in got and got[p] not in h:
                raise Wrong("restore: %s has contents that it never had" % p)
        old = [(p, t) for p, h in self.hist.items() for t in h[:-1] if t in up]
        for p, t in self.r.sample(old, min(len(old), 3)):
            self.version(w.db, p, t, up[t])
        if self.r.random() < 0.5 and w.plugged():
            d = self.r.choice(w.plugged())
            mine = {t for u, has in self.on(d.name).items() if u in self.label for t in has & self.mixed.get(d.name, has)}
            got = w.restored("--drive", w.top(d.name))
            got.update(w.restored("--deleted", "--drive", w.top(d.name)))
            for p, h in self.hist.items():
                if h[-1] in mine and got.get(p) != h[-1].encode():
                    raise Wrong("restore --drive: %s is on %s and does not come back" % (p, d.name))
        for n in range(w.n_out + 1):
            shutil.rmtree(w.p("out%d" % n), ignore_errors=True)

    def version(self, db, p, t, where):
        w = self.w
        vs = [v for v in w.js("versions", db, "Home", p) if v["bytes"] == len(t)]
        if not vs:
            raise Wrong("versions: %s has no version that %s has" % (p, where))
        out = w.p("version")
        w.cli("restore-version", db, "Home", p, vs[0]["version"], out)
        at = os.path.join(out, os.path.basename(p))
        have = open(at).read() if os.path.exists(at) else None
        shutil.rmtree(out, ignore_errors=True)
        if have != t:
            raise Wrong("restore-version: version %s of %s is on %s, plugged in, and does not come back" % (vs[0]["version"], p, where))

    # ---- what happens

    def life(self):
        r, w = self.r, self.w
        for _ in range(r.randint(1, 3)):
            pc = sorted(self.pc())
            k = r.random()
            if k < 0.45 or len(pc) < 3:
                self.new_file()
            elif k < 0.75:
                w.write(r.choice(pc), w.text())
            else:
                os.remove(w.p("PC/Home", r.choice(pc)))
        self.scan()

    def backup(self):
        w, r = self.w, self.r
        up = [d for d in self.drives if d["connected"]]
        if up and r.random() < 0.3:
            d = r.choice(up)
            w.cli("backup", w.db, w.p(d["last_seen_at"].replace(w.t + "/", "")), "--scan")
            up = [d]
        else:
            w.cli("backup", w.db, "--plugged", "--scan")
        self.scanned()
        code, out = w.code, w.out
        self.look()
        if code == 0:
            pc = self.pc()
            for d in self.drives:
                if not d["connected"] or d["label"] not in [x["label"] for x in up] or d["lost"]:
                    continue
                u = [u for u in self.label if self.label[u] == d["label"]][0]
                has = self.on(self.main[u]).get(u, set())
                if d["uncounted"]:
                    raise Wrong("backup: ended with 0, and %s does not count (%s)" % (d["label"], d["uncounted_why"]))
                missing = [p for p, t in pc.items() if t not in has]
                if missing:
                    raise Wrong("backup: ended with 0, and %s lacks %s" % (d["label"], missing))
        elif code != 2 and not (code == 4 and not up):
            raise Wrong("backup: exit %d: %s" % (code, out))

    def plug(self):
        w, r = self.w, self.r
        away = [d for d in w.disks.values() if not d.at]
        if not away or (w.plugged() and r.random() < 0.45):
            if w.plugged():
                w.unplug(r.choice(w.plugged()).name)
            return
        # The disk in use is taken out first, more often than not, as there is one cable.
        if w.plugged() and r.random() < 0.6:
            w.unplug(r.choice(w.plugged()).name)
        w.plug(r.choice(away).name, r.choice(self.free()[:3]))

    def clone(self):
        """A disk copied whole to a new one, or to one that is given up for it."""
        w, r = self.w, self.r
        src = [d for d in w.disks if self.on(d)]
        if not src or len(w.disks) > 5:
            return
        src = r.choice(src)
        dst = self.add_disk()
        w.copy_disk(src, dst, image=r.random() < 0.4)
        if src in self.mixed:
            self.mixed[dst] = self.mixed[src]
        self.away.add(dst)
        if r.random() < 0.5 and w.disks[src].at:
            at = w.disks[src].at
            w.unplug(src)
            w.plug(dst, at)

    def image(self):
        """An image made now, or one from before put on a disk."""
        w, r = self.w, self.r
        src = [d for d in w.disks if self.on(d)]
        if self.images and r.random() < 0.6 and len(w.disks) <= 5:
            folder, numbers = r.choice(self.images)
            dst = self.add_disk()
            w.image_back(folder, numbers, dst)
            self.away.add(dst)
        elif src and len(self.images) < 3:
            folder = w.p("image%d" % len(self.images))
            self.images.append((folder, w.copy_disk(r.choice(src), None, to=folder)))

    def folder_over(self):
        """The BRODALF folder of a disk copied over that of another one: its files
        are all there then, with the ID of the first."""
        w, r = self.w, self.r
        have = [d for d in w.disks if self.on(d)]
        pairs = [(a, b) for a in have for b in have if a != b and not set(self.on(a)) & set(self.on(b))]
        if not pairs:
            return
        a, b = r.choice(pairs)
        w.say("# the BRODALF folder of", a, "is copied to", b)
        shutil.copytree(os.path.join(w.top(a), "BRODALF"), os.path.join(w.top(b), "BRODALF"), dirs_exist_ok=True)
        self.away.add(b)
        self.mixed[b] = set(w.contents(a))

    def wipe(self):
        w, r = self.w, self.r
        up = [d.name for d in w.plugged() if self.on(d.name)]
        if len(up) and len([d for d in w.disks if self.on(d)]) > 1:
            w.format(r.choice(up))

    def tidy(self):
        """Some copies taken off a disk that is plugged in."""
        w, r = self.w, self.r
        # Under hidden names, the same contents may be there twice, once unknown.
        up = [d.name for d in w.plugged() if self.w.contents(d.name) and not (w.kind == "hidden" and d.name in self.mixed)]
        if up:
            d = r.choice(up)
            has = sorted(w.contents(d).values())
            its = {rel: t for t, rel in w.contents(d).items()}
            for rel in r.sample(has, min(len(has), r.randint(1, 2))):
                w.say("# taken off", d, rel)
                self.taken.add(its[rel])
                os.remove(os.path.join(w.top(d), "BRODALF", rel))

    def check_drive(self):
        w, r = self.w, self.r
        up = [d for d in self.drives if d["connected"]]
        if up:
            w.cli("check", w.db, r.choice(up)["label"])

    def own(self):
        """A second disk made a drive of its own."""
        w, r = self.w, self.r
        if w.kind == "hidden":
            return
        for d in w.plugged():
            ids = [u for u in self.on(d.name) if u in self.label]
            if len(ids) == 1 and (len(self.was[ids[0]] | {x for x, u in self.rec if u == ids[0]}) > 1):
                name = "Own %d" % len(self.label)
                before = set(self.on(d.name))
                w.cli("drive", w.db, w.top(d.name), name, "--new")
                if w.code == 0:
                    new = [u for u in self.on(d.name) if u not in before]
                    if new:
                        u = ids[0]
                        self.label[new[0]] = name
                        self.main[new[0]] = d.name
                        self.was[new[0]] = {d.name}
                        self.was[u].discard(d.name)
                        self.rec.pop((d.name, u), None)
                        if self.main.get(u) == d.name:
                            left = [x for x in self.was[u]]
                            if len(left) == 1:
                                self.main[u] = left[0]
                            else:
                                self.main.pop(u)
                return

    def pc_lost(self):
        """The database is gone: from one disk, or with all of them there."""
        w, r = self.w, self.r
        have = [d for d in w.disks if self.on(d) and w.contents(d)]
        if not have:
            return
        first = r.choice(have)
        for d in list(w.plugged()):
            w.unplug(d.name)
        w.plug(first, "D")
        for i, d in enumerate(x for x in have if x != first):
            if r.random() < 0.6 and i < 4:
                w.plug(d, "EFGH"[i])
        shutil.rmtree(w.p("state"), ignore_errors=True)
        db = w.db = w.p("db", "again.brodalf")
        w.cli("recover", w.p("mnt/D"), db)
        if w.code not in (0, 2) or not os.path.exists(db):
            raise Wrong("recover: exit %d: %s" % (w.code, w.out))
        # As the program says: what the other copies of the database know is brought in.
        for _ in range(3):
            do = [x.split(" take-in ")[1].split() for x in w.out.splitlines() if " take-in " in x]
            for x in do:
                w.cli("take-in", db, w.p(x[1]) if "/" in x[1] else x[1])
            w.cli("status", db)
        mine = set(w.contents(first)) & self.mixed.get(first, set(w.contents(first)))
        todo = [(p, t, first) for p, h in self.hist.items() for t in h if t in mine]
        for p, t, d in r.sample(todo, min(len(todo), 5)):
            self.version(db, p, t, d)
        # What the others have, as far as it is known now.
        for d in w.plugged():
            its = set(w.contents(d.name)) - mine - self.taken
            todo = [(p, t) for p, h in self.hist.items() for t in h if t in its]
            for p, t in r.sample(todo, min(len(todo), 3)):
                if any(v["bytes"] == len(t) for v in w.js("versions", db, "Home", p)):
                    self.version(db, p, t, d.name)

    def run(self):
        w, r = self.w, self.r
        self.start()
        self.check()
        steps = [(self.life, 5), (self.backup, 6), (self.plug, 7), (self.clone, 3), (self.image, 1), (self.folder_over, 0.4), (self.wipe, 0.4), (self.tidy, 0.7),
                 (self.check_drive, 3), (self.own, 0.5)]
        acts, weights = zip(*steps)
        for _ in range(r.randint(10, 22)):
            act = r.choices(acts, weights)[0]
            w.say("#", act.__name__)
            act()
            self.check()
            if r.random() < 0.25:
                self.restores()
        self.restores()
        self.pc_lost()


def main():
    bad = 0
    for seed in SEEDS:
        s = Story(seed)
        try:
            s.run()
        except Wrong as e:
            bad += 1
            s.w.say("WRONG:", e)
            for d in s.drives:
                s.w.say(d["label"], "at", d["last_seen_at"], d["connected"], d["uncounted_why"], "on", d["disk"], d["other_disks"])
            print("story %d (%s): %s" % (seed, s.w.kind, str(e)[:1500]), flush=True)
        except Exception:
            bad += 1
            print("story %d: the test itself: %s" % (seed, traceback.format_exc()), flush=True)
        s.w.log.close()
        if "--keep" not in sys.argv and not bad:
            shutil.rmtree(s.w.t, ignore_errors=True)
    print("%d stories, %d wrong" % (len(SEEDS), bad))
    return 1 if bad else 0


sys.exit(main())
