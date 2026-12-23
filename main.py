from c1lib import *
files(); DB=U/"Documents"/"family.brodalf"
ORIG=tree(DOC)
cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
D={}
for n,mb in(("Red",1700),("Blue",1400),("Green",1400)):
    D[n]=Drive(n,mb=mb); cli("drive",DB,D[n].root,n,"--location","shelf "+n); cli("backup",DB,D[n].root)
    if n!="Red": D[n].unplug()
S={}
def esc(a,n=4):
    for _ in range(n):
        if modal(a): a.keys("{ESC}"); time.sleep(.6)
@step
def pull():
    a=S['a']=App(DB,wait=6); idle(a); esc(a)
    for i in range(300): mk(PIC/"Film"/f"clip{i:03d}.mov",1_500_000)
    a.button("Scan now"); idle(a); snap(a,"pull-scanned"); esc(a)
    a.keys("^2"); time.sleep(1); snap(a,"pull-next"); lnames(a)
    P("buttons",[t for c,t in bt(a.win)])
    [a.button(x) for x in [t for c,t in bt(a.win) if t.startswith("Back up to Red")][:1]]
    time.sleep(1.2); snap(a,"pull-running"); D["Red"].unplug(); time.sleep(3); snap(a,"pull-pulled",True); esc(a); time.sleep(2); idle(a); snap(a,"pull-after"); print(log(a)[-2500:]); main(a)
    D["Red"].plug(); time.sleep(6); snap(a,"pull-back",True); esc(a); print(cli("status",DB)[1][:0])
    covered(PIC,D["Red"].root,"red pics after pull")
    left=[p for p in Path(D["Red"].root).rglob("*.brodalf-tmp")]; P("tmp",left)
    bs=[t for c,t in bt(a.win) if t.startswith("Back up to Red")]; 
    if bs: a.button(bs[0])
    idle(a); snap(a,"pull-finished",True); esc(a); covered(PIC,D["Red"].root,"red pics after 2nd"); P("tmp",[p for p in Path(D["Red"].root).rglob("*.brodalf-tmp")])
a=S.get('a')
@step
def full():
    D["Small"]=Drive("Small",mb=680); time.sleep(6); snap(a,"full-in",True); ans(a,"Set it up"); snap(a,"full-name"); ans(a,"OK"); ans(a,"Back up now",wait=5,must=False); idle(a); snap(a,"full-done",True); print(log(a)[-2000:]); esc(a); snap(a,"full-done2"); main(a)
    a.keys("^3"); time.sleep(1); snap(a,"full-local"); lnames(a); D["Small"].unplug(); time.sleep(4)
@step
def wiped():
    D["Red"].unplug(); D["Blue"].plug(); L=D["Blue"].letters[0]; a.close()
    ps(f"Format-Volume -DriveLetter {L} -FileSystem NTFS -NewFileSystemLabel 'NEUES' -Force -Confirm:$false"); D["Blue"].unplug()
    S['a']=b=App(DB,wait=6); idle(b); esc(b); D["Blue"].plug(); time.sleep(7); snap(b,"wiped-in",True); esc(b); time.sleep(1); snap(b,"wiped-notnow"); main(b)
    b.keys("^3"); time.sleep(1); snap(b,"wiped-local"); lnames(b)
    if not ans(b,"Set it up again",wait=1,must=False):
        try: b.button("Set it up again")
        except Exception as e: print(e)
    time.sleep(2); snap(b,"wiped-ask",True); ans(b,"Yes, it was wiped"); snap(b,"wiped-ask2",True); ans(b,"OK",wait=3,must=False); ans(b,"Back up now",wait=4,must=False); idle(b); snap(b,"wiped-done",True); esc(b); covered(DOC,D["Blue"].root,"blue after wipe"); snap(b,"wiped-done2")
@step
def ransomdrive():
    b=S['a']; D["Blue"].unplug(); D["Green"].plug(); b.close(); time.sleep(1)
    n=0
    for p in list((Path(D["Green"].root)/"BRODALF").rglob("*")):
        if p.is_file() and p.suffix.lower() in(".docx",".pdf",".jpg",".mov"):
            p.write_bytes(rnd.randbytes(p.stat().st_size+200)); p.rename(str(p)+".locked"); n+=1
    P("encrypted on green",n); D["Green"].unplug(); D["Red"].plug()
    S['a']=b=App(DB,wait=6); idle(b); esc(b); D["Green"].plug(); time.sleep(8); snap(b,"rdrive-in",True); esc(b); snap(b,"rdrive-in2"); main(b); b.keys("^3"); time.sleep(1); snap(b,"rdrive-local"); lnames(b)
    D["Green"].unplug(); time.sleep(4); snap(b,"rdrive-out")
@step
def ransompc():
    b=S['a']; shift(3)
    for p in list(DOC.rglob("*")):
        if p.is_file(): d=p.read_bytes(); p.write_bytes(rnd.randbytes(len(d)+100)); p.rename(str(p)+".locked")
    b.button("Scan now"); idle(b); snap(b,"rpc-scan",True); print(log(b)[-2500:]); 
    S['dlg']=1
    esc(b); snap(b,"rpc-scan2"); main(b)
    b.button("Back up"); time.sleep(1); snap(b,"rpc-backupmenu"); b.keys("{ESC}"); 
    b.keys("^2"); time.sleep(1); snap(b,"rpc-next"); bs=[t for c,t in bt(b.win) if t.startswith("Back up to")]; P(bs)
    if bs: b.button(bs[0]); time.sleep(2); idle(b); snap(b,"rpc-backup-ask",True)
    ans(b,"Show the changed",wait=3,must=False); time.sleep(1); snap(b,"rpc-changed",True); lnames(b) 
    esc(b); b.keys("^6"); time.sleep(1); snap(b,"rpc-restoretab"); main(b)
@step
def ransomrestore():
    b=S['a']; R=Path("C:/restored"); R.mkdir()
    bs=[t for c,t in bt(b.win)]; P(bs)
    for t in bs:
        if "as they were" in t or t.startswith("Restore the changed"): b.button(t); break
    else:
        t=[t for t in bs if t.startswith("Restore everything")][0]; b.button(t)
    time.sleep(1.5); snap(b,"rr-1",True)
    for i in range(6):
        ms=modal(b)
        if not ms: idle(b)
        if not modal(b): break
        dump(b); snap(b,f"rr-step{i}")
        if any(isfile(d) for d in ms): filedlg(b,R); idle(b); continue
        for x in("Restore","Choose","Continue","OK","Yes"):
            if ans(b,x,wait=1,must=False): break
        else: esc(b,1)
    snap(b,"rr-end",True); print(log(b)[-2500:]); got=tree(R); P("restored",len(got)); hs=set(got.values()); P("orig docs whose content came back",sum(h in hs for h in ORIG.values()),"of",len(ORIG),"names ok",sum(any(g.replace("\\","/").endswith(k.replace("\\","/")) for g in got) for k in list(ORIG)[:50]),"of 50"); print(list(got)[:5]); main(b)
@step
def lost():
    b=S['a']; esc(b); b.keys("^3"); time.sleep(1); 
    for l in b.win.descendants(class_name="SysListView32"):
        if l.is_visible():
            for r in range(l.item_count()):
                if l.get_item(r,0).text().startswith("Green"): l.set_focus(); l.item(r).select(); l.item(r).click_input()
    time.sleep(1); snap(b,"lost-sel"); b.button("More"); time.sleep(.7); snap(b,"lost-more"); b.keys("m"); time.sleep(1); snap(b,"lost-ask",True); esc(b); b.close()
for d in D.values(): d.delete()
