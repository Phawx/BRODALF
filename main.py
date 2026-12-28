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
        walk(app,tag+"-open",W/f"{tag}-x",maxstep=3); app.win.set_focus(); app.keys("^6"); time.sleep(1); app.shot(tag+"-tab"); app.button("Restore everything...")
        walk(app,tag,W/f"{tag}-gui"); time.sleep(2); app.shot(tag+"-end"); print("WINDOW TEXT\n"+logtext(app))
        dests=[p for p in W.iterdir() if p.name==f"{tag}-gui"]; compare(tag+" GUI default",want,dests[0])
    finally: app.close(); d.unplug()

def half(seed,ending):
    me=Path(f"C:/f{seed}"); unpack(me); a=Drive(f"RedF{seed}",mb=1600); db=W/f"f{seed}.brodalf"; r=random.Random(seed)
    cli("new",db,me/"Documents",me/"Pictures",quiet=True); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red",quiet=True); cli("backup",db,a.root,quiet=True); good=tree(me)
    for f in sorted(good):
        if r.random()<.45:
            b=r.randbytes((me/f).stat().st_size+16); (me/f).unlink(); (me/(f+ending)).write_bytes(b)
    app=App(db,wait=9)
    try:
        app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,f"f{seed}",W/f"f{seed}-back",choose=["{ENTER}","{TAB}{ENTER}","{ENTER}","{ENTER}","{ENTER}"]); time.sleep(3); app.shot(f"f{seed}-restored"); print("LOG\n"+logtext(app)[-900:]); compare(f"half {ending!r}: Restore everything, default",good,W/f"f{seed}-back")
    finally: app.close(); a.unplug()
def away():
    me=Path("C:/aw"); unpack(me); a=Drive("RedA",mb=1600); b=Drive("BlueA",mb=1600); db=W/"aw.brodalf"; r=random.Random(4)
    cli("new",db,me/"Documents",me/"Pictures",quiet=True); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red",quiet=True); cli("backup",db,a.root,quiet=True); cli("drive",db,b.root,"Blue",quiet=True); cli("backup",db,b.root,quiet=True); b.unplug()
    (me/"Documents/Thesis").mkdir(); new=[]
    for i in range(14): f=me/f"Documents/Thesis/chapter {i}.txt"; f.write_text(" ".join(r.choice("sun sea sand train hotel lunch walk boat museum rain".split()) for _ in range(400))); new.append(f)
    cli("scan",db,quiet=True); cli("backup",db,"Red"); good=tree(me)
    for f in new: f.with_name(f.name+".lockd").write_bytes(r.randbytes(f.stat().st_size+64)); f.unlink()
    cli("scan",db); cli("backup",db,"Red",quiet=True); a.unplug(); b.plug(); app=App(db,wait=9)
    try:
        app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"aw",W/"aw-gui"); time.sleep(2); app.shot("aw-end"); print("LOG\n"+logtext(app)[-4500:]); compare("away: GUI default",good,W/"aw-gui")
    finally: app.close()
for f,a in((half,(21,"")),(half,(22,".lockd")),(away,()),(one,("aes",)),(one,("gpg",))):
    print("\n#################",f.__name__,a)
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
