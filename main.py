from lab import *
import shutil, traceback, json
def step(f):
    try: f()
    except Exception: print("!! STEP", f.__name__, traceback.format_exc(), flush=True)
W = Path("C:/w"); 
def fresh(name, drives):
    home = W / name / "Home"; home.mkdir(parents=True); db = W / name / "x.brodalf"
    for i in range(4): (home / f"f{i}.txt").write_text(f"c {i} {name}")
    cli("new", db, home); ds = {}
    for l in drives:
        d = Drive(name + l); ds[l] = d; cli("drive", db, d.root, l); cli("backup", db, "--plugged", "--scan"); d.unplug()
    return home, db, ds
def fmt(d): print(ps(f"Format-Volume -DriveLetter {d.letters[0]} -FileSystem NTFS -NewFileSystemLabel 'again' -Force -Confirm:$false"))
def lost(db, d):
    db.rename(db.with_name("lost.old")); nd = db.with_name("new.brodalf"); d.plug(); cli("recover", d.root, nd); cli("scan", nd); return nd
def summary(db):
    c, o = cli("drives", db, "--json", quiet=True); j = json.loads(o[o.index("["):]); print("DRIVES", {x["label"]: (x["uncounted_why"] or "counts", x["same_disk_as"], x["disk"]["serial"], x["disk"]["volume_serial"], x["disk"]["disk_id"]) for x in j})
def s1():
    print("######## one PC, Bob formatted and seen so, Cid backed up with nothing new"); home, db, d = fresh("one", ["Ann", "Bob", "Cid"])
    for l in ("Ann", "Bob", "Cid"): d[l].plug(); cli("need", db); cli("backup", db, "--plugged", "--scan"); d[l].unplug()
    cli("target", db, "3"); summary(db); d["Ann"].plug(); cli("need", db); cli("backup", db, "--plugged", "--scan"); d["Ann"].unplug()
    d["Bob"].plug(); fmt(d["Bob"]); cli("need", db); d["Bob"].unplug(); d["Cid"].plug(); cli("backup", db, "--plugged", "--scan"); cli("need", db); summary(db); d["Cid"].unplug()
    nd = lost(db, d["Ann"]); d["Ann"].unplug(); d["Cid"].plug(); cli("need", nd); cli("take-in", nd, d["Cid"].root); cli("backup", nd, "--plugged", "--scan"); cli("need", nd); cli("at-risk", nd); summary(nd)
    a = App(nd, 6); a.shot("main"); a.close(); d["Cid"].unplug()
step(s1)
