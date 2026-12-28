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
def held2():
    me=Path("C:/h2"); unpack(me); a=Drive("RedH",mb=1600); db=W/"h2.brodalf"; r=random.Random(8)
    cli("new",db,me/"Documents",me/"Pictures",quiet=True); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red",quiet=True); cli("backup",db,a.root,quiet=True); good=tree(me)
    for f in sorted(good):
        if r.random()<.5: (me/f).write_bytes(r.randbytes((me/f).stat().st_size+16))
    app=App(db,wait=9)
    try:
        app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"g1",W/"h2-back",choose=["{ENTER}","{TAB}{ENTER}","{ENTER}","{ENTER}","{ENTER}"]); time.sleep(3); app.shot("g1-restored"); print("LOG\n"+logtext(app)); compare("held2: GUI default, PC is clean",good,W/"h2-back")
    finally: app.close()
    cli("restore",db,W/"h2-bc","--before-change",quiet=True)
    for f in good: shutil.copy2(W/"h2-bc"/f,me/f)
    print("put right:",tree(me)==good); app=App(db,wait=9)
    try: state(app,"g2-right")
    finally: app.close()
    for i in range(2):
        t=[f for f in sorted(good) if f.endswith(".txt")][i]; (me/t).write_text((me/t).read_text()+"one more line"); app=App(db,wait=9)
        try:
            state(app,f"g3-edit{i}"); app.button("Review the changed files"); time.sleep(2); print(uitext(app)); app.shot(f"g3-review{i}"); app.keys("{ESC}")
        except Exception as e: print(repr(e))
        finally: app.close()
for f in(twins,held2):
    print("\n#################",f.__name__)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
