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


def spoil(me,fs,how,r,end=".zz9"):
    for f in fs:
        p=me/f; b=r.randbytes(p.stat().st_size+64); q=p.with_name(p.name+end) if how=="ending" else p.with_name(r.randbytes(8).hex()+end) if how=="names" else p.with_name(p.stem+end); p.unlink(); q.write_bytes(b)
def shapes(n,second):
    me=Path(f"C:/s{n}"); unpack(me); a=Drive(f"RedS{n}",mb=1600); db=W/f"s{n}.brodalf"; r=random.Random(n)
    cli("new",db,me/"Documents",me/"Pictures",quiet=True); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red",quiet=True); cli("backup",db,a.root,quiet=True); good=tree(me); F=sorted(good); r.shuffle(F)
    for i,h in enumerate(["ending","ending",second,second]):
        time.sleep(1.2); spoil(me,F[i*8:i*8+8],h,r); print("wave",i+1,h); cli("scan",db); print(cli("backup",db,"Red",quiet=True)[0])
    app=App(db,wait=9)
    try:
        app.shot(f"s{n}-open"); app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,f"s{n}",W/f"s{n}-gui"); time.sleep(2); app.shot(f"s{n}-end"); compare(f"{second}: GUI default",good,W/f"s{n}-gui"); print("LOG\n"+logtext(app)[-2500:])
    finally: app.close()
    cli("restore",db,W/f"s{n}-bc","--before-change"); compare("cli --before-change",good,W/f"s{n}-bc"); a.unplug()
def comesback():
    me=Path("C:/cb"); unpack(me); a=Drive("RedC",mb=1600); db=W/"cb.brodalf"; r=random.Random(44)
    cli("new",db,me/"Documents",me/"Pictures",quiet=True); cli("scan",db,quiet=True); cli("drive",db,a.root,"Red",quiet=True); cli("backup",db,a.root,quiet=True); good=tree(me); F=sorted(good); r.shuffle(F); hit=F[:12]
    spoil(me,hit,"ending",r); cli("scan",db); cli("backup",db,"Red",quiet=True); cli("restore",db,W/"cb-1","--before-change",quiet=True); compare("first restore",good,W/"cb-1")
    for f in list(tree(me)): (me/f).unlink()
    for f in good: (me/f).parent.mkdir(parents=True,exist_ok=True); shutil.copy2(W/"cb-1"/f,me/f)
    cli("scan",db); print(cli("backup",db,"Red",quiet=True)[0]); time.sleep(2); spoil(me,hit[:6],"ending",r); cli("scan",db); print(cli("backup",db,"Red",quiet=True)[0])
    app=App(db,wait=9)
    try: app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"cb",W/"cb-gui"); time.sleep(2); app.shot("cb-end"); compare("comes back: GUI default",good,W/"cb-gui")
    finally: app.close()
def waits():
    """the originals are on a drive that is in a drawer; then one file deleted since"""
    me=Path("C:/wt"); unpack(me); a=Drive("RedW",mb=1600); b=Drive("BlueW",mb=1600); db=W/"wt.brodalf"; r=random.Random(71)
    cli("new",db,me/"Documents",me/"Pictures",quiet=True); cli("scan",db,quiet=True)
    for d,n in((a,"Red"),(b,"Blue")): cli("drive",db,d.root,n,quiet=True); cli("backup",db,d.root,quiet=True)
    b.unplug(); new=me/"Pictures/New holiday"; new.mkdir()
    for i in range(14): (new/f"story {i}.txt").write_text(" ".join(r.choice("sun sea sand train hotel lunch walk boat".split()) for _ in range(400)))
    cli("scan",db,quiet=True); cli("backup",db,a.root,quiet=True); good=tree(me); time.sleep(1.2)
    spoil(me,[f for f in good if "New holiday" in f],"ending",r); gone=sorted(f for f in good if f.startswith("Documents/"))[0]; (me/gone).unlink(); print("deleted:",gone)
    cli("scan",db); cli("backup",db,a.root,quiet=True); a.unplug(); b.plug(); time.sleep(3)
    app=App(db,wait=9)
    try: app.shot("wt-open"); app.win.set_focus(); app.keys("^6"); time.sleep(1); app.button("Restore everything..."); walk(app,"wt",W/"wt-gui"); time.sleep(2); state(app,"wt-end"); compare("waits: GUI default",good,W/"wt-gui")
    finally: app.close()
    b.unplug()
for f,a in((shapes,(1,"names")),(shapes,(2,"replace")),(comesback,()),(waits,())):
    print("\n#################",f.__name__,a)
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
