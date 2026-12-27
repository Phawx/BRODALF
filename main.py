from story import *
rnd=random.Random(9); top=W/"win"; pc=top/"pc"; make(pc,300,40,40,rnd); db=top/"w.brodalf"
r=Drive("WinRed",fs="exfat",mb=9000); cli("new",db,pc/"docs",pc/"pics"); cli("scan",db); cli("drive",db,r.root,"WinRed")
def warn(a):
    t=a.texts(); print("\n".join(l[:900] for l in t.split("\n") if any(x in l for x in("id=125","id=122","id=123","id=124","id=102","id=160"))))
    for d in a.dialogs(): print(a.texts(d)[:3000])
    try: a.win.child_window
    except Exception: pass
def press(a,s): return step("press "+s,a.button,s)
def big(a): 
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("big button:",c.window_text()); c.click(); time.sleep(.3); return
    print("no big button")
def go():
    a=App(db,wait=6); a.shot("a1-open"); u=used(r.root); big(a); time.sleep(.5); a.shot("a2-after-press")
    e=time.time()+30
    while time.time()<e and used(r.root)-u<200<<20: time.sleep(.01)
    r.unplug(); time.sleep(3); a.shot("a3-unplugged"); warn(a); 
    try: press(a,"1 warning"); press(a,"2 warnings"); a.shot("a3b-warnings")
    except Exception: pass
    r.plug(); time.sleep(5); a.shot("a4-plugged-again"); warn(a)
    edit(pc,rnd,20,"a",40); u=used(r.root); big(a); e=time.time()+30
    while time.time()<e and used(r.root)-u<200<<20: time.sleep(.01)
    print("** app killed"); a.p.kill(); time.sleep(1)
    a=App(db,wait=7); a.shot("a5-reopened-after-kill"); warn(a)
    for s in ("1 warning","2 warnings","3 warnings"): 
        try: a.button(s); break
        except Exception: pass
    a.shot("a6-warnings"); warn(a); big(a); time.sleep(12); a.shot("a7-backed-up"); warn(a); held("window",pc,r.root); a.close()
    # cut a last backup by killing it, PC lost, recover in the window
    edit(pc,rnd,30,"b",40); p=bg("backup",db,r.root,"--scan"); when(p,r.root,250); kill(p); done(p)
    want=tree(pc); ind=set(shas(r.root)); shutil.move(str(pc),str(top/"oldpc")); shutil.move(str(db),str(top/"old.brodalf"))
    a=App(None,wait=5); a.shot("b1-start"); 
    for d in [a.win]+a.dialogs(): print(a.texts(d)[:3000])
    step("menu",a.menu,"File->Recover the database from a backup drive..."); time.sleep(3); a.shot("b2-recover")
    for d in a.dialogs(): print(a.texts(d)[:4000])
    for i in range(6):
        ds=a.dialogs()
        if not ds: break
        a.keys("{ENTER}"); time.sleep(4); a.shot(f"b3-enter{i}")
        for d in a.dialogs(): print(a.texts(d)[:3000])
    a.shot("b9"); warn(a); a.p.kill()
    n=top/"n.brodalf"; cli("recover",r.root,n); cli("restore",n,top/"r"); got=tree(top/"r"); compare("window r",want,got); print("WHOLE ON DRIVE:",[k for k in want if got.get(k)!=want[k] and want[k] in ind][:20])
step("go",go); r.delete()
