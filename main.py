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
def held():
    me=Path("C:/me1"); unpack(me); a=Drive("Red1",mb=1600); db=W/"h.brodalf"; r=random.Random(5)
    cli("new",db,me/"Documents",me/"Pictures"); cli("scan",db); cli("drive",db,a.root,"Red"); cli("backup",db,a.root); good=tree(me)
    for f in sorted(good):
        if r.random()<.5: (me/f).write_bytes(r.randbytes((me/f).stat().st_size+16))
    app=App(db,wait=9)     # 1. the window finds it
    try:
        state(app,"h1-found"); walk(app,"h1",W/"x1",maxstep=2)
        app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"h1r",W/"h-back"); time.sleep(3); app.shot("h1-restored"); compare("held: GUI default vs all",good,W/"h-back")
    finally: app.close()
    cli("restore",db,W/"h-bc","--before-change"); compare("held: bc",good,W/"h-bc")
    for f in good: shutil.copy2(W/"h-bc"/f,me/f)
    print("put right:",tree(me)==good); cli("scan",db); cli("backup",db,"Red")
    app=App(db,wait=9)     # 2. all is right again
    try: state(app,"h2-right"); walk(app,"h2",W/"x2",maxstep=2)
    finally: app.close()
    t=[f for f in sorted(good) if f.endswith(".txt")][0]; (me/t).write_text((me/t).read_text()+"one more line, weeks later"); (me/"Documents/new letter.txt").write_text("Dear all, "*90)
    app=App(db,wait=9)     # 3. one ordinary edit and one new letter
    try:
        state(app,"h3-edit"); walk(app,"h3",W/"x3",maxstep=2)
        for b in("Back up to Red","Back up"):
            try: app.button(b); break
            except Exception as e: print(e)
        time.sleep(2); app.shot("h3-backup"); print(uitext(app)); walk(app,"h3b",W/"x3",maxstep=2); state(app,"h3-after")
        app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"h3r",W/"h3-gui"); app.shot("h3-restored"); compare("held: weeks later, GUI default",tree(me),W/"h3-gui")
    finally: app.close()
    cli("backup",db,"Red"); cli("status",db)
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
for f in(held,never):
    print("\n#################",f.__name__)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
