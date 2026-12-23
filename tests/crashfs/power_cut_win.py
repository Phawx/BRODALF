#!/usr/bin/env python3
"""Power cuts and crashes in the middle of BRODALF's jobs, on Windows.

The counterpart of power_cut.py (Linux). Each scenario sets up a catalog,
a drive and backup roots, then runs one command of brodalf-cli.exe (a
first and a next backup, a restore, a check, a drive's setup, a recovery,
an encrypted backup and, on NTFS, turning compression on) with the
recorder (crashfs_win.dll, loaded by crashfs_win_run.exe), which writes
down every change the command makes to the catalog's folder, a restore's
destination and the drive, with every flush, in the order they took
effect. The catalog and the destination are on one volume (--pc-root),
the drive on a volume of the kind under test (--drive-root, --fs).

winfs_model.py turns the record into the states those folders could be in
had the power gone, or the program been killed, at a point of the run (its
docstring gives the rules for NTFS, ReFS, FAT32 and exFAT, and where each
comes from). Each state is written onto the real volumes, a worker's own
folders on each, and checked with brodalf-cli.exe as a user would after
the power came back:

  1. the catalog opens (a lock file left by the cut is left there: Windows
     opens it again, as BRODALF does);
  2. a check of the drive finds every copy the catalog counts, whole
     (where the drive ignored flushes, or compression was rewriting the
     copies: the check may find damage, but every copy the catalog still
     counts afterwards gives its file back whole);
  3. no file under its real name is torn (not for the drive where it
     ignored flushes, nor for copies compression rewrites in place);
  4. the command run again ends as it did when nothing went wrong (where
     the drive ignored flushes, or compression tore copies: it may report
     problems, and a backup after it mends them; a drive whose ID file
     was lost is set up again as that drive, wiped, or as a new one, as
     BRODALF tells the person to);
  5. then: a check finds every copy whole, the drive holds every file, a
     restore gives the backup roots back byte for byte, a restore's
     destination holds what it should;
  6. nothing that was on the drive or in the destination at the cut is
     gone or changed afterwards, and nothing in the run itself removed,
     replaced or emptied a file that was not BRODALF's own.

And once per scenario, before any cut: the record is complete. The model's
state after the whole run (every change, the handles closed) must be what
the folders really hold, name for name and byte for byte, with the times
BRODALF set. A change the recorder did not see shows there.

Run on Windows, from the build:
  python tests/crashfs/power_cut_win.py --cli build\\Release\\brodalf-cli.exe
      --drive-root E:\\ --pc-root C:\\pcw --fs ntfs|refs|fat32|exfat [--points N]
      [--seeds N] [--jobs N] [--scenario NAME]... [--variant NAME]...
      [--barriers N] [--exfat-top whole|device|none|probe] [--keep] [--plan]

crashfs_win.dll and crashfs_win_run.exe are taken from beside --cli unless
--dll and --launcher say otherwise. It works in <pc-root>\\brodalf-pcw and
<drive-root>\\brodalf-pcw-drive, made new and removed when it passes, and
refuses folders of those names it did not make. --points: cut points per
scenario, sampled (0: every point), beside the start, the end and the
barriers (right after each flush in the catalog's folder, each catalog
save, each group of names flushed); --barriers N keeps only N of those,
sampled, for a short run. --seeds: random states per point for the
variants that draw (cut, drive-cut, noflush). Their defaults, 30 and 1,
can be set by BRODALF_POWER_CUT_POINTS and BRODALF_POWER_CUT_SEEDS.
--plan records each scenario and says how many states those settings
would check, checking none, to size a run.

On exFAT, what a flush of the volume's top folder does is not published;
--exfat-top says what to take it to do (default none, the worst case);
probe finds out on this PC: as administrator, it writes a file in a new
folder, reads the volume raw before and after flushing the top folder, and
takes whole only when that flush wrote the file's data and both new
entries out (three times, the system's own writing ruled out each time).

For trying it out under wine (whose file systems are not Windows'):
--run-prefix runs the programs through a wrapper, --host-pc-root and
--host-drive-root say where this script finds the folders the programs
see as --pc-root and --drive-root, and --spoof FS has the recorder tell
BRODALF the drive is FS (NTFS with a change journal, FAT32 or exFAT), so
it takes the path it takes there.
"""
import argparse
import csv
import io
import json
import multiprocessing
import ntpath
import os
import random
import shlex
import shutil
import stat
import struct
import subprocess
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import power_cut as pc  # noqa: E402
import winfs_model as wm  # noqa: E402
from power_cut import Fail, is_scratch, sha  # noqa: E402

MARK = ".brodalf-power-cut-win"
PASSPHRASE = "correct horse battery staple"
CAT = "cat/c.brodalf"
LABELS = ("cat", "dest", "drive")
RANDOM_VARIANTS = ("cut", "drive-cut", "noflush")


# ---- Where things are --------------------------------------------------------

class Env:
    """Paths as the programs see them (Windows) and as this script does."""

    def __init__(self, a):
        self.prefix = shlex.split(a.run_prefix) if a.run_prefix else []
        self.cli = os.path.abspath(a.cli)
        here = os.path.dirname(self.cli)
        self.dll = os.path.abspath(a.dll or os.path.join(here, "crashfs_win.dll"))
        self.launcher = os.path.abspath(a.launcher or os.path.join(here, "crashfs_win_run.exe"))
        self.pc = a.pc_root
        self.hpc = os.path.abspath(a.host_pc_root or a.pc_root)
        self.dr = a.drive_root
        self.hdr = os.path.abspath(a.host_drive_root or a.drive_root)
        self.spoof = a.spoof
        self.work = os.path.join(self.hpc, "brodalf-pcw")
        self.dwork = os.path.join(self.hdr, "brodalf-pcw-drive")

    def exe(self, host):
        """A program's path for the wrapper (wine: its Z: drive)."""
        return host if not self.prefix or os.name == "nt" else "Z:" + host.replace("/", "\\")

    def win(self, host):
        """A host path under either root, as the programs see it."""
        for h, w in ((self.hpc, self.pc), (self.hdr, self.dr)):
            if host == h or host.startswith(h.rstrip(os.sep) + os.sep):
                rest = os.path.relpath(host, h)
                return w if rest == "." else ntpath.join(w, *rest.split(os.sep))
        raise Fail("not under --pc-root or --drive-root: " + host)


def run_cli(env, base, args, record=None, timeout=900):
    """brodalf-cli in base (a host folder under --pc-root), its temp and
    state folders there; with record: through the recorder."""
    b = env.win(base)
    e = dict(os.environ)
    for v in [v for v in e if v.startswith("CRASHFS_")]:
        del e[v]
    for v in ("TMP", "TEMP"):
        e[v] = ntpath.join(b, "tmp")
    e["LOCALAPPDATA"] = e["BRODALF_STATE"] = ntpath.join(b, "state")
    e["BRODALF_LOG"] = ntpath.join(b, "state", "brodalf.log")
    e["BRODALF_PASSPHRASE"] = e["BRODALF_NEW_PASSPHRASE"] = PASSPHRASE
    if record:
        e.update(record)
    os.makedirs(os.path.join(base, "tmp"), exist_ok=True)
    os.makedirs(os.path.join(base, "state"), exist_ok=True)
    cmd = list(env.prefix)
    if record:
        cmd += [env.exe(env.launcher), env.exe(env.dll)]
    cmd += [env.exe(env.cli)] + list(args)
    try:
        p = subprocess.run(cmd, cwd=base, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=timeout)
    except subprocess.TimeoutExpired:
        return 124, "timed out after %d s" % timeout
    return p.returncode, p.stdout.decode("utf-8", "replace")


def must(env, base, args, code=0):
    rc, out = run_cli(env, base, args)
    if rc != code:
        raise Fail("brodalf-cli %s: exit %d, expected %d\n%s" % (" ".join(args), rc, code, out))
    return out


def unprotect(func, path, _exc):
    """rmtree's error handler: a read-only file is made writable, then removed."""
    try:
        os.chmod(path, stat.S_IWRITE)
        func(path)
    except OSError:
        pass


def rmtree(path):
    if os.path.lexists(path):
        shutil.rmtree(path, onerror=unprotect)


def tree(root, skip_scratch=False):
    """rel path ('/' between parts) -> sha of each file under root."""
    out = {}
    if not os.path.isdir(root):
        return out
    for dp, dns, fns in os.walk(root):
        for fn in fns:
            p = os.path.join(dp, fn)
            rel = os.path.relpath(p, root).replace(os.sep, "/")
            if skip_scratch and is_scratch(rel):
                continue
            with open(p, "rb") as f:
                out[rel] = sha(f.read())
    return out


def fresh_work(path):
    """Our own work folder, made new: one there is removed only if it holds
    our mark (we made it)."""
    if os.path.lexists(path):
        if not os.path.exists(os.path.join(path, MARK)):
            raise Fail("%s is there and was not made by this test; move it or choose another root" % path)
        rmtree(path)
    os.makedirs(path)
    with open(os.path.join(path, MARK), "w") as f:
        f.write("made by tests/crashfs/power_cut_win.py; removed by it\n")


# ---- Windows calls (on Windows only) ------------------------------------------

def win_fs_name(root):
    if os.name != "nt":
        return None
    import ctypes
    fs = ctypes.create_unicode_buffer(64)
    if not ctypes.windll.kernel32.GetVolumeInformationW(ctypes.c_wchar_p(os.path.splitdrive(os.path.abspath(root))[0] + "\\"),
                                                        None, 0, None, None, None, fs, 64):
        return None
    return fs.value


def win_set_attrs(path, attrs):
    if os.name != "nt" or not attrs:
        return
    import ctypes
    ctypes.windll.kernel32.SetFileAttributesW(ctypes.c_wchar_p(path), attrs & 0x7)


def win_compress(path, on, is_dir):
    if os.name != "nt":
        return
    import ctypes
    from ctypes import wintypes
    k = ctypes.windll.kernel32
    k.CreateFileW.restype = wintypes.HANDLE
    h = k.CreateFileW(ctypes.c_wchar_p(path), 0xC0000000, 7, None, 3, 0x02000000 if is_dir else 0, None)
    if h in (None, wintypes.HANDLE(-1).value):
        return
    fmt = ctypes.c_ushort(1 if on else 0)
    got = wintypes.DWORD()
    k.DeviceIoControl(wintypes.HANDLE(h), 0x9C040, ctypes.byref(fmt), 2, None, 0, ctypes.byref(got), None)
    k.CloseHandle(wintypes.HANDLE(h))


# ---- The exFAT probe ------------------------------------------------------------

PROBE_WINDOW = 64 << 20


def probe_exfat_top(env):
    """What a flush of an exFAT volume's top folder writes out, read off the
    volume raw: 'whole', or 'none' (it did not write a new file's data and
    entries; whether it has the device write its cache out cannot be seen).
    None when it cannot tell (not Windows, not administrator, or the
    system's own writer got there first every time).

    The volume is new and nearly empty, so a new file's data and entries
    are put near its start: only its first PROBE_WINDOW bytes are read,
    which takes a fraction of a second, so the look before the flush most
    often comes before the system's own writer (which writes what waits
    about every second). A look that finds nothing after the flush reads
    the whole volume before saying none."""
    if os.name != "nt":
        print("exFAT probe: only on Windows")
        return None
    import ctypes
    from ctypes import wintypes
    k = ctypes.windll.kernel32
    k.CreateFileW.restype = wintypes.HANDLE
    drive = os.path.splitdrive(os.path.abspath(env.hdr))[0]
    if not drive:
        return None
    bad_h = wintypes.HANDLE(-1).value

    k.VirtualAlloc.restype = ctypes.c_void_p
    k.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD, wintypes.DWORD]
    size = 1 << 20
    buf = k.VirtualAlloc(None, size, 0x3000, 4)  # page-aligned, as reads that bypass the cache need

    def disk_extent():
        """(disk number, start, length) of the volume on its disk, asked of
        the volume opened with no access (that flushes nothing)."""
        h = k.CreateFileW(ctypes.c_wchar_p("\\\\.\\" + drive), 0, 7, None, 3, 0, None)
        if h in (None, bad_h):
            return None
        out = ctypes.create_string_buffer(256)
        got = wintypes.DWORD()
        try:
            # IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS
            if not k.DeviceIoControl(wintypes.HANDLE(h), 0x00560000, None, 0, out, 256, ctypes.byref(got), None):
                return None
        finally:
            k.CloseHandle(wintypes.HANDLE(h))
        count, disk, start, length = struct.unpack_from("<I4xI4xqq", out.raw)
        return (disk, start, length) if count == 1 else None

    def raw_find(needles, window=None):
        # Read off the disk itself (\\.\PhysicalDriveN), not through the
        # volume: a read through the volume's own handle may have the file
        # system write out what waits first, which is what is looked for.
        # FILE_FLAG_NO_BUFFERING: what the device holds, not a cache's copy.
        # window: read only that many bytes from the volume's start (None:
        # all of it).
        ext = disk_extent()
        if ext is None or not buf:
            return None
        disk, start, length = ext
        h = k.CreateFileW(ctypes.c_wchar_p("\\\\.\\PhysicalDrive%d" % disk), 0x80000000, 7, None, 3,
                          0x20000000, None)
        if h in (None, bad_h):
            return None
        found = set()
        got = wintypes.DWORD()
        tail = b""
        read = 0
        limit = length if window is None else min(window, length)
        try:
            if not k.SetFilePointerEx(wintypes.HANDLE(h), ctypes.c_longlong(start), None, 0):
                return None
            while read < limit:
                if not k.ReadFile(wintypes.HANDLE(h), ctypes.c_void_p(buf), size, ctypes.byref(got), None) or got.value == 0:
                    break
                read += got.value
                chunk = tail + ctypes.string_at(buf, got.value)
                for n in needles:
                    if n in chunk:
                        found.add(n)
                tail = chunk[-256:]
        finally:
            k.CloseHandle(wintypes.HANDLE(h))
        return found

    def flush_top():
        h = k.CreateFileW(ctypes.c_wchar_p(drive + "\\"), 0x2 | 0x4, 7, None, 3, 0x02000000, None)
        if h in (None, bad_h):
            return False
        ok = k.FlushFileBuffers(wintypes.HANDLE(h))
        k.CloseHandle(wintypes.HANDLE(h))
        return bool(ok)

    base = os.path.join(env.dwork, "probe")
    os.makedirs(base, exist_ok=True)
    wins = 0
    tries = 0
    while wins < 3 and tries < 12:
        tries += 1
        tag = os.urandom(6).hex()
        folder = os.path.join(base, "d" + tag)
        name = "f" + tag
        os.makedirs(folder)
        marker = ("brodalf-probe-" + tag).encode() * 2048
        with open(os.path.join(folder, name), "wb") as f:
            f.write(marker)
        needles = {marker[:64], ("d" + tag).encode("utf-16-le"), name.encode("utf-16-le")}
        before = raw_find(needles, PROBE_WINDOW)
        if before is None:
            print("exFAT probe: cannot read the disk under %s raw (administrator needed)" % drive)
            return None
        if before:
            continue  # the system wrote some of it already: no telling
        if not flush_top():
            print("exFAT probe: the top folder's flush failed")
            return "none"
        after = raw_find(needles, PROBE_WINDOW)
        if after != needles:
            # Not in the window: perhaps put further on. The whole volume
            # says; by then the system's writer may have written it, so
            # only a miss there counts, and a find is no telling.
            whole = raw_find(needles)
            if whole != needles:
                print("exFAT probe: after the top folder's flush, %d of 3 (data, the new folder's entry, the file's "
                      "entry) are on the volume: taken as none" % len(whole or ()))
                return "none"
            continue
        wins += 1
    if wins < 3:
        print("exFAT probe: the system kept writing first; cannot tell")
        return None
    print("exFAT probe: a flush of the top folder wrote a new file's data and both new entries, 3 times of 3: whole")
    return "whole"


# ---- Scenarios ---------------------------------------------------------------

class Scenario:
    """setup(case) prepares case.run (src, cat, dest) and case.drun (drive)
    with brodalf-cli; cmd(drive) is the command recorded, the drive given
    as the programs see it."""
    name = ""
    restore_dest = False
    ntfs_only = False
    backs_up = True      # step 5: check, status, restore afterwards

    def setup(self, case):
        raise NotImplementedError

    def cmd(self, drive):
        raise NotImplementedError


def first_backup_setup(case, encrypt=False):
    env = case.env
    pc.make_sources(case.src, random.Random(1))
    for d in (case.cat, case.dest, case.drive):
        os.makedirs(d, exist_ok=True)
    must(env, case.run, ["new", CAT, env.win(case.src)])
    must(env, case.run, ["drive", CAT, env.win(case.drive), "D"] + (["--encrypt"] if encrypt else []))
    must(env, case.run, ["target", CAT, "1", "1"])
    must(env, case.run, ["scan", CAT])


class FirstBackup(Scenario):
    name = "first-backup"

    def setup(self, case):
        first_backup_setup(case)

    def cmd(self, drive):
        return ["backup", CAT, drive]


class EncryptedBackup(FirstBackup):
    name = "encrypted-backup"

    def setup(self, case):
        first_backup_setup(case, encrypt=True)


class NextBackup(FirstBackup):
    name = "next-backup"

    def setup(self, case):
        first_backup_setup(case)
        must(case.env, case.run, ["backup", CAT, case.env.win(case.drive)])
        case.old_tree = tree(case.src)
        pc.change_sources(case.src, random.Random(2))
        must(case.env, case.run, ["scan", CAT])


class Restore(Scenario):
    name = "restore"
    restore_dest = True
    backs_up = False

    def setup(self, case):
        first_backup_setup(case)
        must(case.env, case.run, ["backup", CAT, case.env.win(case.drive)])
        src, dest = case.src, case.dest
        os.makedirs(os.path.join(dest, "folder 04", "sub"))
        shutil.copy2(os.path.join(src, "folder 04", "sub", "file-010.txt"),
                     os.path.join(dest, "folder 04", "sub", "file-010.txt"))
        pc.write_file(os.path.join(dest, "folder 05", "sub", "file-011.txt"), b"the user's own, not the backup's")
        pc.write_file(os.path.join(dest, "notes.txt"), b"mine")

    def cmd(self, drive):
        return ["restore", CAT, "dest", "--drive", drive]


class Check(FirstBackup):
    name = "check"

    def setup(self, case):
        first_backup_setup(case)
        must(case.env, case.run, ["backup", CAT, case.env.win(case.drive)])

    def cmd(self, drive):
        return ["check", CAT, drive]


class DriveSetup(Scenario):
    name = "drive-setup"

    def setup(self, case):
        pc.make_sources(case.src, random.Random(1))
        for d in (case.cat, case.dest, case.drive):
            os.makedirs(d, exist_ok=True)
        must(case.env, case.run, ["new", CAT, case.env.win(case.src)])
        must(case.env, case.run, ["target", CAT, "1", "1"])
        must(case.env, case.run, ["scan", CAT])

    def cmd(self, drive):
        return ["drive", CAT, drive, "D"]


class Recover(Scenario):
    name = "recover"

    def setup(self, case):
        first_backup_setup(case)
        must(case.env, case.run, ["backup", CAT, case.env.win(case.drive)])

    def cmd(self, drive):
        return ["recover", drive, "cat/recovered.brodalf"]


class Compress(Check):
    """Windows' own compression turned on for the drive: every copy on it
    rewritten compressed (NTFS only)."""
    name = "compress"
    ntfs_only = True

    def cmd(self, drive):
        return ["compress", CAT, drive, "on"]


SCENARIOS = [FirstBackup, NextBackup, Restore, Check, DriveSetup, Recover, EncryptedBackup, Compress]


# ---- One scenario ------------------------------------------------------------

def walk_tree(model_label, host):
    """'label/rest' -> ('dir', None) or ('file', sha, mtime_ns), as the disk has it."""
    out = {model_label: ("dir", None, None)}
    for dp, dns, fns in os.walk(host):
        rel = os.path.relpath(dp, host)
        base = model_label if rel == "." else model_label + "/" + rel.replace(os.sep, "/")
        for d in dns:
            out[base + "/" + d] = ("dir", None, None)
        for fn in fns:
            p = os.path.join(dp, fn)
            with open(p, "rb") as f:
                out[base + "/" + fn] = ("file", sha(f.read()), os.stat(p).st_mtime_ns)
    return out


# How finely each kind of volume keeps a file's modified time, in ns: FAT32
# to 2 s, and exFAT too as Windows sets it (its 10 ms part is not used:
# 1700000000.123 reads back 1700000002 on both); NTFS and ReFS to 100 ns.
TIME_STEP_NS = {"fat32": 2000000000, "exfat": 2000000000}


def same_time(fs, got, want):
    """The time read back is the one set, as finely as that volume keeps it."""
    step = TIME_STEP_NS.get(fs)
    if step is None:
        return got // 100 == want // 100
    return abs(got - want) < step


class Case:
    def time_fs(self, key):
        """The kind of volume a path in the record is on: the drive is on the
        volume being tested, the rest on the runner's own (NTFS)."""
        return self.fs if key.split("/", 1)[0].lower() == "drive" else "ntfs"

    def __init__(self, scen, env, fs, exfat_top):
        self.scen = scen
        self.env = env
        self.fs = fs
        self.exfat_top = exfat_top
        self.dir = os.path.join(env.work, scen.name)
        self.ddir = os.path.join(env.dwork, scen.name)
        self.run = os.path.join(self.dir, "run")
        self.src = os.path.join(self.run, "src")
        self.cat = os.path.join(self.run, "cat")
        self.dest = os.path.join(self.run, "dest")
        self.drive = os.path.join(self.ddir, "run", "drive")
        self.snap = os.path.join(self.dir, "snap")
        self.old_tree = {}

    def hosts(self, wpc, wdr):
        return {"CAT": os.path.join(wpc, "cat"), "DEST": os.path.join(wpc, "dest"), "DRIVE": os.path.join(wdr, "drive")}

    def prepare(self):
        rmtree(self.dir)
        rmtree(self.ddir)
        os.makedirs(self.run)
        os.makedirs(os.path.dirname(self.drive))
        self.scen.setup(self)
        for d in ("tmp", "state"):
            rmtree(os.path.join(self.run, d))
        watched = {"cat": self.cat, "dest": self.dest, "drive": self.drive}
        for lb, host in watched.items():
            shutil.copytree(host, os.path.join(self.snap, lb), copy_function=shutil.copy2)
        self.src_tree = tree(self.src)
        trace = os.path.join(self.dir, "trace")
        rec = {"CRASHFS_WATCH": ";".join("%s=%s" % (lb, self.env.win(h)) for lb, h in watched.items()),
               "CRASHFS_LOG": self.env.win(trace)}
        if self.env.spoof:
            rec["CRASHFS_SPOOF"] = "drive=" + self.env.spoof
        rc, out = run_cli(self.env, self.run, self.scen.cmd(self.env.win(self.drive)), record=rec)
        self.code = rc
        self.first_out = out
        if rc not in (0, 2):
            raise Fail("the recorded run failed (exit %d)\n%s" % (rc, out))
        self.final_tree = {lb: tree(h) for lb, h in watched.items()}
        ops = pc.read_trace(trace)
        self.model = wm.WinModel(LABELS, lambda lb: os.path.join(self.snap, lb))
        self.effects, self.problems, self.doc_sets = wm.build_effects(self.model, ops)
        drive_fs = self.model.vol_fs.get(self.model.vol_of_root["DRIVE"])
        if drive_fs != self.fs:
            raise Fail("the record says the drive is %s, not %s" % (drive_fs, self.fs))
        self.problems += self.complete(watched)
        # The drive as the recorded run left it is moved out of the way: its
        # ID file at the folder the catalog last saw the drive in would make
        # every state's copy of the drive another disk with the same ID (a
        # clone, which BRODALF refuses to take for the drive since 0.24.0).
        # One disk is never at two places in a real power cut.
        os.rename(self.drive, self.drive + "-as-recorded")

    def complete(self, watched):
        """The record accounts for everything the run did: the model's state
        once the run is over is what the folders hold."""
        st, shown = wm.final_state(self.model, self.effects, self.doc_sets)
        timed = {e["ino"] for e in self.effects if e["kind"] == "attr" and e.get("mtime") is not None}
        real = {}
        for lb, host in watched.items():
            real.update(walk_tree(lb, host))
        real_keys = {wm.fold(p): p for p in real}
        bad = []
        for key in sorted(set(real_keys) | set(shown)):
            if key not in shown:
                bad.append("%s is there, but the record never made it" % real_keys[key])
                continue
            iid = shown[key]
            name = st.shown.get(key, key)
            if key not in real_keys:
                bad.append("%s is not there, but the record leaves it there" % name)
                continue
            got = real[real_keys[key]]
            if real_keys[key] != name:
                bad.append("%s is named %s on the disk" % (name, real_keys[key]))
            if self.model.inodes[iid].is_dir != (got[0] == "dir"):
                bad.append("%s is a %s on the disk" % (name, got[0]))
            elif got[0] == "file":
                if got[1] != sha(st.content[iid]):
                    bad.append("%s holds other bytes than the record wrote (%d by the record)" % (name, len(st.content[iid])))
                if iid in timed and st.mtimes.get(iid) is not None and not same_time(self.time_fs(key), got[2], st.mtimes[iid]):
                    bad.append("%s was modified at %d, the record says %d" % (name, got[2], st.mtimes[iid]))
        return ["the record is not complete: " + b for b in bad[:20]]

    # The points to cut, as in power_cut.py.
    def barriers(self):
        eff = self.effects
        cat_vol = self.model.vol_of_root["CAT"]
        drive_vol = self.model.vol_of_root["DRIVE"]
        flush = ("flush", "vflush")
        out = set()
        start = 0
        for j, e in enumerate(eff):
            if e["kind"] in flush:
                if j == 0 or eff[j - 1]["kind"] not in flush:
                    start = j
                in_cat = (e["kind"] == "flush" and e["dkey"].split("/")[0] == "CAT") or \
                         (e["kind"] == "vflush" and e["vol"] == cat_vol != drive_vol)
                if in_cat:
                    out.add(j + 1)
                elif (j + 1 == len(eff) or eff[j + 1]["kind"] not in flush) and start > 0 and \
                        eff[start - 1]["kind"] == "meta" and eff[start - 1]["op"] in ("rename", "link", "unlink"):
                    out.add(j + 1)
            elif e["kind"] == "meta" and e["op"] == "rename" and e["name"].endswith(".BRODALF") and \
                    not is_scratch(e["name"].lower()):
                out.add(j + 1)
        return out

    def points(self, budget, nbarriers, rnd):
        n = len(self.effects)
        allp = list(range(n + 1))
        bars = sorted(self.barriers())
        if nbarriers and len(bars) > nbarriers:
            bars = sorted(rnd.sample(bars, nbarriers))
        if budget <= 0 or budget >= len(allp):
            return allp
        first = {0, n}
        second = set()
        for e in self.effects:
            nm = e.get("name", "")
            if e["kind"] == "meta" and not is_scratch(nm.lower()):
                if not nm.startswith("DRIVE/") or e["op"] in ("rename", "mkdir"):
                    first.add(e["i"] + 1)
                second.add(e["i"])
                second.add(e["i"] + 1)
            elif e["kind"] in ("flush", "vflush"):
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
        return sorted(chosen | {0, n} | set(bars))


def materialize(case, wpc, wdr, st, shown):
    """Write a state onto the volumes: the worker's own cat, dest, drive."""
    hosts = case.hosts(wpc, wdr)
    for h in hosts.values():
        rmtree(h)
    for d in ("tmp", "state", "restored", "restored0"):
        rmtree(os.path.join(wpc, d))
    first_path = {}
    dirs = []
    later_attrs = []
    for key in sorted(shown, key=lambda s: (s.count("/"), s)):
        iid = shown[key]
        name = st.shown.get(key, key)
        parts = name.split("/")
        target = os.path.join(hosts[wm.fold(parts[0])], *parts[1:])
        ino = case.model.inodes[iid]
        if ino.is_dir:
            os.makedirs(target, exist_ok=True)
            dirs.append((target, iid))
            continue
        if iid in first_path:
            try:
                os.link(first_path[iid], target)
            except OSError:
                shutil.copyfile(first_path[iid], target)
        else:
            with open(target, "wb") as f:
                f.write(st.content[iid])
            first_path[iid] = target
        if st.mtimes.get(iid) is not None:
            os.utime(target, ns=(st.mtimes[iid], st.mtimes[iid]))
        if st.compressed.get(iid):
            win_compress(target, True, False)
        if st.attrs.get(iid):
            later_attrs.append((target, st.attrs[iid]))
    for target, iid in reversed(dirs):
        if st.compressed.get(iid):
            win_compress(target, True, True)
        if st.mtimes.get(iid) is not None:
            os.utime(target, ns=(st.mtimes[iid], st.mtimes[iid]))
        if st.attrs.get(iid):
            later_attrs.append((target, st.attrs[iid]))
    for target, attrs in later_attrs:
        win_set_attrs(target, attrs)


def counted_on_drive(case, wpc):
    """Files (relative to the backup root) whose copy, as they are now, the
    catalog counts on the drive D: from export's list."""
    path = os.path.join(wpc, "counted.csv")
    rc, out = run_cli(case.env, wpc, ["export", CAT, "counted.csv"])
    if rc != 0:
        raise Fail("export: exit %d: %s" % (rc, out.strip()[-300:]))
    with open(path, "rb") as f:
        text = f.read().decode("utf-8-sig")
    os.remove(path)
    counted = set()
    rows = csv.reader(io.StringIO(text))
    next(rows)
    for row in rows:
        if row[4] == "yes":
            continue
        if "D" in [d.strip() for d in row[6].split(";")]:
            counted.add(row[1].replace("\\", "/"))
    return counted


def counted_whole(case, wpc, drive, bad):
    """After a check of a drive whose copies may be torn: every copy the
    catalog still counts on it gives its file back whole."""
    try:
        counted = counted_on_drive(case, wpc)
    except Fail as e:
        bad.append("after a check of the drive: " + str(e))
        return
    rc, out = run_cli(case.env, wpc, ["restore", CAT, "restored0", "--drive", drive])
    got = tree(os.path.join(wpc, "restored0"))
    rmtree(os.path.join(wpc, "restored0"))
    want, old = case.src_tree, case.old_tree
    wrong = sorted(p for p in counted if p in want and got.get(p) != want[p] and (p not in old or got.get(p) != old[p]))
    if wrong:
        bad.append("after a check, the catalog counts %d copies on the drive that do not give the file back whole "
                   "(restore exit %d): %s" % (len(wrong), rc, wrong[:5]))


def torn_ok(case, variant):
    """Copies may be torn under their real names: the drive ignored flushes,
    or compression was rewriting them when the power went."""
    return variant == "noflush" or (case.scen.name == "compress" and variant != "kill")



HIDDEN_PART = re.compile(r"[A-Za-z2-7]{24}(\.bdenc)?$")


def moved_aside_to(q):
    """Whether q may be where a copy found damaged was moved aside: under
    .versions, or on a drive that hides names a path of hidden names."""
    if "/.versions/" in "/" + q.replace("\\", "/").lower():
        return True
    parts = q.replace("\\", "/").split("/")
    return "BRODALF" in parts and all(HIDDEN_PART.match(x) for x in parts[parts.index("BRODALF") + 2:])

def check_state(case, wpc, wdr, k, variant, st, shown):
    """The checks after one cut. Returns a list of problems."""
    env = case.env
    bad = []
    name = case.scen.name
    drive = env.win(os.path.join(wdr, "drive"))
    loose = torn_ok(case, variant)
    model = case.model

    def run(args):
        return run_cli(env, wpc, args)

    # 3. Nothing torn under its real name.
    for key, iid in shown.items():
        if model.inodes[iid].is_dir or is_scratch(key.lower()):
            continue
        if key.startswith("CAT/") and key.lower().endswith(".brodalf"):
            continue  # a database written in place: judged by opening it
        if key.startswith("DRIVE/") and (variant == "noflush" or name == "compress"):
            continue
        e = st.setter.get(key)
        shown_name = st.shown.get(key, key)
        if e is not None and e["op"] in ("rename", "link", "replace") and e.get("content") and \
                sha(st.content[iid]) != e["content"]:
            bad.append("%s is under its real name but not whole (%d bytes)" % (shown_name, len(st.content[iid])))
        elif e is not None and e["op"] == "create":
            bad.append("%s was written under its real name, not a temp name" % shown_name)
        if e is None and model.names.get(key) == iid and st.content[iid] != model.inodes[iid].data:
            bad.append("%s, there before the run, was changed" % shown_name)

    hosts = case.hosts(wpc, wdr)
    at_cut = {lb: tree(hosts[lb], skip_scratch=True) for lb in hosts}

    # 1. The catalog opens, a lock file the cut left and all.
    rc, out = run(["status", CAT, "--json"])
    if rc != 0:
        return bad + ["the catalog does not open (exit %d): %s" % (rc, out.strip()[:300])]

    # 2. Every copy the catalog counts is there, whole.
    if name != "drive-setup":
        rc, out = run(["check", CAT, drive])
        if rc != 0 and not (loose and rc == 2):
            bad.append("before running again, a check of the drive: exit %d: %s" % (rc, out.strip()[-400:]))
        if loose and case.scen.backs_up:
            counted_whole(case, wpc, drive, bad)

    if name == "recover":
        rec = os.path.join(wpc, "cat", "recovered.brodalf")
        if os.path.exists(rec):
            rc, out = run(["status", "cat/recovered.brodalf", "--json"])
            if rc != 0:
                bad.append("the recovered catalog left by the cut does not open (exit %d): %s" % (rc, out.strip()[:300]))
        else:
            rc, out = run(case.scen.cmd(drive))
            if rc != case.code:
                bad.append("recovering again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-400:]))
            else:
                rc, out = run(["status", "cat/recovered.brodalf", "--json"])
                if rc != 0:
                    bad.append("the catalog recovered again does not open: " + out.strip()[:300])
    else:
        # 4. The command again.
        rc, out = run(case.scen.cmd(drive))
        if name == "drive-setup" and rc != case.code:
            # Already set up, if the cut came after it was: a backup to it
            # shows it is the catalog's drive.
            rc2, out2 = run(["backup", CAT, drive])
            if rc2 != 0 and variant == "noflush":
                # A drive that ignored flushes may have lost or torn its ID
                # file though the catalog was saved knowing it: as BRODALF
                # tells the person, set it up again as that drive with its
                # copies still on it, wiped, or (cut before the catalog knew
                # it) as a new drive. Since 0.24.0, --wiped is refused while
                # the drive's copies are still on the disk, and --same is
                # what BRODALF names first.
                rc3, out3 = run(["drive", CAT, drive, "--same", "D", "--yes"])
                if rc3 != 0:
                    rc3, out3 = run(["drive", CAT, drive, "D", "--wiped", "D", "--yes"])
                if rc3 != 0:
                    rc3, out3 = run(["drive", CAT, drive, "D", "--new"])
                if rc3 != 0:
                    bad.append("setting the drive up again: exit %d (%s); a backup to it: exit %d (%s); setting it "
                               "up again as D, wiped, or new: exit %d: %s" %
                               (rc, out.strip()[-300:], rc2, out2.strip()[-300:], rc3, out3.strip()[-300:]))
            elif rc2 != 0:
                bad.append("setting the drive up again: exit %d (%s); a backup to it: exit %d: %s" %
                           (rc, out.strip()[-300:], rc2, out2.strip()[-300:]))
        elif rc != case.code and not (loose and rc == 2):
            bad.append("running it again: exit %d, expected %d: %s" % (rc, case.code, out.strip()[-500:]))
        if loose and case.scen.backs_up:
            rc, out = run(["backup", CAT, drive])
            if rc != 0:
                bad.append("a backup to mend the drive: exit %d: %s" % (rc, out.strip()[-300:]))

    # 5. Afterwards.
    if case.scen.backs_up:
        if name == "drive-setup":
            rc, out = run(["backup", CAT, drive])
            if rc != 0:
                bad.append("a backup after setting the drive up again: exit %d: %s" % (rc, out.strip()[-300:]))
        rc, out = run(["check", CAT, drive])
        if rc != 0:
            bad.append("afterwards, a check of the drive: exit %d: %s" % (rc, out.strip()[-400:]))
        if name not in ("drive-setup", "recover"):
            rc, out = run(["status", CAT, "D", "--json"])
            try:
                # A warning (stderr, merged into out) may come before the JSON.
                lines = out.splitlines(True)
                start = next((i for i, x in enumerate(lines) if x.lstrip()[:1] in ("[", "{")), 0)
                s = json.loads("".join(lines[start:]))[0]
                if s["files_behind"] or s["files_not_here"] or s["copies_bad"]:
                    bad.append("afterwards the drive is short: %d behind, %d not on it, %d damaged" %
                               (s["files_behind"], s["files_not_here"], s["copies_bad"]))
            except Exception:
                bad.append("status of the drive afterwards: exit %d: %s" % (rc, out.strip()[:300]))
        rc, out = run(["restore", CAT, "restored", "--drive", drive])
        got = tree(os.path.join(wpc, "restored"))
        if rc != 0 or got != case.src_tree:
            missing = sorted(set(case.src_tree) - set(got))[:5]
            wrong = sorted(p for p in got if p in case.src_tree and got[p] != case.src_tree[p])[:5]
            extra = sorted(set(got) - set(case.src_tree))[:5]
            bad.append("a restore afterwards (exit %d) does not give the backup roots back: missing %s, wrong %s, "
                       "extra %s %s" % (rc, missing, wrong, extra, out.strip()[-200:]))
    elif name == "restore":
        got = tree(hosts["DEST"], skip_scratch=True)
        want = {p: v for p, v in case.final_tree["dest"].items() if not is_scratch(p)}
        if got != want:
            missing = sorted(set(want) - set(got))[:5]
            wrong = sorted(p for p in got if p in want and got[p] != want[p])[:5]
            extra = sorted(set(got) - set(want))[:5]
            bad.append("the destination after restoring again differs: missing %s, wrong %s, extra %s" %
                       (missing, wrong, extra))

    # 6. Nothing that was there at the cut is gone or changed.
    for lb, host in hosts.items():
        now = tree(host, skip_scratch=True)
        for p, h in at_cut[lb].items():
            if lb == "CAT" and p.lower().endswith(".brodalf"):
                continue  # the catalog itself is written in place
            if now.get(p) != h and lb == "DRIVE" and p.rsplit("/", 1)[-1].lower() == "brodalf.media" and \
                    any(now.get(p + x) == h for x in [".damaged"] + [".damaged-%d" % i for i in range(2, 100)]):
                continue  # a damaged drive ID file set aside, kept, when told to set the drive up again
            if now.get(p) != h and lb == "DRIVE" and any(v == h and q not in at_cut[lb] and moved_aside_to(q)
                                                          for q, v in now.items()):
                continue  # a copy found damaged, moved aside whole under .versions, so the good one goes back to its place
            if p not in now:
                bad.append("%s/%s, there after the cut, is gone" % (lb.lower(), p))
            elif now[p] != h:
                bad.append("%s/%s, there after the cut, was changed" % (lb.lower(), p))
    return bad


def worker(case, jobs, wpc, wdr, out_q):
    results = []
    for k, variant, seed in jobs:
        try:
            st = wm.make_state(case.model, case.effects, case.doc_sets, k, variant, seed, case.exfat_top)
            shown = wm.reachable(case.model, st.names)
            materialize(case, wpc, wdr, st, shown)
            bad = check_state(case, wpc, wdr, k, variant, st, shown)
        except Fail as e:
            bad = [str(e)]
        except Exception:
            import traceback
            bad = ["harness error: " + traceback.format_exc()]
        results.append((k, variant, seed, bad))
    out_q.put(results)


def describe_point(case, k):
    if k == 0:
        return "before the first change"
    e = case.effects[k - 1]
    what = e["kind"]
    if what == "meta":
        what = "%s %s" % (e["op"], e["shown"])
    elif what in ("data", "attr"):
        what += " #%d" % e["ino"]
    elif what == "flush":
        what = "flush %s%s" % (e["dkey"].lower(), "" if e["flags"] is None else " (flags 0x%x)" % e["flags"])
    elif what == "vflush":
        what = "flush of volume %d (%s)" % (e["vol"], e["what"])
    return "after effect %d of %d (%s)" % (k, len(case.effects), what)


def main():
    for f in (sys.stdout, sys.stderr):
        try:
            f.reconfigure(errors="backslashreplace")  # a console's code page lacks a character: shown, not a crash
        except (AttributeError, ValueError):
            pass
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--cli", required=True)
    ap.add_argument("--dll")
    ap.add_argument("--launcher")
    ap.add_argument("--pc-root", required=True)
    ap.add_argument("--drive-root", required=True)
    ap.add_argument("--fs", required=True, choices=["ntfs", "refs", "fat32", "exfat"])
    ap.add_argument("--points", type=int, default=pc.env_count("BRODALF_POWER_CUT_POINTS", 30))
    ap.add_argument("--seeds", type=int, default=pc.env_count("BRODALF_POWER_CUT_SEEDS", 1))
    ap.add_argument("--barriers", type=int, default=0)
    ap.add_argument("--jobs", type=int, default=max(1, min(4, os.cpu_count() or 1)))
    ap.add_argument("--scenario", action="append")
    ap.add_argument("--shard", help="K/N: the Kth of N parts of the scenarios, for N machines side by side")
    ap.add_argument("--variant", action="append", choices=list(wm.VARIANTS))
    ap.add_argument("--exfat-top", default="none", choices=["whole", "device", "none", "probe"])
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--plan", action="store_true")
    ap.add_argument("--run-prefix")
    ap.add_argument("--host-pc-root")
    ap.add_argument("--host-drive-root")
    ap.add_argument("--spoof", choices=["NTFS", "FAT32", "EXFAT"])
    a = ap.parse_args()
    known = [s.name for s in SCENARIOS]
    unknown = [n for n in a.scenario or [] if n not in known]
    if unknown:
        ap.error("no scenario named %s; the scenarios are %s" % (", ".join(unknown), ", ".join(known)))
    if a.points < 0 or a.seeds < 0 or a.barriers < 0:
        ap.error("--points, --seeds and --barriers are 0 or more")
    env = Env(a)
    for p in (env.cli, env.dll, env.launcher):
        if not os.path.exists(p):
            ap.error("no such file: " + p)
    real_fs = win_fs_name(env.hdr)
    if real_fs is not None and wm.fs_kind(real_fs) != a.fs:
        ap.error("--drive-root is on %s, not %s" % (real_fs, a.fs))
    try:
        fresh_work(env.work)
        fresh_work(env.dwork)
    except Fail as e:
        sys.exit("power_cut_win.py: %s" % e)
    # Its own copy of the programs: a build while this runs changes nothing.
    own = os.path.join(env.work, "bin")
    os.makedirs(own)
    for attr in ("cli", "dll", "launcher"):
        src = getattr(env, attr)
        shutil.copy2(src, os.path.join(own, os.path.basename(src)))
        setattr(env, attr, os.path.join(own, os.path.basename(src)))
    exfat_top = a.exfat_top
    if a.fs == "exfat" and exfat_top == "probe":
        exfat_top = probe_exfat_top(env) or "none"
        print("exFAT: a flush of the top folder is taken to do: %s" % exfat_top)
    elif exfat_top == "probe":
        exfat_top = "none"
    variants = a.variant or list(wm.VARIANTS)
    names = a.scenario or [s.name for s in SCENARIOS]
    if a.shard:
        names = [cls.name for cls, _ in pc.shard([(s, a.fs) for s in SCENARIOS if s.name in names], a.shard)]
    total_bad = 0
    planned = 0
    t0 = time.time()
    summary = []
    for cls in SCENARIOS:
        if cls.name not in names:
            continue
        scen = cls()
        if scen.ntfs_only and a.fs != "ntfs":
            continue
        if scen.ntfs_only and env.spoof:
            line = "%-17s %-5s skipped: a drive only made to look NTFS (--spoof) cannot compress" % (cls.name, a.fs)
            print(line, flush=True)
            summary.append(line)
            continue
        case = Case(scen, env, a.fs, exfat_top)
        t1 = time.time()
        try:
            case.prepare()
        except Fail as e:
            print("FAIL %s-%s: %s" % (cls.name, a.fs, e), flush=True)
            total_bad += 1
            continue
        for p in case.problems:
            print("FAIL %s-%s, in the run itself: %s" % (cls.name, a.fs, p))
            total_bad += 1
        rnd = random.Random("%s-%s" % (cls.name, a.fs))
        pts = case.points(a.points, a.barriers, rnd)
        jobs = []
        for k in pts:
            for v in variants:
                seeds = range(a.seeds) if v in RANDOM_VARIANTS else [None]
                for s in seeds:
                    seed = 0 if s is None else int(sha(("%s %s %d %d %s" % (cls.name, a.fs, k, s, v)).encode())[:8], 16)
                    jobs.append((k, v, seed))
        # The same state reached twice is checked once.
        unique = {}
        for k, v, seed in jobs:
            st = wm.make_state(case.model, case.effects, case.doc_sets, k, v, seed, exfat_top)
            fp = wm.fingerprint(case.model, wm.reachable(case.model, st.names), st) + (" loose" if torn_ok(case, v) else "")
            unique.setdefault(fp, (k, v, seed))
        todo = sorted(unique.values())
        if a.plan:
            line = "%-17s %-5s %5d changes, %4d barriers, %4d cut points, %5d states, %5d different to check" % (
                cls.name, a.fs, len(case.effects), len(case.barriers()), len(pts), len(jobs), len(todo))
            print(line, flush=True)
            summary.append(line)
            planned += len(todo)
            continue
        print("%s-%s: %d states to check, %d at a time" % (cls.name, a.fs, len(todo), min(a.jobs, len(todo))),
              flush=True)
        n = max(1, min(a.jobs, len(todo)))
        chunks = [todo[i::n] for i in range(n)]
        q = multiprocessing.Queue()
        procs = []
        for i, ch in enumerate(chunks):
            wpc = os.path.join(case.dir, "w%d" % i)
            wdr = os.path.join(case.ddir, "w%d" % i)
            os.makedirs(wpc, exist_ok=True)
            os.makedirs(wdr, exist_ok=True)
            pr = multiprocessing.Process(target=worker, args=(case, ch, wpc, wdr, q))
            pr.start()
            procs.append(pr)
        results = []
        for _ in procs:
            results.extend(q.get())
        for pr in procs:
            pr.join()
        bad_here = 0
        shown_kinds = {}
        for k, variant, seed, bad in sorted(results, key=lambda r: (r[0], r[1])):
            if not bad:
                continue
            bad_here += 1
            key = (variant, tuple(b[:60] for b in bad))
            shown_kinds[key] = shown_kinds.get(key, 0) + 1
            if shown_kinds[key] <= 2:
                print("FAIL %s-%s, cut %s, %s%s:" % (cls.name, a.fs, describe_point(case, k), variant,
                                                     " (seed %d)" % seed if variant in RANDOM_VARIANTS else ""))
                for b in bad[:6]:
                    print("    " + b)
        total_bad += bad_here
        line = "%-17s %-5s %5d changes, %4d cut points, %5d states, %5d different checked, %d failed, %.0f s" % (
            cls.name, a.fs, len(case.effects), len(pts), len(jobs), len(todo), bad_here, time.time() - t1)
        print(line, flush=True)
        summary.append(line)
        if not a.keep:
            rmtree(case.dir)
            rmtree(case.ddir)
    head = "Power cuts and crashes on %s%s:" % (a.fs, " (a flush of the top folder taken as %s)" % exfat_top
                                                 if a.fs == "exfat" else "")
    print("\n".join(["", head] + summary))
    if a.plan:
        print("%d different states to check in all (recorded in %.0f s)" % (planned, time.time() - t0))
        if not a.keep:
            rmtree(env.work)
            rmtree(env.dwork)
        return 1 if total_bad else 0
    print("%s in %.0f s" % ("all passed" if total_bad == 0 else "%d FAILED" % total_bad, time.time() - t0))
    if not a.keep and total_bad == 0:
        rmtree(env.work)
        rmtree(env.dwork)
    return 1 if total_bad else 0


if __name__ == "__main__":
    if os.name != "nt":
        multiprocessing.set_start_method("fork")
    sys.exit(main())
