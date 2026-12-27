from lab import *
import hashlib, shutil, random, traceback
R=random.Random(7)
PC=Path("C:/Users/Public/pc"); DOCS=PC/"Docs"; PICS=PC/"Pictures"; DB=PC/"my.brodalf"
def lp(p): return "\\\\?\\"+str(p).replace("/","\\")
def w(p,b,days=None):
    p=Path(p); os.makedirs(lp(p.parent),exist_ok=True)
    if isinstance(b,str): b=b.encode()
    open(lp(p),"wb").write(b)
    if days is not None: t=time.time()-days*86400; os.utime(lp(p),(t,t))
def tree(d):
    r={}; b=lp(d)
    for a,_,f in os.walk(b):
        for x in f:
            q=os.path.join(a,x); r[q[len(b)+1:]]=hashlib.sha256(open(q,"rb").read()).hexdigest()
    return r
def step(f):
    print("=====",f.__name__,time.strftime("%H:%M:%S"),flush=True)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    sys.stdout.flush()
def diff(want,got,name):
    m=[p for p in want if p not in got]; o=[p for p in want if p in got and got[p]!=want[p]]; e=[p for p in got if p not in want]
    print(f"COMPARE {name}: same {sum(got.get(p)==h for p,h in want.items())} missing {m[:12]} ({len(m)}) other {o[:12]} ({len(o)}) extra {e[:12]} ({len(e)})")
def fill():
    for i in range(40): w(DOCS/f"Letters/letter {i}.txt",f"letter {i} first ".encode()*60,30)
    for i in range(30): w(PICS/f"2025/IMG_{i:04}.jpg",R.randbytes(40000),200)
    w(DOCS/"Résumé/Lebenslauf Müller – 2026.docx",R.randbytes(9000),10)
    w(DOCS/("long "+"x"*90)/("deep "+"y"*90)/("more "+"z"*90)/"end of the path.txt","a long way down",10)
    w(DOCS/"Budget.xlsx",R.randbytes(20000),10); w(DOCS/"empty.txt","",10); w(DOCS/"日本語 メモ.txt","memo",10)
    w(DOCS/"ro.txt","read only",10); ps("attrib +r C:\\Users\\Public\\pc\\Docs\\ro.txt")
    w(DOCS/"hidden.txt","hidden",10); ps("attrib +h C:\\Users\\Public\\pc\\Docs\\hidden.txt")
def wipe_pc():
    ps("attrib -r -h C:\\Users\\Public\\pc\\Docs\\*.txt"); shutil.rmtree(lp(PC)); os.makedirs(PC)
def dump(app,name):
    app.shot(name)
    for d in app.dialogs():
        try: print(app.texts(d)[:3000])
        except Exception as e: print("texts:",e)
        try:
            for c in app.uia(d).descendants():
                t=c.window_text()
                if t: print("   uia",c.friendly_class_name(),repr(t[:400]))
        except Exception as e: print("uia:",e)
def dlgtext(app):
    r=[]
    for d in app.dialogs():
        try:
            ts=[(c.friendly_class_name(),c.window_text()) for c in app.uia(d).descendants()]
        except Exception as e: ts=[("err",str(e))]
        r.append((d,[(k,t) for k,t in ts if t and k not in("TreeItem","ScrollBar","Thumb","Image")]))
    return r
def show(app,name):
    app.shot(name)
    for d,t in dlgtext(app):
        print("DIALOG",repr(d.window_text()),d.class_name())
        for k,x in t[:60]: print("    ",k,repr(x[:900]))
    try: print("LOG tail:",app.win.child_window(control_id=102).window_text()[-1500:] if False else [c.window_text() for c in app.win.descendants() if c.control_id()==102][0][-1800:])
    except Exception as e: print("log:",e)
    try: print("HEADER uia:",[c.window_text() for c in app.uia().descendants() if c.friendly_class_name() in("Static","Button","Text","Hyperlink") and c.window_text()][:60])
    except Exception as e: print("hdr:",e)
def press(app,*names):
    """press the first of these buttons found in the front dialog, else in the main window"""
    for d in app.dialogs()+[app.win]:
        try: cs=[c for c in app.uia(d).descendants() if c.friendly_class_name() in("Button","RadioButton","CheckBox")]
        except Exception: continue
        for n in names:
            for c in cs:
                if c.window_text().replace("&","").startswith(n) and c.is_enabled():
                    print("PRESS",repr(c.window_text()),"in",repr(d.window_text()))
                    try: c.invoke()
                    except Exception:
                        try: c.click()
                        except Exception: c.click_input()
                    time.sleep(2.5); return True
    print("NOT FOUND",names); return False
def idle(app,t=60):
    end=time.time()+t
    while time.time()<end:
        time.sleep(1.5)
        ts=[c.window_text() for c in app.win.descendants() if c.is_visible()]
        if app.dialogs() or not any(x.replace("&","").startswith(("Stop","Pause")) for x in ts): return
