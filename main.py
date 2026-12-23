import json, os, shutil, sqlite3, subprocess, time, traceback
from pathlib import Path
from lab import *
bad = []
def check(what, ok, more=""):
    print(("ok   " if ok else "FAIL ") + what, more if not ok else "")
    if not ok: bad.append(what)
SRC = Path("C:/lab-src"); (SRC / "sub").mkdir(parents=True, exist_ok=True)
for i in range(8): (SRC / ("sub" if i % 2 else "") / f"f{i}.txt").write_text(f"file {i}\n" * 50)
def new(name):
    db = f"C:/lab-{name}.brodalf"
    cli("new", db, SRC); cli("scan", db)
    return db
def drives(db):
    rc, o = cli("drives", db, "--json", quiet=True)
    d = {x["label"]: x for x in json.loads(o[o.index("["):])}
    for k, v in d.items(): print("  ", k, {n: v.get(n) for n in ("connected", "uncounted", "uncounted_why", "same_disk_as", "maybe_same_disk_as", "maybe_wiped", "copies")})
    return d
def short(db):
    rc, o = cli("need", db, "--json", quiet=True)
    j = json.loads(o[o.index("{"):]); return j.get("files_short", j.get("files_at_risk"))
def part(name, f):
    print(f"\n======== {name}")
    try: f()
    except Exception: traceback.print_exc(); bad.append(name + ": exception")

def two_partitions():
    d = Drive("Duo", mb=2400, parts=2); db = new("duo")
    cli("drive", db, d.roots[0], "Duo A"); rc, o = cli("drive", db, d.roots[1], "Duo B")
    check("two partitions: said", 'same disk as the drive "Duo A"' in o, o)
    cli("backup", db, "Duo A", "Duo B")
    ds = drives(db)
    check("two partitions: one place", short(db) == 8 and ds["Duo B"].get("same_disk_as") == "Duo A", str(short(db)))
    d.unplug(); check("two partitions, unplugged: one place", short(db) == 8)
    d.plug(); check("two partitions, back: one place", short(db) == 8)
    global APP_DB; APP_DB = db
    app = App(db, wait=6); app.shot("duo"); print(app.texts()); app.close()
    d.delete()

def two_disks():
    a, b = Drive("Red"), Drive("Blue", fs="exfat"); db = new("two")
    cli("drive", db, a.root, "Red"); cli("drive", db, b.root, "Blue"); cli("backup", db, "Red", "Blue")
    ds = drives(db); check("two disks: two places", short(db) == 0 and not ds["Blue"].get("same_disk_as"))
    a.unplug(); check("one away: two places", short(db) == 0); a.plug()
    # Wiped: formatted, then set up again.
    ps(f"Format-Volume -DriveLetter {b.letters[0]} -FileSystem NTFS -Force -Confirm:$false")
    rc, o = cli("need", db); check("formatted: looks wiped", 'looks wiped' in o and short(db) == 8, o)
    cli("drive", db, b.root, "--wiped", "Blue", "--yes"); cli("backup", db, "Blue"); check("set up again: two places", short(db) == 0)
    ds = drives(db); check("set up again: counts", not ds["Blue"].get("uncounted"))
    # A copy of the whole disk, byte for byte.
    a.unplug(); clone = VH / "clone.vhdx"; shutil.copy(a.vhd, clone)
    c = object.__new__(Drive); c.label, c.vhd, c.letters = "Clone", clone, list(a.letters)
    diskpart([f'select vdisk file="{clone}"', "attach vdisk"]); time.sleep(4)
    print(ps("Get-Disk | ft Number,FriendlyName,SerialNumber,OperationalStatus,Signature,Guid,PartitionStyle -auto; Get-Volume | ft"))
    ds = drives(db); check("clone alone: stands for the drive, counts once", short(db) == 0 and ds["Red"]["connected"] and not ds["Red"].get("uncounted"), str(ds["Red"]))
    try:
        diskpart([f'select vdisk file="{a.vhd}"', "attach vdisk"]); time.sleep(4)
        print(ps("Get-Disk | ft Number,FriendlyName,SerialNumber,OperationalStatus,Signature,Guid,PartitionStyle -auto; Get-Volume | ft"))
        rc, o = cli("status", db); drives(db)
        n = ps("(Get-Disk | ? OperationalStatus -eq 'Offline').Number").strip()
        if n:
            print("offline by collision:", n); print(diskpart([f"select disk {n}", "online disk", "attributes disk clear readonly"])); time.sleep(4)
            print(ps("Get-Disk | ft Number,SerialNumber,OperationalStatus,Signature,Guid -auto; Get-Volume | ft"))
            rc, o = cli("status", db); ds = drives(db)
            print("both online:", "two places at once" in o)
    finally:
        diskpart([f'select vdisk file="{a.vhd}"', "detach vdisk"]); diskpart([f'select vdisk file="{clone}"', "detach vdisk"])
    a.plug(); cli("status", db); drives(db)
    a.delete(); b.delete()

def own_disk():
    db = new("own"); Path("C:/lab-own").mkdir(exist_ok=True)
    subprocess.run(["subst", "Q:", "C:\\lab-own"])
    rc, o = cli("drive", db, "Q:\\", "Subst"); check("subst folder on the files' disk", "same disk as your files" in o, o)
    cli("backup", db, "Subst"); ds = drives(db); check("... does not count", ds["Subst"].get("uncounted") and short(db) == 8)
    m = Path("C:/lab-mnt"); m.mkdir(exist_ok=True); d = Drive("Mounted")
    ps(f"Add-PartitionAccessPath -DriveLetter {d.letters[0]} -AccessPath C:\\lab-mnt")
    rc, o = cli("drive", db, m, "Mounted"); check("disk mounted in a folder: another disk", "same disk" not in o, o)
    cli("backup", db, "Mounted"); check("... counts", short(db) == 8 and not drives(db)["Mounted"].get("uncounted"))
    os.environ.pop("BRODALF_TEST_IMAGE_AS_DISK"); e = None
    db2 = new("img"); rc, o = cli("drive", db2, d.root, "Image", env=e); check("a virtual disk file on the files' disk", "same disk as your files" in o, o); os.environ["BRODALF_TEST_IMAGE_AS_DISK"] = "1"
    subprocess.run(["subst", "Q:", "/d"]); d.delete()

def drive_test():
    d = Drive("Stick", fs="fat32", mb=900); db = new("test")
    cli("option", db, "reserve_mb", "100"); cli("drive", db, d.root, "Stick")
    cli("drive-test", db, "Stick", "write", "--yes"); d.unplug(); d.plug()
    rc, o = cli("drive-test", db, "Stick", "read"); check("drive test passes", rc == 0 and "passed" in o, o)
    cli("drive-test", db, "Stick", "write", "--yes")
    f = next(Path(d.root, "BRODALF").glob("*-drive-test/test-00001.bin"))
    with open(f, "r+b") as h: h.seek(4096); h.write(b"x" * 512)
    rc, o = cli("drive-test", db, "Stick", "read"); check("drive test fails", "failed" in o, o)
    check("failed: does not count", drives(db)["Stick"].get("uncounted_why") is not None)
    cli("drive-test", db, "Stick", "write", "--yes"); rc, o = cli("drive-test", db, "Stick", "read"); check("passes again", "passed" in o, o)
    check("counts again", not drives(db)["Stick"].get("uncounted"))
    d.delete()

def program():
    # tests/test_disks.c on Windows, where the runner has a compiler for it.
    p = next(iter(HERE.rglob("test_disks.exe")), None)
    if not p: print("no test_disks.exe"); return
    r = subprocess.run([str(p)], capture_output=True, text=True, errors="replace"); print(r.stdout[-3000:], r.stderr[-3000:])
    check("test_disks", r.returncode == 0)

for n, f in (("own disk", own_disk), ("test program", program)): part(n, f)
print("\nFAILED:" if bad else "\nALL OK", *bad, sep="\n  ")
