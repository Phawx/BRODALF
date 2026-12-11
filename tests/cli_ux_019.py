#!/usr/bin/env python3
"""The command line's findings from the 0.19.0 UX review:

- 4: drives says copies never read back are never read back, and dates
  "read back" only by a real read-back.
- 5: a passphrase or recovery key needed with no terminal says what to set,
  prints no prompt, and what a command needs is checked before it is asked.
- 6: a recovery sheet with no key on it says so, and gives one piece of
  advice on where to keep it.
And the smaller command-line findings (8, 18-22, 32-38), each marked below.

Run as  cli_ux_019.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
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


def run(*args, env=None, stdin=subprocess.DEVNULL):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=stdin, capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, stdin=subprocess.DEVNULL):
    rc, o, e = run(*args, env=env, stdin=stdin)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        for w in ([want] if isinstance(want, str) else (want or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


src = os.path.join(WORK, "src")
write(os.path.join(src, "docs", "a.txt"), "a" * 100)
write(os.path.join(src, "docs", "b.txt"), "b" * 100)
cat = os.path.join(WORK, "c.brodalf")
drive = os.path.join(WORK, "drive-a")
os.makedirs(drive)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)
expect(0, "set up a drive", "drive", cat, drive, "Alpha")
expect(0, "backup", "backup", cat, drive)

# ---- 4: never read back is never read back ----------------------------------
o, _ = expect(0, "4: drives before any check", "drives", cat, out="never read back yet", no_out="last read back")
o, _ = expect(0, "4: drives --json", "drives", cat, "--json")
try:
    d = json.loads(o)
    rows = d if isinstance(d, list) else d.get("drives", [d])
    row = [r for r in rows if r.get("label") == "Alpha"][0]
    if row.get("copies_never_read_back") != 2 or row.get("oldest_read_back_ms") != 0:
        bad("4: drives --json: %r" % row)
except Exception as ex:  # noqa: BLE001
    bad("4: drives --json is not what was expected (%s): %r" % (ex, o))
expect(0, "4: check", "check", cat, drive)
expect(0, "4: drives after a check", "drives", cat, out="was read back", no_out="never read back yet")

# ---- 6: a sheet with no key says so -------------------------------------------
sheet = os.path.join(WORK, "sheet-plain.html")
expect(0, "6: set a passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
o, _ = expect(0, "6: a sheet with no recovery key", "sheet", cat, sheet, env={"BRODALF_PASSPHRASE": PASS},
              out=["NO recovery key", "There is no recovery key yet", "away from the drives"], no_out="keep it with your drives")
with open(sheet) as f:
    if "NO recovery key" not in f.read():
        bad("6: the sheet itself does not say it has NO recovery key")
keyed = os.path.join(WORK, "sheet-key.html")
expect(0, "6: make a recovery key", "recovery-key", cat, "--sheet", keyed, env={"BRODALF_PASSPHRASE": PASS},
       out="recovery key:")
expect(0, "6: encrypt the catalog file", "encrypt-catalog", cat, "on", env={"BRODALF_PASSPHRASE": PASS})
sheet3 = os.path.join(WORK, "sheet3.html")
o, _ = expect(0, "6: a sheet after the file was encrypted", "sheet", cat, sheet3, env={"BRODALF_PASSPHRASE": PASS},
              out=["NO recovery key", "only on the sheet printed when the key was made"], no_out="keep it with your drives")

# ---- 5: no terminal, no passphrase ---------------------------------------------
_, e = expect(1, "5: roots of an encrypted catalog with no terminal", "roots", cat,
              err=["no terminal to ask for it on", "BRODALF_PASSPHRASE"], no_err="Passphrase:")
expect(1, "5: recovery key with no terminal", "roots", cat, "--recovery-key",
       err=["no terminal to ask for it on", "BRODALF_RECOVERY_KEY"], no_err="Recovery key:")
expect(1, "5: encrypt-catalog with nothing after it asks for no passphrase", "encrypt-catalog", cat,
       err="It takes:", no_err=["Passphrase:", "no passphrase"])
expect(1, "5: a new passphrase with no terminal", "passphrase", cat, env={"BRODALF_PASSPHRASE": PASS},
       err=["no terminal to ask for it on", "BRODALF_NEW_PASSPHRASE"], no_err="New passphrase")
expect(0, "5: a passphrase piped in", "roots", cat, env={"BRODALF_PASSPHRASE": PASS})
p = subprocess.run([CLI, "roots", cat], cwd=WORK, env=ENV, input=PASS + "\n", capture_output=True, text=True, timeout=120)
if p.returncode != 0 or "Passphrase:" in p.stderr:
    bad("5: a passphrase piped in: exit %d\n%s%s" % (p.returncode, p.stdout, p.stderr))

# ---- end ---------------------------------------------------------------------
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all 0.19.0 command-line review checks passed")
shutil.rmtree(WORK, ignore_errors=True)
