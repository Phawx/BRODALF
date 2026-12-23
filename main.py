import glob, json, os, shutil, sys, time, traceback
from lab import *
BASE = "C:\\lab"; os.makedirs(BASE, exist_ok=True)

def files(top, keep=()):
    return sorted(os.path.join(r, f) for r, _, ff in os.walk(top) for f in ff if f not in keep and "System Volume" not in r)
def held(d): return max((p for p in glob.glob(d.root + "BRODALF\\*-*-*-*-*") if os.path.isdir(p)), key=os.path.getctime)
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
    new.unplug(); replug(red, L); print("red at", os.path.exists(red.root)); cli("drives", db); cli("backup", db, red.root)
    for order in (0, 1):
        h = f"{b}\\home{order}"; os.makedirs(h + "\\Dropbox"); os.makedirs(h + "\\Docs"); open(h + "\\Docs\\a.txt", "w").write("a")
        s = [("add", db, h), ("place", db, h + "\\Dropbox", f"Dropbox folder number {order}")]
        for x in s[::-1] if order else s: cli(*x)
    cli("scan", db); cli("star", db, b + "\\home1\\Docs"); cli("backup", db, b + "\\home1\\Dropbox"); cli("scan", db); cli("tree", db)
    red.delete(); cam.delete(); new.delete()

def replug(d, L):
    diskpart([f'select vdisk file="{d.vhd}"', "attach vdisk", "select partition 1", "assign letter=" + L]); d.letters = [L]; time.sleep(3)
def msgs(app, name, k=[0]):
    k[0] += 1; app.shot(f"{k[0]:02d}-{name}")
    r = app.dialogs()
    for w in r: print(name, app.texts(w))
    return r

def dismiss(app):
    for w in app.dialogs():
        try: w.post_message(0x10)
        except Exception as e: print(e)
    time.sleep(1.5)
def tab(app, name):
    from pywinauto import mouse
    for c in app.win.descendants(class_name="SysTabControl32"):
        for i in range(c.tab_count()):
            if c.get_tab_text(i).startswith(name):
                r = c.get_tab_rect(i).mid_point(); o = c.rectangle(); mouse.click(coords=(o.left + r.x, o.top + r.y)); time.sleep(1); return
    print("no tab", name)
def letter_win():
    red, cam = Drive("Red", "ntfs"), Drive("Cam", "exfat"); b, db = story("lw", red, n=6)
    os.makedirs(cam.root + "DCIM"); [open(cam.root + f"DCIM\\p{i}.jpg", "w").write(f"pic {i}") for i in range(3)]
    cli("add", db, cam.root + "DCIM"); cli("scan", db); L = cam.root[0]; cam.unplug()
    new = Drive("NEWDISK", "ntfs"); print(ps(f"Get-Partition -DriveLetter {new.root[0]} | Set-Partition -NewDriveLetter {L}")); new.letters = [L]; time.sleep(2)
    app = App(db, wait=9); msgs(app, "new-at-roots-letter"); dismiss(app)
    tab(app, "Local backups"); app.button("Set up a drive"); time.sleep(1.5); msgs(app, "set-up-menu")
    app.keys("{DOWN}{ENTER}"); time.sleep(3); msgs(app, "set-up-chosen"); app.keys("{ESC}"); dismiss(app); app.close()
    # an encrypted drive, away as a new recovery key is made
    env = {"BRODALF_PASSPHRASE": "one two three four", "BRODALF_NEW_PASSPHRASE": "one two three four"}
    enc = Drive("Safe", "exfat")
    for a in (("drive", db, enc.root, "Safe", "--encrypt"), ("recovery-key", db, "--yes"), ("backup", db, enc.root)): cli(*a, env=env)
    enc.unplug(); cli("recovery-key", db, "--yes", env=env); cli("need", db, env=env); cli("status", db, "Safe", env=env)
    app = App(db, wait=9); msgs(app, "key"); dismiss(app); tab(app, "Local backups")
    app.keys("{TAB}"); app.menu("View->Status of every drive..."); time.sleep(2); ds = msgs(app, "key-table")
    app.close()
    for d in (red, new, enc): d.delete()
part(letter_win)
