#!/usr/bin/env python3
"""Fix check of 0.24.0, group abi (findings left partly fixed by 0.24.0),
the command line's side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_024abi.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [--fail=<fail_io>] [Uxx ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c: what each
folder's disk says about itself comes from BRODALF_TEST_HW.
"""
import json
import shlex
import os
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
        ONLY.append(a.upper())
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
SPACE = {}  # folder -> size in bytes: a small disk of its own (BRODALF_TEST_SPACE), for brodalf-cli-hw
MB = 1024 * 1024


def run(*args, env=None, hw=None, stdin=None):
    if hw is None:
        hw = bool(HW or SPACE)  # a block that says what its disks are runs the hooked build throughout
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % (k, "|".join(str(x) for x in v)) for k, v in HW.items())
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % (k, v) for k, v in SPACE.items())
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



# ---- U224, U65: a drive or place that is another drive's BRODALF folder itself ----------------
if want("U224") or want("U65"):
    db, base = fresh("u224")
    k = folder(base, "kestrel")
    expect(0, "U224: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U224: back up", "backup", db, k)
    top = os.path.join(k, "BRODALF")
    before = sorted(os.listdir(top))
    os.symlink(top, os.path.join(base, "link"))
    os.symlink(k, os.path.join(base, "klink"))
    ways = [top, top + "/", top + "/.", os.path.join(base, "link"), os.path.join(base, "link") + "/",
            os.path.join(base, "klink", "BRODALF"), os.path.relpath(top, WORK)]
    if os.path.exists(os.path.join(k, "brodalf")):  # a disk that does not tell cases apart
        ways.append(os.path.join(k, "brodalf"))
    for i, p in enumerate(ways):
        expect(1, "U224: a drive at %s refused" % p, "drive", db, p, "Inner %d" % i,
               any_="BRODALF's own folder on a backup drive, so it cannot be a drive")
        expect(1, "U65: a place at %s refused" % p, "place", db, p, "Folder number %d on the Oak drive" % i,
               any_="BRODALF's own folder on a backup drive, so it cannot be a place")
    expect(1, "U224: inside it still refused", "drive", db, folder(top, "x"), "Inner x", any_="is inside")
    os.rmdir(os.path.join(top, "x"))
    if sorted(os.listdir(top)) != before:
        bad("U224: something was written in Kestrel's BRODALF folder: %s" % sorted(os.listdir(top)))
    expect(0, "U224: no Inner drive, no place", "drives", db, no_out=["Inner", "Oak drive"])
    # A folder named BRODALF that is not a drive's own folder is still a good drive.
    plain = folder(folder(base, "usb"), "Brodalf")
    expect(0, "U224: a folder of one's own named Brodalf", "drive", db, plain, "Own")

# ---- U158: need for a drive plugged in with a damaged or missing ID file -------------------------
if want("U158"):
    db, base = fresh("u158")
    k = folder(base, "kestrel")
    disks(os.path.join(base, "src"), k)
    expect(0, "U158: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U158: back up", "backup", db, k)
    write(os.path.join(base, "src", "new.txt"), "a new file " * 50)
    expect(0, "U158: scan", "scan", db)
    idf = id_file(base, k)
    good = open(idf, "rb").read()
    for case in ("garbage", "empty", "deleted", "folder"):
        os.remove(idf)
        if case == "garbage":
            write(idf, "not a drive ID file")
        elif case == "empty":
            write(idf, "")
        elif case == "folder":
            os.makedirs(idf)
        expect(None, "U158 (%s): need" % case, "need", db,
               out=["it is plugged in, but cannot be used", "--same Kestrel"], no_out="once it is plugged in")
        j = json_out("need", db)
        if j and "--same" not in (j.get("plug_in_problem") or ""):
            bad("U158 (%s): need --json does not say what is wrong: %s" % (case, j))
        if os.path.isdir(idf):
            os.rmdir(idf)
        elif os.path.exists(idf):
            os.remove(idf)
        with open(idf, "wb") as f:
            f.write(good)
    # Unplugged, need still says to plug it in.
    shutil.move(k, k + "-away")
    expect(None, "U158: unplugged", "need", db, out="once it is plugged in", no_out="cannot be used")
    shutil.move(k + "-away", k)
    HW.clear()

# ---- U161: this database's folder on a drive renamed, under any name -----------------------------
if want("U161"):
    db, base = fresh("u161")
    k = folder(base, "kestrel")
    disks(os.path.join(base, "src"), k)
    expect(0, "U161: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U161: back up", "backup", db, k)
    top = os.path.join(k, "BRODALF")
    uid = [n for n in os.listdir(top) if os.path.isdir(os.path.join(top, n))][0]
    def held():
        return [(d["label"], d["copies"], d["lost"]) for d in json_out("drives", db) or []]

    copies = held()
    for new in ("old-" + uid, uid.upper() + " (1)", "Kestrel backup, kept"):
        os.rename(os.path.join(top, uid), os.path.join(top, new))
        # Where it is now, and where it belongs: the same is said of one that was moved.
        said = ["BRODALF/" + new, "it back to", "BRODALF/" + uid]
        for cmd in (("backup", db, k), ("backup", db, "Kestrel"), ("check", db, k), ("drive", db, k, "Kestrel"),
                    ("drive", db, k, "Other one"), ("drive", db, k, "Other one", "--new"),
                    ("drive", db, k, "--wiped", "Kestrel", "--yes")):
            expect(1, "U161 (%s): %s" % (new, " ".join(cmd[:1] + cmd[3:])), *cmd, any_=said,
                   no_any=["--wiped NAME", "another database", "marked missing"])
        if os.path.exists(os.path.join(top, uid)):
            bad("U161 (%s): a new BRODALF/%s was made beside the renamed one" % (new, uid))
            shutil.rmtree(os.path.join(top, uid))
        os.rename(os.path.join(top, new), os.path.join(top, uid))
        expect(0, "U161 (%s): renamed back, Kestrel backs up" % new, "backup", db, k, no_any="marked missing")
    if held() != copies:
        bad("U161: Kestrel's copies changed: %s -> %s" % (copies, held()))
    expect(0, "U161: no Other one", "drives", db, no_out="Other one")
    HW.clear()

# ---- U178: a drive plugged in twice: the folder named "seen first" is the one it was on before ----
if want("U178"):
    def twice(name, order, moved=False, hw=True):
        db, base = fresh(name)
        k = folder(base, "orig")
        if hw:
            disks(os.path.join(base, "src"), k)
        expect(0, name + ": set up Kestrel", "drive", db, k, "Kestrel")
        expect(0, name + ": back up", "backup", db, k)
        c = os.path.join(base, "clone")
        shutil.copytree(k, c, symlinks=True)
        if moved:  # the original disk now at another folder, the clone where it was
            k2 = os.path.join(base, "orig-now")
            os.rename(k, k2)
            os.rename(c, k)
            if hw:
                HW[k2] = HW[k]
            c, k = k, k2
        if hw:
            HW[c] = ("Test disk", "SN9%d" % len(HW), 500000000000, "VS-99%02d" % len(HW), "blk:9:%d" % len(HW))
        folders = (c, k) if order == "clone first" else (k, c)
        o, e = expect(None, "%s (%s): back up to both" % (name, order), "backup", db, *folders, hw=hw)
        if "%s, where it was seen first, and %s." % (k, c) not in o + e:
            bad("%s (%s): the original %s is not named as seen first\n%s%s" % (name, order, k, o, e))
        expect(None, "%s: the note stays right" % name, "status", db, hw=hw)
        HW.clear()

    twice("u178a", "clone first")
    twice("u178b", "original first")
    twice("u178c", "clone first", moved=True)
    twice("u178d", "clone first", hw=False)

# ---- U176: an extra place where no starred file fits ---------------------------------------------
if want("U176"):
    db, base = fresh("u176", files=4)
    expect(0, "U176: star the files", "star", db, os.path.join(base, "src"))
    pl = folder(base, "place")
    SPACE[pl] = 1 << 40
    expect(0, "U176: place", "place", db, pl, "Small stick for starred files")
    top = os.path.join(pl, "BRODALF")

    def db_copies():
        return sorted(n for r, ds, fs in os.walk(top) for n in fs if n.startswith("catalog-r"))

    before = db_copies()
    used = sum(os.path.getsize(os.path.join(r, n)) for r, ds, fs in os.walk(pl) for n in fs)
    SPACE[pl] = used + 2000  # 2000 bytes free: less than any starred file and its database copy
    o, e = expect(None, "U176: backup with no room", "backup", db, "Small stick for starred files",
                  any_=["no starred file fits", "the database was not copied to the place"],
                  no_any=["on each drive", "for its database copies"])
    print(o + e)
    if db_copies() != before:
        bad("U176: a database copy was written to the place: %s -> %s" % (before, db_copies()))
    expect(None, "U176: places says why", "places", db, out="no room")
    SPACE.clear()

# ---- U48: printed hints run as printed --------------------------------------------------------
if want("U48"):
    # passphrase --recovery-key on an encrypted database file does not tell
    # the user to run passphrase --recovery-key.
    db, base = fresh("u48", files=1)
    PW = "password 48 long"
    expect(0, "U48: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PW})
    o, e = expect(0, "U48: recovery key", "recovery-key", db, "--yes", env={"BRODALF_PASSPHRASE": PW})
    key = [l.split(":", 1)[1].strip() for l in (o + e).splitlines() if l.startswith("recovery key:")]
    if not key:
        bad("U48: no recovery key printed\n" + o + e)
    else:
        expect(0, "U48: encrypt the database file", "encrypt-database", db, "on", env={"BRODALF_PASSPHRASE": PW})
        expect(0, "U48: new passphrase with the recovery key", "passphrase", db, "--recovery-key",
               env={"BRODALF_RECOVERY_KEY": key[0], "BRODALF_NEW_PASSPHRASE": PW + " new"},
               any_="passphrase set", no_any="brodalf-cli passphrase")
        # Another command still says how to set a new passphrase.
        expect(0, "U48: status with the recovery key", "status", db, "--recovery-key",
               env={"BRODALF_RECOVERY_KEY": key[0]}, any_="brodalf-cli passphrase")

    # On Windows a path is quoted for cmd and PowerShell: sh_word built as
    # for Windows, each word read back as a Windows program reads its
    # command line (CommandLineToArgvW's rules).
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cli", "main.c")
    cc = shutil.which("cc") or shutil.which("gcc")
    with open(src, encoding="utf-8") as f:
        text = f.read()
    i = text.find("static const char *sh_word(const char *w)")
    j = text.find("\n}\n", i)
    if i < 0 or j < 0:
        bad("U48: sh_word not found in cli/main.c")
    elif not cc:
        print("U48: no C compiler here; sh_word's Windows quoting not checked")
    else:
        d = os.path.join(WORK, "u48w")
        os.makedirs(d)
        write(os.path.join(d, "w.c"), "#include <ctype.h>\n#include <stdio.h>\n#include <string.h>\n" + text[i:j + 3] +
              "int main(int argc, char **argv) { for (int i = 1; i < argc; i++) printf(\"%s\\n\", sh_word(argv[i])); return 0; }\n")
        p = subprocess.run([cc, "-D_WIN32", "-o", os.path.join(d, "w"), os.path.join(d, "w.c")], capture_output=True, text=True)
        if p.returncode:
            bad("U48: sh_word does not build for Windows:\n" + p.stderr)
        else:
            def win_args(line):
                """A command line split as the Microsoft C runtime splits it."""
                out, cur, quoted, have, k = [], "", False, False, 0
                while k < len(line):
                    c = line[k]
                    if c == "\\":
                        n = 0
                        while k < len(line) and line[k] == "\\":
                            n, k = n + 1, k + 1
                        if k < len(line) and line[k] == '"':
                            cur += "\\" * (n // 2)
                            if n % 2:
                                cur, k = cur + '"', k + 1
                        else:
                            cur += "\\" * n
                        have = True
                        continue
                    if c == '"':
                        quoted, have = not quoted, True
                    elif c in " \t" and not quoted:
                        if have:
                            out.append(cur)
                        cur, have = "", False
                    else:
                        cur, have = cur + c, True
                    k += 1
                if have:
                    out.append(cur)
                return out

            words = ["E:\\", "C:\\db\\home.brodalf", "D:\\My Backups\\", "D:\\My Backups\\home.brodalf", "Blau Seagate",
                     "Clé 日本 🎒", "F:\\a b\\\\"]
            got = subprocess.run([os.path.join(d, "w")] + words, capture_output=True, text=True).stdout.splitlines()
            line = "brodalf-cli drive-test " + " ".join(got) + " write"
            back = win_args(line)[2:-1]
            for w, g, b in zip(words, got, back):
                same = b == w or (w.endswith("\\") and b == w + ".")
                if not same:
                    bad("U48: on Windows %r is printed as %s, which a Windows program reads as %r" % (w, g, b))
            if got and got[0] != "E:\\":
                bad("U48: on Windows a drive's root is printed as %s, not E:\\ as typed" % got[0])
            if len(back) != len(words):
                bad("U48: on Windows the words run into each other: %s -> %r" % (line, back))

# ---- U64: an extra place is not called a drive -------------------------------------------------
if want("U64"):
    db, base = fresh("u64", files=2)
    expect(0, "U64: star the files", "star", db, os.path.join(base, "src"))
    pl = folder(base, "place")
    expect(0, "U64: place", "place", db, pl, "Cloud folder")
    expect(0, "U64: backup to the place", "backup", db, "Cloud folder")
    expect(None, "U64: status of the place", "status", db, out="not read back from the extra place yet",
           no_out="from the drive")
    copies = sorted(os.path.join(r, n) for r, ds, fs in os.walk(pl) for n in fs if n.startswith("f"))
    if len(copies) < 2:
        bad("U64: the place holds no copies of the starred files: %r" % copies)
    else:
        with open(copies[0], "r+b") as f:
            b = f.read(1)
            f.seek(0)
            f.write(bytes([b[0] ^ 0xff]))
        os.remove(copies[1])
        expect(None, "U64: check the place", "check", db, "Cloud folder",
               any_=["damaged on the extra place", "missing on the extra place"], no_any=["damaged on drive", "missing on drive"])

# ---- U120: a typed drive name never goes into a hint unquoted -----------------------------------
if want("U120"):
    db, base = fresh("u120", files=1)
    d = folder(base, "d")
    expect(0, "U120: drive", "drive", db, d, "big")
    flag = os.path.join(base, "ran")
    for typed in ("a$b", "$(touch %s)" % flag, "x`touch %s`" % flag, 'say "hi"'):
        o, e = expect(1, "U120: %s on a drive already set up" % typed, "drive", db, d, typed, any_="already is the drive")
        for line in (o + e).splitlines():
            if "brodalf-cli drive-rename" in line:
                bad("U120: a rename hint for %r, which a name cannot hold: %s" % (typed, line))
    for typed in ("my disk", "it's mine", "Clé 日本"):
        o, e = expect(1, "U120: %s on a drive already set up" % typed, "drive", db, d, typed, any_="drive-rename")
        hint = [l.strip() for l in (o + e).splitlines() if l.strip().startswith("brodalf-cli drive-rename")]
        if not hint:
            bad("U120: no rename hint for %r:\n%s" % (typed, o + e))
            continue
        words = shlex.split(hint[0])
        if words[-2:] != ["big", typed]:
            bad("U120: the hint %s gives %r, not big and %r" % (hint[0], words[-2:], typed))
        # Run as printed (with this database's path), it renames the drive.
        rc = subprocess.run(["sh", "-c", hint[0].replace("brodalf-cli", shlex.quote(CLI), 1)], cwd=WORK, env=ENV,
                            capture_output=True, text=True)
        if rc.returncode:
            bad("U120: the hint %s did not run: %s" % (hint[0], rc.stderr))
        expect(0, "U120: rename back", "drive-rename", db, typed, "big")
    if os.path.exists(flag):
        bad("U120: a hint ran a command in a typed name")

# ---- U123: a wrong word where on or off goes is named -------------------------------------------
if want("U123"):
    db, base = fresh("u123", files=1)
    d = folder(base, "d")
    expect(0, "U123: drive", "drive", db, d, "Tiny")
    for args, word, after in ((("compress", db, "Tiny", "maybe"), "maybe", "after the drive comes on or off"),
                              (("compress", db, "Tiny", "of"), "of", "did you mean off?"),
                              (("encrypt-database", db, "maybe"), "maybe", "after the database comes on or off"),
                              (("wait", db, "src", "Onn"), "Onn", "did you mean on?")):
        expect(1, "U123: %s %s" % (args[0], word), *args, err=['"%s" is not on or off' % word, after],
               no_err="things after the database")
    expect(None, "U123: compress with nothing after the drive", "compress", db, "Tiny", out="compression is")

# ---- (new blocks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
