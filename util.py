import time
from lab import *
import traceback, shutil, random
C=Path("C:/me"); C.mkdir(exist_ok=True)
DB=C/"db.brodalf"
def w(p,t):
    p=Path(p);p.parent.mkdir(parents=True,exist_ok=True);p.write_text(t)
def mk(n=12):
    for i in range(n): w(C/f"docs/work/d{i}.txt",f"doc {i} "+"x"*(i*37+50)); w(C/f"photos/p{i}.jpg",f"photo {i} "+"y"*(i*91+500))
import lab as _lab
def _timed(name):
    f=getattr(_lab,name)
    def g(*a,**k):
        t=time.time()
        try: return f(*a,**k)
        finally:
            d=time.time()-t
            if d>8: print(f"   [{name} took {d:.0f} s: {str(a)[:120]}]")
    setattr(_lab,name,g); return g
cli=_timed("cli"); ps=_timed("ps"); diskpart=_timed("diskpart")
APPS=[]
_I=App.__init__
def _i(self,*a,**k): APPS.append(self); _I(self,*a,**k)
App.__init__=_i
def bar(a):
    for t in ("2 warn","1 warn","3 warn"):
        try: a.button(t); return True
        except Exception: pass
    print("NO WARNINGS BUTTON"); return False
def step(f):
    print("\n==========",f.__name__,flush=True)
    try:f()
    except Exception:traceback.print_exc(file=sys.stdout)
    while APPS:
        a=APPS.pop()
        if getattr(a,"p",None) and a.p.poll() is None: print("(still open: ended)"); a.p.kill(); time.sleep(1)
    sys.stdout.flush()
def see(app,name):
    app.shot(name)
    for d in app.dialogs():
        try:
            print("--- dialog",repr(d.window_text()),d.class_name())
            u=app.uia(d)
            for c in u.descendants():
                t=c.window_text()
                if t and c.element_info.control_type not in("Image",): print("   ",c.element_info.control_type,repr(t)[:600])
        except Exception as e: print("   (cannot read)",e)
def main_texts(app):
    for l in app.texts().splitlines():
        if "''" not in l: print(l[:400])
def press(app,text):
    for d in app.dialogs():
        for c in d.descendants(class_name="Button"):
            if c.is_visible() and c.window_text().replace("&","").startswith(text): c.click(); time.sleep(1.2); print("pressed",text); return True
        try:
            for c in app.uia(d).descendants():
                if c.window_text().replace("&","").startswith(text) and c.element_info.control_type in("Button","RadioButton","Hyperlink"):
                    c.click_input(); time.sleep(1.2); print("pressed(uia)",text); return True
        except Exception as e: print(e)
    try: app.button(text); print("pressed main",text); return True
    except Exception as e: print("NO BUTTON",text); return False
