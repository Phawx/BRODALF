#!/usr/bin/env python3
"""Random stories of drives that a person empties, formats, plugs in anywhere,
tidies, copies onto each other, sets up again rightly and wrongly, and of a PC
that is lost afterwards (tests/r11_z1_world.py).

After every step the program's word is held against what is on the disks: no
file is called backed up more often than it is on disks, and no command takes
or changes anything on a drive. At the end either the PC is lost, and one drive
alone gives back all it had, wherever its folder is, or everything is put
right as the program says, and then every file is safe and what was deleted
on the PC comes back if a drive has it in its place.

Run as  r11_z1_stories.py <brodalf-cli-hw> <empty work folder> [first seed, end] [--keep]"""
import os
import random
import shutil
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from r11_z1_world import World, Wrong, files  # noqa: E402

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
SEEDS = range(NUMS[0], NUMS[1]) if len(NUMS) > 1 else range(14)
LETTERS = "ABCDEFGH"
SHALLOW = ["Backups/BRODALF", "BRODALF photos", "My things/Old/BRODALF", "zz/copies"]
DEEP = "a/b/c/d/e/BRODALF"


class Story:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.w = World(CLI, os.path.join(WORK, "s%d" % seed))
        self.n = 0
        self.deleted = {}
        self.held = {}    # disk: the PC as it was backed up to it, None once a person took copies off it
        self.where = {}   # disk: where its BRODALF folder is now, when moved
        self.folder = {}  # disk: the folder it was set up in
        self.touched = set()  # disks whose copies a person mixed
        self.new_drives = 0
        self.gone = {}    # disk: folders of BRODALF's moved away, by hand

    def text(self):
        self.n += 1
        return "text %d %d\n" % (self.n, self.r.random() * 1e9)

    def start(self):
        w, r = self.w, self.r
        for i in range(r.randint(4, 8)):
            w.write("d%d/f%d.txt" % (i % 3, i), self.text())
        w.cli("new", w.db, w.p("PC/Home"), code=0)
        w.cli("scan", w.db, code=0)
        self.names = {"red": "Red", "blue": "Blue", "green": "Green"}
        for i, n in enumerate(self.names):
            w.disk(n, LETTERS[i], serial="" if r.random() < 0.3 else "S-%s-%d%d" % (n, i, i + 5), size=1000 + 7 * i, parts=1)
            self.folder[n] = "Copies" if r.random() < 0.25 else ""
            os.makedirs(self.base(n), exist_ok=True)
            w.cli("drive", w.db, self.base(n), self.names[n], code=0)
            if r.random() < 0.4:  # used for other things too
                for k in range(3):
                    os.makedirs(os.path.join(w.top(n), "Other %d" % k, "Sub"))
                    with open(os.path.join(w.top(n), "Other %d" % k, "Sub", "own.txt"), "w") as f:
                        f.write(self.text())
        w.disk("stick", serial="STICK-77-1", size=64)
        w.disk("alike", model="MODEL red", serial="S-other-1", size=1000)
        self.backup()

    def base(self, n):
        return os.path.join(self.w.top(n), self.folder[n]) if self.folder[n] else self.w.top(n)

    def rel(self, n, x):
        return os.path.join(self.folder[n], x) if self.folder[n] else x

    def backup(self):
        w = self.w
        w.cli("backup", w.db, "--plugged", "--accept-changes")
        for n in self.names:
            if w.disks[n].at and n not in self.where and n not in self.touched:
                there = set(files(self.base(n)).values()) if os.path.isdir(os.path.join(self.base(n), "BRODALF")) else set()
                if all(v in there for v in w.pc().values()):
                    self.held[n] = w.pc()
                else:
                    self.held[n] = None

    def free(self):
        used = {d.at for d in self.w.disks.values()}
        return [x for x in LETTERS if x not in used]

    def step(self):
        w, r = self.w, self.r
        up = [n for n in self.names if w.disks[n].at]
        away = [n for n in w.disks if not w.disks[n].at]
        what = r.choice(["edit", "edit", "new", "delete", "rename", "backup", "backup", "plug", "plug", "unplug", "unplug", "letter", "empty", "format",
                         "move", "move", "back", "back", "deep", "inside", "over", "wiped", "wiped", "wrong", "check", "swap"])
        w.say("\n######", what)
        pc = sorted(w.pc())
        n = r.choice(up) if up else None
        if what in ("edit", "new", "delete", "rename"):
            if what == "new" or not pc:
                w.write("d%d/n%d.txt" % (r.randint(0, 3), self.n), self.text())
            elif what == "edit":
                w.write(r.choice(pc), self.text())
            else:
                k = r.choice(pc)
                if what == "delete" and len(pc) > 3:
                    self.deleted[k] = w.pc()[k]
                    os.remove(w.p("PC/Home", k))
                else:
                    os.rename(w.p("PC/Home", k), w.p("PC/Home", os.path.dirname(k), "r%d.txt" % self.n))
                    self.n += 1
            w.cli("scan", w.db)
        elif what == "backup":
            self.backup()
        elif what == "plug" and away:
            w.plug(r.choice(away), r.choice(self.free()))
        elif what == "unplug" and up:
            w.unplug(n)
        elif what == "letter" and up:
            w.unplug(n)
            w.plug(n, r.choice(self.free()))
        elif what == "swap" and len(up) > 1:
            a, b = r.sample(up, 2)
            x, y = w.disks[a].at, w.disks[b].at
            w.unplug(a), w.unplug(b)
            w.plug(a, y), w.plug(b, x)
        elif what in ("empty", "format"):
            n = r.choice(list(self.names))  # also away from this PC
            getattr(w, what)(n)
            self.held[n] = None
            self.where.pop(n, None)
            self.gone.pop(n, None)
        elif what in ("move", "deep") and n and n not in self.where and os.path.isdir(os.path.join(self.base(n), "BRODALF")):
            to = DEEP if what == "deep" else r.choice(SHALLOW)
            if not os.path.exists(os.path.join(w.top(n), to)):
                w.move(n, self.rel(n, "BRODALF"), to)
                self.where[n] = to
        elif what == "back" and self.where:
            n = r.choice(sorted(self.where))
            self.put_back(n)
        elif what == "inside" and n:
            tops = [os.path.join(d, x) for d, dirs, _ in os.walk(self.base(n)) for x in dirs if os.path.basename(d) == "Home"]
            tops = [t for t in tops if not t.endswith(" (mine)")]
            if tops:
                t = r.choice(sorted(tops))
                if not os.path.exists(t + " (mine)"):
                    w.move(n, os.path.relpath(t, w.top(n)), os.path.relpath(t + " (mine)", w.top(n)))
                    self.held[n] = None
                    self.touched.add(n)
        elif what == "over" and len(up) > 1:
            a, b = r.sample(up, 2)
            src, dst = os.path.join(self.base(a), "BRODALF"), os.path.join(self.base(b), "BRODALF")
            if os.path.isdir(src) and os.path.isdir(self.base(b)):
                w.say("# the folder of", a, "copied over that of", b)
                shutil.copytree(src, dst, dirs_exist_ok=True)
                self.held[b] = None
                self.touched |= {a, b}
        elif what == "wiped" and up:
            for label, d in w.drives().items():
                if d["wiped"] and d["last_seen_at"] and os.path.isdir(d["last_seen_at"]) and not d["connected"]:
                    w.cli("drive", w.db, d["last_seen_at"], "--wiped", label, "--yes")
                    self.backup()
                    break
        elif what == "wrong" and n and n in self.where:
            w.cli("drive", w.db, self.base(n), "--wiped", self.names[n], "--yes")
            if n not in self.touched and self.where[n] in SHALLOW and w.code == 0 and "BRODALF" in os.listdir(self.base(n)):
                raise Wrong("set up again as wiped, with its folder at %s" % self.where[n])
            self.backup()
        elif what == "check" and n:
            w.cli("check", w.db, self.base(n))
        w.look()
        w.check(what)
        for n, label in self.names.items():
            if w.disks[n].at and n not in self.where and n not in self.touched and self.held.get(n):
                d = w.drives()[label]
                if d["wiped"] or d["maybe_wiped"] or "folder_is_now" in d:
                    raise Wrong("%s: %s is plugged in with all its copies, and is said to be wiped or moved" % (what, label))

    def put_back(self, n):
        w = self.w
        to = os.path.join(self.base(n), "BRODALF")
        if os.path.exists(to):  # set up again meanwhile: that one out of the way
            self.n += 1
            w.move(n, self.rel(n, "BRODALF"), "newer/deep/er/still/BRODALF %d" % self.n)
            self.touched.add(n)
        if not os.path.exists(os.path.join(w.top(n), self.where[n])):
            self.where.pop(n)
            return
        w.move(n, self.where.pop(n), self.rel(n, "BRODALF"))

    def lost(self, n):
        """The PC is gone, and n is at hand."""
        w = self.w
        w.say("\n###### the PC is lost;", n, "is at hand")
        for x in list(w.disks):
            if w.disks[x].at:
                w.unplug(x)
        if n in self.where and self.where[n] == DEEP:
            self.put_back(n)
        w.plug(n, self.r.choice(LETTERS))
        for d in ("PC", "db"):
            shutil.rmtree(w.p(d))
            os.makedirs(w.p(d))
        w.db = w.p("db", "new.brodalf")
        out = w.cli("recover", w.p("mnt", w.disks[n].at) if n in self.where or not self.folder[n] else self.base(n), w.db)
        if w.code:
            raise Wrong("no database is recovered from %s: %s" % (n, out))
        got = w.restored()
        if got != self.held[n] and n in self.where:
            if "Put it back" not in w.out:
                raise Wrong("nothing says how to have the copies on %s back: %s" % (n, w.out))
            self.put_back(n)
            if self.folder[n]:  # (back at the top it belongs elsewhere than the program can know)
                pass
            got = w.restored("--drive", self.base(n))
        if got != self.held[n]:
            miss = [k for k in self.held[n] if got.get(k) != self.held[n][k]]
            raise Wrong("%s alone does not give back what was on it: %s" % (n, miss or sorted(set(got) - set(self.held[n]))))

    def put_right(self):
        """All plugged in, folders put back, wiped drives set up again."""
        w = self.w
        w.say("\n###### everything put right")
        for x in ("stick", "alike"):
            if w.disks[x].at:
                w.unplug(x)
        for n in self.names:
            if not w.disks[n].at:
                w.plug(n, self.free()[0])
        for n in list(self.where):
            self.put_back(n)
        w.cli("status", w.db)
        for label, d in w.drives().items():
            if not d["connected"] and not d["wiped_disk_is_now"]:
                n = [k for k, v in self.names.items() if v == label]
                if n and os.path.isdir(self.base(n[0])) and not os.path.isdir(os.path.join(self.base(n[0]), "BRODALF")):
                    w.cli("drive", w.db, self.base(n[0]), "--wiped", label, "--yes")
                elif n and not os.path.isdir(self.base(n[0])):
                    os.makedirs(self.base(n[0]))
                    w.cli("drive", w.db, self.base(n[0]), "--wiped", label, "--yes")
        for label, d in w.drives().items():
            if d["connected"] and d["uncounted"]:
                w.cli("check", w.db, label)
        w.cli("backup", w.db, "--plugged", "--accept-changes", "--scan")
        need = w.check("put right")
        count = [k for k, d in w.drives().items() if d["connected"] and not d["uncounted"] and not d["same_disk_as"]]
        if need["files_at_risk"] and len(count) >= 2:
            raise Wrong("%d files are at risk though %s count" % (need["files_at_risk"], count))
        got = w.restored("--deleted")
        pc = w.pc()
        for k, v in self.deleted.items():
            if k in pc or k in got:
                continue
            for n in self.names:
                if n in self.touched:
                    continue
                for path, c in files(self.base(n)).items():
                    if c == v and path.startswith("BRODALF/") and path.split("/", 2)[2] == "Home/" + k and "Red Blue Green".find(self.names[n]) >= 0 and \
                            w.drives()[self.names[n]]["connected"]:
                        raise Wrong("%s was deleted on the PC, is whole on %s, and does not come back" % (k, n))

    def run(self):
        self.start()
        for _ in range(self.r.randint(8, 22)):
            self.step()
        can = [n for n in self.names if self.held.get(n) and n not in self.touched]
        if can and self.r.random() < 0.55:
            self.lost(self.r.choice(can))
        else:
            self.put_right()


bad = 0
for seed in SEEDS:
    s = Story(seed)
    try:
        s.run()
    except Wrong as e:
        bad += 1
        s.w.say("WRONG", e)
        print("seed %d: %s" % (seed, str(e)[:700]))
    except Exception:
        bad += 1
        print("seed %d:" % seed)
        traceback.print_exc(limit=-4, file=sys.stdout)
    s.w.log.close()
    if "--keep" not in sys.argv and not bad:
        shutil.rmtree(s.w.t)
print("%d stories, %d wrong" % (len(SEEDS), bad))
sys.exit(1 if bad else 0)
