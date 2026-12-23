#!/usr/bin/env python3
"""The command line's words where they were wrong: a recovered database
with a backup root no drive has a copy of does not send the person to
restore it; a backup whose database could not be saved says why; a sheet
without a key does not point at a key "below"; help and READ ME.txt say
what a backup does and what the file is called.

Run as  r2_g1_cli.py <brodalf-cli> <empty work folder> <fail_io library>  (Linux).
"""
import glob
import os
import shutil
import subprocess
import sys

CLI, WORK, FAIL = (os.path.abspath(a) for a in sys.argv[1:4])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
for d in ("state", "tmp", "home"):
    os.makedirs(WORK + "/" + d)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF") and k != "LD_PRELOAD"}
ENV.update(BRODALF_LOG=WORK + "/state/brodalf.log", BRODALF_STATE=WORK + "/state", TMPDIR=WORK + "/tmp", HOME=WORK + "/home")
PASS = {"BRODALF_PASSPHRASE": "first pass phrase", "BRODALF_NEW_PASSPHRASE": "first pass phrase"}


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def expect(code, args, has=(), lacks=(), **env):
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=dict(ENV, **env), stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=180)
    o = p.stdout + p.stderr
    what = " ".join(args)
    if p.returncode != code:
        bad("%s: exit %d, not %d\n%s" % (what, p.returncode, code, o))
    flat = " ".join(o.split())
    for h in has:
        if h not in flat:
            bad("%s: lacks %r\n%s" % (what, h, o))
    for l in lacks:
        if l in flat:
            bad("%s: has %r\n%s" % (what, l, o))
    return o


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def setup(tag):
    b = os.path.join(WORK, tag)
    write(b + "/Home/a.txt", tag)
    os.makedirs(b + "/Amber")
    expect(0, ["new", b + "/c.brodalf", b + "/Home"])
    expect(0, ["scan", b + "/c.brodalf"])
    expect(0, ["drive", b + "/c.brodalf", b + "/Amber", "Amber"])
    return b, b + "/c.brodalf"


# A root added after the last file copy, its disk away when the database is recovered.
b, db = setup("away")
expect(0, ["backup", db, b + "/Amber"])
write(b + "/Stick/DCIM/1.jpg", "one")
expect(0, ["add", db, b + "/Stick/DCIM"])
expect(0, ["scan", db])
expect(0, ["option", db, "reserve_mb", "0"])
# The copy of the database on the drive knows the root, no drive has its files.
expect(0, ["skip", db, "--root", "DCIM", "--add", "nothing-like-this"])
shutil.copy(db, b + "/copy.brodalf")
os.rename(b + "/Stick", b + "/Stick away")
expect(0, ["recover", b + "/copy.brodalf", b + "/r1.brodalf"],
       has=["which is not there now (no drive has a copy of any of them)", "with root-move"], lacks=["or restore them from the drives"])
os.rename(b + "/Home", b + "/Home away")
expect(0, ["recover", b + "/copy.brodalf", b + "/r2.brodalf"], has=["or restore them from the drives"])

# The save's own reason, not another program each time.
b, db = setup("blame")
expect(1, ["backup", db, b + "/Amber"], has=["the database on this PC could not be saved, so no copy of it went to the drive", "the disk is full"],
       lacks=["Another program may have held"], LD_PRELOAD=FAIL, FAIL_RENAME="/blame/c.brodalf", FAIL_ERRNO="ENOSPC")

# The sheet: with a key, with one printed earlier, with none.
b, db = setup("sheet")
expect(0, ["passphrase", db], **PASS)
expect(0, ["sheet", db, b + "/none.html"], **PASS)
none = open(b + "/none.html", encoding="utf-8").read()
expect(0, ["recovery-key", db, "--sheet", b + "/key.html"], **PASS)
key = open(b + "/key.html", encoding="utf-8").read()
expect(0, ["sheet", db, b + "/later.html"], **PASS)
later = open(b + "/later.html", encoding="utf-8").read()
for name, text, want in (("none", none, "There is no recovery key that opens it instead"), ("key", key, "type the key below"),
                         ("later", later, "type the key from the sheet printed when the key was made")):
    if want not in text:
        bad("the sheet %s lacks %r" % (name, want))
    if name != "key" and "key below" in text:
        bad("the sheet %s has no key on it and says \"the key below\"" % name)

# Help and READ ME.txt.
expect(0, ["help", "backup"], has=["no file of yours on the drive is overwritten or deleted", "set aside whole under .versions"],
       lacks=["is overwritten, moved or deleted"])
expect(0, ["backup", db, b + "/Amber"], **PASS)
for f in glob.glob(b + "/Amber/BRODALF/READ ME.txt"):
    t = open(f, encoding="utf-8").read()
    if "<new database file>" not in t or "catalog file" in t:
        bad("READ ME.txt: %s" % t)
    break
else:
    bad("no READ ME.txt on the drive")

if failures:
    sys.exit("%d failed" % len(failures))
print("all checks passed")
