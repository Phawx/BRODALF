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
def never():
    me=Path("C:/me2"); unpack(me); a=Drive("Red2",mb=1600); db=W/"v.brodalf"; r=random.Random(6)
    cli("new",db,me/"Documents",me/"Pictures"); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red"); cli("backup",db,a.root); old=sorted(tree(me)); src=[f for f in old if f.endswith((".jpg",".docx",".pdf"))]
    new=[]; (me/"Pictures/New holiday").mkdir()
    for i in range(60):
        f=me/f"Pictures/New holiday/story {i}.txt"; f.write_text(" ".join(r.choice("sun sea sand train hotel lunch walk boat museum rain".split()) for _ in range(400))); new.append(f)
    cli("scan",db); good=tree(me)
    for f in new[:12]+[me/x for x in old[:4]]: f.with_name(f.name+".lockd").write_bytes(r.randbytes(f.stat().st_size+64)); f.unlink()
    app=App(db,wait=9)
    try:
        state(app,"v1-open"); walk(app,"v1",W/"y1",maxstep=2); app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"v1r",W/"v-gui"); time.sleep(2); state(app,"v1-restored"); compare("never: GUI default",good,W/"v-gui")
    finally: app.close()
def twins():
    for n,al in((1,True),(2,False)):
        me=Path(f"C:/tw{n}"); unpack(me); r=random.Random(n); alb=me/"Pictures/Summer album"; best=me/"Pictures/Best of"; alb.mkdir(); best.mkdir()
        from PIL import Image, ImageDraw
        for i in range(8):
            im=Image.effect_noise((300,200),40+i).convert("RGB"); ImageDraw.Draw(im).ellipse((20+i*9,30,120+i*9,140),fill=(i*30,90,200)); im.save(alb/f"IMG_{i}.jpg",quality=88)
            if al or i<4: shutil.copy2(alb/f"IMG_{i}.jpg",best/f"IMG_{i}.jpg")
        a=Drive(f"RedT{n}",mb=1600); db=W/f"tw{n}.brodalf"; cli("new",db,me/"Documents",me/"Pictures"); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red",quiet=True); cli("backup",db,a.root); good=tree(me)
        for f in list(alb.iterdir()): f.with_name(f.name+".lockd").write_bytes(r.randbytes(f.stat().st_size+64)); f.unlink()
        alb.rename(me/"Pictures/Summer album.lockd")
        print("########## twins of all" if al else "########## twins of 4 of 8"); cli("scan",db); cli("backup",db,a.root,quiet=True); cli("status",db); cli("restore",db,W/f"tw{n}-cli"); compare("twins cli plain",good,W/f"tw{n}-cli"); cli("restore",db,W/f"tw{n}-bc","--before-change"); compare("twins cli --before-change",good,W/f"tw{n}-bc")
        app=App(db,wait=8)
        try:
            app.shot(f"tw{n}-open"); app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,f"tw{n}",W/f"tw{n}-gui"); compare("twins GUI default",good,W/f"tw{n}-gui")
        finally: app.close()
        a.unplug()
def one(tag):
    dv=d=Drive(tag,mb=1600); tarfile.open(HERE/f"{tag}.tar.gz").extractall(d.root,members=None,filter=lambda m,p: None if m.name in(".","./") else m); want=json.loads((HERE/f"{tag}.json").read_text())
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
    finally: app.close(); dv.unplug()

for f,a in((never,()),(twins,()),(one,("tagaes",)),(one,("webpaes",)),(one,("aes",))):
    print("\n#################",f.__name__,a)
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
