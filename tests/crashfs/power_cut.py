#!/usr/bin/env python3
"""Power cuts and crashes in the middle of BRODALF's jobs (Linux).

Each scenario sets up a catalog, a drive (a folder) and backup roots, then
runs one command of brodalf-cli with tests/crashfs/crashfs.c loaded, which
writes down every change the command makes to the drive, the catalog's
folder and a restore's destination, with every fsync and syncfs, in the
order they took effect. The scenarios (--scenario NAME):

  first-backup, next-backup, encrypted-backup   a backup
  restore, restore-keep-both   a restore (with --keep-both, into a folder
                               with files in the way)
  restore-before-change        a restore into the backup root itself, with the
                               files that something encrypted as before that
  check, verify-unread         a check; verify --unread
  backup-clone                 a backup to a copy of the drive: what only
                               the disk it was copied from has stays known
  drive-setup, drive-wiped     a drive set up; set up again with --wiped
  drive-same                   set up again with --same: its ID file gone,
                               its copies still on it
  recover                      the catalog recovered from a drive
  scan                         a scan: only the catalog's folder changes
  catch-up                     files in a backup root that are behind their
                               last backup brought up to date: at every cut
                               what was there is there, under its name or
                               beside it, or whole on the drive with the
                               last version in its place
  backup-pc-lost, encrypted-backup-pc-lost   a backup as above, and with
                               the power the PC goes: the drive alone gives
                               back every file that is whole on it, and says
                               of the others that they are not
  recover-cut                  the catalog recovered from a drive whose last
                               backup was cut off
  take-in-cut                  what another copy of the database knows brought
                               in, the last backup of that one cut off
  take-in                      what another copy of the database on the drive
                               knows brought in: all of it or nothing
  leftovers                    leftovers --remove --yes: only .brodalf-tmp
                               files go, never a copy of a file so named
  drive-test-write, drive-test-read   the drive test (the recorder tells
                               it the drive has 23 MB free)
  passphrase, recovery-key, encrypt-catalog   a new passphrase (copies of
                               the catalog to the drive too), a new recovery
                               key with its sheet, the catalog file encrypted
  place                        a backup to an extra place (starred files)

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
  drive-power, drive-journal   the drive pulled (power or journal); the
              PC's own disk (catalog, destination) as after a kill
  drive-liar  a drive that says a flush is done without writing out its
              cache, so flushes count for nothing on it: it keeps any
              in-order part of its changes of names and folders, and of
              its data each write kept, lost, torn or left as zeros
  drive-liar-zeros   the same, keeping every change of names and no data
              (names and sizes reached the disk, what was in its cache
              never did)

and for each, as a user would after the power came back:

  1. the catalog opens (a lock file the cut left is removed first, as on
     Linux one has to by hand), read alone and then to be changed: it is a
     database used in place, whose log takes each change before the file
     does, and every write to either is in the record;
  2. a check of the drive finds every copy the catalog counts, whole; on a
     drive that ignored flushes it may find copies missing or damaged
     (exit 2, never 1), and then every copy the catalog still counts gives
     its file back whole (export's list against a restore);
  3. no file under its real name is torn: one that BRODALF renamed or
     linked into place has the whole of what it had when it was named
     (not on a drive that ignored flushes, which holds what it likes);
  4. the command run again ends as it did when nothing went wrong (after
     a drive that ignored flushes, run again starts with the check of 2);
  5. then: a check finds every copy whole, the drive holds every file
     (status: none behind, none missing, none damaged), a restore gives
     the backup roots back byte for byte, and what each scenario adds;
  6. nothing that was on the drive or in the destination at the cut is
     gone or changed afterwards (BRODALF deletes only its own scratch
     files; a damaged drive ID file set aside is kept), and nothing in the
     run itself removed, replaced or truncated a file that was not
     BRODALF's own scratch file or the catalog;
  7. cut at its very end (power, journal, names, drive-power,
     drive-journal), every file the run made is there for good.

Each scenario says what 1, 2, 4 and 5 are for it: a new passphrase or
recovery key must leave the catalog opening with exactly one of the old
and the new secret, a catalog recovered from the drive opening with one
the person has, and a new recovery key only with a sheet holding it.

The second cut: for a few first cuts (BRODALF_POWER_CUT_SECOND, or
--second: how many, spread over the barriers below; default 1, "all" for
every barrier, 0 for none) cut under power, journal and drive-liar, the
state is rebuilt, the command run again in it is recorded with that state
as its starting point, and that run again is cut in turn, at its end and
right after each of its barriers, under power and journal. Checks 1, 2,
3, 6 and 7 apply there, with 2 being that every copy the catalog counts
after the last save is whole.

Run as
  power_cut.py --cli build/brodalf-cli --shim build/libcrashfs.so --work DIR
               [--points N] [--seeds N] [--second N|all] [--jobs N]
               [--scenario NAME]... [--fs ext4|fat]... [--shard K/N] [--keep]
  power_cut.py --list      the scenarios' names

--points: crash points per scenario and file system, sampled, beside the
points always cut (below); 0: every point. --seeds: random states per
point for the journal and drive-liar kinds (0: none of them; the second
cut still takes one). Their defaults, 8 points, 1 seed and a second cut
of 1, are what ctest runs (about 18 minutes on 4 cores; the flushes of the
database's log alone are some 30 points of a backup); BRODALF_POWER_CUT_POINTS,
BRODALF_POWER_CUT_SEEDS and BRODALF_POWER_CUT_SECOND in the environment
set others (CI's runs), and the options set others still. An unknown
--scenario is an error.

Always cut, however few points are asked for: the start and the end, and
right after each barrier, where what lasts on the disk changes: each flush
in the catalog's folder (a save's data, and the folder once the save is
renamed into place), each catalog save renamed into place (on this PC or a
drive), and each group's new names flushed (on the drive or a restore's
destination). A gap in the order of work (a copy counted before it lasts,
a file named before its data lasts) shows there, and a sampled point
rarely lands in that narrow window.

A state that two points or kinds leave alike is given to BRODALF once; what
the model alone tells (3 and 7) is checked for each. The recorder says each
flush worked and passes none on to the disk that --work is on (CRASHFS_QUICK),
which may be one in memory. --cli is brodalf-cli-cut, whose passphrases cost
little to try (cut_hook.c); brodalf-cli itself does too, more slowly.

The file system kinds: ext4 (BRODALF trusts syncfs there and flushes a group
with one) and fat (the recorder says FAT, so BRODALF fsyncs each file and
folder, as on FAT, exFAT and NTFS through FUSE).

Not modelled: a drive that reorders its changes of names (the liar keeps
them in order) or a PC's own disk that ignores flushes; a third cut, or a
second one under names, kill or drive-liar, or away from a barrier; two
programs at once; folders' times, permissions and other attributes; bad
sectors and bit rot (the check's own tests do those); Windows's file
systems and calls; the GUI's own order of work.
"""
import argparse
import collections
import glob
import csv
import hashlib
import json
import multiprocessing
import os
import random
import shutil
import stat
import subprocess
import re
import sys
import time

# The catalog's log, and the new file made when its encryption is turned on or
# off, are its own; the catalog itself is used in place (in_place). A
# recovery makes the database under <name>.new, and that has a log too.
SCRATCH_ENDS = (".brodalf-tmp", ".lock", ".brodalf-wal", ".brodalf.new", ".brodalf.new-wal", ".brodalf.new.new")


def is_scratch(path):
    base = os.path.basename(path)
    if base.endswith(SCRATCH_ENDS) or ".brodalf-tmp." in base:
        return True
    # tmp names with a number: name.1.brodalf-tmp
    if "-drive-test" in path:
        return True
    return False


def in_place(path):
    """The catalog on the PC: a database written in place, page by page with
    its log, so it is judged by opening it (check 1), not by its bytes."""
    return "/cat/" in path and path.endswith(".brodalf")


class Kept:
    """What was worked out last, by a key, up to so many bytes of it."""

    def __init__(self, cap):
        self.cap = cap
        self.size = 0
        self.of = collections.OrderedDict()

    def get(self, key):
        v = self.of.get(key)
        if v is None:
            return None
        self.of.move_to_end(key)
        return v[0]

    def put(self, key, value, size):
        self.of[key] = (value, size)
        self.size += size
        while self.size > self.cap and len(self.of) > 1:
            self.size -= self.of.popitem(last=False)[1][1]


SHAS = Kept(96 << 20)  # id of the bytes: them (so that the id stays theirs) and their hash


def sha(b):
    if len(b) < 512 or not isinstance(b, bytes):
        return hashlib.sha1(b).hexdigest()
    was = SHAS.get(id(b))
    if was is None:
        was = (b, hashlib.sha1(b).hexdigest())
        SHAS.put(id(b), was, len(b))
    return was[1]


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
        self.built = Kept(96 << 20)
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
        db = path.endswith(".brodalf") and not (root_of(model.roots, path) or "").endswith("/drive")  # the database itself; its copies on a drive stay
        if path in initial_names and not is_scratch(path) and not db:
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
            # A name removed while its file keeps another is a move (a
            # rename that may not replace is a link and an unlink).
            if op == "UNLINK":
                if p in initial_names and not any(v == names.get(p) for q, v in names.items() if q != p):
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


def on_drive(e):
    return (e.get("root") or "").endswith("/drive")


def is_liar(variant):
    return variant.startswith("drive-liar")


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
    liar_upto = -1
    if is_liar(variant):
        # A drive that acknowledges a flush without writing out its cache:
        # its flushes count for nothing. It keeps any in-order prefix of its
        # changes of names and folders (all of them for drive-liar-zeros)...
        drive_meta = [e["i"] for e in effects[:k] if e["kind"] == "meta" and on_drive(e)]
        keep = len(drive_meta) if variant == "drive-liar-zeros" else rnd.randint(0, len(drive_meta))
        liar_upto = drive_meta[keep - 1] + 1 if keep else -1

    writes = {}  # inode: [(effect, how much of it stays)], in order

    for e in effects[:k]:
        kind = e["kind"]
        if kind in ("syncall", "fsync", "dsync", "fdatasync"):
            continue
        durable = is_durable(e, marks)
        v = variant
        if variant.startswith("drive-"):
            # The drive cut, the PC's own disk (catalog, destination) as a
            # journal keeps it once it has caught up: all there.
            v = "kill" if not on_drive(e) else variant[6:]
        if v == "kill":
            take = "all"
        elif v.startswith("liar"):
            # ... and of what was written to it, flushed or not, each write
            # kept, lost, torn or left as zeros (all zeros for
            # drive-liar-zeros: the names and sizes reached the disk, the
            # data in its cache never did).
            if kind == "meta":
                take = "all" if e["i"] < liar_upto else None
            elif v == "liar-zeros":
                take = "zeros" if kind == "data" else "all"
            elif kind == "attr":
                take = "all" if rnd.random() < 0.5 else None
            else:
                take = rnd.choice(["all", None, "torn", "zeros"])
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
            writes.setdefault(e["ino"], []).append((e["i"], take))
        elif kind == "attr":
            mtimes[e["ino"]] = e["mtime"]
    for iid, done in writes.items():
        content[iid] = written(model, effects, iid, done, seed)
    return names, content, mtimes, setter


def written(model, effects, iid, done, seed):
    """A file's bytes after the writes in done, each whole ("all"), torn or
    as zeros. States share most of their files: each is made once."""
    key = (iid, seed if any(how == "torn" for _, how in done) else None, tuple(done))
    was = model.built.get(key)
    if was is not None:
        return was
    d = bytearray(model.inodes[iid].data)
    for i, how in done:
        w = effects[i]["w"]
        if w[0] == "trunc":
            n = w[1]
            if len(d) >= n:
                del d[n:]
            else:
                d.extend(bytes(n - len(d)))
            continue
        off, payload = w[1], w[2]
        end = off + len(payload)
        if how == "zeros":
            payload = bytes(len(payload))
        elif how == "torn":
            rnd = random.Random("%d %d" % (seed, i))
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
        if len(d) < off:
            d.extend(bytes(off - len(d)))
        d[off:off + len(payload)] = payload
    d = bytes(d)
    model.built.put(key, d, len(d))
    return d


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


def fingerprint(model, shown, content, mtimes, run, extra=()):
    """What a state holds, whatever the point and the run (its folder is
    left out of the names), and which names are one file."""
    h = hashlib.sha1(repr(extra).encode())
    first = {}
    for p in sorted(shown):
        iid = shown[p]
        name = p[len(run):]
        h.update(name.encode("utf-8", "surrogateescape"))
        if model.inodes[iid].is_dir:
            h.update(b"/")
        elif iid in first:
            h.update(b"=" + first[iid].encode("utf-8", "surrogateescape"))
        else:
            first[iid] = name
            h.update(sha(content[iid]).encode() + str(mtimes.get(iid)).encode())
        h.update(b"\n")
    return h.hexdigest()


def claim(case, fp):
    """Whether this state is the caller's to check: of the states alike,
    in all of a case's processes, one is checked."""
    try:
        os.close(os.open(os.path.join(case.seen, fp), os.O_CREAT | os.O_EXCL | os.O_WRONLY))
        return True
    except FileExistsError:
        return False


# ---- Running BRODALF -------------------------------------------------------

CAT = "cat/c.brodalf"
OLD_PASS = "correct horse battery staple"
NEW_PASS = "a new passphrase for the passphrase scenario"
# Every variable these scripts and the recorder set, cleared before each run.
OWN_VARS = ("LD_PRELOAD", "BRODALF_RECOVERY_KEY", "CRASHFS_LOG", "CRASHFS_WATCH", "CRASHFS_FSTYPE", "CRASHFS_FREE_BYTES",
            "CRASHFS_QUICK")
SHIM = None  # the recorder, loaded into every run: it leaves the real disk's flushes out (CRASHFS_QUICK)


def cli_env(base):
    env = dict(os.environ)
    for v in ("TMPDIR", "TMP", "TEMP"):
        env[v] = os.path.join(base, "tmp")
    env["BRODALF_STATE"] = env["XDG_STATE_HOME"] = env["LOCALAPPDATA"] = os.path.join(base, "state")
    env["BRODALF_LOG"] = os.path.join(base, "state", "brodalf.log")
    env["BRODALF_PASSPHRASE"] = env["BRODALF_NEW_PASSPHRASE"] = OLD_PASS
    for v in OWN_VARS:
        env.pop(v, None)
    if SHIM:
        env["LD_PRELOAD"] = SHIM
        env["CRASHFS_QUICK"] = "1"
    return env


def run_cli(cli, base, args, extra_env=None, split=False):
    """Exit code and output (stdout and stderr together; with split, the
    two apart)."""
    env = cli_env(base)
    for k, v in (extra_env or {}).items():
        if v is None:
            env.pop(k, None)
        else:
            env[k] = v
    os.makedirs(env["TMPDIR"], exist_ok=True)
    os.makedirs(env["BRODALF_STATE"], exist_ok=True)
    p = subprocess.run([cli] + args, cwd=base, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE if split else subprocess.STDOUT, timeout=600)
    out = p.stdout.decode("utf-8", "replace")
    if split:
        return p.returncode, out, p.stderr.decode("utf-8", "replace")
    return p.returncode, out


def must(cli, base, args, code=0, env=None):
    rc, out = run_cli(cli, base, args, env)
    if rc != code:
        raise Fail("brodalf-cli %s: exit %d, expected %d\n%s" % (" ".join(args), rc, code, out))
    return out


def json_of(out):
    """The JSON a --json command printed. Warnings go to stderr, which the
    run merges into out, ahead of it: start at the first line that opens
    the JSON."""
    lines = out.splitlines(True)
    for i, line in enumerate(lines):
        if line.lstrip()[:1] in ("[", "{"):
            out = "".join(lines[i:])
            break
    try:
        return json.loads(out)
    except ValueError:
        return None


ON_DISK = {}  # path: (what stat said, the hash, when it was hashed)


def signature(st):
    return st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns


def hash_on_disk(p, st):
    """The hash of the file at p. One hashed before is not read again while
    stat says the same of it; its change time (which no program can set)
    must have been well over a clock tick old when it was read."""
    was = ON_DISK.get(p)
    if was and was[0] == signature(st) and st.st_ctime_ns < was[2] - 50_000_000:
        return was[1]
    now = time.time_ns()
    with open(p, "rb") as f:
        h = hashlib.sha1(f.read()).hexdigest()
    ON_DISK[p] = (signature(st), h, now)
    return h


def files_in(root):
    """Every file under root (its path from there, with stat's answer) and
    every folder."""
    files, folders, todo = [], [], [""]
    while todo:
        at = todo.pop()
        with os.scandir(os.path.join(root, at)) as it:
            for e in it:
                rel = at + "/" + e.name if at else e.name
                if e.is_dir(follow_symlinks=False):
                    folders.append(rel)
                    todo.append(rel)
                else:
                    files.append((rel, e.stat()))
    return files, folders


def tree(root, skip_scratch=False):
    if not os.path.isdir(root):
        return {}
    return {rel: hash_on_disk(root + "/" + rel, st) for rel, st in files_in(root)[0]
            if not (skip_scratch and is_scratch(root + "/" + rel))}


def write_file(path, data, mtime_ns=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    if mtime_ns is not None:
        os.utime(path, ns=(mtime_ns, mtime_ns))


def remove_locks(base):
    """A lock file a cut left is removed by hand, as on Linux one has to."""
    d = os.path.join(base, "cat")
    for fn in os.listdir(d) if os.path.isdir(d) else []:
        if fn.endswith(".lock"):
            os.remove(os.path.join(d, fn))


def out_of_the_way(drive):
    """The drive is away. Not beside where it was, with another name: on a
    disk that is still there BRODALF finds it, and says that it was moved."""
    away = os.path.join(os.path.dirname(drive) + "-as-recorded", "drive")
    shutil.rmtree(away, ignore_errors=True)
    os.makedirs(os.path.dirname(away), exist_ok=True)
    os.rename(drive, away)


def catalog_folder(drive):
    """BRODALF/<catalog id> on a drive (the folder with the drive's ID file)."""
    top = os.path.join(drive, "BRODALF")
    for fn in sorted(os.listdir(top)):
        if os.path.exists(os.path.join(top, fn, "BRODALF.media")):
            return os.path.join(top, fn)
    raise Fail("no catalog folder on " + drive)


# ---- What is checked, common to the scenarios ------------------------------

def listed(case, base, env):
    """Every file the catalog holds, with its copies, as export writes it."""
    out = os.path.join(base, "listed.csv")
    if os.path.exists(out):
        os.remove(out)
    rc, said = case.cli_run(base, ["export", CAT, out], env)
    if rc != 0:
        return "exit %d: %s" % (rc, said.strip()[:300])
    text = open(out, encoding="utf-8", errors="replace").read().replace(base, "").replace(case.run, "")
    os.remove(out)
    return text


def status_of(case, base, env=None):
    rc, out, err = case.cli_run(base, ["status", CAT, case.scen.label, "--json"], env, split=True)
    j = json_of(out)
    if rc != 0 or not isinstance(j, list) or not j:
        raise Fail("status of the drive: exit %d: %s" % (rc, (out + err).strip()[:300]))
    return j[0]


def status_clean(case, base, env, bad, what="afterwards"):
    try:
        st = status_of(case, base, env)
    except Fail as e:
        bad.append("%s, %s" % (what, e))
        return
    if st["files_behind"] or st["files_not_here"] or st["copies_bad"]:
        bad.append("%s the drive is short: %d behind, %d not on it, %d missing or damaged" %
                   (what, st["files_behind"], st["files_not_here"], st["copies_bad"]))


def restore_same(case, base, env, bad, want=None, what="a restore afterwards"):
    """A restore from the drive gives the backup roots back byte for byte
    (or, with want, exactly those files)."""
    want = case.src_tree if want is None else want
    restored = os.path.join(base, "restored")
    shutil.rmtree(restored, ignore_errors=True)
    rc, out = case.cli_run(base, ["restore", CAT, "restored", "--drive", "drive"], env)
    got = tree(restored)
    shutil.rmtree(restored, ignore_errors=True)
    if rc not in ((0, 2) if want is not case.src_tree else (0,)) or got != want:
        missing = sorted(set(want) - set(got))[:5]
        wrong = sorted(p for p in got if p in want and got[p] != want[p])[:5]
        extra = sorted(set(got) - set(want))[:5]
        bad.append("%s (exit %d) does not give the files back: missing %s, wrong %s, extra %s %s" %
                   (what, rc, missing, wrong, extra, out.strip()[-200:]))


def standard_after(case, base, ctx, bad, status=True, backup_first=False):
    """5: a check is clean, the drive holds every file, a restore gives the
    backup roots back."""
    env = ctx.get("env")
    if backup_first:
        rc, out = case.cli_run(base, ["backup", CAT, "drive"], env)
        if rc != 0:
            bad.append("a backup afterwards: exit %d: %s" % (rc, out.strip()[-300:]))
    rc, out = case.cli_run(base, ["check", CAT, "drive"], env)
    if rc != 0:
        bad.append("afterwards, a check of the drive: exit %d: %s" % (rc, out.strip()[-400:]))
    if status:
        status_clean(case, base, env, bad)
    restore_same(case, base, env, bad)


def counted_on_drive(case, base, env):
    """The files (relative to the backup root) whose copy, as they are now,
    the catalog counts on the drive: from export's list."""
    path = os.path.join(base, "counted.csv")
    rc, out = case.cli_run(base, ["export", CAT, path], env)
    if rc != 0:
        raise Fail("export: exit %d: %s" % (rc, out.strip()[-300:]))
    counted = set()
    with open(path, encoding="utf-8-sig", newline="") as f:
        rows = csv.reader(f)
        next(rows)
        for row in rows:
            if row[4] == "yes":
                continue
            if case.scen.label in [d.strip() for d in row[6].split(";")]:
                counted.add(row[1])
    os.remove(path)
    return counted


def liar_counted_whole(case, base, ctx, bad):
    """After a check of a drive that ignored flushes: every copy the catalog
    still counts on it is whole, so the files it holds as they are now come
    back from it byte for byte. (A torn or missing copy counted as good is
    what this catches.)"""
    env = ctx.get("env")
    try:
        counted = counted_on_drive(case, base, env)
    except Fail as e:
        bad.append("after a check of the drive: " + str(e))
        return
    out_dir = os.path.join(base, "liar-restored")
    shutil.rmtree(out_dir, ignore_errors=True)
    rc, out = case.cli_run(base, ["restore", CAT, "liar-restored", "--drive", "drive"], env)
    got = tree(out_dir)
    shutil.rmtree(out_dir, ignore_errors=True)
    want = case.want_restored()
    old = case.scen.earlier(case)
    wrong = sorted(p for p in counted if p in want and got.get(p) != want[p] and (p not in old or got.get(p) != old[p]))
    if wrong:
        bad.append("after a check, the catalog counts %d copies on the drive that do not give the file back whole "
                   "(restore exit %d): %s" % (len(wrong), rc, wrong[:5]))


def drive_gets_in(case, base, tries, bad, what="before running again"):
    """The person can get in from the drive alone: a catalog recovered from
    it opens with one of the secrets in tries ((env, extra args) pairs)."""
    rec, said = os.path.join(base, "rec"), []
    for env, extra in tries:
        shutil.rmtree(rec, ignore_errors=True)
        os.makedirs(rec)
        rc, out = case.cli_run(base, ["recover", "drive", "rec/r.brodalf"] + extra, env)
        if rc == 0:
            shutil.rmtree(rec, ignore_errors=True)
            return True
        said.append(out.strip()[-600:])
        # The newest copy needs the other secret, which found it damaged (a
        # drive that lied): the older one this secret opens, as it is told.
        m = re.search(r"give that copy:\s+brodalf-cli recover (\S+\.brodalf) ", out)
        if m:
            rc, out = case.cli_run(base, ["recover", m.group(1), "rec/r.brodalf"] + extra, env)
            if rc == 0:
                shutil.rmtree(rec, ignore_errors=True)
                return True
            said.append(out.strip()[-600:])
    shutil.rmtree(rec, ignore_errors=True)
    bad.append("%s, no catalog copy on the drive opens with any secret the person has: %s" % (what, "\n    and: ".join(said)))
    return False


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


def first_backup_setup(cli, run, encrypt=False, env=None, extra=None):
    rnd = random.Random(1)
    make_sources(os.path.join(run, "src"), rnd)
    if extra:
        extra(os.path.join(run, "src"))
    for d in ("cat", "drive", "dest"):
        os.makedirs(os.path.join(run, d), exist_ok=True)
    must(cli, run, ["new", CAT, os.path.join(run, "src")], env=env)
    must(cli, run, ["drive", CAT, "drive", "D"] + (["--encrypt"] if encrypt else []), env=env)
    must(cli, run, ["target", CAT, "1", "1"], env=env)
    must(cli, run, ["scan", CAT], env=env)


class Scenario:
    """setup(run) prepares <run>/src (not watched) and <run>/{cat,drive,dest}
    (watched); cmd is the command recorded. The checks after each cut, in
    order: 3 (from the model), 7 (at the end: what the run made lasts), 1
    opens, 2 counted, 4 again (first cuts only), 5 afterwards (first cuts
    only), 6 (nothing there at the cut gone or changed). Each scenario
    says what 1, 2, 4 and 5 are for it."""
    name = ""
    label = "D"            # the drive's (or extra place's) name in the catalog
    check_drive = True     # 2: a check of the drive before running again
    status_after = True    # 5: the drive's status afterwards
    free_bytes = None      # every run told the drive has this much free space (the drive test)
    precious = ()          # paths (from the run's folder) named like scratch that must stay as they were

    def __init__(self, cli):
        self.cli = cli

    def cmd(self, base):
        raise NotImplementedError

    def setup(self, run):
        raise NotImplementedError

    def env(self, case, base):
        """For every run of brodalf-cli in base."""
        if self.free_bytes is None:
            return {}
        return {"LD_PRELOAD": case.shim, "CRASHFS_WATCH": os.path.join(base, "drive"),
                "CRASHFS_FREE_BYTES": str(self.free_bytes)}

    def main_env(self, case, base, ctx):
        """For the command itself, recorded and run again."""
        return ctx.get("env")

    def list_env(self, case):
        """What opens the catalog once the command ran."""
        return None

    def record_checks(self, case):
        """Problems in the recorded run itself, beyond the common ones."""
        return []

    def opens(self, case, base, ctx, bad):
        """1: the catalog opens."""
        remove_locks(base)
        rc, out = case.cli_run(base, ["status", CAT, "--json"], ctx.get("env"))
        if rc != 0:
            bad.append("the catalog does not open (exit %d): %s" % (rc, out.strip()[:300]))
            return False
        return True

    def counted(self, case, base, ctx, bad):
        """2: a check of the drive finds every copy the catalog counts,
        whole. On a drive that ignored flushes it may find copies missing
        or damaged (exit 2), but never counts one that is not whole."""
        if not self.check_drive:
            return
        rc, out = case.cli_run(base, ["check", CAT, "drive"], ctx.get("env"))
        if is_liar(ctx["variant"]) or is_liar(ctx.get("first_variant", "")):
            if rc not in (0, 2):
                bad.append("a check of the drive that ignored flushes: exit %d: %s" % (rc, out.strip()[-400:]))
            else:
                liar_counted_whole(case, base, ctx, bad)
        elif rc != 0:
            bad.append("before running again, a check of the drive: exit %d: %s" % (rc, out.strip()[-400:]))

    def again(self, case, base, ctx, bad):
        """4: the command run again ends as it did when nothing went wrong."""
        rc, out = case.main(base, self.cmd(base), self.main_env(case, base, ctx))
        if rc != case.code:
            bad.append("running it again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-500:]))

    def afterwards(self, case, base, ctx, bad):
        standard_after(case, base, ctx, bad, status=self.status_after)

    def earlier(self, case):
        """Files (path: content) of the backup roots as they were before:
        what a copy the catalog counts may hold when the catalog has not
        yet seen them change."""
        return {}

    def excused(self, problem):
        """A file there before the run may go in it."""
        return False

    def state(self, case, base, variant, bad):
        """What every state, as the cut left it, must hold."""

    def kept(self, root, rel):
        """6: a file there at the cut that may change afterwards."""
        return root == "cat" and rel.endswith(".brodalf")  # the catalog itself is saved over


class FirstBackup(Scenario):
    name = "first-backup"

    def setup(self, run):
        first_backup_setup(self.cli, run)

    def cmd(self, base):
        return ["backup", CAT, "drive"]


class EncryptedBackup(FirstBackup):
    name = "encrypted-backup"

    def setup(self, run):
        first_backup_setup(self.cli, run, encrypt=True)


class NextBackup(FirstBackup):
    name = "next-backup"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        change_sources(os.path.join(run, "src"), random.Random(2))
        must(self.cli, run, ["scan", CAT])


def restore_setup(cli, run):
    first_backup_setup(cli, run)
    must(cli, run, ["backup", CAT, "drive"])
    src = os.path.join(run, "src")
    dest = os.path.join(run, "dest")
    # Already there as it should be; in the way with other contents;
    # nothing to do with BRODALF.
    os.makedirs(os.path.join(dest, "folder 04", "sub"))
    shutil.copy2(os.path.join(src, "folder 04", "sub", "file-010.txt"),
                 os.path.join(dest, "folder 04", "sub", "file-010.txt"))
    write_file(os.path.join(dest, "folder 05", "sub", "file-011.txt"), b"the user's own, not the backup's")
    write_file(os.path.join(dest, "notes.txt"), b"mine")


def cut_backup(scen, run, cat, skip, args=()):
    """A backup to the drive ended with kill -9 once skip files have their
    names there."""
    env = {"LD_PRELOAD": os.path.join(os.path.dirname(scen.shim), "libkill_at_rename.so"),
           "KILL_AT_RENAME": "*/BRODALF/", "KILL_AT_RENAME_SKIP": str(skip)}
    must(scen.cli, run, ["backup", cat, "drive"] + list(args), code=-9, env=env)
    remove_locks(run)


def whole_on(drive, want, sizes=None):
    """The files of want (path: hash) whose contents are on the drive, under
    a real name or still a temp name; with sizes (path: bytes), encrypted ones, told by the size
    at the place where a new file goes."""
    if sizes is None:
        there = {h for p, h in tree(drive).items() if "/" in p}
        return {p for p, h in want.items() if h in there}
    out = set()
    for folder in glob.glob(os.path.join(drive, "BRODALF", "*", "src")):
        for p, n in sizes.items():
            q = os.path.join(folder, p + ".bdenc")
            if os.path.exists(q) and os.path.getsize(q) == 40 + n + (n // 65536 + 1) * 16:
                out.add(p)
    return out


class BackupPcLost(NextBackup):
    """The power goes during a backup, and the PC with it: only the drive is
    left."""
    name = "backup-pc-lost"
    encrypted = False

    def setup(self, run):
        first_backup_setup(self.cli, run, encrypt=self.encrypted)
        must(self.cli, run, ["backup", CAT, "drive"])
        self.old = tree(os.path.join(run, "src"))
        change_sources(os.path.join(run, "src"), random.Random(2))
        must(self.cli, run, ["scan", CAT])
        self.sizes = None
        if self.encrypted:  # those that have a place of their own there
            self.sizes = {p: os.path.getsize(os.path.join(run, "src", p)) for p in tree(os.path.join(run, "src")) if p not in self.old}

    def opens(self, case, base, ctx, bad):
        return False  # it is lost

    def state(self, case, base, variant, bad):
        drive, new = os.path.join(base, "drive"), os.path.join(base, "new")
        for d in ("state", "cat", "new", "back"):
            shutil.rmtree(os.path.join(base, d), ignore_errors=True)
        os.makedirs(new)
        before = tree(drive, skip_scratch=True)
        rc, out = case.cli_run(base, ["recover", "drive", "new/r.brodalf"])
        if rc != 0:
            if is_liar(variant):
                drive_gets_in(case, base, [({}, [])], bad, what="with the PC lost")
            else:
                bad.append("the PC lost, recover: exit %d: %s" % (rc, out.strip()[-500:]))
            return
        rc, said = case.cli_run(base, ["restore", "new/r.brodalf", "back", "--drive", "drive"])
        got = tree(os.path.join(base, "back"))
        for p, h in sorted(got.items()):
            if h not in (case.src_tree.get(p), self.old.get(p)):
                bad.append("the PC lost, %s came back as it never was" % p)
        if not is_liar(variant):
            whole = whole_on(drive, case.src_tree, self.sizes)
            gone = sorted(p for p in whole if got.get(p) != case.src_tree[p])
            if gone:
                bad.append("the PC lost, %d files whole on the drive do not come back: %s (recover: %s; restore: %s)" %
                           (len(gone), gone[:5], out.strip()[-300:], said.strip()[-300:]))
            if rc not in (0, 2):
                bad.append("the PC lost, restore: exit %d: %s" % (rc, said.strip()[-300:]))
            # A file that the copy of the database knows, and that is not on
            # the drive, is not passed over.
            rc2, js = case.cli_run(base, ["check", "new/r.brodalf", "drive"])
            if rc2 != 0:
                bad.append("the PC lost, a check of the drive: exit %d: %s" % (rc2, js.strip()[-300:]))
            m = re.search(r"(\d+) never backed up", said)
            known = len(got) + (int(m.group(1)) if m else 0)
            short = m and m.group(1) != "0" or "as an older version" in said
            if known < len(self.old) - 4 or (rc == 2) != bool(short):
                bad.append("the PC lost, restore does not say what is not there: exit %d: %s" % (rc, said.strip()[-300:]))
        now = tree(drive, skip_scratch=True)
        if any(now.get(p) != h for p, h in before.items()):
            bad.append("the PC lost, the drive's files changed")


class EncryptedPcLost(BackupPcLost):
    name = "encrypted-backup-pc-lost"
    encrypted = True


class Restore(Scenario):
    name = "restore"

    def setup(self, run):
        restore_setup(self.cli, run)

    def cmd(self, base):
        return ["restore", CAT, "dest", "--drive", "drive"]

    def afterwards(self, case, base, ctx, bad):
        """The destination holds what it should and every file that was
        there before, as it was."""
        got = tree(os.path.join(base, "dest"), skip_scratch=True)
        want = {p: v for p, v in case.final_tree["dest"].items() if not is_scratch(p)}
        if got != want:
            missing = sorted(set(want) - set(got))[:5]
            wrong = sorted(p for p in got if p in want and got[p] != want[p])[:5]
            extra = sorted(set(got) - set(want))[:5]
            bad.append("the destination after restoring again differs: missing %s, wrong %s, extra %s" % (missing, wrong, extra))


class KeepBoth(Restore):
    """A restore with --keep-both into a destination with files in the way:
    a file in the way gets the restored one beside it."""
    name = "restore-keep-both"

    def cmd(self, base):
        return ["restore", CAT, "dest", "--drive", "drive", "--keep-both"]


class Check(FirstBackup):
    name = "check"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])

    def cmd(self, base):
        return ["check", CAT, "drive"]


class Clone(FirstBackup):
    """The first backup to a copy of the drive made before the last backup to it:
    what only the disk it was copied from has is kept on record apart, at every
    cut, and not said to be gone."""
    name = "backup-clone"
    check_drive = False  # the first check says what the disk before has: exit 2 (afterwards)
    only_there = "src/letter only there.txt"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        drive, spare = os.path.join(run, "drive"), os.path.join(run, "spare")
        must(self.cli, run, ["backup", CAT, "drive"])
        shutil.copytree(drive, spare, copy_function=shutil.copy2)
        letter = os.path.join(run, self.only_there)
        with open(letter, "w") as f:
            f.write("written after the drive was copied\n")
        must(self.cli, run, ["backup", CAT, "drive", "--scan"])
        os.remove(letter)
        must(self.cli, run, ["scan", CAT])
        shutil.rmtree(drive)
        os.rename(spare, drive)

    def afterwards(self, case, base, ctx, bad):
        env = ctx.get("env")
        rc, out = case.cli_run(base, ["check", CAT, "drive"], env)
        if rc not in (0, 2):
            bad.append("afterwards, a check of the copy: exit %d: %s" % (rc, out.strip()[-400:]))
        rc, out, _ = case.cli_run(base, ["deleted", CAT, "--json"], env, split=True)
        it = [f for f in json.loads(out) if f["path"] == os.path.basename(self.only_there)] if rc == 0 else []
        if not it or not it[0]["restorable"] or it[0]["no_good_copy_left"] or not it[0]["only_on_another_disk_of_a_drive"]:
            bad.append("what only the disk before has is not said to be there: exit %d: %s" % (rc, it or out.strip()[-400:]))
        standard_after(case, base, ctx, bad, status=True, backup_first=True)


class Verify(Check):
    """Reading back only the copies never read back."""
    name = "verify-unread"

    def cmd(self, base):
        return ["verify", CAT, "drive", "--unread"]


class DriveSetup(Scenario):
    name = "drive-setup"
    check_drive = False
    wiped = False

    def setup(self, run):
        rnd = random.Random(1)
        make_sources(os.path.join(run, "src"), rnd)
        for d in ("cat", "drive", "dest"):
            os.makedirs(os.path.join(run, d), exist_ok=True)
        must(self.cli, run, ["new", CAT, os.path.join(run, "src")])
        must(self.cli, run, ["target", CAT, "1", "1"])
        must(self.cli, run, ["scan", CAT])

    def cmd(self, base):
        return ["drive", CAT, "drive", "D"]

    def again(self, case, base, ctx, bad):
        rc, out = case.main(base, self.cmd(base))
        if rc == case.code:
            return
        # Already set up, if the cut came after it was: a backup to it
        # shows it is the catalog's drive.
        rc2, out2 = case.main(base, ["backup", CAT, "drive"])
        if rc2 == 0:
            return
        if is_liar(ctx["variant"]) or self.wiped:
            # A drive that ignored flushes may have lost its ID file though
            # the catalog was saved knowing it: the person is told to set it
            # up again as that drive with its copies still on it (since
            # 0.24.0 --wiped is refused while they are on the disk), or
            # wiped, as for a disk reformatted.
            if not self.wiped:
                rc3, out3 = case.main(base, ["drive", CAT, "drive", "--same", "D", "--yes"])
                if rc3 == 0:
                    return
            rc3, out3 = case.main(base, ["drive", CAT, "drive", "D", "--wiped", "D", "--yes"])
            if rc3 == 0:
                return
            if not self.wiped:
                # Cut before the catalog knew the drive: it says to set the
                # disk up as a new drive.
                rc3, out3 = case.main(base, ["drive", CAT, "drive", "D", "--new"])
                if rc3 == 0:
                    return
            bad.append("setting the drive up again: exit %d (%s); a backup to it: exit %d (%s); setting it up "
                       "again as D, wiped: exit %d: %s" % (rc, out.strip()[-300:], rc2, out2.strip()[-300:], rc3,
                                                         out3.strip()[-300:]))
            return
        bad.append("setting the drive up again: exit %d (%s); a backup to it: exit %d: %s" %
                   (rc, out.strip()[-300:], rc2, out2.strip()[-300:]))

    def afterwards(self, case, base, ctx, bad):
        standard_after(case, base, ctx, bad, status=False, backup_first=True)


class Wiped(DriveSetup):
    """Setting a disk up again as a wiped drive: its copies are marked
    missing before its ID file is written back. The drive's copies are
    gone by the scenario itself, so there is no check of it before running
    again."""
    name = "drive-wiped"
    wiped = True

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        drive = os.path.join(run, "drive")
        for fn in os.listdir(drive):
            p = os.path.join(drive, fn)
            shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)

    def cmd(self, base):
        return ["drive", CAT, "drive", "D", "--wiped", "D", "--yes"]

    def afterwards(self, case, base, ctx, bad):
        standard_after(case, base, ctx, bad, status=True, backup_first=True)


class Same(DriveSetup):
    """Setting a disk up again as the drive it was, its ID file gone but its
    copies still on it (--same): every copy is made due for a read back,
    and the catalog saved so, before its ID file is written back."""
    name = "drive-same"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        for root, dirs, files in os.walk(os.path.join(run, "drive")):
            if "BRODALF.media" in files:
                os.remove(os.path.join(root, "BRODALF.media"))

    def cmd(self, base):
        return ["drive", CAT, "drive", "D", "--same", "D", "--yes"]

    def again(self, case, base, ctx, bad):
        rc, out = case.main(base, self.cmd(base))
        if rc == case.code:
            return
        # Its ID file written back before the cut: a backup to it shows it
        # is the catalog's drive again.
        rc2, out2 = case.main(base, ["backup", CAT, "drive"])
        if rc2 == 0:
            return
        bad.append("setting the drive up again as D, the same: exit %d (%s); a backup to it: exit %d: %s" %
                   (rc, out.strip()[-300:], rc2, out2.strip()[-300:]))

    def afterwards(self, case, base, ctx, bad):
        standard_after(case, base, ctx, bad, status=True, backup_first=True)


class Recover(Scenario):
    name = "recover"
    status_after = False

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])

    def cmd(self, base):
        return ["recover", "drive", "cat/recovered.brodalf"]

    def again(self, case, base, ctx, bad):
        rec = os.path.join(base, "cat", "recovered.brodalf")
        if os.path.exists(rec):
            rc, out = case.cli_run(base, ["status", "cat/recovered.brodalf", "--json"])
            if rc != 0:
                bad.append("the recovered catalog left by the cut does not open (exit %d): %s" % (rc, out.strip()[:300]))
            # Recovering again refuses to write over it, as it should.
            return
        rc, out = case.main(base, self.cmd(base))
        if rc != case.code:
            bad.append("recovering again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-400:]))
            return
        rc, out = case.cli_run(base, ["status", "cat/recovered.brodalf", "--json"])
        if rc != 0:
            bad.append("the catalog recovered again does not open: " + out.strip()[:300])
        if os.path.exists(rec + ".lock"):
            bad.append("recovering left a lock file")


class RecoverCut(Recover):
    """The drive's last backup was cut off: recovering finds what that one
    had copied beside the list."""
    name = "recover-cut"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        change_sources(os.path.join(run, "src"), random.Random(2))
        must(self.cli, run, ["scan", CAT])
        cut_backup(self, run, CAT, 20)
        must(self.cli, run, ["check", CAT, "drive"])  # this one knows what is there, too

    def again(self, case, base, ctx, bad):
        Recover.again(self, case, base, ctx, bad)
        if bad or ctx.get("level") == 2 or is_liar(ctx["variant"]):
            return
        rc, out = case.cli_run(base, ["restore", "cat/recovered.brodalf", "back", "--drive", "drive"])
        got = tree(os.path.join(base, "back"))
        shutil.rmtree(os.path.join(base, "back"), ignore_errors=True)
        gone = sorted(p for p in whole_on(os.path.join(base, "drive"), case.src_tree) if got.get(p) != case.src_tree[p])
        if rc not in (0, 2) or gone:
            bad.append("recovered again, a restore: exit %d, not back though whole on the drive: %s %s" % (rc, gone[:5], out.strip()[-300:]))

    def afterwards(self, case, base, ctx, bad):
        standard_after(case, base, ctx, bad, status=True, backup_first=True)


class Scan(Scenario):
    """A scan changes only the catalog's folder."""
    name = "scan"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        self.before = tree(os.path.join(run, "src"))
        change_sources(os.path.join(run, "src"), random.Random(2))

    def cmd(self, base):
        return ["scan", CAT]

    def earlier(self, case):
        # Until the scan lasts, the files as the catalog has them are the
        # ones backed up, and a restore gives those back.
        return self.before

    def record_checks(self, case):
        bad = ["the scan changed %s, outside the catalog's folder" % e["name"][len(case.run) + 1:]
               for e in case.effects if e["kind"] == "meta" and not (e.get("root") or "").endswith("/cat")]
        bad += ["the scan wrote to a file outside the catalog's folder (%s)" % e["kind"]
                for e in case.effects if e["kind"] in ("data", "attr") and not (e.get("root") or "").endswith("/cat")]
        if tree(os.path.join(case.run, "src")) != case.src_tree:
            bad.append("the scan changed the backup root")
        return bad[:5]

    def afterwards(self, case, base, ctx, bad):
        standard_after(case, base, ctx, bad, backup_first=True)


class CatchUp(Scenario):
    """A new PC: the backup root (dest) holds the files as an older backup
    had them, the catalog and the drive a newer one."""
    name = "catch-up"
    ASIDE = ".brodalf-older"
    unsaved = "folder 04/sub/file-001.txt"  # its contents there are on no drive

    def setup(self, run):
        first_backup_setup(self.cli, run)
        src, dest = os.path.join(run, "src"), os.path.join(run, "dest")
        must(self.cli, run, ["backup", CAT, "drive"])
        shutil.rmtree(dest)
        shutil.copytree(src, dest, copy_function=shutil.copy2)
        change_sources(src, random.Random(2))
        # Contents a scan saw and no backup took.
        write_file(os.path.join(src, self.unsaved), b"seen, never backed up", 1_700_000_050_000_000_000)
        must(self.cli, run, ["scan", CAT])
        shutil.copy2(os.path.join(src, self.unsaved), os.path.join(dest, self.unsaved))
        write_file(os.path.join(src, self.unsaved), b"and then this", 1_700_000_060_000_000_000)
        # A folder where a file was.
        os.remove(os.path.join(src, "folder 06", "sub", "file-006.txt"))
        write_file(os.path.join(src, "folder 06", "sub", "file-006.txt", "in", "a.txt"), b"a folder now", 1_700_000_070_000_000_000)
        must(self.cli, run, ["backup", CAT, "drive", "--scan"])
        must(self.cli, run, ["root-move", CAT, "src", dest])
        must(self.cli, run, ["scan", CAT])

    def cmd(self, base):
        return ["catch-up", CAT]

    def opens(self, case, base, ctx, bad):
        if not super().opens(case, base, ctx, bad):
            return False
        # The drive (which the check of 2 finds, if there is one) and the
        # root are where this state's are.
        for args in ([["check", CAT, "drive"]] if ctx.get("level") == 2 and not is_liar(ctx["variant"]) else []) + \
                [["root-move", CAT, "src", os.path.join(base, "dest")]]:
            rc, out = case.cli_run(base, args, ctx.get("env"))
            if rc != 0:
                bad.append("%s: exit %d: %s" % (args[0], rc, out.strip()[-300:]))
        return True

    def state(self, case, base, variant, bad):
        was, now = tree(os.path.join(case.snap, "dest")), tree(os.path.join(base, "dest"))
        on_drive = set(tree(os.path.join(base, "drive")).values())
        for p, h in was.items():
            if h in (now.get(p), now.get(p + self.ASIDE)):
                continue
            if p == self.unsaved:
                bad.append("dest/%s, on no drive, is gone" % p)
            elif not is_liar(variant) and h not in on_drive:
                bad.append("the only good contents of dest/%s are gone" % p)
            new = case.src_tree.get(p)
            if now.get(p) != new and not (new is None and any(q.startswith(p + "/") for q in now)):
                bad.append("dest/%s is gone and its last version is not there" % p)

    def kept(self, root, rel):
        return root == "dest" or super().kept(root, rel)

    def excused(self, problem):
        return problem.startswith("removed ") and self.ASIDE in problem  # state() says whether it might

    def record_checks(self, case):
        self.ended(case, case.run, bad := [])
        if tree(os.path.join(case.run, "dest")).get(self.unsaved + self.ASIDE) != sha(b"seen, never backed up"):
            bad.append("the version no drive has was not kept")
        return bad

    def ended(self, case, base, bad):
        self.state(case, base, "", bad)
        now = tree(os.path.join(base, "dest"))
        gone = {"folder 01/sub/file-%03d.txt" % f for f in (3, 4, 5)}  # deleted before the last backup: a scan's business
        want = {p: h for p, h in case.src_tree.items() if p != "folder 02/moved.txt"}
        wrong = sorted(p for p in want if now.get(p) != want[p])
        extra = sorted(p for p in now if p not in case.src_tree and p not in gone and not p.endswith(self.ASIDE)
                       and p != "folder 02/sub/file-007.txt")
        if wrong or extra:
            bad.append("the root afterwards: wrong %s, extra %s" % (wrong[:5], extra[:5]))

    def afterwards(self, case, base, ctx, bad):
        self.ended(case, base, bad)
        for args in (["scan", CAT], ["check", CAT, "drive"]):
            rc, out = case.cli_run(base, args, ctx.get("env"))
            if rc != 0:
                bad.append("afterwards, %s: exit %d: %s" % (args[0], rc, out.strip()[-400:]))
            # file-006.txt is a folder now, and the root was pointed at this
            # state's folder: the scan asks about it.
            elif args[0] == "scan" and (" 0 changed" not in out or "an older version is here" in out or
                                        any("not here, v" in w and "file-006.txt" not in w for w in out.splitlines())):
                bad.append("afterwards, the scan finds: %s" % out.strip()[-400:])


class RestoreBefore(Scenario):
    """A new PC: some files on the drive are encrypted since. Everything into
    the backup root itself with those as they were before."""
    name = "restore-before-change"

    def setup(self, run):
        rnd, dest = random.Random(5), os.path.join(run, "dest")

        def pictures(src):
            for f in range(59):
                write_file(os.path.join(src, "pics", "p%02d.jpg" % f), b"\xff\xd8\xff\xe1\x12\x34Exif\0\0" + rnd.randbytes(1500), 1_700_000_001_000_000_000 + f)
            write_file(os.path.join(src, "pics", "names.txt"), b"who is on which picture\n" * 60, 1_700_000_001_000_000_059)

        first_backup_setup(self.cli, run, extra=pictures)
        src = os.path.join(run, "src")
        must(self.cli, run, ["backup", CAT, "drive"])
        # The person's own edit, found by a scan of its own. Of one that the scan of the change found the first
        # run says that it cannot be told, and ends with 2; run again after a cut it is what is there.
        write_file(os.path.join(src, "pics", "names.txt"), b"who is on which picture, and where\n" * 60, 1_700_000_090_000_000_000)
        must(self.cli, run, ["scan", CAT])
        self.good = tree(src)
        for f in range(12):
            write_file(os.path.join(src, "pics", "p%02d.jpg" % f), rnd.randbytes(1700), 1_700_000_100_000_000_000 + f)
        must(self.cli, run, ["backup", CAT, "drive", "--scan"])
        must(self.cli, run, ["root-move", CAT, "src", dest])

    def cmd(self, base):
        return ["restore", CAT, os.path.join(base, "dest"), "--before-change", "--drive", "drive"]

    def opens(self, case, base, ctx, bad):
        if not super().opens(case, base, ctx, bad):
            return False
        rc, out = case.cli_run(base, ["root-move", CAT, "src", os.path.join(base, "dest")], ctx.get("env"))
        if rc != 0:
            bad.append("root-move: exit %d: %s" % (rc, out.strip()[-300:]))
        return True

    def state(self, case, base, variant, bad):
        for p, h in tree(os.path.join(base, "dest"), skip_scratch=True).items():
            if h != self.good.get(p) and not is_liar(variant):
                bad.append("dest/%s is not as before" % p)

    def afterwards(self, case, base, ctx, bad):
        for args in (["scan", CAT], ["catch-up", CAT], ["scan", CAT]):
            rc, out = case.cli_run(base, args, ctx.get("env"))
            if rc != 0 or "is here, v" in out or "not brought up to date" in out:
                bad.append("afterwards, %s: exit %d: %s" % (args[0], rc, out.strip()[-400:]))
        got = tree(os.path.join(base, "dest"), skip_scratch=True)
        if got != self.good:
            bad.append("the root afterwards: not as before %s" % sorted(p for p in set(got) | set(self.good) if got.get(p) != self.good.get(p))[:5])


class TakeIn(Scenario):
    """Another copy of the database backed up to the drive too: what it knows
    is brought in whole or not at all, and only the catalog changes."""
    name = "take-in"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        other = "cat/other.brodalf"
        must(self.cli, run, ["recover", "drive", other])
        change_sources(os.path.join(run, "src"), random.Random(2))
        must(self.cli, run, ["backup", other, "drive", "--scan"])
        for p in glob.glob(os.path.join(run, "cat", "other*")):
            os.remove(p)

    def cmd(self, base):
        return ["take-in", CAT, os.path.join(base, "drive")]

    def state(self, case, base, variant, bad):
        if self.names_given(case, base) != tree(os.path.join(case.snap, "drive")):
            bad.append("the drive changed")

    def names_given(self, case, base):
        return tree(os.path.join(base, "drive"))

    def afterwards(self, case, base, ctx, bad):
        rc, out = case.cli_run(base, self.cmd(base), ctx.get("env"))
        if rc != 0 or "nothing to bring in" not in out:
            bad.append("afterwards there is more to bring in: exit %d: %s" % (rc, out.strip()[-300:]))
        # The backup root is already as the other copy left it.
        rc, out = case.cli_run(base, ["scan", CAT], ctx.get("env"))
        if rc != 0 or "not brought up to date" in out or " 0 new, 0 changed" not in out:
            bad.append("afterwards, the scan finds: exit %d: %s" % (rc, out.strip()[-400:]))
        standard_after(case, base, ctx, bad, backup_first=True)


class Leftovers(Scenario):
    """leftovers --remove --yes removes the half-written .brodalf-tmp files
    BRODALF left on the drive and nothing else: not a copy of the user's
    own file named like one."""
    name = "leftovers"
    odd = "odd name.brodalf-tmp"

    def setup(self, run):
        first_backup_setup(self.cli, run, extra=lambda src: write_file(os.path.join(src, self.odd),
                                                                         b"the user's own file, named like a temp file"))
        must(self.cli, run, ["backup", CAT, "drive"])
        folder = catalog_folder(os.path.join(run, "drive"))
        rel = os.path.relpath(folder, run)
        self.planted = [os.path.join(rel, "src", "folder 00", "sub", "file-000.txt.brodalf-tmp"),
                        os.path.join(rel, "src", "folder 03", "sub", "file-007.txt.1.brodalf-tmp"),
                        os.path.join(rel, "src", "big", "three.bin.brodalf-tmp")]
        rnd = random.Random(3)
        for p in self.planted:
            # Older than an hour, as leftovers counts only those (a younger
            # one may be a copy another BRODALF is writing now).
            write_file(os.path.join(run, p), rnd.randbytes(rnd.randint(1000, 300000)), 1_700_000_000_000_000_000)
        self.precious = (os.path.join(rel, "src", self.odd),)
        if not os.path.exists(os.path.join(run, self.precious[0])):
            raise Fail("the backup did not copy %s as %s" % (self.odd, self.precious[0]))

    def cmd(self, base):
        return ["leftovers", CAT, "drive", "--remove", "--yes"]

    def record_checks(self, case):
        planted = {os.path.join(case.run, p) for p in self.planted}
        return ["leftovers removed %s, not a half-written file BRODALF left" % e["name"][len(case.run) + 1:]
                for e in case.effects if e["kind"] == "meta" and e["op"] in ("unlink", "rmdir") and
                (e.get("root") or "").endswith("/drive") and e["name"] not in planted][:5]

    def afterwards(self, case, base, ctx, bad):
        left = [p for p in self.planted if os.path.exists(os.path.join(base, p))]
        if left:
            bad.append("half-written files left after removing them again: %s" % left)
        standard_after(case, base, ctx, bad)


class DriveTestWrite(Scenario):
    """drive-test write fills the drive's free space with test data, here a
    few megabytes (the recorder tells BRODALF the drive has that much
    free). The test data is BRODALF's own and may be removed; the copies on
    the drive are never touched."""
    name = "drive-test-write"
    free_bytes = 23 * 1024 * 1024

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        must(self.cli, run, ["option", CAT, "reserve_mb", "0"])

    def cmd(self, base):
        return ["drive-test", CAT, "drive", "write", "--yes", "--anyway"]

    def afterwards(self, case, base, ctx, bad):
        env = ctx.get("env")
        rc, out = case.cli_run(base, ["drive-test", CAT, "drive", "read"], env)
        if rc != 0:
            bad.append("reading the test data back afterwards: exit %d: %s" % (rc, out.strip()[-300:]))
        try:
            st = status_of(case, base, env)
            if st["drive_test"] != "passed":
                bad.append("afterwards the drive test reads %r, not passed" % st["drive_test"])
        except Fail as e:
            bad.append(str(e))
        standard_after(case, base, ctx, bad)


class DriveTestRead(DriveTestWrite):
    """drive-test read reads the test data back and removes it."""
    name = "drive-test-read"

    def setup(self, run):
        super().setup(run)
        must(self.cli, run, ["drive-test", CAT, "drive", "write", "--yes", "--anyway"],
             env={"LD_PRELOAD": self.shim, "CRASHFS_WATCH": os.path.join(run, "drive"),
                  "CRASHFS_FREE_BYTES": str(self.free_bytes)})

    def cmd(self, base):
        return ["drive-test", CAT, "drive", "read"]

    def again(self, case, base, ctx, bad):
        env = ctx.get("env")
        st = status_of(case, base, env)
        if st["drive_test"] == "passed":
            return  # read back before the cut, and the result saved
        rc, out = case.main(base, self.cmd(base), env)
        if rc != case.code:
            bad.append("reading the test data back again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-400:]))

    def afterwards(self, case, base, ctx, bad):
        env = ctx.get("env")
        try:
            st = status_of(case, base, env)
            if st["drive_test"] != "passed":
                bad.append("afterwards the drive test reads %r, not passed" % st["drive_test"])
        except Fail as e:
            bad.append(str(e))
        standard_after(case, base, ctx, bad)


class Place(Scenario):
    """A backup to an extra place: it gets the starred files only."""
    name = "place"
    label = "Cloud folder"
    status_after = False
    starred = ("folder 03", "big")

    def setup(self, run):
        rnd = random.Random(1)
        make_sources(os.path.join(run, "src"), rnd)
        for d in ("cat", "drive", "dest"):
            os.makedirs(os.path.join(run, d), exist_ok=True)
        must(self.cli, run, ["new", CAT, os.path.join(run, "src")])
        must(self.cli, run, ["target", CAT, "1", "1"])
        must(self.cli, run, ["scan", CAT])
        for s in self.starred:
            must(self.cli, run, ["star", CAT, "src", s])
        must(self.cli, run, ["place", CAT, "drive", self.label])

    def cmd(self, base):
        return ["backup", CAT, "drive"]

    def want(self, case):
        return {p: h for p, h in case.src_tree.items() if p.split("/")[0] in self.starred}

    def afterwards(self, case, base, ctx, bad):
        env = ctx.get("env")
        rc, out = case.cli_run(base, ["check", CAT, "drive"], env)
        if rc != 0:
            bad.append("afterwards, a check of the place: exit %d: %s" % (rc, out.strip()[-400:]))
        restore_same(case, base, env, bad, want=self.want(case), what="a restore from the place afterwards")


class PassphraseScenario(Scenario):
    """The catalog file encrypted, an encrypted drive, the catalog's copies
    written to it too."""

    def setup(self, run):
        first_backup_setup(self.cli, run, encrypt=True)
        must(self.cli, run, ["backup", CAT, "drive"])
        must(self.cli, run, ["encrypt-catalog", CAT, "on"])

    def opens_with(self, case, base, env, args=()):
        rc, out = case.cli_run(base, ["status", CAT, "--json"] + list(args), env)
        return rc == 0


class Passphrase(PassphraseScenario):
    """A new passphrase: the catalog opens with exactly one of the old and
    the new one, and so does a catalog recovered from the drive."""
    name = "passphrase"

    def cmd(self, base):
        return ["passphrase", CAT, "--drive", "drive"]

    def main_env(self, case, base, ctx):
        return dict(ctx.get("env") or {}, BRODALF_NEW_PASSPHRASE=NEW_PASS)

    def list_env(self, case):
        return {"BRODALF_PASSPHRASE": NEW_PASS}

    def opens(self, case, base, ctx, bad):
        remove_locks(base)
        ok = [p for p in (OLD_PASS, NEW_PASS) if self.opens_with(case, base, {"BRODALF_PASSPHRASE": p})]
        if len(ok) != 1:
            bad.append("the catalog opens with %d of the old and the new passphrase" % len(ok))
            return False
        ctx["env"] = {"BRODALF_PASSPHRASE": ok[0]}
        drive_gets_in(case, base, [({"BRODALF_PASSPHRASE": p}, []) for p in (OLD_PASS, NEW_PASS)], bad)
        return True

    def afterwards(self, case, base, ctx, bad):
        new = {"BRODALF_PASSPHRASE": NEW_PASS}
        if not self.opens_with(case, base, new) or self.opens_with(case, base, {"BRODALF_PASSPHRASE": OLD_PASS}):
            bad.append("afterwards the catalog does not open with the new passphrase alone")
        drive_gets_in(case, base, [(new, [])], bad, "afterwards")
        standard_after(case, base, {"env": new}, bad)


def key_in(out):
    j = json_of(out)
    return j.get("recovery_key") if isinstance(j, dict) else None


class RecoveryKey(PassphraseScenario):
    """A new recovery key, with its sheet: the catalog opens with exactly
    one of the old and the new key, and with a new one only when a sheet
    holding it is there, whole. A sheet already there is never written
    over (it may hold the key that works): run again after a cut that
    left one, the same command changes nothing, and the person gives
    --sheet a new name."""
    name = "recovery-key"

    def setup(self, run):
        super().setup(run)
        rc, out, err = run_cli(self.cli, run, ["recovery-key", CAT, "--json"], split=True)
        self.key0 = key_in(out)
        if rc != 0 or not self.key0:
            raise Fail("making the first recovery key: exit %d: %s" % (rc, err))

    def sheets(self, base):
        return ["dest/sheet.html"] + ["dest/sheet-%d.html" % i for i in range(2, 20)]

    def sheet(self, base):
        """The first sheet name not there yet: what the person gives."""
        return next(p for p in self.sheets(base) if not os.path.lexists(os.path.join(base, p)))

    def cmd(self, base, sheet=None):
        return ["recovery-key", CAT, "--sheet", sheet or self.sheet(base), "--drive", "drive", "--json", "--yes"]

    def keys(self, case, ctx):
        return [self.key0] + case.keys + ctx.get("more_keys", [])

    def opens_key(self, case, base, key):
        return self.opens_with(case, base, {"BRODALF_PASSPHRASE": None, "BRODALF_RECOVERY_KEY": key}, ["--recovery-key"])

    def sheet_holding(self, base, key):
        for p in self.sheets(base):
            q = os.path.join(base, p)
            if os.path.exists(q):
                data = open(q, "rb").read()
                if key.encode() in data and data.endswith(b"</html>\n"):
                    return p
        return None

    def staged_holding(self, base, key):
        """A sheet written whole under its temporary name and not yet given
        its own: since 0.24.0 (full pass, U200) the catalog is saved with
        the new key, marked as never shown, before the sheet gets its name,
        so a cut there leaves the key whole in that file, and the next
        recovery-key makes a new one without asking."""
        for p in self.sheets(base):
            for q in glob.glob(os.path.join(base, p) + "*.brodalf-tmp"):
                data = open(q, "rb").read()
                if key.encode() in data and data.endswith(b"</html>\n"):
                    return q
        return None

    def opens(self, case, base, ctx, bad):
        if not super().opens(case, base, ctx, bad):
            return False
        ok = [k for k in self.keys(case, ctx) if self.opens_key(case, base, k)]
        if len(ok) != 1:
            bad.append("the catalog opens with %d of the recovery keys" % len(ok))
        elif ok[0] != self.key0 and not self.sheet_holding(base, ok[0]) and not self.staged_holding(base, ok[0]):
            bad.append("the catalog opens with a new recovery key, but no sheet holding it is there, whole")
        drive_gets_in(case, base, [({}, [])], bad)
        return True

    def again(self, case, base, ctx, bad):
        first = self.sheets(base)[0]
        if os.path.lexists(os.path.join(base, first)):
            # The same command first: it must refuse and change not a byte,
            # what the cut left beside the database included. (Whether the
            # keys open it is asked before: that looks at the drives, and
            # may note what it found of them.)
            def there():
                return {d: tree(os.path.join(base, d)) for d in ("cat", "drive", "dest")}

            def works():
                return [k for k in self.keys(case, ctx) if self.opens_key(case, base, k)]
            key, before = works(), there()
            rc, out = case.main(base, self.cmd(base, first), split=True)
            if rc[0] != 1 or "no recovery key was made" not in out:
                bad.append("a new recovery key with --sheet naming the sheet there: exit %d, expected 1: %s" %
                           (rc[0], (rc[1] + out).strip()[-300:]))
            if there() != before or works() != key:
                bad.append("a new recovery key with --sheet naming the sheet there changed something")
        sheet = self.sheet(base)
        rc, out = case.main(base, self.cmd(base, sheet), split=True)
        if rc[0] != case.code:
            bad.append("making a recovery key again: exit %d: %s" % (rc[0], (rc[1] + out).strip()[-300:]))
            return
        ctx["new_key"] = key_in(rc[1])
        ctx["new_sheet"] = sheet

    def afterwards(self, case, base, ctx, bad):
        key = ctx.get("new_key")
        if not key:
            return
        others = [k for k in self.keys(case, ctx) if k != key]
        if not self.opens_key(case, base, key) or any(self.opens_key(case, base, k) for k in others):
            bad.append("afterwards the catalog does not open with the newest recovery key alone")
        if self.sheet_holding(base, key) != ctx["new_sheet"]:
            bad.append("afterwards the sheet just written does not hold the newest recovery key, whole")
        drive_gets_in(case, base, [({"BRODALF_PASSPHRASE": None, "BRODALF_RECOVERY_KEY": key}, ["--recovery-key"])],
                      bad, "afterwards")
        standard_after(case, base, ctx, bad)


class EncryptCatalog(PassphraseScenario):
    """Encrypting the catalog file: it opens as it was (with no passphrase)
    or encrypted (with it), never neither."""
    name = "encrypt-catalog"

    def setup(self, run):
        first_backup_setup(self.cli, run, encrypt=True)
        must(self.cli, run, ["backup", CAT, "drive"])

    def cmd(self, base):
        return ["encrypt-catalog", CAT, "on"]

    def afterwards(self, case, base, ctx, bad):
        if self.opens_with(case, base, {"BRODALF_PASSPHRASE": None}):
            bad.append("afterwards the catalog file opens without the passphrase")
        standard_after(case, base, ctx, bad)


class TakeInCut(TakeIn):
    """... whose last backup was cut off."""
    name = "take-in-cut"

    def setup(self, run):
        first_backup_setup(self.cli, run)
        must(self.cli, run, ["backup", CAT, "drive"])
        other = "cat/other.brodalf"
        must(self.cli, run, ["recover", "drive", other])
        change_sources(os.path.join(run, "src"), random.Random(2))
        cut_backup(self, run, other, 20, ["--scan"])
        for p in glob.glob(os.path.join(run, "cat", "other*")):
            os.remove(p)

    def names_given(self, case, base):
        """As it was before the whole files got their proper names."""
        was, now = tree(os.path.join(case.snap, "drive")), tree(os.path.join(base, "drive"))
        for p, h in was.items():
            if p.endswith(".brodalf-tmp") and p not in now:
                q = [q for q in now if q not in was and now[q] == h]
                if q:
                    now[p] = now.pop(q[0])
        return now

    def afterwards(self, case, base, ctx, bad):
        whole = whole_on(os.path.join(base, "drive"), case.src_tree)
        rc, out = case.cli_run(base, ["restore", CAT, "back", "--drive", "drive"], ctx.get("env"))
        got = tree(os.path.join(base, "back"))
        shutil.rmtree(os.path.join(base, "back"), ignore_errors=True)
        # (One that was moved has its earlier name here until the scan.)
        gone = sorted(p for p in whole if got.get(p) != case.src_tree[p] and case.src_tree[p] not in got.values())
        if gone:
            bad.append("brought in, %d files whole on the drive do not come back: %s: %s" % (len(gone), gone[:5], out.strip()[-300:]))
        rc, out = case.cli_run(base, ["scan", CAT], ctx.get("env"))
        standard_after(case, base, ctx, bad, backup_first=True)


SCENARIOS = [FirstBackup, NextBackup, Restore, RestoreBefore, Check, Clone, DriveSetup, Recover, EncryptedBackup,
             DriveTestWrite, DriveTestRead, Wiped, Same, Scan, CatchUp, TakeIn, Passphrase, RecoveryKey, EncryptCatalog, Place, Verify,
             Leftovers, KeepBoth, BackupPcLost, EncryptedPcLost, RecoverCut, TakeInCut]


# ---- One scenario on one kind of file system ------------------------------

def barriers_of(effects):
    """The points right after each barrier (see the top of this file):
    each flush in the catalog's folder, each catalog save renamed into
    place, and each group's names flushed (a run of flushes right after
    a rename, or a link and the temp name's unlink). A dozen or so per
    scenario."""
    flush = ("syncall", "fsync", "dsync", "fdatasync")
    eff = effects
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


class Recording:
    """The runs of brodalf-cli made while it is on are recorded, each to a
    trace of its own; read() gives them in order as one record."""

    def __init__(self, dir, watch):
        self.dir = dir
        self.watch = watch
        self.traces = []

    def read(self):
        ops = []
        for t in self.traces:
            ops.extend(read_trace(t))
        return ops


class Run:
    """A run recorded (the first run, or a run again after a cut) and what
    it changed: the model, its effects, what the folders held at its end."""
    keys = ()

    def barriers(self):
        return barriers_of(self.effects)

    def take_record(self, rec, snap):
        self.model = Model(self.watch, lambda r: os.path.join(snap, os.path.basename(r)))
        self.effects, self.problems = build_effects(self.model, rec.read())
        self.final_tree = {os.path.basename(w): tree(w) for w in self.watch}
        self.final_list = None


class Case(Run):
    def __init__(self, scen, fs, work, cli, shim):
        self.scen = scen
        self.fs = fs
        self.cli = cli
        self.shim = shim
        scen.shim = shim
        self.dir = os.path.join(work, "%s-%s" % (scen.name, fs))
        self.run = os.path.join(self.dir, "run")
        self.src_dir = os.path.join(self.run, "src")
        self.snap = os.path.join(self.dir, "snap")
        self.seen = os.path.join(self.dir, "seen")
        self.watch = [os.path.join(self.run, d) for d in ("cat", "drive", "dest")]
        self.recording = None
        self.keys = []

    def cli_run(self, base, args, env=None, split=False):
        """brodalf-cli in base (the run's folder or a state's), with what
        the scenario needs; recorded while a recording is on."""
        e = dict(self.scen.env(self, base))
        e.update(env or {})
        rec = self.recording
        if rec is not None:
            trace = os.path.join(rec.dir, "trace-%d" % len(rec.traces))
            rec.traces.append(trace)
            e.update({"LD_PRELOAD": self.shim, "CRASHFS_LOG": trace, "CRASHFS_WATCH": ":".join(rec.watch)})
            if self.fs == "fat":
                e["CRASHFS_FSTYPE"] = "fat"
        return run_cli(self.cli, base, args, e, split)

    def main(self, base, args, env=None, split=False):
        """The command itself (or the one run in its place)."""
        if split:
            rc, out, err = self.cli_run(base, args, env, split=True)
            return (rc, out), err
        return self.cli_run(base, args, env)

    def want_restored(self):
        return self.scen.want(self) if hasattr(self.scen, "want") else self.src_tree

    def prepare(self):
        shutil.rmtree(self.dir, ignore_errors=True)
        os.makedirs(self.run)
        os.makedirs(self.seen)
        self.scen.setup(self.run)
        for d in ("tmp", "state"):
            shutil.rmtree(os.path.join(self.run, d), ignore_errors=True)
        os.makedirs(self.snap)
        for w in self.watch:
            shutil.copytree(w, os.path.join(self.snap, os.path.basename(w)), copy_function=shutil.copy2)
        self.src_tree = tree(self.src_dir)
        self.recording = Recording(self.dir, self.watch)
        self.code, out, err = self.cli_run(self.run, self.scen.cmd(self.run), self.scen.main_env(self, self.run, {}), split=True)
        rec, self.recording = self.recording, None
        self.first_out = out + err
        if self.code not in (0, 2):
            raise Fail("%s: the recorded run failed (exit %d)\n%s" % (self.dir, self.code, self.first_out))
        key = key_in(out)
        if key:
            self.keys = [key]
        self.take_record(rec, self.snap)
        self.problems += self.scen.record_checks(self)
        self.final_list = listed(self, self.run, self.scen.list_env(self))
        # The drive as the recorded run left it is moved out of the way: its
        # ID file at the folder the catalog last saw the drive in would make
        # every state's copy of the drive another disk with the same ID (a
        # clone, which BRODALF refuses to take for the drive since 0.24.0).
        # One disk is never at two places in a real power cut.
        drive = os.path.join(self.run, "drive")
        if os.path.isdir(drive):
            out_of_the_way(drive)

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


class Rerun(Run):
    """The command run again in a state a first cut left, recorded with the
    state as its snapshot, so it can be cut too."""

    def __init__(self, case, base):
        self.case = case
        self.run = base
        self.src_dir = case.src_dir
        self.watch = [os.path.join(base, os.path.basename(w)) for w in case.watch]
        self.snap = base + "-snap"


NEW_FILE_MODE = None  # what a file this script makes gets


def materialize(case, base, shown, content, mtimes):
    """Makes the folders in base what the state says. A file that is there
    already, as it should be, from the state before, stays."""
    global NEW_FILE_MODE
    want, names_of = {}, {}
    for p, iid in shown.items():
        target = base + p[len(case.run):]
        want[target] = iid
        names_of.setdefault(iid, []).append(target)
    is_dir = {iid: case.model.inodes[iid].is_dir for iid in names_of}
    there = set()
    for w in case.watch:
        target = base + w[len(case.run):]
        if not os.path.isdir(target):
            continue
        files, folders = files_in(target)
        for rel, st in files:
            p = target + "/" + rel
            iid = want.get(p)
            if iid is not None and not is_dir[iid] and len(names_of[iid]) == 1 and st.st_nlink == 1 and \
                    st.st_mode == NEW_FILE_MODE and st.st_mtime_ns == mtimes.get(iid) and st.st_size == len(content[iid]) and \
                    hash_on_disk(p, st) == sha(content[iid]):
                there.add(p)
            else:
                os.remove(p)
        for rel in sorted(folders, reverse=True):
            iid = want.get(target + "/" + rel)
            if iid is None or not is_dir[iid]:
                os.rmdir(target + "/" + rel)
        if target not in want:
            os.rmdir(target)
    for target in sorted(want, key=lambda s: (s.count("/"), s)):
        iid = want[target]
        if is_dir[iid]:
            os.makedirs(target, exist_ok=True)
        elif target in there:
            continue
        elif names_of[iid][0] != target:
            continue
        else:
            with open(target, "wb") as f:
                f.write(content[iid])
            if NEW_FILE_MODE is None:
                NEW_FILE_MODE = os.stat(target).st_mode
            if mtimes.get(iid) is not None:
                os.utime(target, ns=(mtimes[iid], mtimes[iid]))
    for names in names_of.values():
        for other in names[1:]:
            if not is_dir[want[other]]:
                os.link(names[0], other)
    for d in ("tmp", "state", "restored", "rec", "liar-restored"):
        shutil.rmtree(os.path.join(base, d), ignore_errors=True)
    # src is shared, read only: link to the case's.
    if not os.path.lexists(os.path.join(base, "src")):
        os.symlink(case.src_dir, os.path.join(base, "src"))


# Variants after whose end everything the run made must be there for good
# (7); the drive-liar ones lose what they like.
LASTING_AT_END = ("power", "names", "journal", "drive-power", "drive-journal")



HIDDEN_PART = re.compile(r"[A-Za-z2-7]{24}(\.bdenc)?$")


def moved_aside_to(q):
    """Whether q may be where a copy found damaged was moved aside: under
    .versions, or on a drive that hides names a path of hidden names."""
    if "/.versions/" in "/" + q.replace("\\", "/").lower():
        return True
    parts = q.replace("\\", "/").split("/")
    return "BRODALF" in parts and all(HIDDEN_PART.match(x) for x in parts[parts.index("BRODALF") + 2:])

def model_checks(run, k, variant, shown, content, setter):
    """The checks that take no run of BRODALF, only the model: done for
    every point, whether or not another left the same state."""
    bad = []

    # 3. Nothing torn under its real name (from the model alone); not on a
    # drive that ignored flushes, which holds what it likes.
    for p, iid in shown.items():
        if run.model.inodes[iid].is_dir or is_scratch(p) or in_place(p):
            continue
        if is_liar(variant) and root_of(run.watch, p).endswith("/drive"):
            continue
        e = setter.get(p)
        if e is not None and e["op"] in ("rename", "link") and e.get("content") and sha(content[iid]) != e["content"]:
            bad.append("%s is under its real name but not whole (%d bytes)" % (p[len(run.run) + 1:], len(content[iid])))
        elif e is not None and e["op"] == "create":
            bad.append("%s was written under its real name, not a temp name" % p[len(run.run) + 1:])
        if e is None and run.model.names.get(p) == iid and content[iid] != run.model.inodes[iid].data:
            bad.append("%s, there before the run, was changed" % p[len(run.run) + 1:])

    # 7. Cut at its end, the run leaves for good every file it made.
    if at_end(run, k, variant):
        for w in run.watch:
            b = os.path.basename(w)
            for rel, h in sorted(run.final_tree[b].items()):
                if is_scratch(rel) or in_place(w + "/" + rel):
                    continue
                iid = shown.get(w + "/" + rel)
                if iid is None or sha(content[iid]) != h:
                    bad.append("the run ended, but %s/%s it left is %s after a cut at its end" %
                               (b, rel, "not there" if iid is None else "not as it left it"))

    return bad


def at_end(run, k, variant):
    return k == len(run.effects) and variant in LASTING_AT_END


def check_state(case, base, k, variant, level=1, run=None, ctx=None):
    """The checks after one cut that run BRODALF. Returns a list of
    problems. run is the run cut: the first one (level 1) or a run again
    (level 2), which gets checks 1, 2 and 6, not 4 and 5."""
    scen = case.scen
    run = run or case
    bad = []
    ctx = dict(ctx or {}, variant=variant, k=k, level=level)

    # What the cut left, to check nothing of it goes afterwards.
    at_cut = {os.path.basename(w): tree(base + w[len(run.run):], skip_scratch=True) for w in run.watch}
    scen.state(case, base, variant, bad)
    precious = {p: sha(open(os.path.join(case.snap, p.split("/", 1)[0], p.split("/", 1)[1]), "rb").read())
                for p in scen.precious}

    # 1. The catalog opens.
    if not scen.opens(case, base, ctx, bad):
        return bad
    # 7, for the catalog: all that the run recorded in it is in it.
    if level == 1 and at_end(run, k, variant):
        now = listed(case, base, ctx.get("env"))
        if now != case.final_list:
            a, b = (now or "").splitlines(), (case.final_list or "").splitlines()
            i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            bad.append("the run ended, but the catalog lists other files or copies after a cut at its end: %r, not %r" %
                       (a[i:i + 1], b[i:i + 1]))
    # 2. Every copy the catalog counts is there, whole.
    scen.counted(case, base, ctx, bad)
    if level == 1:
        # 4. The command again. 5. Afterwards.
        scen.again(case, base, ctx, bad)
        scen.afterwards(case, base, ctx, bad)

    # 6. Nothing that was there at the cut is gone or changed.
    for w in run.watch:
        b = os.path.basename(w)
        now = tree(base + w[len(run.run):], skip_scratch=True)
        for p, h in at_cut[b].items():
            if scen.kept(b, p):
                continue
            if now.get(p) != h and b == "drive" and os.path.basename(p) == "BRODALF.media" and \
                    any(now.get(p + s) == h for s in [".damaged"] + [".damaged-%d" % i for i in range(2, 100)]):
                continue  # a damaged drive ID file set aside, kept, when told to set the drive up again
            if now.get(p) != h and b == "drive" and any(v == h and q not in at_cut[b] and moved_aside_to(q)
                                                        for q, v in now.items()):
                continue  # a copy found damaged, moved aside whole under .versions, so the good one goes back to its place
            if p not in now:
                bad.append("%s/%s, there after the cut, is gone" % (b, p))
            elif now[p] != h:
                bad.append("%s/%s, there after the cut, was changed" % (b, p))
    for p, h in precious.items():
        q = os.path.join(base, p)
        if not os.path.exists(q) or sha(open(q, "rb").read()) != h:
            bad.append("%s, a copy named like a temp file, is %s" % (p, "gone" if not os.path.exists(q) else "changed"))
    return bad


def state_at(run, k, variant, seed):
    names, content, mtimes, setter = make_state(run.model, run.effects, k, variant, seed)
    shown = reachable(run.model, names)
    return shown, content, mtimes, setter


def first_cut(case, job, base, seeds):
    k, variant, seed = job
    try:
        shown, content, mtimes, setter = state_at(case, k, variant, seed)
        bad = model_checks(case, k, variant, shown, content, setter)
        # A drive that ignored flushes is checked more loosely: a state
        # it shares with a strict variant is checked for each; so is one
        # at the run's end, where more is asked.
        if not claim(case, fingerprint(case.model, shown, content, mtimes, case.run,
                                       (is_liar(variant), at_end(case, k, variant)))):
            return k, variant, seed, "same", bad
        materialize(case, base, shown, content, mtimes)
        return k, variant, seed, "checked", bad + check_state(case, base, k, variant)
    except Fail as e:
        return k, variant, seed, "checked", [str(e)]
    except Exception:  # a fault in this script: say where
        import traceback
        return k, variant, seed, "checked", ["harness error: " + traceback.format_exc()]


def record_again(case, base1, variant):
    """The command run again in the state materialized at base1, recorded:
    the state is its snapshot. None when there is nothing to run again.
    After a drive that ignored flushes, what the person runs again starts
    with a check of the drive (which puts copies found under their temp
    names in place, and marks the rest missing or damaged), and that is
    recorded too."""
    rr = Rerun(case, base1)
    remove_locks(base1)
    shutil.rmtree(rr.snap, ignore_errors=True)
    os.makedirs(rr.snap)
    for w in rr.watch:
        shutil.copytree(w, os.path.join(rr.snap, os.path.basename(w)), copy_function=shutil.copy2, symlinks=True)
    bad = []
    ctx = {"variant": variant, "level": 2}
    case.recording = Recording(base1 + "-trace", rr.watch)
    shutil.rmtree(case.recording.dir, ignore_errors=True)
    os.makedirs(case.recording.dir)
    try:
        if case.scen.opens(case, base1, ctx, bad):
            if is_liar(variant):
                case.scen.counted(case, base1, ctx, bad)
            case.scen.again(case, base1, ctx, bad)
    finally:
        rec, case.recording = case.recording, None
    if not rec.traces:
        return None, bad
    rr.take_record(rec, rr.snap)
    rr.keys = [ctx["new_key"]] if ctx.get("new_key") else []
    # As for the recorded run: the drive the run again left is moved out of
    # the way, so the second cut's states hold the only copy of the drive.
    drive = os.path.join(base1, "drive")
    if os.path.isdir(drive):
        out_of_the_way(drive)
    return rr, bad + [p for p in rr.problems if not case.scen.excused(p)]


def second_cuts(case, job, base, seeds):
    """The second cut: a first state's run again, cut at its barriers and
    its end."""
    k, variant, seed = job
    try:
        shown, content, mtimes, setter = state_at(case, k, variant, seed)
        b1 = os.path.join(base, "s1")
        materialize(case, b1, shown, content, mtimes)
        rr, problems = record_again(case, b1, variant)
        if rr is None:
            return k, variant, seed, problems, 0, []
        checked = 0
        fails = []
        for k2 in sorted(rr.barriers() | {len(rr.effects)}):
            v2s = [("power", 0)] + [("journal", int(sha(("%d %d %d" % (seed, k2, s)).encode())[:8], 16))
                                    for s in range(max(1, seeds))]
            for v2, s2 in v2s:
                shown2, content2, mtimes2, setter2 = state_at(rr, k2, v2, s2)
                bad = model_checks(rr, k2, v2, shown2, content2, setter2)
                if claim(case, fingerprint(rr.model, shown2, content2, mtimes2, rr.run, (2, is_liar(variant), rr.keys))):
                    b2 = os.path.join(base, "s2")
                    materialize(rr, b2, shown2, content2, mtimes2)
                    bad += check_state(case, b2, k2, v2, level=2, run=rr,
                                       ctx={"more_keys": list(rr.keys), "first_variant": variant})
                    checked += 1
                if bad:
                    fails.append((describe_point(rr, k2), v2, s2, bad))
        return k, variant, seed, problems, checked, fails
    except Fail as e:
        return k, variant, seed, [str(e)], 0, []
    except Exception:
        import traceback
        return k, variant, seed, ["harness error: " + traceback.format_exc()], 0, []


def describe_point(run, k):
    """What the run was doing at crash point k, for a report."""
    if k == 0:
        return "before the first change"
    e = run.effects[k - 1]
    what = e["kind"]
    if what == "meta":
        what = "%s %s" % (e["op"], e["name"][len(run.run) + 1:])
    elif what in ("data", "attr", "fsync", "fdatasync"):
        what += " #%d" % e["ino"]
    elif what == "dsync":
        what += " " + e["dir"][len(run.run) + 1:]
    return "after effect %d of %d (%s)" % (k, len(run.effects), what)


def env_count(name, default, all_ok=False):
    """A count set in the environment, or default when it is not set
    (with all_ok, "all" too, given as -1)."""
    v = os.environ.get(name, "").strip()
    if not v:
        return default
    if all_ok and v == "all":
        return -1
    try:
        n = int(v)
    except ValueError:
        n = -1
    if n < 0:
        sys.exit("power_cut.py: %s is %r; it must be a whole number, 0 or more%s" % (name, v, ', or "all"' if all_ok else ""))
    return n


def run_pool(jobs, count, case, seeds):
    """Does jobs, a list of (function, its job), on count processes, each
    taking the next when it is done with one. Returns what they gave."""
    q = multiprocessing.Queue()
    next_job = multiprocessing.Value("i", 0)

    def run(i):
        base = os.path.join(case.dir, "w%d" % i)
        os.makedirs(base, exist_ok=True)
        done = []
        while True:
            with next_job.get_lock():
                at = next_job.value
                next_job.value += 1
            if at >= len(jobs):
                break
            what, job = jobs[at]
            done.append((what.__name__, what(case, job, base, seeds)))
        q.put(done)
    procs = [multiprocessing.Process(target=run, args=(i,)) for i in range(max(1, min(count, len(jobs))))]
    for pr in procs:
        pr.start()
    results = []
    for _ in procs:
        results.extend(q.get())
    for pr in procs:
        pr.join()
    return results


def second_points(case, count):
    """The first cuts whose run again is cut too: count barrier points (all
    with count -1), spread evenly over them, the start and the end left
    out (the run again there is the run itself, or one with nothing to
    do)."""
    n = len(case.effects)
    bars = sorted(p for p in case.barriers() if 0 < p < n)
    if count < 0 or count >= len(bars):
        return bars
    if count == 0:
        return []
    return sorted({bars[(i * len(bars)) // count + len(bars) // (2 * count)] for i in range(count)})


# About how long each scenario takes beside the others (seconds on GitHub's
# machine at the default points), for --shard; one not here counts as 30.
LENGTHS = {"first-backup": 65, "next-backup": 52, "restore": 18, "check": 18, "backup-clone": 60, "drive-setup": 17, "recover": 13,
           "encrypted-backup": 74, "drive-test-write": 34, "drive-test-read": 13, "drive-wiped": 7, "drive-same": 6,
           "scan": 14, "passphrase": 43, "recovery-key": 66, "encrypt-catalog": 17, "place": 20, "verify-unread": 22,
           "leftovers": 14, "restore-keep-both": 19, "compress": 76}  # compress: power_cut_win.py's


def shard(todo, spec):
    """The Kth of N parts of todo, "K/N": the longest first, each to the part
    with the least to do yet."""
    m = re.fullmatch(r"(\d+)/(\d+)", spec)
    k, n = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
    if not 1 <= k <= n:
        sys.exit("power_cut.py: --shard is K/N, K from 1 to N, not %r" % spec)
    parts = [[0, []] for _ in range(n)]
    for i in sorted(range(len(todo)), key=lambda i: -LENGTHS.get(todo[i][0].name, 30)):
        least = min(parts, key=lambda p: p[0])
        least[0] += LENGTHS.get(todo[i][0].name, 30)
        least[1].append(i)
    return [todo[i] for i in sorted(parts[k - 1][1])]


def main():
    if sys.argv[1:] == ["--list"]:
        print(";".join(s.name for s in SCENARIOS), end="")
        return 0
    ap = argparse.ArgumentParser()
    ap.add_argument("--cli", required=True)
    ap.add_argument("--shim", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--points", type=int, default=env_count("BRODALF_POWER_CUT_POINTS", 8))
    ap.add_argument("--seeds", type=int, default=env_count("BRODALF_POWER_CUT_SEEDS", 1))
    ap.add_argument("--second", type=lambda v: -1 if v == "all" else int(v),
                    default=env_count("BRODALF_POWER_CUT_SECOND", 1, all_ok=True))
    ap.add_argument("--jobs", type=int, default=max(1, min(8, os.cpu_count() or 1)))
    ap.add_argument("--scenario", action="append")
    ap.add_argument("--fs", action="append", choices=["ext4", "fat"])
    ap.add_argument("--shard", help="K/N: the Kth of N parts of the work, of about the same length, for N machines side by side")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    known = [s.name for s in SCENARIOS]
    unknown = [n for n in a.scenario or [] if n not in known]
    if unknown:
        ap.error("no scenario named %s; the scenarios are %s" % (", ".join(unknown), ", ".join(known)))
    if a.points < 0 or a.seeds < 0 or a.second < -1:
        ap.error("--points, --seeds and --second are 0 or more (--second also all)")
    cli = os.path.abspath(a.cli)
    shim = os.path.abspath(a.shim)
    work = os.path.abspath(a.work)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    # Its own copy of the program: a build while this runs changes nothing.
    global SHIM
    own = os.path.join(work, "bin")
    os.makedirs(own)
    shutil.copy2(cli, os.path.join(own, os.path.basename(cli)))
    shutil.copy2(shim, os.path.join(own, os.path.basename(shim)))
    killer = os.path.join(os.path.dirname(os.path.abspath(shim)), "libkill_at_rename.so")
    if os.path.exists(killer):  # for a backup cut off before the run (cut_backup)
        shutil.copy2(killer, own)
    cli = os.path.join(own, os.path.basename(cli))
    shim = os.path.join(own, os.path.basename(shim))
    SHIM = shim
    names = a.scenario or [s.name for s in SCENARIOS]
    fss = a.fs or ["ext4", "fat"]
    todo = [(cls, fs) for cls in SCENARIOS if cls.name in names for fs in fss]
    if a.shard:
        todo = shard(todo, a.shard)
    total_bad = 0
    t0 = time.time()
    summary = []
    for cls, fs in todo:
        scen = cls(cli)
        scen.shim = shim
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
            jobs.append((k, "drive-liar-zeros", 0))
            for s in range(a.seeds):
                seed = int(sha(("%s %s %d %d" % (cls.name, fs, k, s)).encode())[:8], 16)
                jobs.append((k, "journal", seed))
                jobs.append((k, "drive-journal", seed))
                jobs.append((k, "drive-liar", seed))
        # The second cut.
        jobs2 = []
        for k in second_points(case, a.second):
            jobs2.append((k, "power", 0))
            for s in range(max(1, a.seeds)):
                seed = int(sha(("%s %s %d %d" % (cls.name, fs, k, s)).encode())[:8], 16)
                jobs2.append((k, "journal", seed))
                jobs2.append((k, "drive-liar", seed))
        # The second cuts are long jobs, so they go first.
        done = run_pool([(second_cuts, j) for j in jobs2] + [(first_cut, j) for j in jobs], a.jobs, case, a.seeds)
        results = [r for what, r in done if what == "first_cut"]
        results2 = [r for what, r in done if what == "second_cuts"]
        checked = sum(1 for r in results if r[3] == "checked")
        bad_here = 0
        shown_kinds = {}
        for k, variant, seed, how, bad in sorted(results, key=lambda r: (r[0], r[1])):
            if not bad:
                continue
            bad_here += 1
            key = (variant, tuple(b[:60] for b in bad))
            shown_kinds[key] = shown_kinds.get(key, 0) + 1
            if shown_kinds[key] <= 2:
                print("FAIL %s-%s, cut %s, %s%s:" % (cls.name, fs, describe_point(case, k), variant,
                                                     "" if variant in ("kill", "power", "names", "drive-power",
                                                                       "drive-liar-zeros") else " (seed %d)" % seed))
                for b in bad[:6]:
                    print("    " + b)
        reruns = checked2 = bad2 = 0
        if results2:
            for k, variant, seed, problems, nchecked, fails in sorted(results2, key=lambda r: (r[0], r[1])):
                reruns += 1
                checked2 += nchecked
                where = "%s-%s, run again after a cut %s, %s" % (cls.name, fs, describe_point(case, k), variant)
                for p in problems:
                    print("FAIL %s: %s" % (where, p))
                    bad2 += 1
                for point, v2, s2, bad in fails[:3]:
                    print("FAIL %s, then cut %s, %s:" % (where, point, v2))
                    for b in bad[:6]:
                        print("    " + b)
                bad2 += len(fails)
        bad_here += bad2
        total_bad += bad_here
        line = "%-18s %-4s %5d changes, %4d cut points, %5d states, %5d different checked; %2d runs again cut, " \
               "%4d states checked; %d failed, %.0f s" % (
                   cls.name, fs, len(case.effects), len(pts), len(results), checked, reruns, checked2, bad_here,
                   time.time() - t1)
        print(line, flush=True)
        summary.append(line)
        if not a.keep:
            for i in range(a.jobs):
                shutil.rmtree(os.path.join(case.dir, "w%d" % i), ignore_errors=True)
    print("\n".join(["", "Power cuts and crashes:"] + summary))
    print("%s in %.0f s" % ("all passed" if total_bad == 0 else "%d FAILED" % total_bad, time.time() - t0))
    if not a.keep and total_bad == 0:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if total_bad else 0


if __name__ == "__main__":
    multiprocessing.set_start_method("fork")
    sys.exit(main())
