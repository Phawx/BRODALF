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
    print("######## S1 finding 1, every drive seen once more before the loss"); home, db, d = fresh("one", ["Ann", "Bob", "Cid"])
    for l in ("Ann", "Bob"): d[l].plug(); cli("need", db); d[l].unplug()
    d["Cid"].plug(); cli("backup", db, "--plugged", "--scan"); summary(db); d["Cid"].unplug()
    nd = lost(db, d["Ann"]); d["Ann"].unplug()
    d["Bob"].plug(); diskpart([f'select vdisk file="{d["Bob"].vhd}"', "clean", "create partition primary", 'format fs=ntfs quick label="Dan"', f"assign letter={d['Bob'].letters[0]}"]); time.sleep(3)
    cli("need", nd); cli("drive", nd, d["Bob"].root, "Dan", "--new"); cli("backup", nd, "--plugged", "--scan"); d["Bob"].unplug()
    d["Cid"].plug(); cli("need", nd); cli("take-in", nd, d["Cid"].root); cli("backup", nd, "--plugged", "--scan"); cli("target", nd, "4"); d["Cid"].unplug()
    for l in ("Ann", "Bob", "Cid"): d[l].plug(); cli("backup", nd, "--plugged", "--scan"); d[l].unplug()
    summary(nd); cli("at-risk", nd); cli("drives", nd); d["Cid"].plug(); a = App(nd, 6); a.shot("s1_main"); a.close(); d["Cid"].unplug()
step(s1)
