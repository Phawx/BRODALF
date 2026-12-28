"""The made-up PC of tests/r11_z1_world.py with disks that are copied whole to
other disks: by hand, or as an image of the disk, now or later. For
tests/r13_c1_clones.py and tests/r13_c1_stories.py.

A drive may be plain, encrypted, or encrypted with hidden names. No two contents
in a story are as long as each other, so what a sealed copy holds is told by its
size."""
import os
import shutil

from r11_z1_world import World, Wrong, files  # noqa: F401

SEAL = 56  # a sealed copy of less than 64 KB is this much longer


class CloneWorld(World):
    def __init__(self, cli, top, kind="plain"):
        super().__init__(cli, top)
        self.kind, self.by_len, self.n = kind, {}, 0
        self.volumes = {}  # disk: (volume, table) when it has those of another one
        self.known = {}    # disk: what was on it when the program looked last, by content: where

    # ---- the PC

    def text(self, words="text"):
        self.n += 1
        t = "%s %d " % (words, self.n)
        t += "." * (200 + 7 * self.n - len(t))
        self.by_len[len(t)] = t
        return t

    # ---- the disks

    def plugged(self):
        return [d for d in self.disks.values() if d.at]

    def env(self):
        for d in self.disks.values():
            v = self.volumes.get(d.name)
            if v and not hasattr(d, "own_ident"):
                d.own_ident = d.ident
            if v:
                d.ident = lambda d=d, v=v: "%s|%s|%d|%s|dev%s|%s|%d" % (d.model, d.serial, d.size * 10**9, v[0], d.name, v[1], d.parts)
            elif hasattr(d, "own_ident"):
                d.ident = d.own_ident
        e = super().env()
        if self.kind != "plain":
            e["BRODALF_PASSPHRASE"] = e["BRODALF_NEW_PASSPHRASE"] = "a long pass phrase"
        return e

    def cli(self, *args, code=None):
        out = super().cli(*args, code=code)
        if "could not be kept" in out or "cannot save" in out:
            raise Wrong("%s: %s" % (args[0], out[-600:]))
        return out

    def numbers(self, name):
        """The volume's and the partition table's number of a disk."""
        f = self.disks[name].ident().split("|")
        return f[3], f[5]

    def copy_disk(self, src, dst, image=False, to=None):
        """All that is on src on dst, which was empty: file by file, or as an image
        with the numbers of the volume and the partition table. to: a folder to
        keep it in instead (image_back)."""
        self.env()
        self.say("#", dst or "a file", "gets", "an image of" if image else "all files of", src)
        top = to or self.top(dst)
        if os.path.isdir(top):
            for e in os.listdir(top):
                e = os.path.join(top, e)
                shutil.rmtree(e) if os.path.isdir(e) else os.remove(e)
        shutil.copytree(self.top(src), top, dirs_exist_ok=True)
        if to:
            return self.numbers(src)
        if image:
            self.volumes[dst] = self.numbers(src)
        else:
            self.volumes.pop(dst, None)
            self.disks[dst].gen += 1

    def image_back(self, folder, numbers, dst):
        self.say("# an image from before is put on", dst)
        self.empty(dst)
        shutil.copytree(folder, self.top(dst), dirs_exist_ok=True)
        self.volumes[dst] = numbers

    def format(self, name):
        self.volumes.pop(name, None)
        super().format(name)

    def ids(self, name):
        """The drive ID that is on a disk, or None."""
        base = os.path.join(self.top(name), "BRODALF")
        for u in os.listdir(base) if os.path.isdir(base) else ():
            try:
                with open(os.path.join(base, u, "BRODALF.media")) as f:
                    return dict(x.split("=", 1) for x in f.read().splitlines() if "=" in x)["media_uuid"]
            except (OSError, KeyError):
                pass
        return None

    def contents(self, name):
        """The contents backed up that are on a disk now: where each is."""
        out = {}
        base = os.path.join(self.top(name), "BRODALF")
        for d, _, names in os.walk(base):
            for n in names:
                p = os.path.join(d, n)
                if n.startswith(("catalog-", "BRODALF.media")) or n.endswith((".brodalf-tmp", ".html", ".exe")) or "READ ME" in n:
                    continue
                size = os.path.getsize(p)
                t = self.by_len.get(size - SEAL if n.endswith(".bdenc") else size)
                if not t:
                    continue
                if not n.endswith(".bdenc"):
                    with open(p, "rb") as f:
                        if f.read() != t.encode():
                            continue
                out[t] = os.path.relpath(p, base)
        return out

    def look(self):
        super().look()
        for d in self.plugged():
            self.known[d.name] = self.contents(d.name)

    # ---- what the program says

    def at(self, letter):
        for d in self.plugged():
            if d.at == letter:
                return d.name
        return None
