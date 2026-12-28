from lab import *
import random, hashlib, zipfile, io, shutil, traceback, threading
r = random.Random(5)
W = Path("C:/Users/Public/me"); W.mkdir(parents=True, exist_ok=True)
WORDS = "alpha beta gamma invoice garden the quick brown letter to grandma budget house notes".split()
def text(n=None): return " ".join(r.choice(WORDS) for _ in range(n or r.randint(50, 900))).encode()
from PIL import Image
_pic = {}
def jpg(n=None):
    # a real picture, other each time by a comment in it
    k = (r.randrange(6), bool(n))
    if k not in _pic:
        w, h = (1500, 1100) if n else (160 + 40 * k[0], 120 + 30 * k[0]); im = Image.effect_noise((w, h), 60 + 9 * k[0]).convert("RGB"); b = io.BytesIO(); im.save(b, "JPEG", quality=95 if n else 85); _pic[k] = b.getvalue()
    b = _pic[k]; c = b"%032x" % r.getrandbits(128); return b[:2] + b"\xff\xfe" + (len(c) + 2).to_bytes(2, "big") + c + b[2:]
def docx():
    b = io.BytesIO(); z = zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED); z.writestr("word/document.xml", text()); z.close(); return b.getvalue()
def mk(k): return {"txt": text, "jpg": jpg, "docx": docx}[k]()
def H(b): return hashlib.sha256(b).hexdigest()[:16]
def tree(d):
    o = {}
    for a, ds, fs in os.walk(d):
        for f in fs:
            p = os.path.join(a, f)
            try: o[os.path.relpath(p, d)] = open(p, "rb").read()
            except OSError: pass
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
def hit(R, f, b): put(R / f, b[:5] + r.randbytes(len(b) - 5))
def h1_kept_and_new_pc():
    R, db, good, c, d = setup("Photos", ["jpg"]); d.unplug(); fs = sorted(good); r.shuffle(fs)
    for f in fs[:16]: hit(R, f, good[f])
    print("first 16 of 80 hit, first 5 bytes left"); app = App(db, wait=6); idle(app); app.button("Back up to Photos1"); time.sleep(5); idle(app); dlg(app, "h1-backed-up"); head(app); log(app); app.close(); app.p.kill()
    for f in fs[16:]: hit(R, f, good[f])
    app = App(db, wait=6); idle(app); dlg(app, "h2-rest-hit"); head(app); log(app)
    app.button("Review the changed files"); time.sleep(2); dlg(app, "h3-review"); app.keys("{ESC}"); app.close(); app.p.kill()
    cli("restore", db, W / "k1", "--changed"); cmp({f: good[f] for f in good}, W / "k1", "--changed")
    cli("restore", db, W / "k2", "--before-change"); cmp(good, W / "k2", "--before-change")
    os.unlink(db); shutil.rmtree(R); R.mkdir(); d.plug(); db2 = W / "photos-rec.brodalf"; cli("recover", c.root, d.root, db2)
    app = App(db2, wait=6); idle(app); ds = dlg(app, "h4-new-pc"); press(app, ds[0], "Restore it from my"); ds = dlg(app, "h5"); press(app, ds[0], "Restore it, with the files"); ds = dlg(app, "h5b"); [press(app, x, "Back where it was") for x in ds[:1]]; time.sleep(5); idle(app)
    ds = dlg(app, "h6"); [app.keys("{ESC}") for x in ds]; time.sleep(4); idle(app); dlg(app, "h7-end"); head(app); log(app); cmp(good, R, "restored in the window"); app.close(); app.p.kill(); c.unplug(); d.unplug()
def during():
    R = W / "Family"; db = W / "family.brodalf"
    for i in range(400): put(R / f"f{i%5}/d{i}.jpg", jpg(3000000))
    c, d = Drive("Fam1", mb=6000), Drive("Fam2", mb=6000)
    cli("new", db, R, quiet=True); cli("drive", db, c.root, "Fam1", quiet=True); cli("drive", db, d.root, "Fam2", quiet=True); cli("backup", db, "Fam1", "--scan", quiet=True); c.unplug()
    good = {f: H(b) for f, b in tree(R).items()}
    app = App(db, wait=8); idle(app); dlg(app); app.shot("e0"); app.button("Back up to Fam2"); t = time.time()
    while time.time() - t < 30 and sum(len(f) for _, _, f in os.walk(d.root + "BRODALF" )) < 12: time.sleep(.005)
    n = 0
    for f in sorted(good, reverse=True):
        for k in range(50):
            try: put(R / f, r.randbytes(6000)); n += 1; break
            except OSError: time.sleep(.01)
    print("overwritten", n, "in", time.time() - t, "s"); time.sleep(3); idle(app, 120); dlg(app, "e1-backup-done"); head(app); log(app)
    try: app.button("Review"); time.sleep(2); dlg(app, "e1b-review"); app.keys("{ESC}")
    except Exception as e: print("review", e)
    app.button("Scan now"); time.sleep(3); idle(app); dlg(app, "e2-next-scan"); head(app); log(app)
    c.plug(); time.sleep(4); dlg(app, "e3-other-drive-in"); head(app); app.shot("e3b")
    try: app.button("Back up to Fam1")
    except Exception as e: print("no such button now:", e); app.button("Back up")
    time.sleep(5); idle(app, 90); dlg(app, "e4-second-backup"); head(app); log(app); app.close(); app.p.kill()
    cli("status", db); cli("need", db); g = tree(R); on = {H(b) for b in tree(d.root).values()}; print("overwritten files whose new contents are on Fam2:", sum(H(b) in on for b in g.values()), "of", len(g))
    cli("restore", db, W / "e"); s = {H(b) for b in tree(W / "e").values()}; print("== plain restore good:", sum(v in s for v in good.values()), "of", len(good)); cli("restore", db, W / "e2", "--before-change"); s = {H(b) for b in tree(W / "e2").values()}; print("== before-change good:", sum(v in s for v in good.values()), "of", len(good)); c.unplug(); d.unplug()
def undone():
    R, db, good, c, d = setup("Work", ["txt", "jpg", "docx"]); d.unplug(); fs = sorted(good)
    app = App(db, wait=5); idle(app)
    for f in fs[:50]: put(R / f, mk(f.rsplit(".", 1)[1]))
    app.button("Scan now"); time.sleep(3); idle(app); dlg(app, "u1-batch"); app.shot("u1")
    for f in fs[:50]: put(R / f, good[f])
    app.button("Scan now"); time.sleep(3); idle(app); dlg(app, "u2-undone"); app.shot("u2"); head(app); app.close(); app.p.kill(); cli("need", db); cli("backup", db, "Work1", "--scan")
    put(R / fs[70], mk(fs[70].rsplit(".", 1)[1])); print("one ordinary edit:", fs[70])
    app = App(db, wait=6); idle(app); dlg(app, "u3-one-edit"); app.shot("u3b"); head(app); log(app)
    try: app.button("Back up to Work1")
    except Exception: app.button("Back up"); time.sleep(.6); app.keys("{DOWN}{ENTER}")
    time.sleep(4); idle(app); dlg(app, "u4-asked"); app.p.kill()
def first_drive():
    R = W / "One"; db = W / "one.brodalf"
    for i in range(200): put(R / f"f{i%5}/d{i}.jpg", jpg(3000000))
    c = Drive("One1", mb=3000); cli("new", db, R, quiet=True); cli("drive", db, c.root, "One1", quiet=True); good = tree(R)
    app = App(db, wait=8); idle(app); dlg(app); app.button("Back up to One1"); t = time.time()
    while time.time() - t < 30 and sum(len(f) for _, _, f in os.walk(c.root + "BRODALF")) < 12: time.sleep(.005)
    for f in sorted(good, reverse=True):
        for k in range(50):
            try: put(R / f, r.randbytes(6000)); break
            except OSError: time.sleep(.01)
    time.sleep(3); idle(app, 120); dlg(app, "o1-backup-done"); head(app); log(app); app.button("Review the changed files"); dlg(app, "o2-review"); app.keys("{ESC}"); app.close(); app.p.kill(); time.sleep(1); cli("need", db); c.unplug()
r.seed(99)
for f in (first_drive, during): step(f)
