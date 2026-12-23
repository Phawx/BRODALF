#!/usr/bin/env python3
"""The command line's side of family E of the 0.23.0 full pass: encryption
and the recovery key. Runs cut short are killed at a rename by
tests/kill_at_rename.c (LD_PRELOAD).

Run as  cli_critique_023e.py <brodalf-cli> <empty work folder> <kill_at_rename.so>  (Linux only).
"""
import glob
import json
import os
import re
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
SHIM = os.path.abspath(sys.argv[3])
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}
KEY_RE = re.compile(r"([2-9A-Z]{5}(?:-[2-9A-Z]{5}){5})")


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want] if isinstance(want, str) else (want or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def killed(what, at, *args, env=None, when="before", skip=0):
    """Run killed at the rename whose new name ends with at."""
    e = dict(env or {})
    e.update(LD_PRELOAD=SHIM, KILL_AT_RENAME=at, KILL_AT_RENAME_WHEN=when, KILL_AT_RENAME_SKIP=str(skip))
    rc, o, er = run(*args, env=e)
    if rc != -9:
        bad("%s: not killed (exit %d)\n%s%s" % (what, rc, o, er))
    return o, er


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def read(path):
    with open(path) as f:
        return f.read()


def keys_in(path):
    return KEY_RE.findall(read(path)) if os.path.exists(path) else []


def opens_with(cat, key):
    """Does the database open with this recovery key? (The file is encrypted.)"""
    rc, o, e = run("status", cat, "--recovery-key", env={"BRODALF_RECOVERY_KEY": key})
    return rc == 0


def files(tag, n=3):
    d = os.path.join(WORK, "src-" + tag)
    for i in range(n):
        write(os.path.join(d, "docs", "f%d.txt" % i), ("%s %d " % (tag, i)) * 300)
    return d


def new_db(tag, drives=(), encrypt_file=False):
    src = files(tag)
    cat = os.path.join(WORK, tag + ".brodalf")
    expect(0, tag + ": new", "new", cat, src)
    expect(0, tag + ": scan", "scan", cat)
    expect(0, tag + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    if encrypt_file:
        expect(0, tag + ": encrypt-database on", "encrypt-database", cat, "on", env=P)
    ds = []
    for name in drives:
        d = os.path.join(WORK, tag + "-" + name)
        os.makedirs(d)
        expect(0, tag + ": drive " + name, "drive", cat, d, name, env=P)
        expect(None, tag + ": back up " + name, "backup", cat, name, env=P)
        ds.append(d)
    return src, cat, ds


sheets = os.path.join(WORK, "sheets")
os.makedirs(sheets)

# ---- U05: sheet does not write over a file there --------------------------------
_, c05, _ = new_db("u05")
s1 = os.path.join(sheets, "u05-s1.html")
o, _ = expect(0, "U05: key with a sheet", "recovery-key", c05, "--sheet", s1, env=P)
k05 = keys_in(s1)
if len(k05) != 1:
    bad("U05: the sheet holds %d keys" % len(k05))
before = read(s1)
expect(1, "U05: sheet over it", "sheet", c05, s1, env=P, err="is already there")
if read(s1) != before:
    bad("U05: sheet wrote over the sheet holding the key")
expect(0, "U05: sheet to a new name", "sheet", c05, os.path.join(sheets, "u05-s2.html"), env=P)

# ---- U152, U200: recovery-key cut off at every point it writes the database ----
# Killed after each flush of the database file: the database opens with a key
# that was shown (or is on a sheet, a temporary one too), or the next run says
# that the key made was never shown, and makes one that works.
def db_files(cat):
    return {p: open(p, "rb").read() for p in glob.glob(glob.escape(cat) + "*")}


def put_back(cat, was):
    for p in glob.glob(glob.escape(cat) + "*"):
        os.remove(p)
    for p, b in was.items():
        with open(p, "wb") as f:
            f.write(b)


def cut_at_each_flush(tag, cat, encrypted, first, sheet):
    was = db_files(cat)
    cuts = 0
    for ends in (".brodalf-wal", ".brodalf"):
        for skip in range(60):
            put_back(cat, was)
            for p in glob.glob(sheet + "*"):
                os.remove(p)
            e = dict(P, LD_PRELOAD=SHIM, KILL_AT_FLUSH=os.path.basename(cat)[:-8] + ends, KILL_AT_FLUSH_SKIP=str(skip))
            args = ("--sheet", sheet) if tag == "U200" else ()
            rc, o, er = run("recovery-key", cat, "--yes", *args, env=e)
            if rc == 0:
                break
            if rc != -9:
                bad("%s: flush %d of %s: exit %d\n%s%s" % (tag, skip, ends, rc, o, er))
                break
            cuts += 1
            what = "%s: cut after flush %d of %s" % (tag, skip, ends)
            shown = KEY_RE.findall(o) + [first]
            for p in glob.glob(sheet + "*"):
                shown += keys_in(p)
            expect(0, what + ": it opens with the passphrase", "status", cat, env=P)
            works = [k for k in shown if opens_with(cat, k)] if encrypted else []
            if os.path.exists(sheet) and encrypted and not opens_with(cat, keys_in(sheet)[0]):
                bad(what + ": a sheet whose key opens nothing is at --sheet")
            told = os.path.join(sheets, "told.html")
            if encrypted and works:
                continue
            o, er = expect(0, what + ": sheet", "sheet", cat, told, env=P)
            never = "never shown" in o
            if encrypted and any(opens_with(cat, k) for k in keys_in(told)):  # the sheet shows it now
                os.remove(told)
                if not never:
                    bad(what + ": sheet does not say that this key was never shown\n" + o + er)
                continue
            never = never and "never shown" in read(told)
            os.remove(told)
            if encrypted and not never:
                bad(what + ": no key that was shown opens it, and sheet does not say so\n" + o + er)
            if never:
                o, er = expect(0, what + ": the next run", "recovery-key", cat, env=P, no_any="still works",
                               any_="never have been shown")
                k = KEY_RE.findall(o)
                if not k:
                    bad(what + ": the next run made no key\n" + o + er)
                elif encrypted and not opens_with(cat, k[0]):
                    bad(what + ": the key the next run shows does not open the database")
        else:
            bad("%s: recovery-key flushes %s more than 60 times" % (tag, ends))
    if cuts < 3:
        bad("%s: only %d cuts (the test does not test)" % (tag, cuts))
    put_back(cat, was)


_, c152, (d152,) = new_db("u152", drives=("Kite",), encrypt_file=True)
o, _ = expect(0, "U152: first key", "recovery-key", c152, env=P)
k1 = KEY_RE.findall(o)
cut_at_each_flush("U152", c152, True, k1[0], os.path.join(sheets, "u152.html"))
# Killed after the copies to the drives: the key was shown before them, and
# it opens the copy on the drive.
o, e = killed("U152: killed after the drive copy", "*/catalog-r", "recovery-key", c152, "--yes", env=P, when="after")
k3 = KEY_RE.findall(o)
if not k3:
    bad("U152: killed after the drive copy, no key was shown\n%s%s" % (o, e))
else:
    r152 = os.path.join(WORK, "u152-recovered.brodalf")
    expect(0, "U152: recover with the key shown", "recover", d152, r152, "--recovery-key",
           env={"BRODALF_RECOVERY_KEY": k3[0]})

_, c200, _ = new_db("u200", encrypt_file=True)
key1 = os.path.join(sheets, "u200-key1.html")
expect(0, "U200: first key", "recovery-key", c200, "--sheet", key1, env=P)
cut_at_each_flush("U200", c200, True, keys_in(key1)[0], os.path.join(sheets, "u200-key2.html"))

# ---- U208: a sheet write cut short before its rename -----------------------------
key7 = os.path.join(sheets, "u208-key7.html")
killed("U208: sheet killed before its rename", "u208-key7.html", "sheet", c200, key7, env=P)
if not glob.glob(key7 + "*brodalf-tmp"):
    bad("U208: the kill left no temporary sheet (the test does not test)")
expect(0, "U208: sheet again", "sheet", c200, key7, env=P)
left = glob.glob(key7 + "*brodalf-tmp")
if left:
    bad("U208: left beside the sheet: %r" % left)

# U152: on a database file that is not encrypted, sheet says the key made by
# a run cut off was never shown, never "keep that one".
_, c152b, _ = new_db("u152b")
o, _ = expect(0, "U152b: first key", "recovery-key", c152b, env=P)
cut_at_each_flush("U152b", c152b, False, KEY_RE.findall(o)[0], os.path.join(sheets, "u152b.html"))

# ---- U35: sheet with the key on it, into a backup root or onto a drive ---------
src35, c35, (d35,) = new_db("u35", drives=("Red",), encrypt_file=True)
expect(0, "U35: a key", "recovery-key", c35, "--sheet", os.path.join(sheets, "u35-first.html"), env=P)
in_root = os.path.join(src35, "docs", "x.html")
expect(1, "U35: sheet into a root", "sheet", c35, in_root, env=P, err="inside the backup root")
if os.path.exists(in_root) or glob.glob(in_root + "*"):
    bad("U35: the sheet was written into the root")
on_drive = os.path.join(d35, "x.html")
expect(1, "U35: sheet onto a drive", "sheet", c35, on_drive, env=P, err="backup drive")
if os.path.exists(on_drive):
    bad("U35: the sheet was written onto the drive")
# --yes does not answer it; --key-in-backups, which names the risk, does
# (critique 0.25.0, 2).
expect(1, "U35: into a root with --yes", "sheet", c35, in_root, "--yes", env=P, err="--key-in-backups")
expect(0, "U35: into a root with --key-in-backups", "sheet", c35, in_root, "--key-in-backups", env=P)
os.remove(in_root)

# ---- U108, U109: which drives have the new key -----------------------------------
_, c108, (kite, hare) = new_db("u108", drives=("Kite", "Hare"), encrypt_file=True)
shutil.move(hare, hare + "-away")
s108 = os.path.join(sheets, "u108.html")
expect(0, "U109: key with Hare away", "recovery-key", c108, "--sheet", s108, env=P, any_='not plugged in now: "Hare"',
       no_any='"Kite". They')
rows = {}
for row in read(s108).split("<tr><td><b>")[1:]:
    rows[row.split("</b>", 1)[0]] = row.split("</td>", 1)[0]
if "gets this key" not in rows.get("Kite", ""):
    bad("U108: the sheet does not say Kite gets the key\n%r" % rows)
if "does not have this key yet" not in rows.get("Hare", ""):
    bad("U108: the sheet does not say Hare lacks the key\n%r" % rows)
shutil.move(hare + "-away", hare)
_, e = expect(1, "U109: recover from Hare with a wrong passphrase", "recover", hare, os.path.join(WORK, "u109.brodalf"),
              env={"BRODALF_PASSPHRASE": "not the passphrase"}, err="does not open", no_err="--recovery-key")
_, e = expect(1, "U109: recover from Kite with a wrong passphrase", "recover", kite, os.path.join(WORK, "u109k.brodalf"),
              env={"BRODALF_PASSPHRASE": "not the passphrase"}, err="--recovery-key")

# ---- U100: check reads back the sealed copies of an encrypted folder ------------
src100, c100, _ = new_db("u100")
expect(0, "U100: encrypt a folder", "encrypt-folder", c100, os.path.basename(src100), "docs", env=P)
d100 = os.path.join(WORK, "u100-Plain")
os.makedirs(d100)
expect(0, "U100: drive", "drive", c100, d100, "Plain", env=P)
expect(None, "U100: back up", "backup", c100, "Plain", env=P)
sealed = sorted(glob.glob(os.path.join(d100, "**", "*.bdenc"), recursive=True))
if not sealed:
    bad("U100: no sealed copies on the drive")
else:
    with open(sealed[0], "r+b") as f:
        f.seek(60)
        f.write(b"XXXXXX")
    expect(2, "U100: verify --unread without the passphrase", "verify", c100, d100, "--unread",
           out="not checked (passphrase needed)")
    expect(2, "U100: check without the passphrase", "check", c100, d100, out="not checked (passphrase needed)")
    expect(None, "U100: status", "status", c100, no_out="every copy: nothing wrong found")
    o, _ = expect(2, "U100: check with the passphrase", "check", c100, d100, env=P, out="1 damaged",
                  no_out="not checked")

# ---- U34, U128: the database copies that an earlier passphrase still unlocks ----
src34, c34, (plain34,) = new_db("u34", drives=("Plain",))
enc34 = os.path.join(WORK, "u34-Enc")
os.makedirs(enc34)
expect(0, "U34: encrypted drive", "drive", c34, enc34, "Enc", "--encrypt", env=P)
expect(None, "U34: back up Enc", "backup", c34, "Enc", env=P)
shutil.move(enc34, enc34 + "-away")
P2 = {"BRODALF_PASSPHRASE": PASS, "BRODALF_NEW_PASSPHRASE": "a second passphrase"}
o, e = expect(0, "U34: passphrase change", "passphrase", c34, env=P2)
for want in ("Plain: ", "Enc: ", "with an earlier passphrase"):
    if want not in o + e:
        bad("U34: the earlier copies do not name %r\n%s%s" % (want, o, e))
shutil.move(enc34 + "-away", enc34)
# U128: copies from two passphrases back are not said to open with the one
# before the last change.
expect(None, "U128: back up Plain", "backup", c34, "Plain", env={"BRODALF_PASSPHRASE": "a second passphrase"})
expect(0, "U128: another change", "passphrase", c34,
       env={"BRODALF_PASSPHRASE": "a second passphrase", "BRODALF_NEW_PASSPHRASE": "a third passphrase"})
expect(0, "U128: drives", "drives", c34, env={"BRODALF_PASSPHRASE": "a third passphrase"},
       out="with an earlier passphrase", no_out="before the last change")

# ---- U133: encrypt-folder with a path that is not there asks for nothing -------
src133 = files("u133")
c133 = os.path.join(WORK, "u133.brodalf")
expect(0, "U133: new", "new", c133, src133)
expect(0, "U133: scan", "scan", c133)
expect(1, "U133: a mistyped path", "encrypt-folder", c133, os.path.basename(src133), "Nope",
       env={"BRODALF_NEW_PASSPHRASE": PASS}, err='there is no "Nope"', no_any=["passphrase", "write it down"])
expect(0, "U133: the right path", "encrypt-folder", c133, os.path.basename(src133), "docs",
       env={"BRODALF_NEW_PASSPHRASE": PASS}, out="encrypted on every drive")

# ---- U95: a few KB to encrypt take "under a second", said once -----------------
expect(0, "U95: plain again", "plain-folder", c133, os.path.basename(src133), "docs", env=P)
expect(0, "U95: encrypt a few KB", "encrypt-folder", c133, os.path.basename(src133), "docs", env=P,
       any_="under a second of extra work", no_any="up to under a second")

# ---- U124: with BRODALF_PASSPHRASE nothing waits for the passphrase -------------
src124, c124, _ = new_db("u124")
expect(0, "U124: encrypt a folder", "encrypt-folder", c124, os.path.basename(src124), "docs", env=P)
d124 = os.path.join(WORK, "u124-Drive")
os.makedirs(d124)
expect(0, "U124: drive", "drive", c124, d124, "Drive", env=P)
for args in (("preview", c124, d124, "--json"), ("need", c124, "--json")):
    o, _ = expect(None, "U124: " + args[0], *args, env=P)
    try:
        j = json.loads(o)
    except ValueError:
        bad("U124: %s: not JSON\n%s" % (args[0], o))
        continue
    found = [v for k, v in (j.items() if isinstance(j, dict) else []) if k == "files_need_passphrase"]
    if found != [0]:
        bad("U124: %s gives files_need_passphrase %r\n%s" % (args[0], found, o))
    o, _ = expect(None, "U124: %s without it" % args[0], *args)
    if '"files_need_passphrase": 0' in o.replace(" ", "").replace(":", ": "):
        bad("U124: %s without the passphrase says none need it (the test does not test)\n%s" % (args[0], o))
expect(None, "U124: back up", "backup", c124, "Drive", env=P)
expect(None, "U124: restore-plan without it", "restore-plan", c124, out="need the passphrase")
expect(None, "U124: restore-plan", "restore-plan", c124, env=P, no_out="need the passphrase")

# ---- U69: encrypt-database off names where copies are readable from now on -----
_, c69, _ = new_db("u69", drives=("Plain69",), encrypt_file=True)
box = os.path.join(WORK, "u69-box")
os.makedirs(box)
expect(0, "U69: a place", "place", c69, box, "Box folder", env=P)
expect(0, "U69: encrypt-database off", "encrypt-database", c69, "off", env=P,
       out=['"Plain69"', '"Box folder" (extra place)', "not encrypted either"])

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
