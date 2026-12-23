import glob, json, os, shutil, sys, time, traceback
from lab import *
BASE = "C:\\lab"; os.makedirs(BASE, exist_ok=True)

def files(top, keep=()):
    return sorted(os.path.join(r, f) for r, _, ff in os.walk(top) for f in ff if f not in keep and "System Volume" not in r)
def held(d): return glob.glob(d.root + "BRODALF\\*-*-*")[0]
def hit(d, how):
    top = held(d)
    for k, f in enumerate(files(top, ("BRODALF.media",) if how in ("same", "encid") else ())):
        if how == "some" and "docs" in f and k % 4 == 0: continue
        n = os.path.getsize(f)
        if how == "same":
            if "docs" in f: open(f, "wb").write(os.urandom(n))
        else:
            open(f + ".locked", "wb").write(os.urandom(n + 64)); os.remove(f)
    if how == "empty":
        for f in files(top): os.remove(f)
def story(name, *drives, n=40):
    b = os.path.join(BASE, name); os.makedirs(b + "\\docs\\sub")
    for i in range(n):
        open(f"{b}\\docs\\{'sub' if i % 2 else '.'}\\f{i}.txt", "w").write(f"document {i}\n" * (i + 1))
    db = b + "\\c.brodalf"
    cli("new", db, b + "\\docs", quiet=True); cli("scan", db, quiet=True)
    for d in drives: cli("drive", db, d.root, d.label, quiet=True)
    cli("backup", db, "--plugged", quiet=True)
    return b, db
def part(f):
    print("\n=====", f.__name__, "====="); sys.stdout.flush()
    try: f()
    except Exception: traceback.print_exc()
    sys.stdout.flush()

def cli_part():
    red, blue = Drive("Red", "ntfs"), Drive("Blue", "exfat")
    for how in ("same", "enc", "some"):
        b, db = story("cli-" + how, red, blue)
        hit(blue, how)
        cli("need", db); cli("need", db); cli("backup", db, "--plugged"); cli("drives", db)
        if how == "same": cli("check", db, blue.root)
        elif how == "enc": cli("drive", db, blue.root, "--wiped", "Blue", "--yes")
        else: cli("drive", db, blue.root, "--same", "Blue", "--yes"); cli("check", db, blue.root)
        cli("backup", db, blue.root); cli("need", db); cli("check", db, blue.root)
        for d in (red, blue): shutil.rmtree(d.root + "BRODALF", ignore_errors=True)
    red.delete(); blue.delete()

def letters_part():
    red = Drive("Red", "ntfs"); b, db = story("letters", red, n=4)
    L = red.root[0]; red.unplug()
    cam = Drive("Cam", "exfat"); print(ps(f"Get-Partition -DriveLetter {cam.root[0]} | Set-Partition -NewDriveLetter {L}")); cam.letters = [L]; time.sleep(2)
    os.makedirs(cam.root + "DCIM"); [open(cam.root + f"DCIM\\p{i}.jpg", "w").write(f"pic {i}") for i in range(3)]
    cli("add", db, cam.root + "DCIM"); cli("scan", db); cli("status", db)
    cli("drive", db, cam.root, "Cam", "--new", "--yes")
    cam.unplug(); new = Drive("New", "ntfs"); print(ps(f"Get-Partition -DriveLetter {new.root[0]} | Set-Partition -NewDriveLetter {L}")); new.letters = [L]; time.sleep(2)
    cli("drive", db, new.root, "New", "--new"); cli("backup", db, new.root); cli("drives", db)
    new.unplug(); red.plug(); print("red at", os.path.exists(red.root)); cli("drives", db); cli("backup", db, red.root)
    for order in (0, 1):
        h = f"{b}\\home{order}"; os.makedirs(h + "\\Dropbox"); os.makedirs(h + "\\Docs"); open(h + "\\Docs\\a.txt", "w").write("a")
        s = [("add", db, h), ("place", db, h + "\\Dropbox", f"Dropbox {order}")]
        for x in s[::-1] if order else s: cli(*x)
    cli("scan", db); cli("star", db, b + "\\home1\\Docs"); cli("backup", db, b + "\\home1\\Dropbox"); cli("scan", db); cli("tree", db)
    red.delete(); cam.delete(); new.delete()

def msgs(app, name, k=[0]):
    k[0] += 1; app.shot(f"{k[0]:02d}-{name}")
    r = app.dialogs()
    for w in r: print(name, app.texts(w))
    return r
def win_part():
    red, blue = Drive("Red", "ntfs"), Drive("Blue", "exfat"); b, db = story("win", red, blue)
    blue.unplug(); hit(red, "same"); red.unplug()
    app = App(db, wait=5); msgs(app, "nothing-in")
    red.plug(); time.sleep(8); ds = msgs(app, "red-plugged-same-size")
    for w in ds:
        try: w.post_message(0x10)
        except Exception as e: print(e)
    time.sleep(2); msgs(app, "red-after-message"); print(app.texts())
    app.keys("{ESC}")
    try: app.button("Check every copy"); time.sleep(4); msgs(app, "check-pressed")
    except Exception as e: print("no check button", e)
    for w in app.dialogs(): print(app.texts(w)); 
    app.keys("{ENTER}"); time.sleep(6); msgs(app, "check-done")
    app.keys("{ESC}"); time.sleep(1); print(app.texts())
    app.close(); print(cli("need", db))
    # Blue: every file encrypted, its ID file too
    blue.plug(); hit(blue, "enc"); blue.unplug()
    app = App(db, wait=5)
    blue.plug(); time.sleep(9); ds = msgs(app, "blue-plugged-all-encrypted")
    for w in ds:
        try: w.post_message(0x10)
        except Exception as e: print(e)
    time.sleep(2); msgs(app, "blue-after-message"); print(app.texts())
    try: app.button("Set it up again"); time.sleep(3); ds = msgs(app, "set-up-again")
    except Exception as e: print("no set up button", e)
    app.keys("{ENTER}"); time.sleep(2); msgs(app, "set-up-wiped-asked")
    app.keys("%s"); time.sleep(2); msgs(app, "set-up-2")
    for w in app.dialogs():
        try: app.button("Set it up again", w)
        except Exception as e: print(e)
    time.sleep(10); msgs(app, "blue-set-up-done"); app.close(); cli("need", db); cli("drives", db)
    red.delete(); blue.delete()
for f in (cli_part, letters_part, win_part): part(f)
