"""A made-up PC with two backup drives, for the tests of changes of many files
at once (r9_x3_changes.py, r9_x3_stories.py, r10_y1_byfile.py, r11_z2_*.py). The files
are made as files of their type are, from their first byte to the last, as BRODALF
looks at both; an attack is made of random bytes written over them, or over a part
of them."""
import gzip
import io
import os
import random
import re
import shutil
import struct
import subprocess
import time
import zipfile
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


def jpg(noise, _):
    segment = lambda mark, data: b"\xff" + mark + struct.pack(">H", len(data) + 2) + data
    return (b"\xff\xd8" + segment(b"\xe0", b"JFIF\0\1\1\0\0\1\0\1\0\0") + segment(b"\xe1", b"Exif\0\0MM\0*\0\0\0\x08\0\0\0\0\0\0") + segment(b"\xdb", b"\0" + bytes(range(1, 65)))
            + segment(b"\xc0", b"\x08\0\x40\0\x40\1\1\x11\0") + segment(b"\xc4", b"\0" + bytes(16)) + segment(b"\xda", b"\1\1\0\0\x3f\0") + noise.replace(b"\xff", b"\xff\0") + b"\xff\xd9")


def png(noise, _):
    chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + noise[i:i + 48].ljust(48, b"\0") for i in range(0, len(noise), 48))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 16, len(rows) // 49, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def office(name):
    def make(noise, text):
        out = io.BytesIO()
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for n, data in (("[Content_Types].xml", b"<Types/>"), (name, b"<doc>" + text + b"</doc>"), ("docProps/app.xml", b"<Properties/>" + noise[:9].hex().encode())):
                z.writestr(zipfile.ZipInfo(n, (2020, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)
        return out.getvalue()
    return make


def pdf(noise, text):
    out, at = b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n", []
    parts = (b"<</Type/Catalog/Pages 2 0 R>>", b"<</Type/Pages/Kids[3 0 R]/Count 1>>", b"<</Type/Page/Parent 2 0 R/Contents 4 0 R>>",
             b"<</Filter/FlateDecode/Length %d>>\nstream\n%s\nendstream" % (len(zlib.compress(text)), zlib.compress(text)),
             b"<</Subtype/Image/Length %d>>\nstream\n%s\nendstream" % (len(noise), noise))
    for i, p in enumerate(parts):
        at.append(len(out))
        out += b"%d 0 obj\n%s\nendobj\n" % (i + 1, p)
    return out + b"xref\n0 6\n0000000000 65535 f \n" + b"".join(b"%010d 00000 n \n" % a for a in at) + b"trailer\n<</Size 6/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF\n" % len(out)


def mp3(noise, _):
    frames = b"".join(b"\xff\xfb\x90\x64" + (noise + noise)[i:i + 413] for i in range(0, len(noise), 413))
    return b"ID3\3\0\0\0\0\0\x15TIT2\0\0\0\x0b\0\0\0" + noise[:5].hex().encode() + frames


def film(kind):
    def make(noise, _):
        box = lambda name, data: struct.pack(">I", 8 + len(data)) + name + data
        if kind == b"heic":
            return box(b"ftyp", b"heic\0\0\0\0mif1heic") + box(b"meta", bytes(4) + box(b"hdlr", bytes(4) + b"\0\0\0\0pict" + bytes(13))) + box(b"mdat", noise)
        return box(b"ftyp", b"isom\0\0\2\0isommp41") + box(b"moov", box(b"mvhd", bytes(100)) + box(b"trak", box(b"tkhd", bytes(84)))) + box(b"mdat", noise)
    return make


def doc(noise, text):
    head = b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1" + bytes(16) + struct.pack("<HHHHH", 0x3E, 3, 0xFFFE, 9, 6) + bytes(10) + struct.pack("<IIIIIIII", 1, 1, 0, 4096, 0xFFFFFFFE, 0, 0xFFFFFFFE, 0) + struct.pack("<109I", 0, *[0xFFFFFFFF] * 108)
    fat = struct.pack("<128I", 0xFFFFFFFD, 0xFFFFFFFE, *[0xFFFFFFFF] * 126)
    root = "Root Entry".encode("utf-16-le").ljust(64, b"\0") + struct.pack("<HBB", 22, 5, 0) + bytes(60)
    return head + fat + root.ljust(512, b"\0") + text.ljust(2048, b"\0") + noise[:200]


MADE = {"jpg": jpg, "png": png, "docx": office("word/document.xml"), "xlsx": office("xl/workbook.xml"), "zip": office("a letter.txt"), "pdf": pdf, "mp3": mp3, "heic": film(b"heic"), "mp4": film(b"mp4"), "doc": doc,
        "gz": lambda noise, text: gzip.compress(text, mtime=0), "o": lambda noise, text: b"\x7fELF\2\1\1\0" + bytes(56) + text, "obj": lambda noise, text: zlib.compress(text),
        "rar": lambda noise, _: b"Rar!\x1a\7\1\0" + noise}  # of a known type, of which nothing else is looked at
# Of these a part can be encrypted and nothing in them would tell.
OPAQUE = (".heic", ".mp4", ".gz", ".rar", ".obj")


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
    if ext in MADE:
        return MADE[ext](noise, text)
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

    def fill(self, n, folders=8, types=TYPES, make=contents):
        for i in range(n):
            ext = types[i % len(types)]
            self.write("d%d/f%d.%s" % (i % folders, i, ext), make(self.r, ext))

    def hit(self, rels, way, keep=0, every=0):
        """What ransomware does to files, on made-up ones. keep: so many bytes at the
        start stay as they were (of a file twice as long); every: so do blocks of that
        size, each second one from the first on."""
        for rel in rels:
            data = self.r.randbytes(1700)
            if keep or every:
                with open(os.path.join(self.docs, rel), "rb") as f:
                    was = f.read()
                if keep and len(was) >= 2 * keep:
                    data = was[:keep] + self.r.randbytes(len(was) - keep)
                elif every and len(was) >= 2 * every:
                    data = b"".join(was[i:i + every] if i // every % 2 == 0 else self.r.randbytes(len(was[i:i + every])) for i in range(0, len(was), every))
                else:
                    data = self.r.randbytes(len(was) + 40)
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
