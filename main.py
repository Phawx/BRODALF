from lab import *
import hashlib, shutil, traceback, time
def step(f):
    print("\n######", f.__name__)
    try: f()
    except Exception: traceback.print_exc()
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()[:16] if Path(p).exists() else None
def state(root): return {str(p.relative_to(root)): h(p) for p in Path(root).rglob('*') if p.is_file()} if Path(root).exists() else {}
def w(p, t): p = Path(p); p.parent.mkdir(parents=True, exist_ok=True); p.write_text(t)
S = {}
def setup(tag):
    red, blue = Drive("Red" + tag, fs="exfat"), Drive("Blue" + tag)
    pc = Path(f"C:/pc{tag}"); docs = pc / "Docs"; db = pc / "x.brodalf"
    for i in range(1, 7): w(docs / f"f{i}.txt", f"file {i}, as in June")
    w(docs / "thesis.txt", "thesis, June"); w(docs / "thesis-new.txt", "thesis, first draft of the new text")
    cli("new", db, docs); cli("scan", db)
    cli("drive", db, red.root, "Red", "--new"); cli("drive", db, blue.root, "Blue", "--new")
    cli("backup", db, red.root, blue.root)
    red.unplug()
    w(docs / "thesis-new.txt", "thesis, FINISHED in November, 200 pages"); time.sleep(3)
    cli("backup", db, blue.root, "--scan")
    os.replace(docs / "thesis-new.txt", docs / "thesis.txt"); w(docs / "f1.txt", "file 1, December"); time.sleep(3)
    cli("backup", db, blue.root, "--scan")
    last = state(docs)
    print("### the PC dies"); shutil.rmtree(pc); blue.unplug(); red.plug(); pc.mkdir()
    cli("recover", red.root, db)
    blue.plug(); cli("take-in", db, blue.root)
    return red, blue, docs, db, last
def cmp(docs, last, when):
    now = state(docs); print(f"--- {when}:", {k: ("OK" if now.get(k) == v else "WRONG: " + (Path(docs) / k).read_text() if (Path(docs) / k).exists() else "NOT THERE") for k, v in last.items()}, "extra:", sorted(set(now) - set(last)))
def dump(app):
    print(app.texts())
    for d in app.dialogs(): print("DIALOG", app.texts(d))
def a_cli_and_window():
    red, blue, docs, db, last = setup("A")
    docs.mkdir(parents=True, exist_ok=True)
    cli("restore", db, docs, "--root", "Docs"); cmp(docs, last, "after the restore")
    app = App(db, wait=10); app.shot("A1-window-after-its-scan"); dump(app)
    S["A"] = (app, docs, db, last)
    print(app.menus())
    app.close()
    cli("catch-up", db); cmp(docs, last, "after catch-up")
    cli("versions", db, "Docs", "thesis.txt"); cli("need", db)
    red.unplug(); blue.unplug()
def b_window_first():
    red, blue, docs, db, last = setup("B")
    print("### the window is opened (its own scan) before the files are back")
    app = App(db, wait=10); app.shot("B1-window-before-files-are-back"); dump(app)
    for d in app.dialogs(): app.keys("{ESC}")
    app.shot("B2"); app.close()
    cli("versions", db, "Docs", "thesis.txt")
    docs.mkdir(parents=True, exist_ok=True)
    cli("restore", db, docs, "--root", "Docs"); cmp(docs, last, "after the restore")
    cli("scan", db); cli("need", db)
    red.unplug(); blue.unplug()
step(a_cli_and_window); step(b_window_first)
