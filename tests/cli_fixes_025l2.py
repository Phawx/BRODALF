#!/usr/bin/env python3
"""Helper l2 of the fixes for the 0.25.0 critique's Low findings, the
command line's side: drives, extra places, encryption and recover. Each
block names the critique's finding it checks (25, 26, 28, 29, 30, 32, 38,
40, 41, 45, 47, 48, 54, 56, 57).

Run as  cli_fixes_025l2.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [25 26 ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c: what each
folder's disk says about itself (BRODALF_TEST_HW, or a made-up sysfs with
BRODALF_TEST_SYSFS and BRODALF_TEST_SYSDEV), and how big it is
(BRODALF_TEST_SPACE), comes from the environment; a folder not listed says
nothing about itself, so a drive folder is not taken to be on the disk of
the files, as it may be with brodalf-cli.
"""
import glob
import json
import os
import shutil
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
ONLY = sys.argv[4:]  # run only these blocks, for working on one
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(block):
    return not ONLY or block in ONLY


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW", "BRODALF_TEST_SPACE",
          "BRODALF_TEST_FREE", "BRODALF_TEST_SYSFS", "BRODALF_TEST_SYSDEV", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}
SPACE = {}  # folder -> size in bytes: a small disk of its own (BRODALF_TEST_SPACE)
SYSDEV = {}  # folder -> "major:minor" of the block device it is on, read through the made-up sysfs
HW = {}  # folder -> what its disk says about itself (BRODALF_TEST_HW)
FAKE = os.path.join(WORK, "fakesys")
KB = 1024
MB = 1024 * 1024


def run(*args, env=None, cwd=None, plain=False):
    e = dict(ENV)
    if SPACE:
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % (k, v) for k, v in SPACE.items())
    if HW:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    if SYSDEV:
        e["BRODALF_TEST_SYSFS"] = FAKE
        e["BRODALF_TEST_SYSDEV"] = ";".join("%s=%s" % kv for kv in SYSDEV.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI if plain else CLI_HW] + list(args), cwd=cwd or WORK, env=e, stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, cwd=None, plain=False, out=None, err=None, no_out=None, no_err=None, any_=None,
           no_any=None):
    rc, o, e = run(*args, env=env, cwd=cwd, plain=plain)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def json_out(*args, env=None):
    rc, o, e = run(*(list(args) + ["--json"]), env=env)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s%s" % (args, o, e))
        return None


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode())


def setup(name, files=None, drives=(), target=None):
    """A database with one root src holding files (path -> bytes), scanned,
    and drive folders set up by name. The base folder, src, the database and
    the drive folders."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "src")
    os.makedirs(src, exist_ok=True)
    for rel, data in (files or {"a.txt": b"a" * 100, "b.txt": b"b" * 200, "d/c.txt": b"c" * 300}).items():
        write(os.path.join(src, rel), data)
    db = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", db, src)
    if target:
        expect(0, name + ": target", "target", db, str(target))
    expect(0, name + ": scan", "scan", db)
    paths = []
    for d in drives:
        p = os.path.join(base, d)
        os.makedirs(p, exist_ok=True)
        expect(0, name + ": drive " + d, "drive", db, p, d)
        paths.append(p)
    return base, src, db, paths


def held(folder):
    """Bytes the files under folder take, as the space hook counts them."""
    total = 0
    for dirpath, dirs, files in os.walk(folder):
        for n in dirs + files:
            total += os.lstat(os.path.join(dirpath, n)).st_blocks * 512
    return total + os.lstat(folder).st_blocks * 512


def lines_with(text, word):
    return [l for l in text.splitlines() if word in l]


# ---- 45: one "read back:" line for a drive ---------------------------------------------------------
if want("45"):
    base, src, db, (bravo,) = setup("c45", drives=("Bravo",))
    expect(0, "45: backup", "backup", db, "Bravo")
    expect(0, "45: verify", "verify", db, "Bravo")
    write(os.path.join(src, "new.txt"), b"new" * 30)
    expect(0, "45: scan", "scan", db)
    expect(0, "45: backup again", "backup", db, "Bravo")
    o, e = expect(0, "45: drives", "drives", db, out=["never read back yet", "read back longest ago"])
    if len(lines_with(o, "read back:")) != 1:
        bad("45: drives prints %d \"read back:\" lines for one drive\n%s" % (len(lines_with(o, "read back:")), o))


# ---- 38: of two drives that help as much, need names the plugged-in one ----------------------------
if want("38"):
    base, src, db, (alpha, zulu) = setup("c38", drives=("Alpha", "Zulu"))
    os.rename(alpha, alpha + "-away")  # Alpha is not plugged in now; Zulu is
    o, e = expect(None, "38: need", "need", db)
    hint = "".join(lines_with(o, "brodalf-cli backup"))
    if '"Zulu"' not in hint:
        bad("38: need does not send you to the plugged-in Zulu, as useful as Alpha\n%s" % o)
    j = json_out("need", db)
    if j is not None and (j.get("plug_in") or {}).get("drive") != "Zulu":
        bad("38: need --json does not name the plugged-in Zulu: %r" % j)
    os.rename(alpha + "-away", alpha)


# ---- 47: recover lists a copy's save time from inside it, not its file's date ----------------------
if want("47"):
    base, src, db, (drv,) = setup("c47", drives=("Kilo",))
    expect(0, "47: backup", "backup", db, "Kilo")
    copies = sorted(glob.glob(os.path.join(drv, "BRODALF", "*", "catalog-r*.brodalf")))
    if not copies:
        bad("47: no database copy on the drive")
    else:
        old = time.mktime((2020, 1, 1, 12, 0, 0, 0, 0, -1))
        for c in copies:
            os.utime(c, (old, old))
        o, e = expect(0, "47: recover", "recover", drv, os.path.join(base, "new.brodalf"), no_any="2020-01-01",
                      any_=["revision", "saved %s" % time.strftime("%Y-%m-%d")])
        j = json_out("recover", drv, os.path.join(base, "new2.brodalf"))
        found = (j or {}).get("found") or []
        if not found or found[0].get("saved_ms", 0) < (time.time() - 86400 * 2) * 1000:
            bad("47: recover --json gives the file's date as saved_ms: %r" % j)
    # An encrypted copy says its time too: its header is readable without the key.
    base, src, db, _ = setup("c47e")
    expect(0, "47: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    enc = os.path.join(base, "Enc")
    os.makedirs(enc)
    expect(0, "47: encrypted drive", "drive", db, enc, "Enc", "--encrypt", env=P)
    expect(0, "47: backup to it", "backup", db, "Enc", env=P)
    o, e = expect(0, "47: recover the encrypted copy", "recover", enc, os.path.join(base, "new.brodalf"), env=P,
                  any_="saved %s" % time.strftime("%Y-%m-%d"))


# ---- 40: recover never puts the new database among a drive's copies ---------------------------------
if want("40"):
    base, src, db, (drv,) = setup("c40", drives=("Lima",))
    expect(0, "40: backup", "backup", db, "Lima")
    folder = glob.glob(os.path.join(drv, "BRODALF", "*-*-*-*-*"))
    if folder:
        into = os.path.join(folder[0], "catalog-r99999999.brodalf")
        expect(1, "40: recover among the copies", "recover", drv, into, err="among the database copies")
        if os.path.exists(into):
            bad("40: recover wrote the new database among the drive's copies")
        other = os.path.join(folder[0], "mine.brodalf")
        expect(1, "40: recover into the copies folder", "recover", drv, other, err="among the database copies")
        if os.path.exists(other):
            bad("40: recover wrote the new database into the drive's copies folder")
    else:
        bad("40: no copies folder on the drive")
    # Into a backup root: done, and said.
    inroot = os.path.join(src, "recovered.brodalf")
    expect(0, "40: recover into the backup root", "recover", drv, inroot, any_="inside the backup root")
    # On the drive itself, beside its BRODALF folder: done, with the warning new gives.
    ondrive = os.path.join(drv, "kept-here.brodalf")
    expect(0, "40: recover onto the drive", "recover", drv, ondrive, any_='backup drive "Lima"')


# ---- 54: recover to a folder, and a drive folder that is not there -----------------------------------
if want("54"):
    base, src, db, (drv,) = setup("c54", drives=("Mike",))
    expect(0, "54: backup", "backup", db, "Mike")
    reports = os.path.join(STATE, "reports")
    before = set(os.listdir(reports)) if os.path.isdir(reports) else set()
    o, e = expect(1, "54: recover to a name ending in /", "recover", drv, "nodir/", cwd=base, err="is a folder",
                  no_any=["error report", "File exists"])
    if os.path.exists(os.path.join(base, "nodir")):
        bad("54: recover made the folder nodir/")
    if len(lines_with(e, "brodalf:")) != 1:
        bad("54: recover to a folder says it more than once\n%s" % e)
    after = set(os.listdir(reports)) if os.path.isdir(reports) else set()
    if after - before:
        bad("54: recover to a folder filed an error report: %s" % (after - before))
    os.makedirs(os.path.join(base, "there"))
    expect(1, "54: recover to a folder that is there", "recover", drv, os.path.join(base, "there"), err="is a folder")
    new = os.path.join(base, "new.brodalf")
    expect(1, "54: a mistyped drive folder among several", "recover", drv, os.path.join(base, "nosuchfolder"), new,
           err="nosuchfolder is not there")
    if os.path.exists(new):
        bad("54: recover made the database although a drive folder given is not there")
    expect(1, "54: a drive folder that is not there alone", "recover", os.path.join(base, "nosuch"), new,
           err="nosuch is not there")
    expect(0, "54: recover as it should be", "recover", drv, new)


# ---- 28: two drive folders on one volume that tells nothing are one place ----------------------------
if want("28"):
    d = os.path.join(FAKE, "sys", "devices", "virtual", "block", "loop6")
    write(os.path.join(d, "dev"), "7:6\n")
    write(os.path.join(d, "size"), "%d\n" % 62500000)
    links = os.path.join(FAKE, "sys", "dev", "block")
    os.makedirs(links, exist_ok=True)
    os.symlink(os.path.relpath(d, links), os.path.join(links, "7:6"))
    base = os.path.join(WORK, "c28")
    pa, pb = os.path.join(base, "d3", "partA"), os.path.join(base, "d3", "partB")
    SYSDEV[pa] = SYSDEV[pb] = "7:6"
    base, src, db, _ = setup("c28", target=2)
    os.makedirs(pa)
    os.makedirs(pb)
    expect(0, "28: set up PA", "drive", db, pa, "PA")
    expect(0, "28: set up PB, on the same volume", "drive", db, pb, "PB", any_='is on the same disk as the drive "PA"')
    expect(None, "28: back up to both", "backup", db, "PA", "PB")
    expect(None, "28: need counts one place", "need", db, out="3 of 3 files")
    expect(0, "28: drives says so", "drives", db, out='on the same disk as the drive')
    SYSDEV.clear()

# ---- 41: search, versions and tree say a drive on the files' disk does not count ---------------------
if want("41"):
    base = os.path.join(WORK, "c41")
    src = os.path.join(base, "src")
    hotel, india = os.path.join(base, "Hotel"), os.path.join(base, "India")
    HW[src] = HW[hotel] = "ROOTDISK|ROOTSER-41|1000000000000|ROOTVOL|disk:0@R|"
    HW[india] = "OtherDisk|OTHERSER-41|1000000000000|OTHERVOL|disk:1@I|"
    base, src, db, _ = setup("c41", files={"y.txt": b"y" * 100})
    os.makedirs(hotel)
    os.makedirs(india)
    expect(0, "41: drive Hotel, on the files' disk", "drive", db, hotel, "Hotel", any_="same disk as your files")
    expect(0, "41: drive India", "drive", db, india, "India")
    expect(None, "41: backup to Hotel", "backup", db, "Hotel")
    o, e = expect(0, "41: search", "search", db, "y.txt", out="same disk as your files, does not count")
    j = json_out("search", db, "y.txt")
    rows = j if isinstance(j, list) else (j or {}).get("results") or (j or {}).get("found") or []
    if not rows or "Hotel" not in (rows[0].get("drives_not_counting") or []):
        bad("41: search --json does not flag Hotel as not counting: %r" % j)
    expect(0, "41: versions", "versions", db, "src/y.txt", out="same disk as your files: does not count")
    expect(0, "41: tree", "tree", db, out='copies on "Hotel" are on the same disk as these files')
    # A drive that counts is not marked.
    expect(None, "41: backup to India", "backup", db, "India")
    o, e = expect(0, "41: search again", "search", db, "y.txt")
    if "India (" in o:
        bad("41: search marks India, which counts\n%s" % o)
    HW.clear()

# ---- 29: encrypted-folders: no "yet" for plain copies that stay, and the drives holding them named --------
if want("29"):
    base, src, db, (d1,) = setup("c29", files={"secret/s1.txt": b"TOPSECRET-1", "secret/s2.txt": b"TOPSECRET-2",
                                               "pub/p.txt": b"public"}, drives=("D1",))
    expect(0, "29: backup in plain", "backup", db, "D1")
    expect(0, "29: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, "29: encrypt-folder", "encrypt-folder", db, "src", "secret", env=P)
    expect(0, "29: encrypted-folders", "encrypted-folders", db, env=P,
           out=["2 files have only plain copies", 'readable by anyone who has the drive: 2 on "D1"'],
           no_out="no encrypted copy yet")
    j = json_out("encrypted-folders", db, env=P)
    if j is not None and (j.get("files_only_plain") != 2 or
                          [(x.get("drive"), x.get("copies")) for x in j.get("plain_copies_on") or []] != [("D1", 2)]):
        bad("29: encrypted-folders --json: %r" % j)
    # A second drive gets an encrypted copy at its next backup: "yet" is right for it.
    d2 = os.path.join(base, "D2")
    os.makedirs(d2)
    expect(0, "29: drive D2", "drive", db, d2, "D2", env=P)
    expect(0, "29: encrypted-folders with D2", "encrypted-folders", db, env=P, out="2 with no encrypted copy yet",
           no_out="have only plain copies")
    expect(0, "29: backup to D2", "backup", db, "D2", env=P)
    expect(0, "29: encrypted-folders after", "encrypted-folders", db, env=P, out=["2 encrypted copies", '2 on "D1"'],
           no_out=["the next backup to a drive without one", "have only plain copies", '"D2"'])

# ---- 30: plain-folder on a part of an encrypted folder: a command to paste, saying it takes in all ------
if want("30"):
    base, src, db, _ = setup("c30", files={"secret/s1.txt": b"s", "public/p.txt": b"p"})
    expect(0, "30: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, "30: encrypt the root", "encrypt-folder", db, "src", env=P)
    o, e = expect(1, "30: plain-folder on a part", "plain-folder", db, "src", "public", env=P,
                  err=["cannot be made plain alone", "all of src", "brodalf-cli plain-folder %s src" % db])
    expect(1, "30: plain-folder on a path that is not there", "plain-folder", db, "src", "secret/nothere", env=P,
           err="there is no", no_err="encrypted through")
    # The same for a starred folder.
    expect(0, "30: star the root", "star", db, "src")
    expect(1, "30: unstar a part", "unstar", db, "src", "public", err=["brodalf-cli unstar %s src" % db])

# ---- 48: deleted-forget names the files only encrypted drives hold, and says nothing of them otherwise ---
if want("48"):
    files = {"keep/f%02d.txt" % i: b"kept file %d" % i for i in range(20)}
    files["p.txt"] = b"plain file"
    base, src, db, (plain,) = setup("c48", files=files, drives=("Plain",))
    expect(0, "48: backup to Plain", "backup", db, "Plain")
    expect(0, "48: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    fox = os.path.join(base, "Foxtrot")
    os.makedirs(fox)
    expect(0, "48: Foxtrot, encrypted, names hidden", "drive", db, fox, "Foxtrot", "--encrypt", "--hide-names", env=P)
    os.rename(plain, plain + "-away")
    write(os.path.join(src, "H2", "s1.txt"), b"only on Foxtrot")
    expect(0, "48: scan", "scan", db, env=P)
    expect(None, "48: backup to Foxtrot", "backup", db, "Foxtrot", env=P)
    os.rename(plain + "-away", plain)
    os.remove(os.path.join(src, "H2", "s1.txt"))
    os.remove(os.path.join(src, "p.txt"))
    expect(None, "48: scan the deletions", "scan", db, env=P)
    # Only s1.txt is held by Foxtrot alone (p.txt is on Plain and Foxtrot).
    o, e = expect(1, "48: forget all, asked", "deleted-forget", db, "--all", env=P,
                  any_=["(src/H2/s1.txt) has", "only encrypted copies", "can no longer find or restore it"],
                  no_any="src/p.txt")
    expect(1, "48: forget the plain one, asked", "deleted-forget", db, "src", "p.txt", env=P, no_any="encrypted")
    expect(1, "48: forget the sealed one, asked", "deleted-forget", db, "src", "H2/s1.txt", env=P,
           any_=["they are all encrypted, or on a drive that", "hides names: BRODALF can no longer"])

# ---- 56: encrypt-database on/off --json carries what the words warn of ----------------------------------
if want("56"):
    base, src, db, (d1,) = setup("c56", drives=("Plainy",))
    expect(0, "56: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    j = json_out("encrypt-database", db, "on", env=P)
    if j is not None and j.get("scripts_need_passphrase") is not True:
        bad("56: encrypt-database on --json does not say scripts now need the passphrase: %r" % j)
    j = json_out("encrypt-database", db, "on", env=P)
    if j is not None and j.get("scripts_need_passphrase") is not True:
        bad("56: encrypt-database on --json (already on) does not say scripts need the passphrase: %r" % j)
    j = json_out("encrypt-database", db, "off", env=P)
    if j is not None and [x.get("drive") for x in j.get("plain_copies_to") or []] != ["Plainy"]:
        bad("56: encrypt-database off --json does not list the plain drive: %r" % j)

# ---- 57: two copies of one database backing up to one drive at once: no bare "cannot write" lines --------
if want("57"):
    files = {"s%03d.dat" % i: os.urandom(2000) for i in range(300)}
    base, src, db, (d1,) = setup("c57", files=files, drives=("D1",))
    other = os.path.join(base, "copy.brodalf")
    shutil.copyfile(db, other)
    e = dict(ENV)
    procs = [subprocess.Popen([CLI_HW, "backup", x, "D1"], cwd=WORK, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True) for x in (db, other)]
    outs = [p.communicate(timeout=300)[0] for p in procs]
    for o in outs:
        for line in o.splitlines():
            if "cannot write the copy of" in line and line.rstrip().endswith("to the drive"):
                bad("57: a failed copy is said with no reason: %r" % line)
                break
    # The next backup takes in what the other one wrote.
    expect(0, "57: backup again", "backup", db, "D1")

# ---- 32: summaries that read better than they are ---------------------------------------------------------
if want("32"):
    # (a) The sets bar by bytes: a set short only of its big file is not nearly full.
    files = {"small/f%02d.txt" % i: os.urandom(10 * KB) for i in range(30)}
    files["big.bin"] = os.urandom(3 * MB)
    base, src, db, _ = setup("c32a", files=files, target=1)
    expect(0, "32: keep 1 MB free", "option", db, "reserve_mb", "1")
    d = os.path.join(base, "Small")
    os.makedirs(d)
    SPACE[d] = 1 << 40
    expect(0, "32: drive Small", "drive", db, d, "Small")
    SPACE[d] = held(d) + 2 * MB  # room past what is kept free for the small files, not the big one
    expect(None, "32: backup to Small", "backup", db, "Small")
    o, e = expect(None, "32: sets", "sets", db)
    line = "".join(lines_with(o, "backup 1:"))
    import re
    m = re.search(r"(\d+)%", line)
    if "30 of 31 files" not in line or not m or int(m.group(1)) >= 50:
        bad("32: the sets bar of a set short only of its big file: %r" % line)
    SPACE.clear()
    # (b) A sparse file: the preview says how much is data.
    base, src, db, (d2,) = setup("c32b", files={"a.txt": b"a"}, drives=("Roomy",))
    with open(os.path.join(src, "sparse.img"), "wb") as f:
        f.seek(64 * MB)
        f.write(b"end of a sparse file")
    expect(0, "32: scan the sparse file", "scan", db)
    o, e = expect(0, "32: preview", "preview", db, "Roomy")
    if "empty space in files with holes" not in o and os.stat(os.path.join(src, "sparse.img")).st_blocks * 512 < MB:
        bad("32: preview does not say the sparse file is mostly empty space\n%s" % o)
    # (c) The verify hint names a drive whose copies count.
    base = os.path.join(WORK, "c32c")
    src = os.path.join(base, "src")
    aaa, good = os.path.join(base, "Aaa"), os.path.join(base, "Good")
    HW[src] = HW[aaa] = "ROOTDISK|ROOTSER-32|1000000000000|ROOTVOL|disk:0@R|"
    HW[good] = "OtherDisk|OTHERSER-32|1000000000000|OTHERVOL|disk:1@G|"
    base, src, db, _ = setup("c32c", target=1)
    os.makedirs(aaa)
    os.makedirs(good)
    expect(0, "32: drive Aaa, on the files' disk", "drive", db, aaa, "Aaa")
    expect(0, "32: drive Good", "drive", db, good, "Good")
    expect(None, "32: backup to both", "backup", db, "Aaa", "Good")
    o, e = expect(None, "32: sets with copies not read back", "sets", db, any_="--unread")
    hint = "".join(lines_with(o + e, "--unread"))
    if '"Aaa"' in hint or '"Good"' not in hint:
        bad("32: the verify hint names a drive whose copies do not count: %r" % hint)
    HW.clear()
    # (d) status after a backup that only took in copies already there.
    base, src, db, (d4,) = setup("c32d", drives=("Delta",))
    shutil.copyfile(db, db + ".before")
    expect(0, "32: backup", "backup", db, "Delta")
    shutil.copyfile(db + ".before", db)  # the database as before that backup: its copies not recorded
    expect(None, "32: backup again takes them in", "backup", db, "Delta", any_="3 already there")
    expect(0, "32: status", "status", db, "Delta", out="0 copied, 3 already there")

# ---- 26: preview and the backup agree on how many files fit on a nearly full drive (allocation units) -----
if want("26"):
    files = {"s/f%03d.txt" % i: os.urandom(100) for i in range(300)}
    base, src, db, _ = setup("c26", files=files, target=1)
    expect(0, "26: keep 1 MB free", "option", db, "reserve_mb", "1")
    d = os.path.join(base, "Nearly")
    os.makedirs(d)
    SPACE[d] = 1 << 40
    expect(0, "26: drive", "drive", db, d, "Nearly")
    keep = ((json_out("preview", db, "Nearly") or {}).get("reserve_bytes") or MB)
    SPACE[d] = held(d) + keep + 400 * KB  # room for some 100 of the 300 small files, at 4 KB each
    j = json_out("preview", db, "Nearly")
    wont = (j or {}).get("files_wont_fit")
    o, e = expect(None, "26: backup", "backup", db, "Nearly")
    import re
    m = re.search(r"(\d+) files? \([^)]*\) did not fit", o + e)
    did_not = int(m.group(1)) if m else 0
    if wont is None or wont != did_not:
        bad("26: preview said %r files will not fit, the backup %d did not\n%s%s" % (wont, did_not, o, e))
    SPACE.clear()

# ---- 25: an extra place's limit counts BRODALF's own program, and keeps room for the next database copy ----
# brodalf-cli itself (not -hw) copies the program to a drive or place: it is
# one of BRODALF's own programs.
if want("25"):
    files = {"s/f%02d.bin" % i: os.urandom(20 * KB) for i in range(40)}
    base, src, db, _ = setup("c25", files=files)
    expect(0, "25: star", "star", db, "src", "s", plain=True)
    cloud = os.path.join(base, "cloud")
    os.makedirs(cloud)

    def programs(folder):
        return glob.glob(os.path.join(folder, "BRODALF", "brodalf-cli-*"))

    expect(0, "25: place with a 300 KB limit", "place", db, cloud, "Fake Dropbox folder", "--limit", "300KB", plain=True,
           out="only while it fits under the limit")
    if programs(cloud):
        bad("25: the program was copied to a place whose limit it breaks: %s" % programs(cloud))
    expect(0, "25: places", "places", db, plain=True, no_out="(over it)")
    o, e = expect(None, "25: backup to the place", "backup", db, "Fake Dropbox folder", plain=True,
                  no_any="the database was not copied")
    if " copied (" not in o or "backup: 0 copied" in o:
        bad("25: the backup to the place copied no starred file\n%s%s" % (o, e))
    if programs(cloud):
        bad("25: a backup put the program past the place's limit")
    expect(0, "25: places after", "places", db, plain=True, no_out="(over it)")
    # A limit that BRODALF's own files already fill: said at once.
    tiny = os.path.join(base, "tiny")
    os.makedirs(tiny)
    expect(0, "25: place with a 2 KB limit", "place", db, tiny, "Tiny cloud folder", "--limit", "2KB", plain=True,
           any_=["already take the 2 KB limit", "place-limit"])
    # Raised far enough, the next backup puts the program there too.
    expect(0, "25: raise the limit", "place-limit", db, "Fake Dropbox folder", "100MB", plain=True)
    expect(None, "25: backup after raising it", "backup", db, "Fake Dropbox folder", plain=True)
    if not programs(cloud):
        bad("25: the program is not copied once the limit leaves room for it")
    # With no limit, as before.
    free_ = os.path.join(base, "free")
    os.makedirs(free_)
    expect(0, "25: place with no limit", "place", db, free_, "Unlimited cloud folder", plain=True)
    if not programs(free_):
        bad("25: the program is not copied to a place with no limit")


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
