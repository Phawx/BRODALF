import sys, os, shutil, time, zipfile, random, traceback, datetime, re
from pathlib import Path
from lab import *
R=random.Random(9); T0=time.time(); Z=zipfile.ZipFile(HERE/"data.zip"); NEW=[n for n in Z.namelist() if n.startswith("new/")]
BASE=[n for n in Z.namelist() if not n.startswith("new/")]
shift=0
def days(n):
    global shift
    shift+=n; ps(f"Set-Date -Adjust ([TimeSpan]::FromSeconds({int(n*86400)}))")
def tree(top):
    top=Path(top); return {str(p.relative_to(top)).replace("\\","/"):p.read_bytes() for p in top.rglob("*") if p.is_file()} if top.exists() else {}
class Story:
    def __init__(s,name):
        s.name=name; s.home=Path("C:/lab")/name; shutil.rmtree(s.home,ignore_errors=True); s.home.mkdir(parents=True)
        for n in BASE: Z.extract(n,s.home)
        s.db=s.home/"files.brodalf"; s.docs=[s.home/"Documents",s.home/"Pictures"]
        s.red,s.blue=Drive("Red"+name[-1],mb=900),Drive("Blue"+name[-1],mb=900)
        cli("new",s.db,*s.docs,quiet=True)
        for d,n in((s.red,"Red"),(s.blue,"Blue")): cli("drive",s.db,d.root,n,"--new",quiet=True)
        cli("backup",s.db,"--plugged","--scan",quiet=True)
    def now(s): return {d.name+"/"+p:b for d in s.docs for p,b in tree(d).items()}
    def put(s,rel,ext):
        n=[x for x in NEW if x.endswith("."+ext)][0]; NEW.remove(n); (s.home/rel).parent.mkdir(parents=True,exist_ok=True); (s.home/rel).write_bytes(Z.read(n))
    def hit(s,files,how,ext=".lk1"):  # overwrite made-up files with random bytes
        for p in files:
            q=s.home/p; b=R.randbytes(q.stat().st_size+16)
            if how=="inplace": q.write_bytes(b)
            elif how=="append": Path(str(q)+ext).write_bytes(b); q.unlink()
            elif how=="random": (q.parent/(R.randbytes(6).hex()+ext)).write_bytes(b); q.unlink()
def settle(app,tag,dest=None,enter=True,n=14,answer=None):
    """goes through whatever the window asks, taking the default each time"""
    quiet=0
    for i in range(n):
        time.sleep(1.2); ds=[d for d in app.dialogs() if d.class_name()=="#32770"]
        if not ds:
            quiet+=1
            if quiet>=4: break
            continue
        quiet=0; d=ds[0]; app.shot(f"{tag}-{i}")
        try: txt=app.uia(d).window_text(); els=[(e.element_info.control_type,e.window_text()) for e in app.uia(d).descendants() if e.window_text()]
        except Exception as e: els=[("?",repr(e))]
        picker=any("Choose this folder" in t for _,t in els)
        print(f"  [{tag}-{i}] dialog {d.window_text()!r}"); 
        if not picker:
            for c,t in els[:30]: print("     ",c,"|",t.replace("\n"," / ")[:900])
        d.set_focus()
        if picker and dest:
            Path(dest).mkdir(parents=True,exist_ok=True)
            eds=[c for c in d.descendants(class_name="Edit") if c.is_visible()]; eds[-1].set_edit_text(str(Path(dest))); time.sleep(.4)
            [c for c in d.descendants(class_name="Button") if "Choose this folder" in c.window_text().replace("&","")][0].click(); time.sleep(1)
        else: app.keys("{ENTER}")
def log_of(app):
    for c in app.win.descendants():
        t=c.window_text()
        if c.class_name() in("Edit","RichEdit50W","RICHEDIT50W") and len(t)>60: print("   EDIT:",t[-2500:])
def gui_restore(s,tag,dest):
    app=App(s.db,wait=5); 
    try:
        settle(app,tag+"-open"); app.shot(tag+"-main"); print(app.texts()[:3500])
        app.menus() 
        try: app.button("Restore everything...")
        except Exception:
            for tabc in app.win.descendants(class_name="SysTabControl32"):
                names=[tabc.get_tab_text(i) for i in range(tabc.tab_count())]; print("tabs",names)
                if any(x.startswith("Restore") for x in names): tabc.select([i for i,x in enumerate(names) if x.startswith("Restore")][0]); time.sleep(1)
            app.shot(tag+"-tab"); app.button("Restore everything...")
        settle(app,tag+"-r",dest=dest); time.sleep(4); app.shot(tag+"-after"); print(app.texts()[:6000])
    finally: app.close()
    return tree(dest)
def judge(s,tag,want,got,enc):
    ok=sum(got.get(p)==b for p,b in want.items()); e=[p for p,b in got.items() if b in enc]
    print(f"### {tag}: wanted {len(want)}, brought {len(got)}, good {ok}, encrypted brought {len(e)} {e[:3]}; missing {[p for p in want if p not in got][:5]}")
def story1():
    s=Story("s1"); days(10); s.put("Documents/Work/letter.txt","txt"); cli("backup",s.db,"--plugged","--scan",quiet=True); days(5)
    good=s.now(); L=sorted(good); R.shuffle(L); s.hit(L[:20],"random"); enc=set(s.now().values())-set(good.values())
    app=App(s.db,wait=5); settle(app,"s1-open"); app.shot("s1-before"); print(app.texts()[:2500])
    for b in("Back up","Scan"):
        try: app.button(b); break
        except Exception as e: print(e)
    settle(app,"s1-backup"); time.sleep(5); app.shot("s1-backedup"); print(app.texts()[:5000]); app.close()
    cli("status",s.db)
    judge(s,"s1 window default",good,gui_restore(s,"s1",s.home/"back"),enc)
    c,o=cli("restore",s.db,s.home/"back2","--before-change"); judge(s,"s1 cli --before-change",good,tree(s.home/"back2"),enc)
    s.red.unplug(); s.blue.unplug()
def story2():
    s=Story("s2"); days(10); good=s.now(); L=sorted(good); R.shuffle(L)
    s.hit(L[:20],"random"); cli("backup",s.db,"--plugged","--scan"); days(1)
    s.hit(L[20:70],"random"); enc=set(s.now().values())-set(good.values())
    cli("backup",s.db,"--plugged","--scan"); cli("backup",s.db,"--plugged","--scan","--accept-changes",quiet=True)
    judge(s,"s2 window default",good,gui_restore(s,"s2",s.home/"back"),enc)
    c,o=cli("restore",s.db,s.home/"back2","--before-change"); judge(s,"s2 cli --before-change",good,tree(s.home/"back2"),enc)
    s.red.unplug(); s.blue.unplug()
def story3():
    s=Story("s3"); days(12); L=sorted(s.now())
    for i,p in enumerate([p for p in L if p.endswith(".pdf")][:5]): s.put(p+".gpg","gpg"); (s.home/p).unlink()
    for p in [p for p in L if p.endswith(".jpg")][:12]:
        from PIL import Image; Image.open(s.home/p).save(str(s.home/p)[:-3]+"png"); (s.home/p).unlink()
    cli("backup",s.db,"--plugged","--scan"); s.blue.unplug(); days(14); s.put("Documents/Work/newer.docx","docx"); cli("backup",s.db,"--plugged","--scan",quiet=True); days(3)
    good=s.now(); L=sorted(good); s.hit(L,"append"); enc=set(s.now().values())-set(good.values())
    app=App(s.db,wait=5); settle(app,"s3-open"); app.shot("s3-hit"); print(app.texts()[:4000]); 
    for b in("Back up","Scan"):
        try: app.button(b); break
        except Exception as e: print(e)
    settle(app,"s3-backup"); app.shot("s3-hit2"); print(app.texts()[:5000]); app.close()
    judge(s,"s3 window default",good,gui_restore(s,"s3",s.home/"back"),enc)
    # a new PC, only the drive that was away
    s.red.unplug(); s.blue.plug(); db2=s.home/"pc2"/"files.brodalf"; db2.parent.mkdir(); cli("recover",s.blue.root,db2); s.db=db2
    judge(s,"s3 new PC, older drive, window default",good,gui_restore(s,"s3n",s.home/"back3"),enc)
    s.red.plug(); cli("take-in",db2,s.red.root)
    judge(s,"s3 new PC, both drives, window default",good,gui_restore(s,"s3m",s.home/"back4"),enc)
for f in(story1,story2,story3):
    print("\n==========",f.__name__,round(time.time()-T0)); 
    try: f()
    except Exception: traceback.print_exc()
ps(f"Set-Date -Adjust ([TimeSpan]::FromSeconds({-int(shift*86400)}))"); print("done")
