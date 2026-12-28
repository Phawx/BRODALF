"""A made-up PC with disks that can be plugged in at any place, formatted,
emptied, tidied, copied onto each other, for tests/r11_z1_drives.py and
tests/r11_z1_stories.py.

Each disk is a folder: mnt/<letter> while it is plugged in there, away/<disk>
else. What it says about itself goes to the program by the test hook of
brodalf-cli-hw (tests/hw_hook.c). A record of its own (truth) says which
contents were on each disk when the program last could look at it."""
import json
import os
import shutil
import subprocess

SCRATCH = (".brodalf-tmp", ".brodalf-test")


class Wrong(Exception):
    pass


def files(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                out[os.path.relpath(os.path.join(d, n), top)] = f.read()
    return out


class Disk:
    def __init__(self, name, serial=None, model=None, size=1000, parts=1):
        self.name, self.serial, self.model, self.size, self.parts = name, serial or "", model or "MODEL " + name, size, parts
        self.gen = 0
        self.at = None

    def ident(self):
        """As the disk says it now; a format gives new volume and table numbers."""
        return "%s|%s|%d|V%s%d|dev%s|T%s%d|%d" % (self.model, self.serial, self.size * 10**9, self.name, self.gen, self.name, self.name, self.gen,
                                                 self.parts)


class World:
    def __init__(self, cli, top):
        self.exe, self.t = cli, top
        shutil.rmtree(top, ignore_errors=True)
        for d in ("PC/Home", "mnt", "away", "db"):
            os.makedirs(self.p(d))
        self.db = self.p("db", "x.brodalf")
        self.disks, self.truth = {}, {}
        self.log = open(self.p("story.txt"), "w")
        self.code, self.n_out = 0, 0

    def p(self, *a):
        return os.path.join(self.t, *a)

    def say(self, *a):
        print(*a, file=self.log, flush=True)

    def disk(self, name, letter=None, **kw):
        d = self.disks[name] = Disk(name, **kw)
        os.makedirs(self.p("away", name))
        if letter:
            self.plug(name, letter)
        return d

    def top(self, name):
        d = self.disks[name]
        return self.p("mnt", d.at) if d.at else self.p("away", name)

    def plug(self, name, letter):
        self.say("# plug", name, "in at", letter)
        os.rename(self.p("away", name), self.p("mnt", letter))
        self.disks[name].at = letter

    def unplug(self, name):
        self.say("# unplug", name)
        d = self.disks[name]
        os.rename(self.p("mnt", d.at), self.p("away", name))
        d.at = None

    def format(self, name):
        self.say("# format", name)
        self.empty(name)
        self.disks[name].gen += 1

    def empty(self, name):
        self.say("# empty", name)
        for e in os.listdir(self.top(name)):
            e = os.path.join(self.top(name), e)
            shutil.rmtree(e) if os.path.isdir(e) else os.remove(e)

    def move(self, name, a, b):
        self.say("# on", name, "move", a, "to", b)
        a, b = os.path.join(self.top(name), a), os.path.join(self.top(name), b)
        os.makedirs(os.path.dirname(b), exist_ok=True)
        os.rename(a, b)

    def write(self, rel, text):
        path = self.p("PC/Home", rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)

    def env(self):
        pc = "PCDISK|PC-SERIAL-1|500000000000|VPC|devpc|TPC|1"
        up = [d for d in self.disks.values() if d.at]
        e = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
        e.update(HOME=self.t, BRODALF_LOG=self.p("log"), BRODALF_STATE_DIR=self.p("state"), BRODALF_AUDIT="1",
                 BRODALF_TEST_HW=";".join(["%s=%s" % (self.t, pc)] + ["%s=%s" % (self.p("mnt", d.at), d.ident()) for d in up]),
                 BRODALF_TEST_VOLUMES=";".join(self.p("mnt", x) for x in "ABCDEFGH"), BRODALF_TEST_MOUNTS=self.p("mnt"))
        return e

    def look(self):
        """What is on each disk that is plugged in, as the program can see it."""
        for d in self.disks.values():
            if d.at:
                self.truth[d.name] = {v for k, v in files(self.top(d.name)).items() if "/Home/" in "/" + k}

    def cli(self, *args, code=None):
        before = {d.name: files(self.top(d.name)) for d in self.disks.values()}
        r = subprocess.run([self.exe] + [str(a) for a in args], cwd=self.t, env=self.env(), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=120)
        out = r.stdout.decode("utf-8", "replace").replace(self.t + "/", "")
        self.code, self.out = r.returncode, out
        if "--json" not in args:
            self.say("$", *[str(a).replace(self.t + "/", "") for a in args])
            self.say(out + "[exit %d]" % r.returncode)
        if r.returncode < 0 or "AddressSanitizer" in out:
            raise Wrong("%s crashed (%d)" % (args[0], r.returncode))
        # Nothing of the person's, and no copy, is changed or taken off a drive.
        for name, was in before.items():
            now = files(self.top(name))
            for k, v in was.items():
                if k.endswith(SCRATCH) or os.path.basename(k) in ("BRODALF.media",) or "READ ME" in k:
                    continue
                if now.get(k) != v and v not in now.values():
                    raise Wrong("%s: %s on %s is gone or was written over" % (args[0], k, name))
        self.look()
        if code is not None and r.returncode != code:
            raise Wrong("%s: exit %d, not %d: %s" % (" ".join(map(str, args)).replace(self.t + "/", ""), r.returncode, code, out))
        return out

    def js(self, *args):
        out = self.cli(*args, "--json")
        at = min([i for i in (out.find("\n["), out.find("\n{")) if i >= 0], default=-1) + 1
        try:
            return json.loads(out[at:])
        except ValueError:
            raise Wrong("%s: no JSON: %s" % (args[0], out[:600]))

    def drives(self):
        return {d["label"]: d for d in self.js("drives", self.db)}

    def pc(self):
        return files(self.p("PC/Home"))

    def true_copies(self, content):
        return [n for n, c in self.truth.items() if content in c]

    def check(self, what):
        """need, at-risk and tree against the truth. The PC was scanned as it is."""
        pc = self.pc()
        risk = self.js("at-risk", self.db, "--all")
        need = self.js("need", self.db)
        listed = {f["path"]: f for f in risk["files"]}
        for k, v in pc.items():
            there = self.true_copies(v)
            f = listed.get(k)
            says = f["copies"] if f else 2
            if says > len(there):
                raise Wrong("%s: %s has %s copies%s, but it is on %s only" % (what, k, says, "" if f else " (not at risk)", there or "no disk"))
        if need["files_at_risk"] < sum(len(self.true_copies(v)) < 2 for v in pc.values()):
            raise Wrong("%s: need says %d at risk, there are more" % (what, need["files_at_risk"]))
        up = {v for d in self.disks.values() if d.at for v in self.truth.get(d.name, ())}
        for root in self.js("tree", self.db):
            todo = [("", c) for c in root.get("children", [])]
            while todo:
                at, c = todo.pop()
                if c["folder"]:
                    todo += [(at + c["name"] + "/", x) for x in c["children"]]
                elif at + c["name"] in pc:
                    v = pc[at + c["name"]]
                    if c["state"] == "available" and c.get("connected") and v not in up:
                        raise Wrong("%s: the tree says that %s is on a drive plugged in, and it is not" % (what, at + c["name"]))
                    if c["state"] in ("available", "offline") and not self.true_copies(v):
                        raise Wrong("%s: the tree says that %s is backed up, and no disk has it" % (what, at + c["name"]))
        return need

    def restored(self, *args):
        """A restore into a new folder: its files."""
        self.n_out += 1
        out = self.p("out%d" % self.n_out)
        self.cli("restore", self.db, out, *args)
        got = files(out) if os.path.isdir(out) else {}
        return {k[5:] if k.startswith("Home/") else k: v for k, v in got.items()}
