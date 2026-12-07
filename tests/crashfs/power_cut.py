#!/usr/bin/env python3
"""Power cuts and crashes in the middle of BRODALF's jobs (Linux).

Each scenario sets up a catalog, a drive (a folder) and backup roots, then
runs one command of brodalf-cli (a backup, a restore, a check, a drive's
setup, a recovery) with tests/crashfs/crashfs.c loaded, which writes down
every change the command makes to the drive, the catalog's folder and a
restore's destination, with every fsync and syncfs, in the order they took
effect.

From that record this script rebuilds what those folders could hold had the
power gone, or the program been killed, at a point of the run, with the
rules a file system keeps and the worst it may do within them:

  kill        every change made so far is there (the program was killed:
              what it wrote is in the system's cache, which survives)
  power       only what an fsync, an fsync of the folder or a syncfs made
              last (the worst a file system without a journal, such as FAT,
              may do), each file's and folder's changes on their own
  journal     names and folders as a journal keeps them: everything up to
              the last flush of any kind and, in order, a random number of
              the changes after it; data not flushed is kept, lost, torn
              (some 4 KB blocks only) or left as zeros, at random
  names       every change of names and folders, and only the data that
              was flushed: a rename that lasted with data that did not

and for each, as a user would after the power came back:

  1. the catalog opens (a lock file the cut left is removed first, as on
     Linux one has to by hand);
  2. a check of the drive finds every copy the catalog counts, whole;
  3. no file under its real name is torn: one that BRODALF renamed or
     linked into place has the whole of what it had when it was named;
  4. the command run again ends as it did when nothing went wrong;
  5. then: a check finds every copy whole, the drive holds every file
     (status: none behind, none missing, none damaged), a restore gives
     the backup roots back byte for byte, a restore's destination holds
     what it should and every file that was there before, as it was;
  6. nothing that was on the drive or in the destination at the cut is
     gone or changed afterwards (BRODALF deletes only its own scratch
     files), and nothing in the run itself removed, replaced or truncated
     a file that was not BRODALF's own scratch file or the catalog.

Run as
  power_cut.py --cli build/brodalf-cli --shim build/libcrashfs.so --work DIR
               [--points N] [--seeds N] [--jobs N] [--scenario NAME]... [--fs ext4|fat]...

--points: crash points per scenario and file system, sampled, beside the
points always cut (below); 0: every point. --seeds: random states per
point for the journal kinds. Their defaults, 30 and 1, are what ctest runs;
BRODALF_POWER_CUT_POINTS and BRODALF_POWER_CUT_SEEDS in the environment
set others (CI's short run on every push, its weekly deep one), and the
options set others still. An unknown --scenario is an error.

Always cut, however few points are asked for: the start and the end, and
right after each barrier, where what lasts on the disk changes: each flush
in the catalog's folder (a save's data, and the folder once the save is
renamed into place), each catalog save renamed into place (on this PC or a
drive), and each group's new names flushed (on the drive or a restore's
destination). A gap in the order of work (a copy counted before it lasts,
a file named before its data lasts) shows there, and a sampled point
rarely lands in that narrow window.

The file system kinds: ext4 (BRODALF trusts syncfs there and flushes a group
with one) and fat (the recorder says FAT, so BRODALF fsyncs each file and
folder, as on FAT, exFAT and NTFS through FUSE).
"""
import argparse
import hashlib
import json
import multiprocessing
import os
import random
import shutil
import stat
import subprocess
import sys
import time

SCRATCH_ENDS = (".brodalf-tmp", ".saving", ".recovering", ".lock", ".snapshot", ".job")


def is_scratch(path):
    base = os.path.basename(path)
    if base.endswith(SCRATCH_ENDS) or ".brodalf-tmp." in base:
        return True
    # tmp names with a number: name.1.brodalf-tmp
    if "-drive-test" in path:
        return True
    return False


def sha(b):
    return hashlib.sha1(b).hexdigest()


class Fail(Exception):
    pass


# ---- The record ------------------------------------------------------------

def read_trace(path):
    data = open(path, "rb").read()
    ops = []
    i = 0
    while i < len(data):
        j = data.index(b"\n", i)
        f = data[i:j].decode("utf-8", "surrogateescape").split("\t")
        i = j + 1
        payload = None
        if f[1] == "WRITE":
            n = int(f[4])
            payload = data[i:i + n]
            i += n
        ops.append((f[1], f[2:], payload))
    return ops


class Inode:
    __slots__ = ("id", "is_dir", "data", "mtime")

    def __init__(self, id, is_dir, data=b"", mtime=None):
        self.id = id
        self.is_dir = is_dir
        self.data = data
        self.mtime = mtime


def dirname(p):
    return p.rsplit("/", 1)[0]


def root_of(roots, p):
    for r in roots:
        if p == r or p.startswith(r + "/"):
            return r
    return None


class Model:
    """The folders as the record leaves them: names to inodes, inodes with
    their bytes. Built once from the snapshot taken before the command, then
    the record is turned into effects, each naming the inodes and folders
    it touches, so any subset can be applied in order."""

    def __init__(self, roots, snap_of):
        self.roots = roots
        self.inodes = {}
        self.names = {}
        self.next_id = 1
        for r in roots:
            self._load(r, snap_of(r))

    def new_inode(self, is_dir, data=b"", mtime=None):
        ino = Inode(self.next_id, is_dir, data, mtime)
        self.next_id += 1
        self.inodes[ino.id] = ino
        return ino

    def _load(self, root, snap):
        self.names[root] = self.new_inode(True).id
        for dp, dns, fns in os.walk(snap):
            rel = os.path.relpath(dp, snap)
            base = root if rel == "." else root + "/" + rel
            for d in sorted(dns):
                self.names[base + "/" + d] = self.new_inode(True).id
            for fn in sorted(fns):
                sp = os.path.join(dp, fn)
                st = os.lstat(sp)
                if not stat.S_ISREG(st.st_mode):
                    raise Fail("not a plain file in the snapshot: " + sp)
                self.names[base + "/" + fn] = self.new_inode(False, open(sp, "rb").read(), st.st_mtime_ns).id


def build_effects(model, ops):
    """Replay the whole record once, resolving every name to its inode.
    Returns the effects and a list of problems found in the record itself."""
    names = dict(model.names)
    data = {i: n.data for i, n in model.inodes.items()}
    fds = {}
    effects = []
    problems = []
    initial_names = set(model.names)

    inode_root = {}
    for p, iid in model.names.items():
        inode_root[iid] = root_of(model.roots, p)

    def fx(**kw):
        kw["i"] = len(effects)
        if "ino" in kw:
            kw["root"] = inode_root.get(kw["ino"])
        elif "name" in kw:
            kw["root"] = root_of(model.roots, kw["name"])
        elif "dir" in kw:
            kw["root"] = root_of(model.roots, kw["dir"])
        effects.append(kw)

    def destructive(what, path):
        if path in initial_names and not is_scratch(path) and not path.endswith(".brodalf"):
            problems.append("%s %s, which was there before the run" % (what, path))

    for op, f, payload in ops:
        if op == "OPEN":
            fd, created, truncated, is_dir, path = int(f[0]), f[1] == "1", f[2] == "1", f[3] == "1", f[5]
            if created:
                ino = model.new_inode(is_dir)
                inode_root[ino.id] = root_of(model.roots, path)
                data[ino.id] = b""
                fx(kind="meta", changes=[(path, ino.id)], dirs={dirname(path)}, op="create", name=path)
                names[path] = ino.id
            if path not in names:
                raise Fail("opened a file the record never saw made: " + path)
            iid = names[path]
            if truncated and data[iid]:
                destructive("truncated", path)
                fx(kind="data", ino=iid, w=("trunc", 0))
                data[iid] = b""
            fds[fd] = (iid, path, is_dir)
        elif op == "CLOSE":
            fds.pop(int(f[0]), None)
        elif op == "DUP":
            fds[int(f[1])] = fds[int(f[0])]
        elif op == "WRITE":
            iid = fds[int(f[0])][0]
            off = int(f[1])
            d = data[iid]
            if len(d) < off:
                d = d + bytes(off - len(d))
            data[iid] = d[:off] + payload + d[off + len(payload):]
            fx(kind="data", ino=iid, w=("write", off, payload))
        elif op == "TRUNCATE":
            iid = fds[int(f[0])][0]
            n = int(f[1])
            d = data[iid]
            data[iid] = d[:n] if len(d) >= n else d + bytes(n - len(d))
            fx(kind="data", ino=iid, w=("trunc", n))
        elif op == "MTIME":
            fx(kind="attr", ino=fds[int(f[0])][0], mtime=int(f[1]))
        elif op == "MTIME_PATH":
            fx(kind="attr", ino=names[f[1]], mtime=int(f[0]))
        elif op in ("FSYNC", "FDATASYNC"):
            iid, path, is_dir = fds[int(f[0])]
            if is_dir:
                fx(kind="dsync", dir=path)
            else:
                fx(kind="fsync" if op == "FSYNC" else "fdatasync", ino=iid)
        elif op == "SYNCFS":
            # Each of the folders (catalog, drive, destination) stands for
            # a file system of its own: a syncfs writes out only its own.
            fx(kind="syncall", fs=root_of(model.roots, fds[int(f[0])][1]))
        elif op == "SYNC":
            fx(kind="syncall", fs=None)
        elif op in ("RENAME", "LINK"):
            a, b = f[1], f[2]
            iid = names[a]
            changes = []
            if op == "RENAME" and model.inodes[iid].is_dir:
                for p in sorted(n for n in names if n.startswith(a + "/")):
                    changes.append((p, None))
                    changes.append((b + p[len(a):], names[p]))
            if b in names and names[b] != iid:
                destructive("replaced", b)
            if op == "RENAME":
                changes = [(a, None), (b, iid)] + changes
            else:
                changes = [(b, iid)]
            fx(kind="meta", changes=changes, dirs={dirname(a), dirname(b)} if op == "RENAME" else {dirname(b)},
               op=op.lower(), name=b, content=sha(data[iid]) if not model.inodes[iid].is_dir else None)
            for p, v in changes:
                if v is None:
                    names.pop(p, None)
                else:
                    names[p] = v
        elif op in ("UNLINK", "RMDIR"):
            p = f[0]
            if op == "UNLINK":
                destructive("removed", p)
            elif any(n.startswith(p + "/") for n in initial_names) or p in initial_names:
                destructive("removed the folder", p)
            fx(kind="meta", changes=[(p, None)], dirs={dirname(p)}, op=op.lower(), name=p)
            names.pop(p, None)
        elif op == "MKDIR":
            p = f[0]
            ino = model.new_inode(True)
            inode_root[ino.id] = root_of(model.roots, p)
            data[ino.id] = b""
            fx(kind="meta", changes=[(p, ino.id)], dirs={dirname(p)}, op="mkdir", name=p)
            names[p] = ino.id
        elif op == "UNSUPPORTED":
            problems.append("the recorder could not follow: " + " ".join(f))
        else:
            problems.append("unknown record " + op)
    return effects, problems


# ---- States ----------------------------------------------------------------

def durable_marks(effects, k):
    """For the first k effects: the last index of each kind of flush."""
    last_all = {}  # file system (None: every one) -> index of its last syncfs
    last_any = -1
    fsync = {}
    fdsync = {}
    dsync = {}
    for e in effects[:k]:
        kind = e["kind"]
        if kind == "syncall":
            last_all[e["fs"]] = e["i"]
        elif kind == "fsync":
            fsync[e["ino"]] = e["i"]
        elif kind == "fdatasync":
            fdsync[e["ino"]] = e["i"]
        elif kind == "dsync":
            dsync[e["dir"]] = e["i"]
        else:
            continue
        last_any = e["i"]
    return last_all, last_any, fsync, fdsync, dsync


def is_durable(e, marks):
    last_all, _, fsync, fdsync, dsync = marks
    i = e["i"]
    if i < last_all.get(None, -1) or i < last_all.get(e.get("root"), -1):
        return True
    kind = e["kind"]
    if kind == "meta":
        return any(i < dsync.get(d, -1) for d in e["dirs"])
    if kind == "data":
        return i < fsync.get(e["ino"], -1) or i < fdsync.get(e["ino"], -1)
    if kind == "attr":
        return i < fsync.get(e["ino"], -1)
    return True


def make_state(model, effects, k, variant, seed):
    """names -> inode id, inode id -> (data, mtime), for crash point k."""
    names = dict(model.names)
    setter = {}
    content = {i: n.data for i, n in model.inodes.items()}
    mtimes = {i: n.mtime for i, n in model.inodes.items()}
    rnd = random.Random(seed)
    marks = durable_marks(effects, k)
    meta_upto = k
    if variant.endswith("journal"):
        start = marks[1] + 1 if marks[1] >= 0 else 0
        meta_upto = rnd.randint(start, k)

    def apply_write(iid, w, how):
        d = content[iid]
        if w[0] == "trunc":
            n = w[1]
            content[iid] = d[:n] if len(d) >= n else d + bytes(n - len(d))
            return
        off, payload = w[1], w[2]
        end = off + len(payload)
        if how == "zeros":
            payload = bytes(len(payload))
        elif how == "torn":
            b = bytearray(d[off:end].ljust(len(payload), b"\0"))
            keep_any = False
            for s in range(0, len(payload), 4096):
                if rnd.random() < 0.5:
                    b[s:s + 4096] = payload[s:s + 4096]
                    keep_any = True
            if not keep_any and len(d) < end and rnd.random() < 0.5:
                end = max(len(d), off)  # size not extended either
                b = b[:max(0, end - off)]
            payload = bytes(b)
            end = off + len(payload)
        if len(d) < off:
            d = d + bytes(off - len(d))
        content[iid] = d[:off] + payload + d[end:]

    for e in effects[:k]:
        kind = e["kind"]
        if kind in ("syncall", "fsync", "fdatasync", "dsync"):
            continue
        durable = is_durable(e, marks)
        v = variant
        if variant.startswith("drive-"):
            # The drive cut, the PC's own disk (catalog, destination) as a
            # journal keeps it once it has caught up: all there.
            v = "kill" if not (e.get("root") or "").endswith("/drive") else variant[6:]
        if v == "kill":
            take = "all"
        elif v == "power":
            take = "all" if durable else None
        elif v == "names":
            take = "all" if (kind == "meta" or durable) else None
        else:  # journal
            if kind == "meta":
                take = "all" if (durable or e["i"] < meta_upto) else None
            elif durable:
                take = "all"
            elif kind == "attr":
                take = "all" if rnd.random() < 0.5 else None
            else:
                take = rnd.choice(["all", None, "torn", "zeros"])
        if take is None:
            continue
        if kind == "meta":
            for p, v in e["changes"]:
                if v is None:
                    names.pop(p, None)
                    setter.pop(p, None)
                else:
                    names[p] = v
                    setter[p] = e
                    content.setdefault(v, b"")
        elif kind == "data":
            apply_write(e["ino"], e["w"], take)
        elif kind == "attr":
            mtimes[e["ino"]] = e["mtime"]
    return names, content, mtimes, setter


def reachable(model, names):
    """The names whose folders are all there, as a disk would show them."""
    out = {}
    for p in sorted(names, key=lambda s: s.count("/")):
        if p in model.roots:
            out[p] = names[p]
            continue
        parent = dirname(p)
        if parent in out and model.inodes[out[parent]].is_dir:
            out[p] = names[p]
    return out


def fingerprint(model, shown, content, mtimes):
    h = hashlib.sha1()
    for p in sorted(shown):
        iid = shown[p]
        h.update(p.encode("utf-8", "surrogateescape"))
        if model.inodes[iid].is_dir:
            h.update(b"/")
        else:
            h.update(sha(content[iid]).encode())
            h.update(str(mtimes.get(iid)).encode())
            h.update(str(iid).encode())
    return h.hexdigest()


# ---- Running BRODALF -------------------------------------------------------

def cli_env(base):
    env = dict(os.environ)
    for v in ("TMPDIR", "TMP", "TEMP"):
        env[v] = os.path.join(base, "tmp")
    env["BRODALF_STATE"] = env["XDG_STATE_HOME"] = env["LOCALAPPDATA"] = os.path.join(base, "state")
    env["BRODALF_LOG"] = os.path.join(base, "state", "brodalf.log")
    env["BRODALF_PASSPHRASE"] = env["BRODALF_NEW_PASSPHRASE"] = "correct horse battery staple"
    env.pop("LD_PRELOAD", None)
    return env


def run_cli(cli, base, args, extra_env=None):
    env = cli_env(base)
    if extra_env:
        env.update(extra_env)
    os.makedirs(env["TMPDIR"], exist_ok=True)
    os.makedirs(env["BRODALF_STATE"], exist_ok=True)
    p = subprocess.run([cli] + args, cwd=base, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=600)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def must(cli, base, args, code=0):
    rc, out = run_cli(cli, base, args)
    if rc != code:
        raise Fail("brodalf-cli %s: exit %d, expected %d\n%s" % (" ".join(args), rc, code, out))
    return out


def tree(root, skip_scratch=False):
    out = {}
    if not os.path.isdir(root):
        return out
    for dp, dns, fns in os.walk(root):
        for fn in fns:
            p = os.path.join(dp, fn)
            if skip_scratch and is_scratch(p):
                continue
            out[os.path.relpath(p, root)] = sha(open(p, "rb").read())
    return out


def write_file(path, data, mtime_ns=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    if mtime_ns is not None:
        os.utime(path, ns=(mtime_ns, mtime_ns))


# ---- Scenarios -------------------------------------------------------------

def make_sources(src, rnd):
    """Many small files in folders (more than a group of 256, so several
    groups), two big files (copied through the writer thread), an empty
    one, one just over 64 KB."""
    for d in range(12):
        for f in range(25):
            n = rnd.randint(0, 3000)
            write_file(os.path.join(src, "folder %02d" % d, "sub", "file-%03d.txt" % f),
                       ("%d %d " % (d, f)).encode() + rnd.randbytes(n), 1_700_000_000_000_000_000 + d * 1000 + f)
    write_file(os.path.join(src, "big", "one.bin"), rnd.randbytes(5 * 1024 * 1024 + 123), 1_700_000_000_123_000_000)
    write_file(os.path.join(src, "big", "two.bin"), rnd.randbytes(4 * 1024 * 1024 + 4097), 1_700_000_000_456_000_000)
    write_file(os.path.join(src, "empty.txt"), b"", 1_700_000_000_789_000_000)
    write_file(os.path.join(src, "just over 64 KB.dat"), rnd.randbytes(65537), 1_700_000_001_000_000_000)


def change_sources(src, rnd):
    for d, f in ((0, 1), (0, 2), (3, 4), (5, 5), (7, 9), (11, 24)):
        p = os.path.join(src, "folder %02d" % d, "sub", "file-%03d.txt" % f)
        write_file(p, b"changed " + rnd.randbytes(rnd.randint(1, 5000)), 1_700_000_100_000_000_000 + d + f)
    for f in range(30):
        write_file(os.path.join(src, "new folder", "deeper", "n%02d.txt" % f), rnd.randbytes(rnd.randint(0, 2000)),
                   1_700_000_200_000_000_000 + f)
    for f in (3, 4, 5):
        os.remove(os.path.join(src, "folder 01", "sub", "file-%03d.txt" % f))
    os.rename(os.path.join(src, "folder 02", "sub", "file-007.txt"), os.path.join(src, "folder 02", "moved.txt"))
    write_file(os.path.join(src, "big", "one.bin"), rnd.randbytes(5 * 1024 * 1024 + 999), 1_700_000_300_000_000_000)


class Scenario:
    """setup(run) prepares <run>/src (not watched) and <run>/{cat,drive,dest}
    (watched) and returns the command to record."""
    name = ""
    restore_dest = False

    def __init__(self, cli):
        self.cli = cli

    def cmd(self, base):
        raise NotImplementedError

    def setup(self, run):
        raise NotImplementedError


def first_backup_setup(cli, run, encrypt=False):
    rnd = random.Random(1)
    make_sources(os.path.join(run, "src"), rnd)
    for d in ("cat", "drive", "dest"):
        os.makedirs(os.path.join(run, d), exist_ok=True)
    must(cli, run, ["new", "cat/c.brodalf", os.path.join(run, "src")])
    must(cli, run, ["drive", "cat/c.brodalf", "drive", "D"] + (["--encrypt"] if encrypt else []))
    must(cli, run, ["target", "cat/c.brodalf", "1", "1"])
    must(cli, run, ["scan", "cat/c.brodalf"])


class FirstBackup(Scenario):
    name = "first-backup"

    def setup(self, run):
        first_backup_setup(self.cli, run)

    def cmd(self, base):
        return ["backup", "cat/c.brodalf", "drive"]


class EncryptedBackup(Scenario):
    name = "encrypted-backup"

    def setup(self, run):
        first_backup_setup(self.cli, run, encrypt=True)

    def cmd(self, base):
        return ["backup", "cat/c.brodalf", "drive"]


class NextBackup(Scenario):
    name = "next-backup"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", "cat/c.brodalf", "drive"])
        change_sources(os.path.join(run, "src"), random.Random(2))
        must(self.cli, run, ["scan", "cat/c.brodalf"])

    def cmd(self, base):
        return ["backup", "cat/c.brodalf", "drive"]


class Restore(Scenario):
    name = "restore"
    restore_dest = True

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", "cat/c.brodalf", "drive"])
        src = os.path.join(run, "src")
        dest = os.path.join(run, "dest")
        # Already there as it should be; in the way with other contents;
        # nothing to do with BRODALF.
        os.makedirs(os.path.join(dest, "folder 04", "sub"))
        shutil.copy2(os.path.join(src, "folder 04", "sub", "file-010.txt"),
                     os.path.join(dest, "folder 04", "sub", "file-010.txt"))
        write_file(os.path.join(dest, "folder 05", "sub", "file-011.txt"), b"the user's own, not the backup's")
        write_file(os.path.join(dest, "notes.txt"), b"mine")

    def cmd(self, base):
        return ["restore", "cat/c.brodalf", "dest", "--drive", "drive"]


class Check(Scenario):
    name = "check"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", "cat/c.brodalf", "drive"])

    def cmd(self, base):
        return ["check", "cat/c.brodalf", "drive"]


class DriveSetup(Scenario):
    name = "drive-setup"

    def setup(self, run):
        rnd = random.Random(1)
        make_sources(os.path.join(run, "src"), rnd)
        for d in ("cat", "drive", "dest"):
            os.makedirs(os.path.join(run, d), exist_ok=True)
        must(self.cli, run, ["new", "cat/c.brodalf", os.path.join(run, "src")])
        must(self.cli, run, ["target", "cat/c.brodalf", "1", "1"])
        must(self.cli, run, ["scan", "cat/c.brodalf"])

    def cmd(self, base):
        return ["drive", "cat/c.brodalf", "drive", "D"]


class Recover(Scenario):
    name = "recover"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", "cat/c.brodalf", "drive"])
        os.makedirs(os.path.join(run, "cat2"), exist_ok=True)

    def cmd(self, base):
        return ["recover", "drive", "cat/recovered.brodalf"]


SCENARIOS = [FirstBackup, NextBackup, Restore, Check, DriveSetup, Recover, EncryptedBackup]


# ---- One scenario on one kind of file system ------------------------------

class Case:
    def __init__(self, scen, fs, work, cli, shim):
        self.scen = scen
        self.fs = fs
        self.cli = cli
        self.shim = shim
        self.dir = os.path.join(work, "%s-%s" % (scen.name, fs))
        self.run = os.path.join(self.dir, "run")
        self.snap = os.path.join(self.dir, "snap")
        self.watch = [os.path.join(self.run, d) for d in ("cat", "drive", "dest")]

    def prepare(self):
        shutil.rmtree(self.dir, ignore_errors=True)
        os.makedirs(self.run)
        self.scen.setup(self.run)
        for d in ("tmp", "state"):
            shutil.rmtree(os.path.join(self.run, d), ignore_errors=True)
        os.makedirs(self.snap)
        for w in self.watch:
            shutil.copytree(w, os.path.join(self.snap, os.path.basename(w)), copy_function=shutil.copy2)
        self.src_tree = tree(os.path.join(self.run, "src"))
        self.dest_before = tree(os.path.join(self.run, "dest"))
        trace = os.path.join(self.dir, "trace")
        extra = {"LD_PRELOAD": self.shim, "CRASHFS_LOG": trace, "CRASHFS_WATCH": ":".join(self.watch)}
        if self.fs == "fat":
            extra["CRASHFS_FSTYPE"] = "fat"
        env = cli_env(self.run)
        env.update(extra)
        os.makedirs(env["TMPDIR"], exist_ok=True)
        os.makedirs(env["BRODALF_STATE"], exist_ok=True)
        p = subprocess.run([self.cli] + self.scen.cmd(self.run), cwd=self.run, env=env, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
        self.code = p.returncode
        self.first_out = p.stdout.decode("utf-8", "replace")
        if self.code not in (0, 2):
            raise Fail("%s: the recorded run failed (exit %d)\n%s" % (self.dir, self.code, self.first_out))
        self.final_tree = {os.path.basename(w): tree(w) for w in self.watch}
        self.ops = read_trace(trace)
        self.model = Model(self.watch, lambda r: os.path.join(self.snap, os.path.basename(r)))
        self.effects, self.problems = build_effects(self.model, self.ops)

    def barriers(self):
        """The points right after each barrier (see the top of this file):
        each flush in the catalog's folder, each catalog save renamed into
        place, and each group's names flushed (a run of flushes right after
        a rename, or a link and the temp name's unlink). A dozen or so per
        scenario."""
        flush = ("syncall", "fsync", "dsync", "fdatasync")
        eff = self.effects
        out = set()
        start = 0  # where the run of flushes e is in began
        for j, e in enumerate(eff):
            if e["kind"] in flush:
                if j == 0 or eff[j - 1]["kind"] not in flush:
                    start = j
                if (e.get("root") or "").endswith("/cat"):
                    out.add(j + 1)
                elif (j + 1 == len(eff) or eff[j + 1]["kind"] not in flush) and start > 0 and \
                        eff[start - 1]["kind"] == "meta" and eff[start - 1]["op"] in ("rename", "link", "unlink"):
                    out.add(j + 1)
            elif e["kind"] == "meta" and e["op"] == "rename" and e["name"].endswith(".brodalf") and \
                    not is_scratch(e["name"]):
                out.add(j + 1)
        return out

    def points(self, budget, rnd):
        """Every point (budget 0), or: the start, the end and the barriers
        (always), and budget points sampled: the start, the end and each
        moment the catalog or a destination got a file under its real name;
        then the moments around flushes and real names on the drive; then
        any."""
        n = len(self.effects)
        allp = list(range(n + 1))
        if budget <= 0 or budget >= len(allp):
            return allp
        first = {0, n}
        second = set()
        for e in self.effects:
            name = e.get("name", "")
            if e["kind"] == "meta" and not is_scratch(name):
                if not (e.get("root") or "").endswith("/drive") or e["op"] in ("rename", "mkdir") or \
                        "/BRODALF/" in name and name.count("/") - name.index("/BRODALF/") < 0:
                    first.add(e["i"] + 1)
                second.add(e["i"])
                second.add(e["i"] + 1)
            elif e["kind"] in ("syncall", "fsync", "dsync", "fdatasync"):
                second.add(e["i"])
                second.add(e["i"] + 1)
        first = sorted(first)
        if len(first) > budget // 2:
            first = sorted(set(first[:2]) | set(rnd.sample(first, budget // 2)))
        chosen = set(first)
        second = sorted(second - chosen)
        chosen |= set(rnd.sample(second, min(len(second), max(0, (budget * 4) // 5 - len(chosen)))))
        rest = [p for p in allp if p not in chosen]
        chosen |= set(rnd.sample(rest, min(len(rest), max(0, budget - len(chosen)))))
        return sorted(chosen | {0, n} | self.barriers())


def materialize(case, base, shown, content, mtimes):
    for w in case.watch:
        target = base + w[len(case.run):]
        shutil.rmtree(target, ignore_errors=True)
    first_path = {}
    for p in sorted(shown, key=lambda s: (s.count("/"), s)):
        iid = shown[p]
        target = base + p[len(case.run):]
        ino = case.model.inodes[iid]
        if ino.is_dir:
            os.makedirs(target, exist_ok=True)
            continue
        if iid in first_path:
            os.link(first_path[iid], target)
            continue
        with open(target, "wb") as f:
            f.write(content[iid])
        if mtimes.get(iid) is not None:
            os.utime(target, ns=(mtimes[iid], mtimes[iid]))
        first_path[iid] = target
    for d in ("tmp", "state", "restored"):
        shutil.rmtree(os.path.join(base, d), ignore_errors=True)
    # src is shared, read only: link to the case's.
    if not os.path.exists(os.path.join(base, "src")):
        os.symlink(os.path.join(case.run, "src"), os.path.join(base, "src"))


def check_state(case, base, k, variant, shown, content, setter):
    """The checks after one cut. Returns a list of problems."""
    cli = case.cli
    bad = []
    cat = "cat/c.brodalf"
    name = case.scen.name

    # 3. Nothing torn under its real name (from the model alone).
    for p, iid in shown.items():
        if case.model.inodes[iid].is_dir or is_scratch(p):
            continue
        e = setter.get(p)
        if e is not None and e["op"] in ("rename", "link") and e.get("content") and sha(content[iid]) != e["content"]:
            bad.append("%s is under its real name but not whole (%d bytes)" % (p[len(case.run) + 1:], len(content[iid])))
        elif e is not None and e["op"] == "create":
            bad.append("%s was written under its real name, not a temp name" % p[len(case.run) + 1:])
        if e is None and case.model.names.get(p) == iid and content[iid] != case.model.inodes[iid].data:
            bad.append("%s, there before the run, was changed" % p[len(case.run) + 1:])

    # What the cut left, to check nothing of it goes afterwards.
    at_cut = {os.path.basename(w): tree(base + w[len(case.run):], skip_scratch=True) for w in case.watch}

    # 1. The catalog opens.
    lock = os.path.join(base, "cat", "c.brodalf.lock")
    if os.path.exists(lock):
        os.remove(lock)
    if name == "recover":
        rlock = os.path.join(base, "cat", "recovered.brodalf.lock")
        if os.path.exists(rlock):
            os.remove(rlock)
    rc, out = run_cli(cli, base, ["status", cat, "--json"])
    if rc != 0:
        return bad + ["the catalog does not open (exit %d): %s" % (rc, out.strip()[:300])]

    # 2. Every copy the catalog counts is there, whole.
    if name != "drive-setup":
        rc, out = run_cli(cli, base, ["check", cat, "drive"])
        if rc != 0:
            bad.append("before running again, a check of the drive: exit %d: %s" % (rc, out.strip()[-400:]))

    if name == "recover":
        rec = os.path.join(base, "cat", "recovered.brodalf")
        if os.path.exists(rec):
            rc, out = run_cli(cli, base, ["status", "cat/recovered.brodalf", "--json"])
            if rc != 0:
                bad.append("the recovered catalog left by the cut does not open (exit %d): %s" % (rc, out.strip()[:300]))
            else:
                # 4 for recover: it is there and opens; recovering again
                # refuses to write over it, as it should.
                pass
        else:
            rc, out = run_cli(cli, base, case.scen.cmd(base))
            if rc != case.code:
                bad.append("recovering again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-400:]))
            else:
                rl = os.path.join(base, "cat", "recovered.brodalf.lock")
                rc, out = run_cli(cli, base, ["status", "cat/recovered.brodalf", "--json"])
                if rc != 0:
                    bad.append("the catalog recovered again does not open: " + out.strip()[:300])
                if os.path.exists(rl):
                    bad.append("recovering left a lock file")
    else:
        # 4. The command again.
        rc, out = run_cli(cli, base, case.scen.cmd(base))
        if name == "drive-setup" and rc != case.code:
            # Already set up, if the cut came after it was: a backup to it
            # shows it is the catalog's drive.
            rc2, out2 = run_cli(cli, base, ["backup", cat, "drive"])
            if rc2 != 0:
                bad.append("setting the drive up again: exit %d (%s); a backup to it: exit %d: %s" %
                           (rc, out.strip()[-300:], rc2, out2.strip()[-300:]))
        elif rc != case.code:
            bad.append("running it again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-500:]))

    # 5. Afterwards.
    if name in ("first-backup", "next-backup", "encrypted-backup", "check", "recover", "drive-setup"):
        if name == "drive-setup":
            rc, out = run_cli(cli, base, ["backup", cat, "drive"])
            if rc != 0:
                bad.append("a backup after setting the drive up again: exit %d: %s" % (rc, out.strip()[-300:]))
        rc, out = run_cli(cli, base, ["check", cat, "drive"])
        if rc != 0:
            bad.append("afterwards, a check of the drive: exit %d: %s" % (rc, out.strip()[-400:]))
        if name != "drive-setup" and name != "recover":
            rc, out = run_cli(cli, base, ["status", cat, "D", "--json"])
            try:
                st = json.loads(out)[0]
                if st["files_behind"] or st["files_not_here"] or st["copies_bad"]:
                    bad.append("afterwards the drive is short: %d behind, %d not on it, %d damaged" %
                               (st["files_behind"], st["files_not_here"], st["copies_bad"]))
            except Exception:
                bad.append("status of the drive afterwards: exit %d: %s" % (rc, out.strip()[:300]))
        restored = os.path.join(base, "restored")
        rc, out = run_cli(cli, base, ["restore", cat, "restored", "--drive", "drive"])
        got = tree(restored)
        if rc != 0 or got != case.src_tree:
            missing = sorted(set(case.src_tree) - set(got))[:5]
            wrong = sorted(p for p in got if p in case.src_tree and got[p] != case.src_tree[p])[:5]
            extra = sorted(set(got) - set(case.src_tree))[:5]
            bad.append("a restore afterwards (exit %d) does not give the backup roots back: missing %s, wrong %s, extra %s %s" %
                       (rc, missing, wrong, extra, out.strip()[-200:]))
    elif name == "restore":
        got = tree(os.path.join(base, "dest"), skip_scratch=True)
        want = dict(case.final_tree["dest"])
        want = {p: v for p, v in want.items() if not is_scratch(p)}
        if got != want:
            missing = sorted(set(want) - set(got))[:5]
            wrong = sorted(p for p in got if p in want and got[p] != want[p])[:5]
            extra = sorted(set(got) - set(want))[:5]
            bad.append("the destination after restoring again differs: missing %s, wrong %s, extra %s" % (missing, wrong, extra))

    # 6. Nothing that was there at the cut is gone or changed.
    for w in case.watch:
        b = os.path.basename(w)
        now = tree(base + w[len(case.run):], skip_scratch=True)
        for p, h in at_cut[b].items():
            if b == "cat" and p.endswith(".brodalf"):
                continue  # the catalog itself is saved over
            if p not in now:
                bad.append("%s/%s, there after the cut, is gone" % (b, p))
            elif now[p] != h:
                bad.append("%s/%s, there after the cut, was changed" % (b, p))
    return bad


def worker(case, jobs, base, out_q):
    results = []
    seen = {}
    for k, variant, seed in jobs:
        try:
            names, content, mtimes, setter = make_state(case.model, case.effects, k, variant, seed)
            shown = reachable(case.model, names)
            fp = fingerprint(case.model, shown, content, mtimes)
            if fp in seen:
                results.append((k, variant, seed, "same", seen[fp]))
                continue
            materialize(case, base, shown, content, mtimes)
            bad = check_state(case, base, k, variant, shown, content, setter)
            seen[fp] = (k, variant)
            results.append((k, variant, seed, "checked", bad))
        except Fail as e:
            results.append((k, variant, seed, "checked", [str(e)]))
        except Exception as e:  # a fault in this script: say where
            import traceback
            results.append((k, variant, seed, "checked", ["harness error: " + traceback.format_exc()]))
    out_q.put(results)


def describe_point(case, k):
    """What the run was doing at crash point k, for a report."""
    if k == 0:
        return "before the first change"
    e = case.effects[k - 1]
    what = e["kind"]
    if what == "meta":
        what = "%s %s" % (e["op"], e["name"][len(case.run) + 1:])
    elif what in ("data", "attr", "fsync", "fdatasync"):
        what += " #%d" % e["ino"]
    elif what == "dsync":
        what += " " + e["dir"][len(case.run) + 1:]
    return "after effect %d of %d (%s)" % (k, len(case.effects), what)


def env_count(name, default):
    """A count set in the environment, or default when it is not set."""
    v = os.environ.get(name, "").strip()
    if not v:
        return default
    try:
        n = int(v)
    except ValueError:
        n = -1
    if n < 0:
        sys.exit("power_cut.py: %s is %r; it must be a whole number, 0 or more" % (name, v))
    return n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cli", required=True)
    ap.add_argument("--shim", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--points", type=int, default=env_count("BRODALF_POWER_CUT_POINTS", 30))
    ap.add_argument("--seeds", type=int, default=env_count("BRODALF_POWER_CUT_SEEDS", 1))
    ap.add_argument("--jobs", type=int, default=max(1, min(8, os.cpu_count() or 1)))
    ap.add_argument("--scenario", action="append")
    ap.add_argument("--fs", action="append", choices=["ext4", "fat"])
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    known = [s.name for s in SCENARIOS]
    unknown = [n for n in a.scenario or [] if n not in known]
    if unknown:
        ap.error("no scenario named %s; the scenarios are %s" % (", ".join(unknown), ", ".join(known)))
    if a.points < 0 or a.seeds < 0:
        ap.error("--points and --seeds are 0 or more")
    cli = os.path.abspath(a.cli)
    shim = os.path.abspath(a.shim)
    work = os.path.abspath(a.work)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    # Its own copy of the program: a build while this runs changes nothing.
    own = os.path.join(work, "bin")
    os.makedirs(own)
    shutil.copy2(cli, os.path.join(own, os.path.basename(cli)))
    shutil.copy2(shim, os.path.join(own, os.path.basename(shim)))
    cli = os.path.join(own, os.path.basename(cli))
    shim = os.path.join(own, os.path.basename(shim))
    names = a.scenario or [s.name for s in SCENARIOS]
    fss = a.fs or ["ext4", "fat"]
    total_bad = 0
    t0 = time.time()
    summary = []
    for cls in SCENARIOS:
        if cls.name not in names:
            continue
        for fs in fss:
            scen = cls(cli)
            case = Case(scen, fs, work, cli, shim)
            t1 = time.time()
            try:
                case.prepare()
            except Fail as e:
                print("FAIL %s-%s: %s" % (cls.name, fs, e))
                total_bad += 1
                continue
            for p in case.problems:
                print("FAIL %s-%s, in the run itself: %s" % (cls.name, fs, p))
                total_bad += 1
            rnd = random.Random("%s-%s" % (cls.name, fs))
            pts = case.points(a.points, rnd)
            jobs = []
            for k in pts:
                jobs.append((k, "kill", 0))
                jobs.append((k, "power", 0))
                jobs.append((k, "names", 0))
                jobs.append((k, "drive-power", 0))
                for s in range(a.seeds):
                    seed = int(sha(("%s %s %d %d" % (cls.name, fs, k, s)).encode())[:8], 16)
                    jobs.append((k, "journal", seed))
                    jobs.append((k, "drive-journal", seed))
            n = max(1, min(a.jobs, len(jobs)))
            chunks = [jobs[i::n] for i in range(n)]
            q = multiprocessing.Queue()
            procs = []
            for i, ch in enumerate(chunks):
                base = os.path.join(case.dir, "w%d" % i)
                os.makedirs(base, exist_ok=True)
                pr = multiprocessing.Process(target=worker, args=(case, ch, base, q))
                pr.start()
                procs.append(pr)
            results = []
            for _ in procs:
                results.extend(q.get())
            for pr in procs:
                pr.join()
            checked = sum(1 for r in results if r[3] == "checked")
            bad_here = 0
            shown_kinds = {}
            for k, variant, seed, how, bad in sorted(results, key=lambda r: (r[0], r[1])):
                if how != "checked" or not bad:
                    continue
                bad_here += 1
                key = (variant, tuple(b[:60] for b in bad))
                shown_kinds[key] = shown_kinds.get(key, 0) + 1
                if shown_kinds[key] <= 2:
                    print("FAIL %s-%s, cut %s, %s%s:" % (cls.name, fs, describe_point(case, k), variant,
                                                         "" if not variant.endswith("journal") else " (seed %d)" % seed))
                    for b in bad[:6]:
                        print("    " + b)
            total_bad += bad_here
            line = "%-18s %-4s %5d changes, %4d cut points, %5d states, %5d different checked, %d failed, %.0f s" % (
                cls.name, fs, len(case.effects), len(pts), len(results), checked, bad_here, time.time() - t1)
            print(line, flush=True)
            summary.append(line)
            if not a.keep:
                for i in range(n):
                    shutil.rmtree(os.path.join(case.dir, "w%d" % i), ignore_errors=True)
    print("\n".join(["", "Power cuts and crashes:"] + summary))
    print("%s in %.0f s" % ("all passed" if total_bad == 0 else "%d FAILED" % total_bad, time.time() - t0))
    if not a.keep and total_bad == 0:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if total_bad else 0


if __name__ == "__main__":
    multiprocessing.set_start_method("fork")
    sys.exit(main())
