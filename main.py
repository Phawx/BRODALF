from lab import *
import tarfile, json, hashlib, random, shutil, traceback, os, time
from pywinauto.keyboard import send_keys
W=Path("C:/t"); W.mkdir(exist_ok=True)
sha=lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
def tree(d): return {str(p.relative_to(d)).replace("\\","/"):sha(p) for p in Path(d).rglob("*") if p.is_file()} if Path(d).exists() else {}
def compare(tag,want,d,log=""):
    g=tree(d); mis=[f for f in want if f not in g]; oth=[f for f in want if f in g and g[f]!=want[f]]; ext=[f for f in g if f not in want]
    print(f"## {tag}: want {len(want)} got {len(g)}; missing {len(mis)} {mis[:8]}; other {len(oth)} {oth[:8]}; extra {len(ext)} {ext[:8]}")
def uitext(app):
    from pywinauto import Desktop
    out=[]
    for w in app.dialogs():
        try:
            u=app.uia(w); out.append("DIALOG "+repr(w.window_text())+" "+w.class_name())
            for c in u.descendants():
                t=c.window_text()
                if t and c.element_info.control_type in("Text","Button","RadioButton","CheckBox","Hyperlink","Edit"): out.append(f"   {c.element_info.control_type}{' FOCUS' if c.has_keyboard_focus() else ''}: {t}")
        except Exception as e: out.append("  uia "+repr(e))
    return "\n".join(out)
def picker(app):
    for w in app.dialogs():
        for c in w.descendants():
            if c.control_id()==1152 or (c.class_name()=="Button" and "Choose this folder" in c.window_text()): return w
def walk(app,tag,dest,maxstep=9,choose=None):
    """default choices, all the way; the folder picker gets dest"""
    Path(dest).mkdir(parents=True,exist_ok=True); done=False; last=None; idle=0
    for i in range(60):
        time.sleep(1.2); d=app.dialogs()
        if not d:
            idle+=1
            if done and idle>6: break
            if idle>18: break
            continue
        idle=0; w=picker(app)
        if w:
            app.shot(f"{tag}-pick{i}"); ed=[c for c in w.descendants() if c.class_name()=="Edit" and c.is_visible()][-1]; ed.set_edit_text(str(dest).replace("/","\\")); time.sleep(.5)
            [c for c in w.descendants(class_name="Button") if "Choose this" in c.window_text()][0].click(); done=True; time.sleep(1.5); continue
        t=uitext(app); print(f"-- {tag} step {i}\n{t}"); app.shot(f"{tag}-q{i}")
        if t==last and maxstep<=0: break
        maxstep-=1; last=t; d[0].set_focus(); time.sleep(.2); send_keys(choose.pop(0) if choose else "{ENTER}")
def logtext(app):
    r=[]
    for c in app.win.descendants():
        try:
            t=c.window_text()
            if c.is_visible() and len(t)>40: r.append(c.class_name()+": "+t[-3500:])
        except Exception: pass
    return "\n".join(r)

def unpack(me): me.mkdir(); tarfile.open(HERE/"pc.tar.gz").extractall(me,filter=lambda m,p: None if m.name in(".","./") else m)
def state(app,tag): app.shot(tag); print("LOG\n"+logtext(app)[-3000:])

def one(tag):
    d=Drive(tag,mb=1600); tarfile.open(HERE/f"{tag}.tar.gz").extractall(d.root,members=None,filter=lambda m,p: None if m.name in(".","./") else m); want=json.loads((HERE/f"{tag}.json").read_text())
    db=W/f"{tag}.brodalf"; cli("recover",d.root,db); cli("restore",db,W/f"{tag}-cli"); compare(tag+" cli plain",want,W/f"{tag}-cli")
    app=App(db,wait=6)
    try:
        
        for i in range(8):
            time.sleep(1.5); d=app.dialogs()
            if not d: break
            print("-- open",i,"\n"+uitext(app)); app.shot(f"{tag}-open{i}"); d[0].set_focus(); send_keys("{ESC}")
        app.win.set_focus(); app.keys("^6"); time.sleep(1); app.shot(tag+"-tab"); app.button("Restore everything...")
        walk(app,tag,W/f"{tag}-gui"); time.sleep(2); app.shot(tag+"-end"); print("WINDOW TEXT\n"+logtext(app))
        dests=[p for p in W.iterdir() if p.name==f"{tag}-gui"]; compare(tag+" GUI default",want,dests[0])
    finally: app.close(); d.unplug()

for f,a in((one,("tagaes",)),(one,("webpaes",)),(one,("aes",)),(one,("gpg",)),(one,("acc",)),(one,("few",))):
    print("\n#################",f.__name__,a)
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
