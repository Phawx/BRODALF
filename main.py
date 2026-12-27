import hashlib, os, random, shutil, sys, time, traceback
from pathlib import Path
from lab import *
W = Path("C:/Users/Public/work"); W.mkdir(parents=True, exist_ok=True)
os.environ["BRODALF_PASSPHRASE"] = os.environ["BRODALF_NEW_PASSPHRASE"] = "correct horse 9"

def tree(top):
    return {str(p.relative_to(top)): hashlib.sha256(p.read_bytes()).hexdigest() for p in Path(top).rglob("*") if p.is_file()}

def drain(a, name, want=(), turns=6, wait=3):
    """Shoots and prints what is up; presses the first of want that a dialog has, else closes it."""
    empty = 0
    for i in range(turns):
        time.sleep(wait)
        ds = a.dialogs(); a.shot("%s-%d" % (name, i))
        if not ds:
            empty += 1
            if empty > 1: break
            continue
        d = ds[0]; print("--- %s %d:" % (name, i)); print(a.texts(d)[:3000])
        edits = [c for c in d.descendants() if c.class_name() == "Edit" and c.is_visible()]
        if edits and "assphrase" in " ".join(c.window_text() for c in d.descendants()) and "PASS" in want:
            edits[0].set_focus(); time.sleep(.2); a.keys("correct{SPACE}horse{SPACE}9{ENTER}"); continue
        for w in want:
            try:
                if w != "PASS" and a.button(w, d): print("   pressed", w); break
            except Exception: pass
        else:
            d.set_focus(); a.keys("{ESC}"); print("   closed")

def main_texts(a, name):
    print("=== main window:", name)
    for l in a.texts().split("\n"):
        if any(x in l for x in ("Static", "Button", "Edit")) and "''" not in l: print(l[:400])

def story(name, fs, red=(), secret=True, spoil=None, up=True):
    print("\n##########", name)
    top = W / name; docs, pics = top / "Documents", top / "Pictures"; r = random.Random(name)
    for i in range(120):
        for d in (docs, pics):
            p = d / ("f%d" % (i % 10)) / ("n%d.dat" % i); p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(r.randbytes(400 + 97 * i))
    db = top / "family.brodalf"
    R, B = Drive("Red", fs=fs, mb=900), Drive("Blue", fs="ntfs", mb=900)
    a = None
    try:
        cli("new", db, docs, pics, quiet=True)
        cli("drive", db, R.root, "Red", "--new", *red); cli("drive", db, B.root, "Blue", "--new")
        cli("scan", db, quiet=True); cli("backup", db, "Red", "Blue"); B.unplug()
        for i in range(24): (docs / ("f%d" % (i % 10)) / ("n%d.dat" % i)).write_bytes(r.randbytes(400 + 97 * i if i < 6 else 9000 + i))
        for i in range(48):
            p = docs / "new" / ("m%d.dat" % i); p.parent.mkdir(exist_ok=True); p.write_bytes(r.randbytes(3000 + i))
        ps("Format-Volume -DriveLetter %s -FileSystem %s -NewFileSystemLabel Red -Force -Confirm:$false" % (R.root[0], fs.upper()))
        cli("drive", db, R.root, "--wiped", "Red", "--yes"); cli("backup", db, "Red", "--scan", "--accept-changes", quiet=True); cli("check", db, "Red")
        want = {"Documents\\" + k: v for k, v in tree(docs).items()}; want.update({"Pictures\\" + k: v for k, v in tree(pics).items()})
        box = next(p for p in Path(R.root, "BRODALF").iterdir() if p.is_dir())
        if spoil: spoil(box, r)
        on_red = tree(box)
        R.unplug(); shutil.rmtree(docs); shutil.rmtree(pics)
        for f in top.glob("family.brodalf*"): f.unlink()
        B.plug()
        if not secret:
            for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE"): os.environ.pop(k, None)
        cli("recover", B.root, db, quiet=True); cli("restore", db, docs, "--root", "Documents"); cli("restore", db, pics, "--root", "Pictures"); cli("scan", db)
        a = App(db, wait=8); drain(a, name + "-open", turns=3)
        print("*** Red is plugged in"); R.plug(); time.sleep(6)
        drain(a, name + "-plugged", want=("Bring in", "PASS") if up else (), turns=6)
        main_texts(a, name + " after plugging in")
        if up:
            for i in range(3):
                try: a.button("Bring them up to date"); break
                except Exception as e: print(e); time.sleep(3)
            drain(a, name + "-up", want=("Bring them", "Yes", "OK", "PASS"), turns=5)
            main_texts(a, name + " at the end")
        for t in ("1 warning", "2 warnings", "3 warnings", "4 warnings"):
            try: a.button(t); break
            except Exception: pass
        time.sleep(2); a.shot(name + "-warnings"); 
        for d in a.dialogs(): print(a.texts(d)[:3000])
        have = {"Documents\\" + k: v for k, v in tree(docs).items()}; have.update({"Pictures\\" + k: v for k, v in tree(pics).items()})
        print("RESULT %s: as the lost PC had them: %d of %d" % (name, sum(have.get(k) == v for k, v in want.items()), len(want)))
        a.close(); a = None
        os.environ["BRODALF_PASSPHRASE"] = "correct horse 9"
        cli("need", db); cli("check", db, "Red"); cli("backup", db, "Red", "--scan", "--accept-changes"); cli("check", db, "Red")
        now = tree(box); print("RESULT %s: files on Red changed since: %s" % (name, [k for k, v in on_red.items() if "\\" in k and now.get(k) != v][:5]))
    except Exception: traceback.print_exc(file=sys.stdout)
    finally:
        os.environ["BRODALF_PASSPHRASE"] = os.environ["BRODALF_NEW_PASSPHRASE"] = "correct horse 9"
        try:
            if a: a.shot(name + "-failed"); a.p.kill()
        except Exception: pass
        R.delete(); B.delete()
    sys.stdout.flush()

def ransom(box, r):
    for p in box.rglob("*.dat"): p.write_bytes(r.randbytes(p.stat().st_size + 40))
def no_db(box, r):
    p = max(box.glob("catalog-r*.brodalf"), key=lambda p: p.name); b = bytearray(p.read_bytes()); m = len(b) // 2; b[m:m + 500] = b"\xa5" * 500; p.write_bytes(b)

story("L", "exfat")
story("L-fat", "fat32", ("--encrypt", "--hide-names"))
story("ransom", "exfat", spoil=ransom, up=False)
story("nodb", "ntfs", spoil=no_db, up=False)
story("locked", "exfat", ("--encrypt",), secret=False, up=False)
