"""A made-up PC with two backup drives, for the tests of changes of many files
at once (r9_x3_changes.py, r9_x3_stories.py). The files begin as files of their
type do; an attack is made of random bytes written over them."""
import os
import random
import re
import shutil
import struct
import subprocess
import time
import zlib

SECRET = {"BRODALF_PASSPHRASE": "correct-horse-9", "BRODALF_NEW_PASSPHRASE": "correct-horse-9"}
KINDS = {"plain": [], "enc": ["--encrypt"], "hide": ["--encrypt", "--hide-names"]}
DAY = 86400
TYPES = ("txt", "jpg", "docx", "pdf", "mp3", "c", "png", "csv")


class Wrong(Exception):
    pass


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                out[os.path.relpath(os.path.join(d, n), top).replace(os.sep, "/")] = f.read()
    return out


def contents(r, ext, size=1500):
    """What a program leaves in a file of this type: other each time."""
    noise = r.randbytes(size)
    text = " ".join(r.choice(("letter", "house", "Gr\u00fc\u00dfe", "invoice", "summer", "42", "is", "of", "the")) for _ in range(size // 6)).encode()
    if ext in ("txt", "c"):
        return text
    if ext == "csv":
        return b"\n".join(b"%d;%d;%d" % (r.randrange(10 ** 6), r.randrange(99), r.randrange(10 ** 4)) for _ in range(size // 14))
    if ext == "latin":
        return text.decode().encode("latin-1")
    head = {"jpg": b"\xff\xd8\xff\xe1\x12\x34Exif\0\0", "docx": b"PK\x03\x04\x14\0\6\0", "xlsx": b"PK\x03\x04\x14\0\6\0", "pdf": b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n", "mp3": b"ID3\4\0\0\0\0\2\1",
            "png": b"\x89PNG\r\n\x1a\n", "o": b"\x7fELF\2\1\1\0", "gz": b"\x1f\x8b\x08\0", "heic": b"\0\0\0\x18ftypheic", "mp4": b"\0\0\0\x20ftypisom",
            "doc": b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", "zip": b"PK\x03\x04\x0a\0", "obj": zlib.compress(text)[:2]}.get(ext)
    if head is not None:
        return head + noise
    if ext == "sav":  # a game's or a program's own format: numbers
        return struct.pack("<200I", *(r.randrange(5000) for _ in range(200))) + b"\0" * 64
    return noise


class PC:
    def __init__(self, cli, work, name, red="plain", blue="plain", seed=None):
        self.cli, self.t = cli, os.path.join(work, name)
        shutil.rmtree(self.t, ignore_errors=True)
        for d in ("pc/Docs", "home", "tmp", "state", "Red", "Blue", "off"):
            os.makedirs(self.p(d))
        self.r = random.Random(name if seed is None else seed)
        self.docs, self.db = self.p("pc/Docs"), self.p("pc/x.brodalf")
        self.at = {"Red": self.p("Red"), "Blue": self.p("Blue")}
        self.clock, self.log, self.n_out = -80 * DAY, [], 0
        hw = ["%s=WD|%s|1000000000000|V%s|s%s|i%s" % (self.p(d), d, d, d, d) for d in ("Red", "Blue", "pc")]
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(BRODALF_AUDIT="1", HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_STATE=self.p("state"), BRODALF_LOG=self.p("log"),
                        BRODALF_TEST_MOUNTS=self.p("none"), BRODALF_TEST_VOLUMES=";".join(self.at.values()), BRODALF_TEST_HW=";".join(hw))
        if red != "plain" or blue != "plain":
            self.env.update(SECRET)
        self.kinds = {"Red": red, "Blue": blue}

    def p(self, *a):
        return os.path.join(self.t, *a)

    def begin(self):
        self.run("new", self.db, self.docs)
        self.run("option", self.db, "reserve_mb", "1")  # the disk the tests run on may be nearly full
        for d in ("Red", "Blue"):
            self.run("drive", self.db, self.at[d], d, "--new", *KINDS[self.kinds[d]])

    def run(self, *a, ok=(0,), more=None):
        env = dict(self.env, BRODALF_TEST_CLOCK=str(int(self.clock)), **(more or {}))
        self.clock += 60
        r = subprocess.run([self.cli, *map(str, a)], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=300)
        out = r.stdout.decode("utf-8", "replace")
        self.log.append("$ %s\n%s[exit %d]" % (" ".join(map(str, a)), out, r.returncode))
        if ok is not None and r.returncode not in ok:
            raise Wrong("exit %d of: %s" % (r.returncode, " ".join(map(str, a))))
        self.code = r.returncode
        return out

    def days(self, n):
        self.clock += n * DAY

    def write(self, rel, data):
        path = os.path.join(self.docs, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        now = time.time() + self.clock
        os.utime(path, (now, now))

    def fill(self, n, folders=8, types=TYPES):
        for i in range(n):
            ext = types[i % len(types)]
            self.write("d%d/f%d.%s" % (i % folders, i, ext), contents(self.r, ext))

    def hit(self, rels, way):
        """What ransomware does to files, on made-up ones."""
        for rel in rels:
            data = self.r.randbytes(1700)
            if way == "inplace":
                self.write(rel, data)
            else:
                self.write(rel + ".locked", data)
                os.remove(os.path.join(self.docs, rel))

    def away(self, d):
        os.rename(self.at[d], self.p("off", d))

    def back(self, d):
        os.rename(self.p("off", d), self.at[d])

    def lose_pc(self):
        self.n_out += 1
        os.rename(self.p("pc"), self.p("lost%d" % self.n_out))
        os.makedirs(self.p("pc"))

    def restored(self, *more, ok=(0, 2)):
        """What a restore into another folder brings, and what it said."""
        self.n_out += 1
        to = self.p("out%d" % self.n_out)
        said = self.run("restore", self.db, to, *more, ok=ok)
        got = tree(to)
        shutil.rmtree(to, ignore_errors=True)
        return got, said


# What says that many files changed at once, before a restore or a catch-up.
SAYS = re.compile(r"(\d+) files? (?:was|were) (?:changed or gone|rewritten or replaced)")
BEFORE = re.compile(r'--before "([0-9: -]+)"')


def expect(what, yes):
    if not yes:
        raise Wrong(what)


def same(what, want, got):
    bad = [p for p in sorted(set(want) | set(got)) if want.get(p) != got.get(p)]
    if bad:
        raise Wrong("%s: %d files are not as they should be: %s" % (what, len(bad), ", ".join("%s%s" % (p, " missing" if p not in got else " extra" if p not in want else "") for p in bad[:6])))
