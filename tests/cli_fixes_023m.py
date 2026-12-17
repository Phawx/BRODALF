#!/usr/bin/env python3
"""The command line's side of family M of the 0.23.0 full pass (round 2):
the engine and the saved data.

Run as  cli_fixes_023m.py <brodalf-cli> <empty work folder> [--fixture=<cli_fixture>] [Uxx ...]
(POSIX only). With U numbers, only those blocks run; without the fixture
tool, the blocks that need it are left out.
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
FIXTURE = ([os.path.abspath(a.split("=", 1)[1]) for a in sys.argv[3:] if a.startswith("--fixture=")] or [None])[0]
ONLY = set(a.upper() for a in sys.argv[3:] if not a.startswith("--"))
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u in ONLY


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
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text, mtime=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    if mtime is not None:
        os.utime(path, (mtime, mtime))


def read(path):
    with open(path) as f:
        return f.read()


def lose(cat):
    """The database is lost: the file and anything beside it."""
    d = os.path.dirname(cat)
    for n in os.listdir(d):
        if n.startswith(os.path.basename(cat)):
            p = os.path.join(d, n)
            if os.path.isdir(p):
                shutil.rmtree(p)
            else:
                os.remove(p)


def setup(name, files, drives=("Red",), encrypt=False, scan=True):
    """A database with one root R holding files (path -> text), scanned, and drives."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "R")
    os.makedirs(src, exist_ok=True)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", cat, src)
    if scan:
        expect(0, name + ": scan", "scan", cat)
    if encrypt:
        expect(0, name + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    paths = []
    for d in drives:
        p = os.path.join(base, d)
        os.makedirs(p)
        expect(0, name + ": drive " + d, "drive", cat, p, d, env=P if encrypt else None)
        paths.append(p)
    return base, src, cat, paths



# ---- U51: names typed in either Unicode form, beyond the Latin letters ------
if want("U51"):
    import unicodedata
    base, src, cat, (red,) = setup("u51", {"a.txt": "a"})
    blue = os.path.join(base, "blue")
    os.makedirs(blue)
    nfc, nfd = unicodedata.normalize("NFC", "한글 Việt"), unicodedata.normalize("NFD", "한글 Việt")
    expect(0, "U51: set up a Hangul name", "drive", cat, blue, nfc)
    expect(1, "U51: the same name decomposed is taken", "drive", cat, os.path.join(base, "x"), nfd,
           any_="already called")
    write(os.path.join(src, unicodedata.normalize("NFD", "Ελλάδα.txt")), "greek")
    write(os.path.join(src, unicodedata.normalize("NFD", "한국.txt")), "korean")
    expect(0, "U51: a Greek rule", "skip", cat, "--add", unicodedata.normalize("NFC", "Ελλάδα*"))
    expect(0, "U51: a Hangul rule with ?", "skip", cat, "--add", "??.txt")
    o, e = expect(0, "U51: scan", "scan", cat)
    if "2 skipped" not in o + e:
        bad("U51: both files left out by their rules\n" + o + e)


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
