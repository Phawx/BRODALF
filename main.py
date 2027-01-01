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
    print("######## S1 finding 1"); home, db, d = fresh("one", ["Ann", "Bob", "Cid"]); nd = lost(db, d["Ann"]); d["Ann"].unplug()
    d["Bob"].plug(); fmt(d["Bob"]); cli("need", nd); cli("drive", nd, d["Bob"].root, "Dan", "--new"); cli("backup", nd, "--plugged", "--scan"); d["Bob"].unplug()
    d["Cid"].plug(); cli("need", nd); cli("take-in", nd, d["Cid"].root); cli("backup", nd, "--plugged", "--scan"); summary(nd); cli("target", nd, "4"); cli("at-risk", nd); d["Bob"].plug(); cli("need", nd); summary(nd); cli("drives", nd); d["Bob"].unplug(); d["Cid"].unplug()
def s2():
    print("######## S2 set up again as Bob, Ann from before that"); home, db, d = fresh("two", ["Ann", "Bob", "Cid"])
    d["Bob"].plug(); fmt(d["Bob"]); cli("need", db); d["Ann"].plug(); cli("backup", db, d["Ann"].root, "--scan"); summary(db); d["Ann"].unplug()
    cli("drive", db, d["Bob"].root, "--wiped", "Bob", "--yes"); (home / "only.txt").write_text("c only"); cli("backup", db, "--plugged", "--scan"); d["Bob"].unplug(); (home / "only.txt").unlink()
    d["Cid"].plug(); cli("backup", db, "--plugged", "--scan"); summary(db); cli("deleted", db); d["Cid"].unplug()
    nd = lost(db, d["Ann"]); d["Ann"].unplug(); d["Cid"].plug(); cli("need", nd); cli("take-in", nd, d["Cid"].root); cli("need", nd); summary(nd); cli("deleted", nd); cli("restore", nd, W / "two" / "out", "--deleted")
    a = App(nd, 6); a.shot("s2_main"); print(a.texts()); [print(a.texts(w)) for w in a.dialogs()]
    try: a.menu("Tools->" + [m.strip() for m in a.menus().split("\n") if "elet" in m][0].split("\t")[0]); time.sleep(2); a.shot("s2_deleted"); [print(a.texts(w)) for w in a.dialogs()]
    except Exception as e: print("menu", e, a.menus())
    a.close(); d["Bob"].plug(); cli("need", nd); summary(nd); cli("deleted", nd); d["Bob"].unplug(); d["Cid"].unplug()
def s3():
    print("######## S3 formatted, set up again as Bob, no backup to it yet; Cid backed up"); home, db, d = fresh("three", ["Ann", "Bob", "Cid"])
    d["Ann"].plug(); (home / "f9.txt").write_text("c nine"); cli("backup", db, "--plugged", "--scan"); d["Ann"].unplug(); d["Bob"].plug(); fmt(d["Bob"]); cli("drive", db, d["Bob"].root, "--wiped", "Bob", "--yes"); d["Bob"].unplug()
    d["Cid"].plug(); cli("backup", db, "--plugged", "--scan"); cli("target", db, "3"); cli("need", db); cli("at-risk", db); d["Cid"].unplug()
    nd = lost(db, d["Ann"]); d["Ann"].unplug(); d["Cid"].plug(); cli("take-in", nd, d["Cid"].root); cli("target", nd, "3"); cli("need", nd); cli("at-risk", nd); summary(nd); d["Cid"].unplug(); d["Bob"].plug(); cli("need", nd); summary(nd)
for f in (s1, s2, s3): step(f)
