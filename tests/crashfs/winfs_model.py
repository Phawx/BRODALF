"""What NTFS, ReFS, FAT32 and exFAT may leave on a disk after a power cut,
for power_cut_win.py: the record crashfs_win.c makes of one run of
brodalf-cli.exe, turned into the states its folders could be in had the
power gone (or the program been killed) at any point of it.

The record and its effects
--------------------------
Each change the record holds becomes an effect, numbered in the order it
took effect, on one volume: a change of names (a file or folder made, a
rename, a link, a delete), of a file's data (a write at an offset, a new
size, compression rewriting it), of what the folder entry holds (times,
attributes), or a flush. Names ignore letter case, as Windows' do: a name
is kept folded to upper case (the key) with the case it was last given
(shown). A cut at point k leaves effects 0..k-1 done, each lasting or not
by the rules below; what does not last is undone.

The rules, with their sources
-----------------------------
Microsoft documents what a flush promises only loosely, and NTFS's and
exFAT's sources are not published; where a rule is not published the
worst case is modelled and that is said. The sources:

  [FFB]   FlushFileBuffers, learn.microsoft.com/windows/win32/api/fileapi/
          nf-fileapi-flushfilebuffers: "Flushes the buffers of a specified
          file and causes all buffered data to be written to a file"; a
          handle to a volume flushes every file on it.
  [NTFX]  NtFlushBuffersFileEx, learn.microsoft.com/windows-hardware/
          drivers/ddi/ntifs/nf-ntifs-ntflushbuffersfileex: FLUSH_FLAGS_
          FILE_DATA_ONLY (1), FLUSH_FLAGS_NO_SYNC (2: the data is written
          into the device's cache but the device is not asked to write
          its cache out), FLUSH_FLAGS_FILE_DATA_SYNC_ONLY (4).
  [MOVE]  MoveFileExW, learn.microsoft.com/windows/win32/api/winbase/
          nf-winbase-movefileexw: MOVEFILE_WRITE_THROUGH "does not return
          until the file is actually moved on the disk".
  [WT]    CreateFileW, FILE_FLAG_WRITE_THROUGH and FILE_FLAG_NO_BUFFERING
          (learn.microsoft.com/windows/win32/fileio/file-caching): writes
          through go to the disk before the call returns ("write through
          ... flushes the data to disk"); without buffering bypasses the
          system's cache but not the disk's.
  [NTFS]  "How NTFS works" / "NTFS recoverability" (learn.microsoft.com,
          Windows Server docs): changes to names, folders and the file
          records are logged and replayed in order at mount; file data is
          not logged.
  [FAT]   The FAT driver's published source, github.com/microsoft/
          Windows-driver-samples, filesys/fastfat: flush.c,
          FatCommonFlushBuffers: a user file's flush writes its data, then
          its folder entry (FatUpdateDirentFromFcb, size and times) and
          the allocation table, written through, then has the device write
          out its cache (FatHijackIrpAndFlushDevice); a flush of a folder
          that is not the root "does nothing"; a flush of the root folder
          or of the volume flushes the volume whole (FatFlushVolume: every
          file, every folder, the table), then the device.

NTFS and ReFS (one rule for both, as BRODALF assumes; ReFS is a
copy-on-write file system with checkpoints, not a log, and keeps names in
order at least as well):
  - Names, folders, times and attributes go through an in-order log
    [NTFS]. After a cut, every one up to the last point the log was
    forced lasts, plus an in-order prefix of the rest (any length).
  - FlushFileBuffers on any handle (a file, a folder, the volume) forces
    the log to that point, writes that file's data (every file's, for the
    volume) and then has the device write out its cache [FFB]. That the
    log is forced whole by a flush of any one file is not published; it
    is what BRODALF's own design takes on trust, and NTFS writes its log
    in order, so forcing it to a file's last change forces what came
    before.
  - NtFlushBuffersFileEx with FLUSH_FLAGS_NO_SYNC puts the file's data in
    the device's cache only [NTFX]: it lasts a power cut only once a
    later full flush on the same volume has the device write its cache
    out; a kill it survives anyway. That it forces the log is not
    published: modelled as not. FLUSH_FLAGS_FILE_DATA_ONLY: the data and
    a device flush, nothing of the log (worst case of an unclear rule);
    FLUSH_FLAGS_FILE_DATA_SYNC_ONLY: as a full flush.
  - A rename written through (MOVEFILE_WRITE_THROUGH [MOVE], or through
    a handle opened written through) and a write through a handle opened
    written through are in the log, and on the disk, when the call
    returns [MOVE][WT]. A write without buffering is in the device's
    cache: it lasts after the next device flush.
  - A volume flush (a handle to the volume) flushes every file's data.

FAT32 and exFAT (no log):
  - Each change of a name lasts only once it is flushed. A rename is a
    new folder entry written and the old one deleted (a replace deletes
    the one in the way first), each a write of its own: until flushed,
    a rename may leave both names, either, or neither, also within one
    folder (worst case: fastfat may put the new entry in another sector
    of the folder; the task's "a cross-folder rename" is the case that is
    certain).
  - A file's flush makes its data, its times and its own folder entry
    (the one by its name at the flush) last, then flushes the device
    [FAT]: a rename's new entry, not the old entry's delete, nor the
    entry of a folder made new above it.
  - A flush of the root folder or the volume makes everything on the
    volume last [FAT]. That holds for FAT32 from fastfat's source. For
    exFAT the driver's source is not published: --exfat-top says what a
    flush of the top folder is taken to do: whole (as FAT32), device (the
    device's cache only) or none (nothing at all; the worst case, and the
    default). power_cut_win.py's probe settles it on Windows (it reads the
    disk under the volume raw before and after the flush); on CI's runner
    it finds whole.
  - A flush of any other folder does nothing [FAT] (not even the device).
  - A rename written through is not counted (worst case: Microsoft
    documents MOVEFILE_WRITE_THROUGH for moves done as a copy [MOVE];
    BRODALF does not trust it either).
  - Unflushed changes may survive in any combination.

Unflushed data, everywhere: kept, lost, torn (some 4 KB sectors only, the
size perhaps not extended) or zeros. A rewrite by compression (FSCTL_SET_
COMPRESSION) that is not flushed may tear the file: some sectors, or all,
garbled (zeros here).

A drive that ignores flushes (the variant "noflush", the drive only):
nothing its flushes or writes through promise holds. NTFS still writes its
log in order (a drive that also reorders writes breaks NTFS itself, which
this does not model), so names there are an in-order prefix from the
start of the run; on FAT32 and exFAT any combination; data as unflushed.

Killed rather than cut: every change made lasts (the system's cache
survives), and Windows closes the program's handles, so a file opened
delete-on-close (the catalog's lock), or marked for delete, goes.

Variants: kill; cut (random, seeded, within the rules); worst (nothing
unflushed lasts); names (every name change lasts, data only if flushed);
drive-cut, drive-worst (the drive alone loses power, the PC's volume is
as killed); noflush (the drive ignores flushes, the PC's volume as
killed).
"""
import bisect
import hashlib
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from power_cut import Fail, Inode, is_scratch, read_trace, sha  # noqa: E402

FILETIME_1970 = 116444736000000000
SECTOR = 4096
NO_SYNC = 0x2
DATA_ONLY = 0x1
DATA_SYNC_ONLY = 0x4
VARIANTS = ("kill", "cut", "worst", "names", "drive-cut", "drive-worst", "noflush")


def fold(s):
    """Upper case as Windows compares names: one character for one."""
    out = []
    for c in s:
        u = c.upper()
        out.append(u if len(u) == 1 else c)
    return "".join(out)


def parent(key):
    return key.rsplit("/", 1)[0] if "/" in key else None


def filetime_ns(ft):
    return (ft - FILETIME_1970) * 100


def ns_filetime(ns):
    return ns // 100 + FILETIME_1970


def fs_kind(name):
    n = (name or "").upper()
    if n in ("FAT", "FAT32", "VFAT"):
        return "fat32"
    if n == "EXFAT":
        return "exfat"
    if n == "REFS":
        return "refs"
    return "ntfs"


class WinModel:
    """The watched folders before the run: label -> snapshot folder. Keys
    are 'LABEL/REST' folded; shown names 'label/rest'."""

    def __init__(self, labels, snap_of):
        self.labels = list(labels)
        self.roots = [fold(lb) for lb in self.labels]
        self.label_of = {fold(lb): lb for lb in self.labels}
        self.inodes = {}
        self.names = {}
        self.shown = {}
        self.attrs = {}
        self.next_id = 1
        self.vol_of_root = {}
        self.vol_fs = {}
        for lb in self.labels:
            self._load(lb, snap_of(lb))

    def new_inode(self, is_dir, data=b"", mtime=None):
        ino = Inode(self.next_id, is_dir, data, mtime)
        self.next_id += 1
        self.inodes[ino.id] = ino
        return ino

    def _load(self, label, snap):
        root = fold(label)
        self.names[root] = self.new_inode(True).id
        self.shown[root] = label
        for dp, dns, fns in os.walk(snap):
            rel = os.path.relpath(dp, snap)
            base = label if rel == "." else label + "/" + rel.replace(os.sep, "/")
            for d in sorted(dns):
                p = base + "/" + d
                self.names[fold(p)] = self.new_inode(True).id
                self.shown[fold(p)] = p
            for fn in sorted(fns):
                sp = os.path.join(dp, fn)
                st = os.stat(sp)
                p = base + "/" + fn
                iid = self.new_inode(False, open(sp, "rb").read(), st.st_mtime_ns).id
                self.names[fold(p)] = iid
                self.shown[fold(p)] = p
                self.attrs[iid] = getattr(st, "st_file_attributes", 0) & 0x7  # read-only, hidden, system

    def root_of(self, key):
        r = key.split("/", 1)[0]
        return r if r in self.vol_of_root else None

    def vol_of(self, key):
        return self.vol_of_root.get(key.split("/", 1)[0])


class FileObj:
    __slots__ = ("iid", "key", "is_dir", "wt", "nb", "doc", "posix", "vol", "refs")

    def __init__(self, iid, key, is_dir, flags, vol):
        self.iid = iid
        self.key = key
        self.is_dir = is_dir
        self.wt = "WT" in flags
        self.nb = "NB" in flags
        self.doc = "DOC" in flags
        self.posix = False
        self.vol = vol
        self.refs = 1


def build_effects(model, ops):
    """Replay the record once. Returns (effects, problems, doc_sets):
    doc_sets[k] is the files a kill at point k would delete (open
    delete-on-close, or marked for delete)."""
    names = dict(model.names)
    shown = dict(model.shown)
    data = {i: n.data for i, n in model.inodes.items()}
    initial = set(model.names)
    fos = {}
    opens = {}
    pending = set()
    effects = []
    problems = []
    doc_sets = []
    doc_now = frozenset()

    for op, f, payload in ops:
        if op == "VOLUME":
            model.vol_fs[int(f[0])] = fs_kind(f[1])
        elif op == "WATCH":
            model.vol_of_root[fold(f[0])] = int(f[1])
    if set(model.vol_of_root) != set(model.roots):
        raise Fail("the record watched %s, not %s" % (sorted(model.vol_of_root), sorted(model.roots)))

    def doc_state():
        s = set(pending)
        for fo in fos.values():
            if fo.doc:
                s.add(fo.iid)
        return frozenset(i for i in s if opens.get(i, 0) > 0 or i in pending)

    def fx(**kw):
        nonlocal doc_now
        kw["i"] = len(effects)
        doc_sets.append(doc_now)
        effects.append(kw)

    def apply_parts(parts):
        for _, changes, _ in parts:
            for k, v, disp in changes:
                if v is None:
                    names.pop(k, None)
                    shown.pop(k, None)
                else:
                    names[k] = v
                    shown[k] = disp

    def destructive(what, key):
        if key in initial and not is_scratch(key.lower()) and not key.endswith(".BRODALF"):
            problems.append("%s %s, which was there before the run" % (what, shown.get(key, key)))

    def meta(op, parts, key, wt, ino=None, content=None):
        vol = model.vol_of(key)
        fx(kind="meta", op=op, parts=parts, name=key, shown=shown_after(parts, key), wt=wt, vol=vol, ino=ino,
           content=content)
        apply_parts(parts)

    def shown_after(parts, key):
        for _, changes, _ in parts:
            for k, v, disp in changes:
                if k == key and v is not None:
                    return disp
        return shown.get(key, key)

    def children(a):
        return sorted(p for p in names if p.startswith(a + "/"))

    def unlink_key(key, op="unlink"):
        if key not in names:
            problems.append("a delete of %s, which the record does not hold" % key)
            return
        parts = [("del", [(p, None, None) for p in children(key)] + [(key, None, None)], None)]
        meta(op, parts, key, False)

    def rename(a_path, b_path, replace_ok, wt, op="rename"):
        a, b = fold(a_path), fold(b_path)
        if a not in names:
            raise Fail("a rename of %s, which the record never saw made" % a_path)
        iid = names[a]
        is_dir = model.inodes[iid].is_dir
        if model.vol_of(a) != model.vol_of(b):
            problems.append("a rename from one volume to another: %s to %s" % (a_path, b_path))
        parts = []
        if b in names and names[b] != iid:
            if not replace_ok:
                problems.append("a rename onto %s without replacing, which the record says is there" % b_path)
            destructive("replaced", b)
            parts.append(("deltarget", [(p, None, None) for p in children(b)] + [(b, None, None)], None))
        adds = [(b, iid, b_path)]
        dels = []
        if is_dir:
            for p in children(a):
                rest = shown[p][len(shown[a]):] if p in shown else p[len(a):]
                adds.append((b + p[len(a):], names[p], b_path + rest))
                if a != b:
                    dels.append((p, None, None))
        parts.append(("add", adds, iid))
        if a != b:
            parts.append(("del", dels + [(a, None, None)], None))
        meta(op, parts, b, wt, ino=iid, content=None if is_dir else sha(data[iid]))
        for fo in fos.values():
            if fo.key == a or fo.key.startswith(a + "/"):
                fo.key = b + fo.key[len(a):]

    def close_fo(fo):
        nonlocal doc_now
        opens[fo.iid] = opens.get(fo.iid, 1) - 1
        if fo.doc:
            pending.add(fo.iid)
        last = opens[fo.iid] <= 0
        if fo.iid in pending and (last or fo.posix):
            pending.discard(fo.iid)
            key = fo.key if names.get(fo.key) == fo.iid else next((k for k, v in names.items() if v == fo.iid), None)
            if key is not None:
                # Killed just before, Windows would have closed it all the same.
                doc_now = doc_state() | {fo.iid}
                unlink_key(key, "delete-on-close")

    def fobj(h):
        fo = fos.get(h)
        if fo is None:
            raise Fail("a handle the record never saw opened: " + h)
        return fo

    for op, f, payload in ops:
        if op in ("VOLUME", "WATCH"):
            continue
        if op == "OPEN":
            h, made, emptied, is_dir, flags, path = f[0], f[1] == "1", f[2] == "1", f[3] == "1", f[4], f[5]
            key = fold(path)
            if made:
                if key in names:
                    problems.append("made %s, which the record says was there" % path)
                ino = model.new_inode(is_dir)
                data[ino.id] = b""
                meta("mkdir" if is_dir else "create", [("add", [(key, ino.id, path)], ino.id)], key, "WT" in flags,
                     ino=ino.id)
            if key not in names:
                raise Fail("opened a file the record never saw made: " + path)
            iid = names[key]
            if emptied and data[iid]:
                destructive("emptied", key)
                fx(kind="data", vol=model.vol_of(key), ino=iid, w=("trunc", 0), wt="WT" in flags, nb=False)
                data[iid] = b""
            fos[h] = FileObj(iid, key, is_dir, flags.split(","), model.vol_of(key))
            opens[iid] = opens.get(iid, 0) + 1
        elif op == "REOPEN":
            old = fobj(f[0])
            fo = FileObj(old.iid, old.key, old.is_dir, f[2].split(","), old.vol)
            fos[f[1]] = fo
            opens[fo.iid] = opens.get(fo.iid, 0) + 1
        elif op == "DUP":
            fo = fobj(f[0])
            fo.refs += 1
            fos[f[1]] = fo
        elif op == "CLOSE":
            fo = fos.pop(f[0], None)
            if fo is not None:
                fo.refs -= 1
                if fo.refs <= 0:
                    close_fo(fo)
        elif op == "WRITE":
            fo = fobj(f[0])
            off = int(f[1])
            d = data[fo.iid]
            if len(d) < off:
                d = d + bytes(off - len(d))
            data[fo.iid] = d[:off] + payload + d[off + len(payload):]
            fx(kind="data", vol=fo.vol, ino=fo.iid, w=("write", off, payload), wt=fo.wt, nb=fo.nb)
        elif op == "TRUNCATE":
            fo = fobj(f[0])
            n = int(f[1])
            d = data[fo.iid]
            if n < len(d) and fo.key in initial and names.get(fo.key) == fo.iid:
                destructive("truncated", fo.key)
            data[fo.iid] = d[:n] if len(d) >= n else d + bytes(n - len(d))
            fx(kind="data", vol=fo.vol, ino=fo.iid, w=("trunc", n), wt=fo.wt, nb=False)
        elif op == "TIMES":
            fo = fobj(f[0])
            m = int(f[2])
            if 0 < m < 0x7FFFFFFFFFFFFFFF:
                fx(kind="attr", vol=fo.vol, ino=fo.iid, mtime=filetime_ns(m), wt=fo.wt)
        elif op in ("ATTR", "ATTRP"):
            if op == "ATTR":
                fo = fobj(f[0])
                iid, vol, wt = fo.iid, fo.vol, fo.wt
            else:
                key = fold(f[1])
                if key not in names:
                    raise Fail("attributes of a file the record never saw made: " + f[1])
                iid, vol, wt = names[key], model.vol_of(key), False
            fx(kind="attr", vol=vol, ino=iid, attrs=int(f[-1] if op == "ATTR" else f[0], 16) & 0x7, wt=wt)
        elif op == "RENAME":
            fl = int(f[0], 16)
            rename(f[1], f[2], bool(fl & 1), bool(fl & 8))
        elif op == "RENAMEH":
            fo = fobj(f[0])
            fl = int(f[1], 16)
            rename(shown.get(fo.key, fo.key), f[2], bool(fl & 1), fo.wt)
            fo.key = fold(f[2])
        elif op == "REPLACE":
            replaced, replacement, backup = f[0], f[1], f[2]
            if backup != "-":
                rename(replaced, backup, True, False, "replace")
            else:
                destructive("replaced", fold(replaced))
                unlink_key(fold(replaced), "replace")
            rename(replacement, replaced, True, False, "replace")
        elif op == "LINK":
            a, b = fold(f[0]), fold(f[1])
            if a not in names:
                raise Fail("a link to %s, which the record never saw made" % f[0])
            iid = names[a]
            meta("link", [("add", [(b, iid, f[1])], iid)], b, False, ino=iid, content=sha(data[iid]))
        elif op in ("UNLINK", "RMDIR"):
            key = fold(f[0])
            if op == "UNLINK":
                destructive("removed", key)
            elif key in initial or any(p.startswith(key + "/") for p in initial):
                destructive("removed the folder", key)
            unlink_key(key, op.lower())
        elif op == "MKDIR":
            key = fold(f[0])
            ino = model.new_inode(True)
            data[ino.id] = b""
            meta("mkdir", [("add", [(key, ino.id, f[0])], ino.id)], key, False, ino=ino.id)
        elif op == "DISPOSE":
            fo = fobj(f[0])
            fl = int(f[1], 16)
            if fl & 0x100:  # FileDispositionInfo
                if fl & 1:
                    pending.add(fo.iid)
                else:
                    pending.discard(fo.iid)
            elif fl & 8:  # on close
                fo.doc = bool(fl & 1)
            elif fl & 1:
                pending.add(fo.iid)
                fo.posix = bool(fl & 2)
            else:
                pending.discard(fo.iid)
        elif op in ("FLUSH", "FLUSHEX"):
            fo = fobj(f[0])
            fx(kind="flush", vol=fo.vol, ino=fo.iid, is_dir=fo.is_dir, dkey=fo.key,
               flags=None if op == "FLUSH" else int(f[1], 16))
        elif op == "VFLUSH":
            what = f[1]
            fx(kind="vflush", vol=int(f[0]), what=what.split("-")[0], flags=0 if what.endswith("-ex") else None)
        elif op == "VFLUSHFLAGS":
            if not effects or effects[-1]["kind"] != "vflush":
                raise Fail("VFLUSHFLAGS without its VFLUSH")
            effects[-1]["flags"] = int(f[0], 16)
        elif op == "COMPRESS":
            fo = fobj(f[0])
            on = int(f[1]) != 0
            if not fo.is_dir and data[fo.iid]:
                fx(kind="data", vol=fo.vol, ino=fo.iid, w=("compress",), wt=fo.wt, nb=False)
            fx(kind="attr", vol=fo.vol, ino=fo.iid, compressed=on, wt=fo.wt)
        elif op == "SPARSE":
            pass  # holes read as zeros: what the file holds does not change
        elif op == "EXIT":
            for h in list(fos):
                fo = fos.pop(h)
                fo.refs -= 1
                if fo.refs <= 0:
                    close_fo(fo)
        elif op == "UNSUPPORTED":
            problems.append("the recorder could not follow: " + " ".join(f))
        else:
            problems.append("unknown record " + op)
        doc_now = doc_state()
    doc_sets.append(doc_now)
    return effects, problems, doc_sets


# ---- What lasts --------------------------------------------------------------

class Lasting:
    """For a cut at point k, what of effects[:k] lasts by the rules, volume
    by volume. ignore: volumes whose flushes count for nothing (noflush)."""

    def __init__(self, model, effects, k, exfat_top="none", ignore=()):
        self.model = model
        self.k = k
        self.ignore = set(ignore)
        self.fs = model.vol_fs
        self.exfat_top = exfat_top
        self.syncs = {}        # vol -> sorted indices where the device wrote its cache out
        self.whole = {}        # vol -> sorted indices of flushes of everything on it
        self.log = {}          # vol -> log forced up to (exclusive)
        self.data_flush = {}   # ino -> sorted indices: its data written and the device flushed
        self.pushed = {}       # ino -> sorted indices: its data put in the device's cache
        self.dirent = {}       # (ino, key) -> sorted indices: its folder entry by that name written, device flushed
        self.dirent_any = {}   # ino -> sorted indices: its folder entry written, by whatever name
        for e in effects[:k]:
            kind = e["kind"]
            v = e["vol"]
            if v in self.ignore:
                continue
            fat = self.fs.get(v) in ("fat32", "exfat")
            if kind in ("meta", "data", "attr") and e.get("wt") and not fat:
                self.log[v] = max(self.log.get(v, 0), e["i"] + 1)
            if kind == "flush":
                fl = e["flags"]
                sync = fl is None or not (fl & NO_SYNC)
                full = fl is None or fl == 0 or fl & DATA_SYNC_ONLY
                if e["is_dir"]:
                    if fat:
                        continue  # a folder that is not the root: nothing [FAT]
                    if sync:
                        self._add(self.syncs, v, e["i"])
                        if full:
                            self.log[v] = max(self.log.get(v, 0), e["i"])
                    continue
                if sync:
                    self._add(self.syncs, v, e["i"])
                    self._add(self.data_flush, e["ino"], e["i"])
                    if full:
                        if fat:
                            self._add(self.dirent, (e["ino"], e["dkey"]), e["i"])
                            self._add(self.dirent_any, e["ino"], e["i"])
                        else:
                            self.log[v] = max(self.log.get(v, 0), e["i"])
                else:
                    self._add(self.pushed, e["ino"], e["i"])
            elif kind == "vflush":
                fl = e["flags"]
                if fl is not None and fl & NO_SYNC:
                    continue  # put in the device's cache; worst case: nothing named
                what = e["what"]
                if fat:
                    if what == "volume":
                        self._add(self.whole, v, e["i"])
                        self._add(self.syncs, v, e["i"])
                    elif what == "top":
                        how = "whole" if self.fs[v] == "fat32" else exfat_top
                        if how == "whole":
                            self._add(self.whole, v, e["i"])
                        if how in ("whole", "device"):
                            self._add(self.syncs, v, e["i"])
                    else:  # a file outside the watched folders: its own entry, then the device
                        self._add(self.syncs, v, e["i"])
                else:
                    self._add(self.syncs, v, e["i"])
                    self.log[v] = max(self.log.get(v, 0), e["i"])
                    if what == "volume":
                        self._add(self.whole, v, e["i"])

    @staticmethod
    def _add(d, key, i):
        d.setdefault(key, []).append(i)

    @staticmethod
    def _after(lst, i):
        """The first index in sorted lst greater than i, or None."""
        if not lst:
            return None
        j = bisect.bisect_right(lst, i)
        return lst[j] if j < len(lst) else None

    def is_fat(self, v):
        return self.fs.get(v) in ("fat32", "exfat")

    def data(self, e):
        v = e["vol"]
        if v in self.ignore:
            return False
        i = e["i"]
        if e.get("wt"):
            return True
        if self._after(self.whole.get(v), i) is not None:
            return True
        if self._after(self.data_flush.get(e["ino"]), i) is not None:
            return True
        p = self._after(self.pushed.get(e["ino"]), i)
        if p is not None and self._after(self.syncs.get(v), p) is not None:
            return True
        if e.get("nb") and self._after(self.syncs.get(v), i) is not None:
            return True
        return False

    def logged(self, e):
        """NTFS, ReFS: a change of names or of a folder entry, in the log."""
        return e["i"] < self.log.get(e["vol"], 0)

    def fat_part(self, e, pkind, changes, iid):
        """FAT32, exFAT: one part of a change of names lasts."""
        v = e["vol"]
        if v in self.ignore:
            return False
        if self._after(self.whole.get(v), e["i"]) is not None:
            return True
        if pkind == "add" and iid is not None and not self.model.inodes[iid].is_dir:
            key = changes[0][0]
            if self._after(self.dirent.get((iid, key)), e["i"]) is not None:
                return True
        return False

    def fat_attr(self, e):
        v = e["vol"]
        if v in self.ignore:
            return False
        if self._after(self.whole.get(v), e["i"]) is not None:
            return True
        return self._after(self.dirent_any.get(e["ino"]), e["i"]) is not None


def vol_modes(model, variant):
    """How each volume is cut in a variant."""
    drive = model.vol_of_root.get("DRIVE")
    out = {}
    for v in set(model.vol_of_root.values()):
        if variant in ("kill", "cut", "worst", "names"):
            out[v] = variant
        elif variant in ("drive-cut", "drive-worst"):
            out[v] = variant[6:] if v == drive else "kill"
        elif variant == "noflush":
            out[v] = "noflush" if v == drive else "kill"
        else:
            raise Fail("no variant " + variant)
    return out


class State:
    __slots__ = ("names", "shown", "content", "mtimes", "attrs", "compressed", "setter")


def make_state(model, effects, doc_sets, k, variant, seed, exfat_top="none"):
    """The folders at a cut at point k in a variant: a State."""
    rnd = random.Random(seed)
    modes = vol_modes(model, variant)
    ignore = [v for v, m in modes.items() if m == "noflush"]
    last = Lasting(model, effects, k, exfat_top, ignore)
    st = State()
    st.names = dict(model.names)
    st.shown = dict(model.shown)
    st.content = {i: n.data for i, n in model.inodes.items()}
    st.mtimes = {i: n.mtime for i, n in model.inodes.items()}
    st.attrs = dict(model.attrs)
    st.compressed = {}
    st.setter = {}
    prefix = {}
    for v, m in modes.items():
        if m in ("cut", "noflush") and not last.is_fat(v):
            lo = 0 if m == "noflush" else min(last.log.get(v, 0), k)
            prefix[v] = rnd.randint(lo, k)

    def apply_write(iid, w, how):
        d = st.content[iid]
        if w[0] == "trunc":
            n = w[1]
            st.content[iid] = d[:n] if len(d) >= n else d + bytes(n - len(d))
            return
        if w[0] == "compress":
            if how in ("torn", "zeros"):
                b = bytearray(d)
                for s in range(0, len(b), SECTOR):
                    if how == "zeros" or rnd.random() < 0.5:
                        b[s:s + SECTOR] = bytes(len(b[s:s + SECTOR]))
                st.content[iid] = bytes(b)
            return
        off, payload = w[1], w[2]
        end = off + len(payload)
        if how == "zeros":
            payload = bytes(len(payload))
        elif how == "torn":
            b = bytearray(d[off:end].ljust(len(payload), b"\0"))
            keep_any = False
            for s in range(0, len(payload), SECTOR):
                if rnd.random() < 0.5:
                    b[s:s + SECTOR] = payload[s:s + SECTOR]
                    keep_any = True
            if not keep_any and len(d) < end and rnd.random() < 0.5:
                end = max(len(d), off)
                b = b[:max(0, end - off)]
            payload = bytes(b)
            end = off + len(payload)
        if len(d) < off:
            d = d + bytes(off - len(d))
        st.content[iid] = d[:off] + payload + d[end:]

    def apply_changes(e, changes):
        for p, v, disp in changes:
            if v is None:
                st.names.pop(p, None)
                st.shown.pop(p, None)
                st.setter.pop(p, None)
            else:
                st.names[p] = v
                st.shown[p] = disp
                st.setter[p] = e
                st.content.setdefault(v, b"")

    for e in effects[:k]:
        kind = e["kind"]
        if kind in ("flush", "vflush"):
            continue
        v = e["vol"]
        mode = modes[v]
        fat = last.is_fat(v)
        if kind == "meta":
            for pkind, changes, iid in e["parts"]:
                if mode in ("kill", "names"):
                    take = True
                else:
                    lasts = last.fat_part(e, pkind, changes, iid) if fat else (v not in last.ignore and last.logged(e))
                    if lasts or mode in ("worst",):
                        take = lasts
                    elif fat:
                        take = rnd.random() < 0.5
                    else:
                        take = e["i"] < prefix[v]
                if take:
                    apply_changes(e, changes)
        elif kind == "attr":
            if mode in ("kill", "names"):
                take = True
            else:
                lasts = (last.fat_attr(e) if fat else (v not in last.ignore and last.logged(e)))
                if lasts or mode == "worst":
                    take = lasts
                elif fat:
                    take = rnd.random() < 0.5
                else:
                    take = e["i"] < prefix[v]
            if take:
                if e.get("mtime") is not None:
                    st.mtimes[e["ino"]] = e["mtime"]
                if e.get("attrs") is not None:
                    st.attrs[e["ino"]] = e["attrs"]
                if e.get("compressed") is not None:
                    st.compressed[e["ino"]] = e["compressed"]
        elif kind == "data":
            if mode == "kill":
                how = "all"
            elif last.data(e):
                how = "all"
            elif mode in ("worst", "names"):
                how = None
            else:
                how = rnd.choice(["all", None, "torn", "zeros"])
            if how is not None:
                apply_write(e["ino"], e["w"], how)
    # Killed: Windows closes the handles; delete-on-close files go.
    gone = doc_sets[k]
    if gone:
        for p in [p for p, iid in st.names.items() if iid in gone and modes.get(model.vol_of(p)) == "kill"]:
            st.names.pop(p, None)
            st.shown.pop(p, None)
            st.setter.pop(p, None)
    return st


def reachable(model, names):
    """The names whose folders are all there."""
    out = {}
    for p in sorted(names, key=lambda s: s.count("/")):
        if p in model.roots:
            out[p] = names[p]
            continue
        par = parent(p)
        if par in out and model.inodes[out[par]].is_dir:
            out[p] = names[p]
    return out


def fingerprint(model, shown_keys, st):
    h = hashlib.sha1()
    for p in sorted(shown_keys):
        iid = shown_keys[p]
        h.update(st.shown.get(p, p).encode("utf-8", "surrogateescape"))
        if model.inodes[iid].is_dir:
            h.update(b"/")
        else:
            h.update(sha(st.content[iid]).encode())
            h.update(str(st.mtimes.get(iid)).encode())
            h.update(str(st.attrs.get(iid, 0)).encode())
            h.update(str(iid).encode())
        h.update(str(st.compressed.get(iid)).encode())
    return h.hexdigest()


def final_state(model, effects, doc_sets):
    """Every change made, and the handles closed: what the folders hold once
    the run is over, by the record."""
    st = make_state(model, effects, doc_sets, len(effects), "kill", 0)
    return st, reachable(model, st.names)
