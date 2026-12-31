import re,time,hashlib,json,shutil,os,traceback,sys
from pathlib import Path
from lab import *
SRC=Path("C:/Users/Public/Family"); DB=Path("C:/Users/Public/family.brodalf")
N=[0]
def step(t): N[0]+=1; print(f"\n######## {N[0]}. {t}   [{time.strftime('%H:%M:%S')}]",flush=True)
def put(rel,txt): p=SRC/rel; p.parent.mkdir(parents=True,exist_ok=True); p.write_text(txt)
def edit(k):
    for i in range(1,4): put(f"Photos/w{k}_{i}.jpg",f"week {k} photo {i} "*500)
    put("Docs/diary.txt",f"diary as of week {k} "*50)
def setup():
    for i in range(1,21): put(f"Photos/p{i}.jpg",f"photo {i} "*3000)
    put("Docs/diary.txt","diary 0"); put("Docs/tax.txt","tax 2025")
    cli("new",DB,SRC)
truth={}; plugged={}
def shas(root):
    r=set()
    for d,_,fs in os.walk(root):
        for f in fs:
            try: r.add(hashlib.sha256(open(os.path.join(d,f),"rb").read()).hexdigest())
            except Exception: pass
    return r
def snap():
    for n,d in plugged.items():
        if d: truth[n]=shas(d.root)
def plug(n,d): d.plug(); plugged[n]=d; print("plugged",n,"at",d.root)
def unplug(n): snap(); plugged[n].unplug(); print("unplugged",n); d=plugged[n]; plugged[n]=None; return d
def letter(d,l):   # give the drive another letter
    diskpart([f"select volume {d.letters[0]}",f"remove letter={d.letters[0]}",f"assign letter={l}"]); d.letters[0]=l; time.sleep(1)
def fmt(d,label,clean=False):
    if clean:
        diskpart([f'select vdisk file="{d.vhd}"',"clean","create partition primary",f'format fs=ntfs quick label="{label}"',f"assign letter={d.letters[0]}"])
    else: diskpart([f"select volume {d.letters[0]}",f'format fs=ntfs quick override label="{label}"'])
    time.sleep(1); print("formatted",d.root,label,"clean" if clean else "")
def says(what):
    """what the app says of each file against the bytes on all disks"""
    snap()
    try:
        _,o=cli("at-risk",DB,"--all","--json",quiet=True); j=json.loads(o[o.index("{"):])
        risk={f["path"].replace("\\","/"):f["copies"] for f in j["files"]}
        _,o=cli("drives",DB,"--json",quiet=True); i=min(x for x in (o.find("["),o.find("{")) if x>=0); dr=json.loads(o[i:])
        more=[];less=[]
        for p in SRC.rglob("*"):
            if not p.is_file(): continue
            h=hashlib.sha256(p.read_bytes()).hexdigest(); real=[n for n,t in truth.items() if h in t]
            k=p.relative_to(SRC).as_posix(); s=risk.get(k,risk.get("Family/"+k,2))
            if s>len(real): more.append((k,s,real))
            if s<min(2,len(real)): less.append((k,s,real))
        print(f"== {what}: said>real {len(more)} {more[:2]} | said<real {len(less)} {less[:2]}")
        print("   drives:",{x["label"]:("counts" if not x["uncounted_why"] and not x["lost"] else x["uncounted_why"] or "lost") for x in dr})
    except Exception as e: print("says failed",repr(e)); print(o[:600])
class Ui(App):
    def ctl(s,w):
        """(type,name,wrapper) of a dialog by UI Automation"""
        from pywinauto import Application
        a=Application(backend="uia").connect(process=s.p.pid); r=[]
        for c in a.window(handle=w.handle).descendants():
            try: r.append((c.element_info.control_type,c.window_text(),c))
            except Exception: pass
        return r
    def main(s,shot=None):
        t=[]
        for c in s.win.descendants():
            try:
                if c.is_visible():
                    x=c.window_text().strip()
                    if x and c.class_name() not in("msctls_updown32",) and x not in t: t.append(x)
            except Exception: pass
        print("  main window:"," | ".join(x.replace("\r\n"," / ")[:300] for x in t)[:2600])
        if shot: s.shot(shot)
    def settle(s,pol,name="",quiet=7,most=90):
        """answers what comes up; pol: list of (pattern in the dialog, button start or None=leave)"""
        last=time.time(); t0=last; k=0
        while time.time()-last<quiet and time.time()-t0<most:
            if not s.alive(): print("!!! APP GONE",s.p.returncode); return
            ds=s.dialogs()
            if not ds: time.sleep(.5); continue
            w=ds[0]
            time.sleep(.6)
            try: c=s.ctl(w)
            except Exception as e: print("ctl",e); time.sleep(1); continue
            if not c: time.sleep(1); continue
            txt="\n".join(x for t,x,_ in c if x and t not in("TitleBar","MenuItem","MenuBar","Thumb"))
            k+=1; s.shot(f"{N[0]:02d}-{name}-{k}")
            print(f"  -- dialog {w.window_text()!r}:\n      "+txt.replace("\r","").replace("\n","\n      ")[:2200])
            for pat,btn,*typ in pol:
                if re.search(pat,txt,re.S):
                    if typ:
                        for e in w.descendants(class_name="Edit"):
                            if e.is_visible(): e.set_edit_text(typ[0]); break
                    if btn is None: print("  -> left open"); return
                    b=[x for t,n,x in c if t in("Button","RadioButton","CheckBox","Hyperlink") and n.replace("&","").startswith(btn)]
                    if not b: print("  !! no button",btn,[n for t,n,_ in c if t=="Button"]); s.keys("{ESC}"); break
                    print("  -> press",b[0].window_text().split("\n")[0][:80])
                    try: b[0].invoke()
                    except Exception:
                        try: b[0].click_input()
                        except Exception as e: print("  !! press failed",e)
                    break
            else:
                print("  !! no policy: Esc"); s.keys("{ESC}")
            time.sleep(1); last=time.time()
def tryit(f,*a):
    try: return f(*a)
    except Exception: print("!!! STEP FAILED"); traceback.print_exc()

def pol(name,which="No, set it up as a new drive",wiped="Not now",extra=()):
    """right or wrong answers: which = the button to press at 'Is this disk one of your drives', wiped = at 'Is this Red, wiped?'"""
    return list(extra)+[(r"Set this disk up again as","Set it up again"),(r"Yes, it was wiped",wiped),(r"Is this disk",which),
            (r"Give the drive a name","Set up drive",name),(r"Never ask about","Set it up as a backup drive"),(r"You can test the drive later","Back up now"),
            (r"Have them count","Have them count"),(r"Back up now","Back up now"),(r"Not now","Not now"),(r"\bOK\b","OK"),(r"","Close")]
def big(app):
    """press the main button whose words say to back up"""
    for c in app.win.descendants(class_name="Button"):
        t=c.window_text().replace("&","")
        if c.is_visible() and c.is_enabled() and t.startswith("Back up to "): print("  press",t); c.click(); time.sleep(1); return
    print("  no big back-up button:",[c.window_text() for c in app.win.descendants(class_name="Button") if c.is_visible()][:14])
