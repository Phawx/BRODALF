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
def log(app): 
    for c in app.win.descendants(class_name="Edit"):
        if c.control_id() == 102: print("LOG", c.window_text()[-3500:])
def head(app):
    try:
        for c in app.uia().descendants():
            t = c.window_text().strip()
            if c.element_info.control_type in ("Text", "Hyperlink", "Custom", "Pane", "Group") and len(t) > 25: print("   HEAD", c.element_info.control_type, repr(t[:900]))
    except Exception as e: print("head", e)
def setup(name, ks, n=80, mb=1500):
    R = W / name; db = W / (name + ".brodalf")
    for i in range(n): k = ks[i % len(ks)]; put(R / f"f{i%5}/d{i}.{k}", mk(k))
    good = tree(R); c, d = Drive(name + "1", mb=mb), Drive(name + "2", mb=mb)
    cli("new", db, R, quiet=True); cli("drive", db, c.root, name + "1", quiet=True); cli("drive", db, d.root, name + "2", quiet=True); cli("backup", db, "--plugged", "--scan", quiet=True)
    return R, db, good, c, d
def f1_window():
    R, db, good, c, d = setup("Docs", ["txt", "jpg", "docx"]); d.unplug(); fs = sorted(good); r.shuffle(fs)
    for f in fs[:2]: put(R / f, r.randbytes(len(good[f])))
    print("hit first and backed up:", fs[:2]); cli("backup", db, "Docs1", "--scan", quiet=True)
    os.unlink(db); shutil.rmtree(R); R.mkdir(); d.plug()
    db2 = W / "docs-rec.brodalf"; cli("recover", c.root, d.root, db2, quiet=True)
    app = App(db2, wait=6); idle(app); ds = dlg(app, "a1-open")
    press(app, ds[0], "Restore it from my"); ds = dlg(app, "a2-restore-where"); 
    for k in range(4):
        if not ds: break
        for b in ("Restore", "Put them", "OK", "Yes", "Continue", "Close"):
            if press(app, ds[0], b): break
        time.sleep(3); idle(app); ds = dlg(app, f"a3-{k}")
    app.shot("a4-end"); log(app); head(app); cmp(good, R, "restored in the window")
    app.button("Back up"); time.sleep(1); app.shot("a5"); app.keys("{ESC}"); app.close()
    c.unplug(); d.unplug()
def f2_window():
    R, db, good, c, d = setup("Papers", ["txt", "jpg", "docx"]); fs = sorted(good); r.shuffle(fs)
    for f in fs[:52]: b = r.randbytes(len(good[f])); os.unlink(R / f); put(str(R / f) + ".locked", b)
    # the same PC with its database kept, for comparison
    shutil.copy(db, W / "kept.brodalf"); app = App(W / "kept.brodalf", wait=6); idle(app); dlg(app, "b0-kept"); app.shot("b0b"); head(app); app.close(); app.p.kill()
    os.unlink(db); os.unlink(W / "kept.brodalf")
    db2 = W / "papers-rec.brodalf"; cli("recover", c.root, d.root, db2)
    app = App(db2, wait=6); idle(app); ds = dlg(app, "b1-recovered"); head(app); log(app)
    for x in ds: 
        press(app, x, "Bring") 
    time.sleep(4); idle(app); dlg(app, "b2"); head(app); log(app); cmp(good, R, "folder after the window's steps"); print(len([p for p in tree(R) if p.endswith(".locked")]), ".locked still there")
    app.close(); app.p.kill(); cli("need", db2); cli("backup", db2, "--plugged", "--scan"); cli("restore", db2, W / "p1"); cmp(good, W / "p1", "restore")
    c.unplug(); d.unplug()
def pulled():
    R = W / "Big"; db = W / "big.brodalf"
    for i in range(500): put(R / f"f{i%6}/a{i}.jpg", jpg(1500000))
    cli("new", db, R, quiet=True); a = Drive("Red", mb=4000); cli("drive", db, a.root, "Red", quiet=True)
    app = App(db, wait=8); idle(app); app.shot("c1")
    for x in app.dialogs(): app.keys("{ESC}")
    app.button("Back up to Red"); n = 0; t = time.time()
    while time.time() - t < 40:
        n = sum(len(f) for _, _, f in os.walk(a.root + "BRODALF"))
        if n > 130: break
        time.sleep(.02)
    print("files on Red when pulled:", n); a.unplug(); app.shot("c2-pulled")
    for i in range(1, 500, 9): put(R / f"f{i%6}/a{i}.jpg", jpg(300000))
    os.rename(R / "f0", R / "f0 renamed"); put(R / "f1/a1.jpg", b"my new notes under an old name"); os.rename(R / "f2/a2.jpg", R / "f2/x"); os.rename(R / "f2/a8.jpg", R / "f2/a2.jpg"); os.rename(R / "f2/x", R / "f2/a8.jpg")
    time.sleep(3); ds = dlg(app, "c3"); log(app); head(app)
    for x in ds: app.keys("{ESC}")
    a.plug(); time.sleep(5); ds = dlg(app, "c4-replug"); log(app); head(app)
    for x in ds: app.keys("{ESC}")
    app.button("Back up to Red"); t = time.time(); time.sleep(3)
    while time.time() - t < 20 and sum(len(f) for _, _, f in os.walk(a.root + "BRODALF")) < 300: time.sleep(.02)
    app.shot("c5-second"); app.p.kill(); a.unplug(); print("killed and pulled in the second one"); time.sleep(1)
    for i in range(3, 500, 11): 
        p = R / f"f{i%6}/a{i}.jpg"
        if p.exists(): put(p, jpg(200000))
    cur = tree(R); a.plug(); app = App(db, wait=8); idle(app); ds = dlg(app, "c6-reopened"); log(app); head(app)
    for x in ds: app.keys("{ESC}")
    app.button("Back up to Red"); time.sleep(4); idle(app, 90); dlg(app, "c7-done"); log(app); head(app); app.close(); app.p.kill()
    cli("check", db, "Red"); cli("status", db); cli("restore", db, W / "o1"); g = tree(W / "o1"); print("== restore equals the PC:", g == cur, [p for p in set(g) | set(cur) if g.get(p) != cur.get(p)][:5]); a.unplug()
def converted():
    R, db, good, c, d = setup("Photos", ["jpg"]) 
    for f in good: os.unlink(R / f); put(str(R / f)[:-4] + ".webp", b"RIFF\x88\x13\0\0WEBPVP8 " + r.randbytes(5000))
    app = App(db, wait=6); idle(app); ds = dlg(app, "d1-converted"); head(app)
    if ds: press(app, ds[0], "The files really") or press(app, ds[0], "I ")
    for k in range(3):
        ds = dlg(app, f"d2-{k}")
        if ds: 
            for b in ("Mark", "They", "Yes", "OK", "Delete"):
                if press(app, ds[0], b): break
    idle(app); head(app); log(app); app.shot("d3"); app.p.kill(); cli("need", db); cli("backup", db, "--plugged", "--scan"); 
for f in (f1_window, f2_window, pulled, converted): step(f)
