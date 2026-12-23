from h import *
W=Path("C:/w"); W.mkdir(); DB=W/"big.brodalf"; roots=[]
os.environ["BRODALF_LOG"]=str(OUT/"app.log")
@step("files")
def _():
    (W/"Flat"/"one").mkdir(parents=True); roots.append(W/"Flat")
    for i in range(100000):
        with open(W/"Flat"/"one"/f"f{i:06}.txt","wb") as f: f.write(b"flat %d"%i)
    roots.append(W/"Tree")
    for d in range(1500):
        p=W/"Tree"/f"y{d%15}"/f"m{d}"; p.mkdir(parents=True)
        for i in range(100):
            with open(p/f"doc {i}.txt","wb") as f: f.write(b"tree %d %d"%(d,i))
    c("new",DB,*roots); c("scan",DB,timeout=900)
D=[]
def enabled(a,text):
    for x in a.win.descendants(class_name="Button"):
        if x.window_text().replace("&","").startswith(text): return x.is_enabled()
def ready(a,mx=400):
    t=time.time()
    while time.time()-t<mx:
        try:
            if enabled(a,"Scan now"): return time.time()-t
        except Exception as x: print(x)
        time.sleep(.5)
    return -1
def hung(a): return ctypes.windll.user32.IsHungAppWindow(a.win.handle)
def closeit(a):
    t=time.time(); a.win.post_message(0x10)
    try: a.p.wait(180); print("closed after %.1f s"%(time.time()-t))
    except Exception: print("NOT closed in 180 s"); dd(a,"notclosed"); a.p.kill()
def look(n):
    t=time.time(); a=App(DB,wait=2); r=ready(a); print(f"{n} drives: buttons usable {time.time()-t:.1f} s after start"); a.shot(f"ready-{n}")
    for x in a.win.descendants():
        if x.control_id()==102: print("LOG:",x.window_text()[-600:])
    print(ps(f"Get-Process -Id {a.p.pid} | Select WorkingSet64,CPU | Out-String").strip())
    tv=[x for x in a.win.descendants() if "TreeView" in x.class_name()][0]
    a.keys("^1"); one=[r for r in tv.roots() if "Flat" in r.text()][0]; one.expand(); time.sleep(.5)
    t=time.time(); one.children()[0].select(); 
    lv=[x for x in a.win.descendants() if x.control_id()==129][0]
    while time.time()-t<60 and lv.item_count()<100000: time.sleep(.1)
    print("100k folder listed after %.1f s, %d items"%(time.time()-t,lv.item_count())); a.shot(f"flat-{n}")
    lv.set_focus(); t=time.time(); a.keys("{END}"); print("END %.1f"%(time.time()-t)); a.shot(f"flat-end-{n}")
    t=time.time(); a.keys("^a"); time.sleep(.3); 
    while hung(a) and time.time()-t<60: time.sleep(.2)
    print("select all %.1f"%(time.time()-t)); time.sleep(1.5); a.shot(f"flat-all-{n}")
    for k in "23456":
        t=time.time(); a.keys("^"+k); time.sleep(.2)
        while hung(a) and time.time()-t<60: time.sleep(.2)
        print("tab",k,"%.1f"%(time.time()-t)); time.sleep(3); a.shot(f"tab{k}-{n}")
    t=time.time(); a.button("Scan now"); time.sleep(1); print("scan again: usable after %.1f s"%(ready(a)+1))
    t=time.time(); a.menu("Tools->Settings..."); time.sleep(1); dd(a)
    if press(a,"OK") or 1: print("settings ok; usable after %.1f"%ready(a))
    a.keys("{ESC}")
    closeit(a)
@step("3 drives")
def _():
    for i in range(3): D.append(Drive(f"D{i}",mb=6000)); c("drive",DB,D[i].root,f"Drive {i}",n=3)
    c("backup",DB,D[0].root,timeout=1200); c("need",DB); look(3)
@step("12 drives")
def _():
    for i in range(3,12): D.append(Drive(f"D{i}",mb=1500)); c("drive",DB,D[i].root,f"Drive {i}",n=3)
    c("need",DB,n=8); look(12)
@step("12 drives in a drawer but one")
def _():
    for d in D[1:]: d.unplug()
    c("need",DB,n=8); look(1)
print("done",time.time()-T0)
