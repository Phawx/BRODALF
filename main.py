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
def german():
    import winreg
    red = Drive("Red", "ntfs"); b, db = story("de", red); hit(red, "same")
    src = open(HERE / "probe.txt", "w") if False else None
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, "Software\\BRODALF") as k: winreg.SetValueEx(k, "Language", 0, winreg.REG_SZ, "de")
    app = App(db, wait=9); msgs(app, "german"); dismiss(app); msgs(app, "german-after"); app.close()
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, "Software\\BRODALF") as k: winreg.SetValueEx(k, "Language", 0, winreg.REG_SZ, "es")
    app = App(db, wait=9); msgs(app, "spanish"); dismiss(app); msgs(app, "spanish-after"); app.close()
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, "Software\\BRODALF") as k: winreg.DeleteValue(k, "Language")
    red.delete()
def win_part():
    red, blue = Drive("Red", "ntfs"), Drive("Blue", "exfat"); b, db = story("win", red, blue)
    # most encrypted, some left, the ID file gone
    hit(blue, "some"); blue.unplug()
    app = App(db, wait=5); blue.plug(); time.sleep(9); msgs(app, "some-plugged"); dismiss(app); msgs(app, "some-after")
    for t in ("Local backups", "Next backup"):
        try: tab(app, t); msgs(app, "some-" + t.split()[0])
        except Exception as e: print("tab", e)
    try: app.button("Back up..."); time.sleep(2); msgs(app, "back-up-pressed"); app.keys("{ESC}"); dismiss(app)
    except Exception as e: print("back up", e)
    try: app.button("Set it up again"); time.sleep(3); msgs(app, "some-set-up"); app.keys("{ENTER}"); time.sleep(4); msgs(app, "some-check-asked")
    except Exception as e: print("no set up button", e)
    app.keys("{ENTER}"); time.sleep(7); msgs(app, "some-checked"); print(app.texts()); dismiss(app)
    app.close(); cli("need", db); cli("backup", db, blue.root); cli("need", db)
    # emptied: the folder there, nothing in it
    if 0: pass
    hit(red, "empty"); app = App(db, wait=9); msgs(app, "empty"); print(app.texts()); dismiss(app)
    try: app.button("Set it up again"); time.sleep(3); msgs(app, "empty-set-up"); app.keys("{ESC}")
    except Exception as e: print("no set up button", e)
    app.close(); cli("need", db)
    # one all encrypted and one fine, a backup of both from the window
    b, db = story("win2", red, blue); hit(red, "same"); open(b + "\\docs\\new.txt", "w").write("new")
    app = App(db, wait=9); msgs(app, "both"); dismiss(app)
    app.menu("File->#0") if False else None
    tab(app, "Local backups"); msgs(app, "both-local"); print(app.texts())
    app.keys("^b"); time.sleep(2); msgs(app, "both-ctrl-b"); app.close()
    # a drive that is hit as BRODALF is open: the backup finds it
    b, db = story("win3", blue); app = App(db, wait=6); dismiss(app); hit(blue, "encid"); open(b + "\\docs\\new.txt", "w").write("new")
    try: app.button("Scan now"); time.sleep(4); msgs(app, "open-scan"); app.button("Back up to Blue"); time.sleep(6); msgs(app, "open-backup"); print(app.texts())
    except Exception as e: print(e)
    dismiss(app); msgs(app, "open-end"); app.close(); cli("need", db)
    red.delete(); blue.delete()
for f in (win_part, german): part(f)
