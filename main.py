from lab import *
import random, hashlib, zipfile, io, shutil, traceback, threading
r = random.Random(5)
W = Path("C:/Users/Public/me"); W.mkdir(parents=True, exist_ok=True)
WORDS = "alpha beta gamma invoice garden the quick brown letter to grandma budget house notes".split()
def text(n=None): return " ".join(r.choice(WORDS) for _ in range(n or r.randint(50, 900))).encode()
def jpg(n=None): return b"\xff\xd8\xff\xe0\0\x10JFIF\0\x01\x01\0\0\x01\0\x01\0\0" + r.randbytes(n or r.randint(3000, 90000)) + b"\xff\xd9"
def docx():
    b = io.BytesIO(); z = zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED); z.writestr("word/document.xml", text()); z.close(); return b.getvalue()
def mk(k): return {"txt": text, "jpg": jpg, "docx": docx}[k]()
def H(b): return hashlib.sha256(b).hexdigest()[:16]
def tree(d):
    o = {}
    for a, ds, fs in os.walk(d):
        for f in fs: p = os.path.join(a, f); o[os.path.relpath(p, d)] = open(p, "rb").read()
    return o
def put(p, b): p = Path(p); p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(b)
def step(f):
    print("\n######", f.__name__)
    try: f()
    except Exception: traceback.print_exc(); print("STEP FAILED", f.__name__)
def dlg(app, name=None):
    time.sleep(1.5); ds = app.dialogs()
    for d in ds:
        try: print("DIALOG", d.window_text(), d.class_name()); 
        except Exception: continue
        try:
            for c in app.uia(d).descendants():
                t = c.window_text().strip()
                if t: print("   ", c.element_info.control_type, repr(t[:1200]))
        except Exception as e: print("uia", e)
    if name: app.shot(name)
    return ds
def press(app, d, text):
    for c in app.uia(d).descendants():
        if c.element_info.control_type in ("Button", "Hyperlink", "SplitButton") and c.window_text().replace("&", "").startswith(text):
            c.click_input(); time.sleep(1.5); return True
    print("no", text, "in", d.window_text()); return False
def statics(app, n=60):
    print("\n".join(l for l in app.texts().splitlines() if "''" not in l)[:5000])
def idle(app, t=60):
    # waits until no Stop button shows in the main window
    e = time.time() + t; time.sleep(1.5)
    while time.time() < e:
        if not any(c.is_visible() and c.window_text().replace("&", "") in ("Stop", "Cancel") for c in app.win.descendants(class_name="Button")): return
        time.sleep(.5)
    print("still busy")
def cmp(good, d, what):
    g = tree(d); s = {H(b) for b in g.values()}
    m = [f for f in good if H(good[f]) not in s]; print(f"== {what}: {len(good)-len(m)} of {len(good)} files back in their good state; not: {m[:8]}")
S = {}
def pulled():
    R = W / "Work"; db = W / "work.brodalf"
    for i in range(300): put(R / f"f{i%6}/a{i}.jpg", jpg(400000))
    cli("new", db, R); a = Drive("Red", mb=3000); b = Drive("Blue", mb=3000); S["a"], S["b"] = a, b
    cli("drive", db, a.root, "Red"); cli("drive", db, b.root, "Blue"); cli("backup", db, "Blue", "--scan")
    for i in range(0, 300, 7): put(R / f"f{i%6}/a{i}.jpg", jpg(400000))
    app = App(db, wait=6); idle(app); dlg(app, "p1-open"); statics(app)
    app.win.set_focus(); app.button("Back up"); time.sleep(.6); app.shot("p2-menu"); app.keys("{DOWN}"); app.keys("{ENTER}")
    t = time.time()
    while time.time() - t < 25:
        n = sum(len(f) for _, _, f in os.walk(a.root + "BRODALF")); 
        if n > 60: break
        time.sleep(.05)
    print("files on Red when pulled:", n); a.unplug(); app.shot("p3-pulled")
    for i in range(1, 300, 9): put(R / f"f{i%6}/a{i}.jpg", jpg(300000))
    os.rename(R / "f0", R / "f0 renamed"); put(R / "f1/a1.jpg", b"my new notes under an old name")
    time.sleep(4); [press(app, d, "OK") or press(app, d, "Close") for d in dlg(app, "p4-after-pull")]; statics(app)
    a.plug(); time.sleep(4); [press(app, d, "OK") or press(app, d, "Close") for d in dlg(app, "p5-replug")]; statics(app)
    S["cur"] = tree(R); app.close()
    c, o = cli("status", db); cli("backup", db, "Red", "--scan"); cli("check", db, "Red"); cli("need", db)
    b.unplug(); cli("restore", db, W / "o1"); b.plug()
    g, cur = tree(W / "o1"), S["cur"]; print("== restore from Red alone equals the PC:", g == cur, [p for p in set(g) | set(cur) if g.get(p) != cur.get(p)][:5])
def wave():
    R = W / "Docs"; db = W / "docs.brodalf"; K = 2
    for i in range(80): k = ["txt", "jpg", "docx"][i % 3]; put(R / f"f{i%5}/d{i}.{k}", mk(k))
    good = tree(R); fs = sorted(good); r.shuffle(fs); S["good"], S["fs"], S["db"] = good, fs, db
    c, d = Drive("Gold", mb=1500), Drive("Grey", mb=1500); S["c"], S["d"] = c, d
    cli("new", db, R); cli("drive", db, c.root, "Gold"); cli("drive", db, d.root, "Grey"); cli("backup", db, "--plugged", "--scan"); d.unplug()
    time.sleep(2)
    for f in fs[:K]: put(R / f, r.randbytes(len(good[f])))
    app = App(db, wait=5); idle(app); dlg(app, "w1-open-2-hit"); statics(app)
    app.win.set_focus(); app.button("Back up"); time.sleep(.5); app.keys("{DOWN}"); app.keys("{ENTER}"); time.sleep(5); idle(app); dlg(app, "w2-backed-up"); statics(app)
    for f in fs[K:]: put(R / f, r.randbytes(len(good[f])))
    app.button("Back up"); time.sleep(.5); app.keys("{DOWN}"); app.keys("{ENTER}"); time.sleep(5); idle(app); dlg(app, "w3-asked"); app.keys("{ESC}"); time.sleep(1); statics(app); app.shot("w4-after-esc"); 
    for x in app.dialogs(): app.keys("{ESC}")
    app.close()
    # the PC is set up anew: no files, no database
    shutil.copy(db, W / "old.keep"); os.unlink(db); shutil.rmtree(R); R.mkdir(); d.plug()
def recover_win():
    app = App(None, wait=4); dlg(app, "r1-start"); statics(app)
    try: print(app.menus()[:3000])
    except Exception as e: print(e)
def recover_cli():
    db2 = W / "rec.brodalf"; cli("recover", S["c"].root, S["d"].root, db2)
    app = App(db2, wait=6); idle(app); dlg(app, "r2-open-recovered"); statics(app)
    app.keys("^6"); time.sleep(2); app.shot("r3-restore-tab"); statics(app); S["app"] = app
    app.button("Restore everything"); time.sleep(3); dlg(app, "r4-restore-all")
def after():
    app = S.get("app"); 
    if app: app.shot("r5"); app.p.kill()
    db2 = W / "rec.brodalf"; cli("restore", db2, W / "o2"); cmp(S["good"], W / "o2", "restore"); cli("restore", db2, W / "o3", "--before-change"); cmp(S["good"], W / "o3", "restore --before-change")
for f in (pulled, wave, recover_win, recover_cli, after): step(f)
