from lab import *; from story_setup import *; import traceback, datetime
def step(name,f):
    print("=====",name,flush=True)
    try: return f()
    except Exception: traceback.print_exc()
def clock(days): ps(f"Set-Date (Get-Date).AddDays({days})"); print("clock now",datetime.datetime.now())
def show(a,n):
    a.shot(n); r=[]
    for w in a.dialogs():
        print("DIALOG",repr(w.window_text()),w.class_name())
        try:
            for e in a.uia(w).descendants():
                x=e.window_text()
                if x and e.element_info.control_type in("Text","Button","Edit","RadioButton","CheckBox"): print("   ",e.element_info.control_type,repr(x[:1200])); r.append((e.element_info.control_type,x))
        except Exception as e: print("uia",e)
    return r
def log(a):
    for c in a.win.descendants(class_name="Edit"):
        if c.control_id()==102: print("LOG",c.window_text()[-1800:])
def click(a,text):
    for w in a.dialogs():
        for c in w.descendants(class_name="Button"):
            if c.window_text().replace("&","").startswith(text): print("CLICK",c.window_text()); c.click(); time.sleep(2.5); return True
def walk(a,tag,out,prefer,rounds=12):
    """answers each window: by prefer, else its default button; gives the folder where one is asked for"""
    for k in range(rounds):
        time.sleep(1.5); ds=a.dialogs()
        if not ds:
            time.sleep(4)
            if not a.dialogs(): break
        txt=show(a,f"{tag}-r{k}")
        if any(t=="Button" and x=="Choose this folder" for t,x in txt):
            Path(out).mkdir(exist_ok=True); w=[w for w in a.dialogs() if any(c.window_text().replace("&","")=="Choose this folder" for c in w.descendants())][0]
            e=[c for c in w.descendants(class_name="Edit") if c.is_visible() and c.is_enabled()][-1]; e.set_text(str(out)); time.sleep(.5); a.shot(f"{tag}-r{k}-folder"); click(a,"Choose this folder"); continue
        if not any(click(a,p) for p in prefer): print("DEFAULT"); a.dialogs()[0].set_focus(); a.keys("{ENTER}")
def compare(tag,good,out,bad=()):
    for base in [Path(out)/"Documents",Path(out)]:
        if base.exists():
            g=table(base); m=[p for p in good if p not in g]; w=[p for p in good if p in g and g[p]!=good[p]]
            print(f"RESULT {tag} {base}: good files {len(good)}, back {len(g)}, missing {len(m)} {m[:25]}, wrong {len(w)} {w[:25]}, encrypted among them {sum(h in bad for h in g.values())}"); return
    print("RESULT",tag,"nothing there")
ps("Set-Service w32time -StartupType Disabled; Stop-Service w32time")
def end(a):
    a.close()
def base(tag,own):
    r=random.Random(11); W=Path("C:/"+tag); W.mkdir(); D=W/"Documents"; (D/"Private").mkdir(parents=True); db=W/"life.brodalf"
    for i in range(100): k=["docx","jpg","txt","pdf"][i%4]; (D/f"a{i:03}.{k}").write_bytes(make(k,r))
    for i in range(20): (D/"Private"/f"p{i:02}.docx").write_bytes(make("docx",r))
    cli("new",db,D,quiet=True); red=Drive(tag); cli("drive",db,red.root,tag,quiet=True); cli("backup",db,red.root,"--scan",quiet=True); clock(7)
    if own:
        for i in range(20): (D/"Private"/f"p{i:02}.docx").unlink(); (D/"Private"/f"p{i:02}.docx.gpg").write_bytes(b"\x8c\x0d\x04"+r.randbytes(9000))
        cli("backup",db,red.root,"--scan"); clock(45); (D/"new.txt").write_bytes(text(r)); cli("backup",db,red.root,"--scan",quiet=True); clock(1)
    return r,W,D,db,red

OFFER=["This PC is clean"]  # every other question: its default button
def restore_all(a,tag,W,good,bad):
    a.keys("^6"); time.sleep(1); a.shot(tag+"-tab"); a.button("Restore everything"); walk(a,tag,W/"back",OFFER); time.sleep(4); show(a,tag+"-end"); log(a)
    for c in a.win.descendants():
        if c.is_visible() and c.control_id()==273: print("TAB SAYS",c.window_text()[:2500])
    compare(tag+" window",good,W/"back",bad)
def D():
    r,W,D,db,red=base("D",True); good=table(D); F=sorted(p for p in D.rglob("*") if p.is_file()); G=[p for p in F if p.suffix==".gpg"][:6]; bad=set()
    for p in G+r.sample([p for p in F if p.suffix!=".gpg"],14): d=r.randbytes(p.stat().st_size); bad.add(H(d)); p.write_bytes(d)
    a=App(db,wait=8); a.button("Back up"); time.sleep(2); a.keys("{DOWN}{ENTER}"); time.sleep(8); show(a,"D-1-after"); log(a); restore_all(a,"D-2",W,good,bad); end(a)
    cli("restore",db,W/"cliback","--before-change"); compare("D cli",good,W/"cliback",bad); red.unplug()
def F():
    r,W,D,db,red=base("F",True); good=table(D); bad=set()
    for p in [p for p in D.rglob("*") if p.is_file()]: d=r.randbytes(p.stat().st_size); bad.add(H(d)); p.write_bytes(d)
    a=App(db,wait=8); a.button("Back up"); time.sleep(2); a.keys("{DOWN}{ENTER}"); time.sleep(8); show(a,"F-1"); click(a,"Back up anyway"); time.sleep(8); show(a,"F-2-after"); log(a); restore_all(a,"F-3",W,good,bad); end(a); red.unplug()
def G():
    # nothing but the person's own encryption: by the default buttons it stays
    r,W,D,db,red=base("G",True); good=table(D)
    a=App(db,wait=8); restore_all(a,"G-1",W,good,()); end(a)
    cli("restore",db,W/"cliback","--before-change"); compare("G cli",good,W/"cliback"); red.unplug()
def B():
    r,W,D,db,red=base("B",False); good=table(D); F=[p for p in D.rglob("*") if p.is_file()]; bad=attack(r.sample(F,24),r,"random")
    a=App(db,wait=8); a.button("Back up"); time.sleep(2); a.keys("{DOWN}{ENTER}"); time.sleep(8); show(a,"B-1-after"); restore_all(a,"B-2",W,good,bad); end(a); red.unplug()
def C():
    r,W,D,db,red=base("C",False); good=table(D); when=(datetime.datetime.now()-datetime.timedelta(hours=1)).strftime("%Y-%m-%d %H:%M"); clock(3)
    for i in range(12): p=D/f"a{i:03}.{['docx','jpg','txt','pdf'][i%4]}"; p.write_bytes(text(r,300))
    cli("backup",db,red.root,"--scan"); clock(5); shutil.rmtree(D); db.unlink(); D.mkdir()
    cli("recover",red.root,db); cli("restore",db,D,"--before",when); compare("C after restore --before",good,D)
    a=App(db,wait=8); show(a,"C-1-open"); print(a.texts()[:3000])
    for c in a.win.descendants():
        if c.is_visible() and "Bring them up to date" in c.window_text(): print("CLICK",c.window_text()); c.click(); break
    walk(a,"C-2",W/"x",["Bring them up to date"],5); time.sleep(3); show(a,"C-3-end"); log(a); compare("C after pressing the button",good,D); end(a); red.unplug()
for f in(D,F,G): step(f.__name__,f)
