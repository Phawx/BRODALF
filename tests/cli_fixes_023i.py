#!/usr/bin/env python3
"""Family I of the 0.23.0 full pass (hints, words, translations and docs),
the command line's side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_023i.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [Uxx ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c: what each
folder's disk says about itself comes from BRODALF_TEST_HW.
"""
import json
import os
import shlex
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
FAIL_IO = None  # tests/fail_io.c built, given as --fail=<library>
ONLY = []  # run only these blocks (U numbers), for working on one
for a in sys.argv[4:]:
    if a.startswith("--fail="):
        FAIL_IO = os.path.abspath(a[7:])
    else:
        ONLY.append(a)
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}  # folder -> (model, serial, bytes, volume serial, disk now), for brodalf-cli-hw


def run(*args, env=None, hw=None, stdin=None):
    if hw is None:
        hw = bool(HW)  # a block that says what its disks are runs the hooked build throughout
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % (k, "|".join(str(x) for x in v)) for k, v in HW.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW if hw else CLI] + list(args), cwd=WORK, env=e,
                       stdin=subprocess.DEVNULL if stdin is None else None, input=stdin,
                       capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, hw=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env, hw=hw)
    if code is not None and rc != code and not (isinstance(code, tuple) and rc in code):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want] if isinstance(want, str) else (want or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def want(block):
    return not ONLY or block in ONLY


def fresh(name, files=3):
    """A folder of its own with a database over a few files: (db, base)."""
    base = os.path.join(WORK, name)
    os.makedirs(base)
    src = os.path.join(base, "src")
    for i in range(files):
        write(os.path.join(src, "f%d.txt" % i), ("file %d of %s " % (i, name)) * 200)
    db = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", db, src)
    expect(0, name + ": scan", "scan", db, hw=True)  # the disks of this PC are not the ones made up later
    return db, base


def folder(base, name):
    p = os.path.join(base, name)
    os.makedirs(p, exist_ok=True)
    return p


def id_file(db_base, drive):
    """The drive ID file in drive (one database per base)."""
    top = os.path.join(drive, "BRODALF")
    for d in os.listdir(top):
        p = os.path.join(top, d, "BRODALF.media")
        if os.path.exists(p) or os.path.isdir(os.path.join(top, d)):
            return p
    return None


def disks(*folders):
    """Each folder on a disk of its own, with a serial number of its own."""
    for p in folders:
        n = 200 + len(HW)
        HW[p] = ("Test disk", "SN%d" % n, 500000000000, "VS-%04d" % n, "blk:8:%d" % n)


def json_out(*args, hw=None):
    import json
    rc, o, e = run(*args, "--json", hw=hw)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s%s" % (args, o, e))
        return None



# ---- U18: drives says why two drives on one disk count as one ------------------------------------
if want("U18"):
    db, base = fresh("u18")
    d1, d2 = folder(base, "d1"), folder(base, "d2")
    disks(os.path.join(base, "src"))
    HW[d1] = ("Stick", "S1", 64000000000, "V1", "blk:7:16")
    HW[d2] = ("Stick", "S1", 64000000000, "V2", "blk:7:16")
    expect(0, "U18: A", "drive", db, d1, "A")
    expect(0, "U18: B", "drive", db, d2, "B")
    expect(None, "U18: back up", "backup", db, "A", "B")
    expect(None, "U18: need points to drives", "need", db, out="drives")
    expect(0, "U18: drives says why", "drives", db, out='[on the same disk as the drive "A"')

# ---- U136: drives, status and at-risk JSON agree on connected and drive_test ------------------------
if want("U136"):
    db, base = fresh("u136")
    d1 = folder(base, "d1")
    disks(os.path.join(base, "src"), d1)
    expect(0, "U136: drive", "drive", db, d1, "Solo")
    expect(0, "U136: back up", "backup", db, "Solo")
    dj = json_out("drives", db)
    sj = json_out("status", db)
    if dj is not None and sj is not None:
        d = [x for x in dj if x["label"] == "Solo"][0]
        s = [x for x in sj if x.get("drive") == "Solo"]
        if not d.get("connected"):
            bad("U136: drives --json says not connected: %r" % d)
        for k in ("drive_test", "same_disk_as", "uncounted_why"):
            if k not in d:
                bad("U136: drives --json lacks %s" % k)
        if s and "drive_test" in s[0] and s[0]["drive_test"] != d.get("drive_test"):
            bad("U136: drive_test differs: status %r, drives %r" % (s[0]["drive_test"], d.get("drive_test")))
        if s and s[0].get("connected") != d.get("connected"):
            bad("U136: connected differs between status and drives")
    HW.clear()


# ---- U48: printed hints run as printed ---------------------------------------------------------
def hint_words(text, start):
    """The words of the first line of text holding start, as sh reads them."""
    for line in text.splitlines():
        if start in line:
            try:
                return shlex.split(line[line.index(start):])
            except ValueError as e:
                bad("U48: the hint does not parse in sh: %r (%s)" % (line, e))
                return []
    bad("U48: no line with %r in\n%s" % (start, text))
    return []


if want("U48"):
    db, base = fresh("u48")
    odd = folder(base, "Clé 日本 🎒")
    other = folder(base, "dr")
    disks(os.path.join(base, "src"), odd, other)
    o, e = expect(0, "U48: setup in an odd folder", "drive", db, odd, "Odd", env={"BRODALF_TEST_FREE": "100000000"})
    w = hint_words(o + e, "brodalf-cli drive-test")
    if w and (w[2] != db or w[3] != odd):
        bad("U48: drive-test hint names %r" % w)
    # The read-back hint of status names a drive.
    expect(0, "U48: drive", "drive", db, other, "Other")
    expect(None, "U48: back up", "backup", db, "Other")
    o, e = expect(None, "U48: status", "status", db)
    w = hint_words(o + e, "verify ")
    if w and (w[1] != db or w[2] != "Other" or w[3] != "--unread"):
        bad("U48: read-back hint names %r" % w)
    # A place's limit: the command names the place and a size that takes them.
    src = os.path.join(base, "src")
    for i in range(3):
        write(os.path.join(src, "star", "s%d.txt" % i), "starred %d " % i * 30000)
    expect(0, "U48: scan", "scan", db)
    expect(0, "U48: star", "star", db, "src", "star")
    pl = folder(base, "pl")
    disks(pl)
    expect(0, "U48: place", "place", db, pl, "Cloud folder here")
    expect(0, "U48: limit", "place-limit", db, "Cloud folder here", "200KB")
    o, e = expect(None, "U48: back up the place", "backup", db, "Cloud folder here")
    w = hint_words(o + e, "brodalf-cli place-limit")
    if w:
        if w[2] != db or w[3] != "Cloud folder here":
            bad("U48: place-limit hint names %r" % w)
        expect(0, "U48: the limit printed", *w[1:])
        o, e = expect(None, "U48: back up again", "backup", db, "Cloud folder here")
        if "over the" in o + e:
            bad("U48: the limit printed does not take the files\n" + o + e)
    # old-versions: the skip command names a root and a file.
    write(os.path.join(src, "f0.txt"), "big " * 300000)
    expect(0, "U48: scan a big one", "scan", db)
    expect(None, "U48: back it up", "backup", db, "Other")
    write(os.path.join(src, "f0.txt"), "changed " * 300)
    expect(0, "U48: scan the change", "scan", db)
    expect(None, "U48: back up the change", "backup", db, "Other")
    o, e = expect(0, "U48: old-versions", "old-versions", db)
    w = hint_words(o + e, "skip ")
    if w and (w[1] != db or w[3] != "src" or not w[5].startswith("/")):
        bad("U48: skip hint names %r" % w)
    # encrypt-database keeps its name in its refusal.
    expect(1, "U48: encrypt-database without on/off", "encrypt-database", db, err="encrypt-database", no_err="encrypt-catalog:")
    expect(1, "U48: encrypt-database with no word", "encrypt-database", db, no_err="encrypt-catalog was given")
    HW.clear()

# ---- U52: mistakes and a read-only drive are said plainly, with no error report ---------------------
if want("U52"):
    db, base = fresh("u52")
    nowhere = os.path.join(base, "nowhere")
    for args in (("new", os.path.join(nowhere, "x.brodalf"), os.path.join(base, "src")),
                 ("export", db, os.path.join(nowhere, "e.csv")),
                 ("place", db, os.path.join(nowhere, "pl"), "Somewhere in the cloud")):
        expect(1, "U52: %s in a folder not there" % args[0], *args, any_="not", no_any=["error report", "new issue"])
    if FAIL_IO:
        ro = folder(base, "ro")
        expect(1, "U52: a read-only drive", "drive", db, ro, "RO",
               env={"LD_PRELOAD": FAIL_IO, "FAIL_OPEN": "*ro/BRODALF", "FAIL_ERRNO": "EROFS"},
               err="read-only", no_any=["error report", "new issue"])

# ---- U55, U120: drive names --------------------------------------------------------------------
if want("U55") or want("U120"):
    db, base = fresh("u55")
    d = folder(base, "d")
    expect(0, "U55: drive", "drive", db, d, "Big")
    expect(1, "U55: empty new name", "drive-rename", db, "Big", "", err="empty")
    expect(0, "U120: the same name", "drive-rename", db, "Big", "Big", out="already", no_out='renamed "Big" to "Big"')
    for name in ('Dad $HOME', 'a`id`b', 'say "x"'):
        expect(1, "U120: name %r refused" % name, "drive-rename", db, "Big", name, err="cannot hold")
    expect(0, "U120: a name with ' is fine", "drive-rename", db, "Big", "Dad's")
    o, e = expect(None, "U120: status", "status", db, "Dad's")


# ---- U53: scan --accept and --gone that do nothing say so --------------------------------------------
if want("U53"):
    db, base = fresh("u53")
    expect(0, "U53: --accept on a file that is not damaged", "scan", db, "--accept", "src/f0.txt", any_="not a damaged file")
    expect(0, "U53: --gone on a root that is there", "scan", db, "--gone", "src", any_="nothing was marked gone")

# ---- U58: scan counts: links are skipped, one folder count ---------------------------------------
if want("U58"):
    db, base = fresh("u58")
    src = os.path.join(base, "src")
    os.makedirs(os.path.join(src, "sub", "deeper"))
    os.symlink("/etc", os.path.join(src, "l1"))
    os.symlink(os.path.join(base, "nowhere"), os.path.join(src, "l2"))
    o, e = expect(None, "U58: scan", "scan", db, out="2 skipped")
    j = json_out("scan", db)
    import re
    m = re.search(r"in (\d+) folder", o)
    if j is not None and m and j["folders_seen"] != int(m.group(1)):
        bad("U58: folders: text %s, JSON %s" % (m.group(1), j["folders_seen"]))

# ---- U59: hints that lead to a refusal --------------------------------------------------------
if want("U59"):
    db, base = fresh("u59")
    src = os.path.join(base, "src")
    os.symlink("/etc/hostname", os.path.join(src, "hl"))
    o, e = expect(None, "U59: scan with a link to a file", "scan", db, no_any="add it as a backup root")
    o, e = expect(1, "U59: backup on the folder holding the root", "backup", db, base, no_any="To make it one")

# ---- U60: a link to a root is refused as a root ----------------------------------------------------
if want("U60"):
    db, base = fresh("u60")
    link = os.path.join(base, "doclink")
    os.symlink(os.path.join(base, "src"), link)
    expect(1, "U60: drive on a link to the root", "drive", db, link, "X", err="backup root", no_err="not a drive or folder")


# ---- U54: root-stop and root-resume when nothing changes; a near-miss root name -----------------------
if want("U54"):
    db, base = fresh("u54")
    expect(0, "U54: stop", "root-stop", db, "src")
    expect(0, "U54: stop again", "root-stop", db, "src", out="already", no_out="no longer scanned")
    expect(0, "U54: resume", "root-resume", db, "src", out="scan")
    expect(0, "U54: resume again", "root-resume", db, "src", out="already")
    expect(1, "U54: a near miss", "root-stop", db, "scr", err='did you mean "src"')
    expect(1, "U54: case only", "root-stop", db, "SRC", err='did you mean "src"')

# ---- U123: small wording, command line ---------------------------------------------------------
if want("U123"):
    db, base = fresh("u123")
    expect(0, "U123: stop", "root-stop", db, "src")
    expect(None, "U123: at-risk on a stopped root", "at-risk", db, "--root", "src", any_="is stopped")
    expect(0, "U123: resume", "root-resume", db, "src", out="scan")
    d = folder(base, "d")
    disks(os.path.join(base, "src"), d)
    expect(0, "U123: drive", "drive", db, d, "Tiny")
    expect(1, "U123: drive-test with a typo", "drive-test", db, "Tiny", "wrte", err=['"wrte"', "did you mean write"],
           no_err="was given 2 things")
    expect(1, "U123: largest 0", "largest", db, "0", err="from 1")
    o, e = expect(0, "U123: help search", "help", "search", out="every word")
    expect(None, "U123: back up", "backup", db, "Tiny")
    expect(0, "U123: mark broken", "drive-lost", db, "Tiny", "broken", "--yes")
    expect(0, "U123: check a broken drive", "check", db, d, out="still do not count")
    expect(0, "U123: found again", "drive-found", db, "Tiny")
    # Test data that waits goes with a wipe.
    d2 = folder(base, "d2")
    disks(d2)
    expect(0, "U123: drive 2", "drive", db, d2, "Stick")
    expect(0, "U123: drive test", "drive-test", db, "Stick", "write", "--yes", env={"BRODALF_TEST_FREE": "2000000"})
    shutil.rmtree(os.path.join(d2, "BRODALF"))
    for f in os.listdir(d2):
        p = os.path.join(d2, f)
        shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)
    expect(0, "U123: wiped", "drive", db, d2, "--wiped", "Stick", "--yes")
    o, e = expect(None, "U123: the test after the wipe", "drive-test", db, "Stick", no_any="waits")
    o, e = expect(None, "U123: read after the wipe", "drive-test", db, "Stick", "read")
    if (o + e).count("is gone") > 1:
        bad("U123: test data gone said twice\n" + o + e)
    HW.clear()

# ---- U56: a folder holding several roots names them all ----------------------------------------
if want("U56"):
    base = os.path.join(WORK, "u56")
    home = folder(base, "home")
    for n in ("Documents", "Pictures", "Music"):
        write(os.path.join(home, n, "a.txt"), "x" * 100)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U56: new", "new", db, os.path.join(home, "Documents"))
    expect(0, "U56: add Pictures", "add", db, os.path.join(home, "Pictures"))
    expect(0, "U56: add Music", "add", db, os.path.join(home, "Music"))
    expect(1, "U56: add the folder holding them", "add", db, home, err=["Documents", "Pictures", "Music", "--take-in"])

# ---- U57: JSON is one value as the help says; no prompt text in the error; no answer is said --------
if want("U57"):
    import json, pty, select
    db, base = fresh("u57")
    d = folder(base, "d")
    disks(d)
    expect(0, "U57: drive", "drive", db, d, "One")
    o, e = expect(0, "U57: help", "help", out="array")
    for args in (("roots", db), ("drives", db), ("status", db), ("need", db)):
        rc, o, e = run(*args, "--json")
        try:
            v = json.loads(o)
            if not isinstance(v, (list, dict)):
                bad("U57: %s --json is neither a list nor an object" % args[0])
        except ValueError:
            bad("U57: %s --json does not parse\n%s" % (args[0], o))

    def at_terminal(*args):
        """Run at a terminal, answer nothing (Ctrl+D): (exit code, what was printed)."""
        env = dict(ENV)
        env["BRODALF_TEST_HW"] = ";".join("%s=%s" % (k, "|".join(str(x) for x in v)) for k, v in HW.items())
        pid, fd = pty.fork()
        if pid == 0:
            os.execve(CLI_HW, [CLI_HW] + list(args), env)
        said = b""
        sent = False
        while True:
            r, _, _ = select.select([fd], [], [], 100)
            if not r: # it would wait for an answer for good
                os.kill(pid, 9)
                break
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                break
            if not chunk:
                break
            said += chunk
            if not sent and b"Type yes" in said:
                os.write(fd, b"\x04")
                sent = True
        _, status = os.waitpid(pid, 0)
        return os.waitstatus_to_exitcode(status), said.decode("utf-8", "replace")

    rc, said = at_terminal("drive-lost", db, "One", "lost")
    if rc != 1 or "nothing was changed" not in said:
        bad("U57: Ctrl+D at a yes prompt says nothing (exit %d)\n%s" % (rc, said))
    rc, said = at_terminal("drive-lost", db, "One", "lost", "--json")
    j = said[said.find("{"):] if "{" in said else ""
    try:
        v = json.loads(j)
        m = v["error"]["message"]
        if "Type yes" in m or "nothing was changed" not in m:
            bad("U57: the JSON error holds the prompt\n" + m)
    except (ValueError, KeyError, TypeError):
        bad("U57: --json at a prompt gave no error object\n" + said)
    HW.clear()

# ---- U64: an extra place is not a drive in the same-disk words, and counts starred files only ------
if want("U64"):
    db, base = fresh("u64")
    d = folder(base, "d")
    p = folder(base, "p")
    HW[d] = ("Test disk", "SN64", 500000000000, "VS-64", "blk:8:64")
    HW[p] = HW[d]
    expect(0, "U64: star one", "star", db, "src", "f1.txt")
    expect(0, "U64: drive", "drive", db, d, "One")
    expect(0, "U64: place", "place", db, p, "Cloud folder here on the PC")
    expect(None, "U64: back up", "backup", db, "One")
    expect(None, "U64: status", "status", db, no_any="count as one")
    expect(None, "U64: drives", "drives", db, no_any="count as one")
    o, e = expect(None, "U64: status of the place", "status", db, "Cloud folder here on the PC", out="not on it:     1 file ")
    expect(None, "U64: back up to the place", "backup", db, "Cloud folder here on the PC")
    o, e = expect(None, "U64: status of the place after", "status", db, "Cloud folder here on the PC",
                  out="not on it:     0 files", no_any="count as one")
    HW.clear()

# ---- U67: the progress line names the file, small ones too, cut to the terminal's width -----------
if want("U67"):
    import pty, select, fcntl, termios, struct, unicodedata
    db, base = fresh("u67", files=1)
    src = os.path.join(base, "src")
    # A line comes four times a second at most, and this backup may take less than
    # that: it is let run for moments only, a quarter of a second of the clock apart.
    for i in range(3000):
        write(os.path.join(src, "mail-%04d.eml" % i), "x" * 32768)
    write(os.path.join(src, "\u6587\u4ef6\u540d\u5b57\u5f88\u957f\u7684\u4e00\u4e2a\u6587\u4ef6-%s.txt" % ("\u6c49" * 30)), "y" * 100)
    expect(0, "U67: scan", "scan", db)
    d = folder(base, "d")
    expect(0, "U67: drive", "drive", db, d, "One")

    def pty_run(*args):
        import signal, time
        pid, fd = pty.fork()
        if pid == 0:
            os.chdir(WORK)
            os.execve(CLI, [CLI] + list(args), ENV)
        fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 0, 0))
        said = b""
        while True:
            r, _, _ = select.select([fd], [], [], 0.003)
            if not r:
                os.kill(pid, signal.SIGSTOP) # no error once it has ended: it is not waited for yet
                time.sleep(0.26)
                os.kill(pid, signal.SIGCONT)
                continue
            try:
                chunk = os.read(fd, 65536)
            except OSError:
                break
            if not chunk:
                break
            said += chunk
        os.waitpid(pid, 0)
        return said.decode("utf-8", "replace")

    said = pty_run("backup", db, "One")
    lines = [l for l in said.replace("\n", "\r").split("\r") if l.startswith("backup to")]
    if not any(".eml" in l for l in lines):
        bad("U67: no progress line names a small file\n" + "\n".join(lines[:5]))

    def cols(t):
        return sum(0 if unicodedata.combining(c) else 2 if unicodedata.east_asian_width(c) in "WF" else 1 for c in t)
    for l in lines:
        if cols(l.rstrip()) > 79:
            bad("U67: a progress line is wider than the terminal (%d columns)\n%s" % (cols(l.rstrip()), l))
            break

# ---- U68: preview of a drive that is not plugged in goes by the room last seen ----------------------
if want("U68"):
    db, base = fresh("u68")
    d = folder(base, "d")
    # A disk of its own: beside it on the PC's disk its folder would be found, and said to be moved.
    HW.update({base: ("PC", "S-PC", 10 ** 12, "V-PC", "pc"), d: ("Stick", "S-1", 10 ** 11, "V-1", "stick")})
    expect(0, "U68: drive", "drive", db, d, "Alpha 3G")
    os.rename(d, d + "-away")
    expect(0, "U68: preview, not plugged in", "preview", db, "Alpha 3G", any_=["not plugged in", "last seen"])
    expect(1, "U68: a typo is still refused", "preview", db, "Alpha 3", err="did you mean")
    HW.clear()

# ---- U80: each command's help shows every option it takes ----------------------------------------
if want("U80"):
    import re
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cli", "main.c"), encoding="utf-8").read()
    table = re.search(r"g_command_options\[\] = \{(.*?)\n\};", src, re.S).group(1)
    for cmd, opts in re.findall(r'\{"([a-z-]+)", "([^"]*)"\}', table):
        rc, o, e = run("help", cmd)
        for op in opts.split():
            if not re.search(re.escape(op) + r"(?![a-z-])", o + e):
                bad("U80: help %s does not show %s" % (cmd, op))

# ---- U125: a backup to several drives in turn names the drive that is full -------------------------
if want("U125"):
    db, base = fresh("u125", files=1)
    for i in range(5):
        with open(os.path.join(base, "src", "f%d" % i), "wb") as f:
            f.write(os.urandom(400000))
    expect(0, "U125: scan", "scan", db)
    a, b = folder(base, "a"), folder(base, "b")
    disks(a, b)
    expect(0, "U125: reserve", "option", db, "reserve_mb", "1")
    expect(0, "U125: Alpha", "drive", db, a, "Alpha")
    expect(0, "U125: Bravo", "drive", db, b, "Bravo")
    expect(None, "U125: back up to both, Bravo fills", "backup", db, "Alpha", "Bravo",
           env={"BRODALF_TEST_SPACE": "%s=2600000" % b}, any_='"Bravo" has no room', no_any="the drive has no room")
    HW.clear()

# ---- U126: encrypt-folder names the size of all set to be encrypted, and says when nothing changed ----
if want("U126"):
    db, base = fresh("u126")
    write(os.path.join(base, "src", "Clients", "a.txt"), "c" * 100000)
    expect(0, "U126: scan", "scan", db)
    env = {"BRODALF_NEW_PASSPHRASE": "a good passphrase"}
    expect(0, "U126: encrypt src", "encrypt-folder", db, "src", "f0.txt", env=env)
    expect(0, "U126: encrypt Clients", "encrypt-folder", db, "src", "Clients", env=env, out="in all", no_out="you picked")
    expect(0, "U126: again", "encrypt-folder", db, "src", "Clients", env=env, out="already", no_out="from its next copy")

# ---- U127: a place description that is too short is called that, with what it needs ----------------
if want("U127"):
    db, base = fresh("u127")
    p = folder(base, "vault")
    expect(1, "U127: two short words", "place", db, p, "Vault NAS", err=["too short", "10"])

# ---- U145: a root that waits for its disk is not logged as not found ------------------------------
if want("U145"):
    db, base = fresh("u145")
    stick = os.path.join(base, "stick")
    netz = os.path.join(stick, "Netz")
    write(os.path.join(netz, "n.txt"), "n" * 100)
    expect(0, "U145: add Netz", "add", db, netz)
    expect(0, "U145: wait", "wait", db, "Netz", "on")
    os.rename(stick, stick + "-away")
    applog = os.path.join(base, "app.log")
    expect(None, "U145: scan", "scan", db, env={"BRODALF_LOG": applog}, any_="waits for its disk")
    text = open(applog, encoding="utf-8", errors="replace").read() if os.path.exists(applog) else ""
    if "waits for its disk" not in text:
        bad("U145: the app log does not have the scan\n" + text[-2000:])
    if "could not be found" in text:
        bad("U145: a root that waits is logged as not found\n" + text[-2000:])

# ---- U98 and U81 (command line): small wording, plurals and columns ----------------------------------
if want("U98") or want("U81"):
    db, base = fresh("u98", files=1)
    d = folder(base, "d")
    disks(d)
    expect(0, "U98: drive", "drive", db, d, "Stick")
    o, e = expect(0, "U98: drive test of one file", "drive-test", db, "Stick", "write", "--yes", env={"BRODALF_TEST_FREE": "65536"},
                  no_any="in 1 files")
    m = folder(base, "m")
    disks(m)
    expect(0, "U98: drive Main", "drive", db, m, "Main")
    expect(None, "U98: back up", "backup", db, "Main")
    expect(1, "U98: verify --days past the option", "verify", db, "Main", "--days", "5000", err="3650")
    expect(0, "U81: sets of one file", "sets", db, out="of 1 file,", no_out="of 1 files")
    write(os.path.join(base, "src", "sub", "s.txt"), "s" * 50)
    wide = "\u6587\u4ef6\u5939"
    write(os.path.join(base, wide, "w.txt"), "w" * 50)
    expect(0, "U98: add a root with wide letters", "add", db, os.path.join(base, wide))
    expect(None, "U98: scan", "scan", db)
    expect(1, "U98: versions of a folder", "versions", db, "src", "sub", err="is a folder")
    o, e = expect(0, "U98: roots", "roots", db)
    import unicodedata
    def cols(t):
        return sum(2 if unicodedata.east_asian_width(c) in "WF" else 1 for c in t)
    starts = set()
    for l in o.splitlines():
        if "file" in l:
            starts.add(cols(l[:l.index(" file")]))
    if len(starts) > 1:
        bad("U98: roots columns do not line up\n" + o)
    os.remove(os.path.join(base, "src", "f0.txt"))
    expect(None, "U98: scan the delete", "scan", db)
    j = json_out("deleted", db)
    if not j or not all(x.get("connected") for x in j):
        bad("U98: deleted --json says not connected for a plugged-in drive\n%r" % (j,))
    expect(0, "U81: deleted lists one", "deleted", db, out="keep it listed", no_out="keep them")
    expect(0, "U81: deleted-ack of one", "deleted-ack", db, "src", "f0.txt", out="it stays", no_out="they stay")
    write(os.path.join(base, "src", "never.txt"), "n")
    expect(None, "U98: scan new", "scan", db)
    os.remove(os.path.join(base, "src", "never.txt"))
    expect(None, "U98: scan its delete", "scan", db)
    expect(0, "U98: forget a file never backed up", "deleted-forget", db, "src", "never.txt", "--yes", out="never backed up",
           no_out="copies stay")
    HW.clear()

# ---- (new blocks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
