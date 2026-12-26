from gui import *
R=random.Random(4)
PASS="correct horse battery"
def typed_pass():
    a=S["a"]; e=time.time()+15
    while time.time()<e:
        w=[x for x in a.dialogs() if "passphrase" in x.window_text().lower()]
        if w:
            print(uiadump(w[0])); w[0].set_focus(); time.sleep(.4); shot("passphrase"); a.keys(PASS+"{ENTER}"); return True
        if job(): return False
        time.sleep(.2)
    return False
def story(kind, first):
    tag=kind+("-first" if first else "")
    print("\n################ pulled out mid-backup, then the PC is lost:",tag)
    U=rf"C:\Users\Public\{tag}"; P=U+r"\Pictures"; DB=U+r"\home.brodalf"; os.makedirs(P); os.environ["BRODALF_PASSPHRASE"]=os.environ["BRODALF_NEW_PASSPHRASE"]=PASS
    for i in range(20): open(P+rf"\old {i}.jpg","wb").write(R.randbytes(40000+i))
    d=Drive("Red"+kind[:3],mb=6000); cli("new",DB,P); cli("target",DB,1); cli("scan",DB,quiet=True); cli("drive",DB,d.root,"Red",*(["--encrypt"] if kind=="enc" else ["--encrypt","--hide-names"] if kind=="hide" else []))
    if not first: cli("backup",DB,d.root)
    for i in range(500): open(P+rf"\new {i}.jpg","wb").write(R.randbytes(2_000_000+i))
    for i in range(3): open(P+rf"\old {i}.jpg","wb").write(R.randbytes(50000+i))
    openapp(DB,5); step(tag+"-open",None,[("","Not now"),("","Close")],60)
    def pull():
        S["a"].keys("^b"); time.sleep(.7); S["a"].keys("{DOWN}{ENTER}")
        if kind!="plain": print("passphrase typed:",typed_pass())
        e=time.time()+15
        while time.time()<e and not job(): time.sleep(.05)
        time.sleep(1.6); shot(tag+"-mid"); print("job runs",job()); d.unplug()
    step(tag+"-pulled",pull,[("unplugged","Close"),("","Close")],texts=True)
    S["a"].close(); truth=tree(P); cli("status",DB)
    shutil.rmtree(P)
    for x in os.listdir(U): os.remove(U+"\\"+x) if os.path.isfile(U+"\\"+x) else None
    d.plug(); on=tree(d.root); sizes={os.path.getsize(os.path.join(b,f)) for b,_,fs in os.walk("\\\\?\\"+d.root) for f in fs if not f.endswith(".brodalf-tmp")}
    bytes_on=set(on.values()); size={}
    for x in truth: i=int(x.split()[1].split(".")[0]); size[x]=2_000_000+i if x.startswith("new") else 50000+i if i<3 else 40000+i
    whole=[x for x in truth if (truth[x] in bytes_on if kind=="plain" else 40+size[x]+(size[x]//65536+1)*16 in sizes)]
    print("WHOLE on the drive:",len(whole),"of",len(truth))
    new=U+r"\recovered.brodalf"; cli("recover",d.root,new); cli("status",new); cli("restore",new,U+r"\got"); got=tree(U+r"\got")
    print("GIVEN BACK right (command line):",sum(got.get(x)==truth[x] for x in whole),"of",len(whole),"whole; files back in all",len(got))
    cli("check",new,d.root); shutil.rmtree(U+r"\got",ignore_errors=True); [os.remove(U+"\\"+x) for x in os.listdir(U) if os.path.isfile(U+"\\"+x)]
    # the same through the window
    openapp(None,5); shot(tag+"-new-pc")
    step(tag+"-start",None,[("","Not now")],15)
    S["a"].keys("%f"); S["a"].keys("r"); time.sleep(6); shot(tag+"-recover-dialog")
    for w in S["a"].dialogs(): print("DIALOG",w.window_text(),uiadump(w))
    def go():
        for w in S["a"].dialogs():
            for t in ("Recover it",):
                if press(w,t): print("pressed",t); return
    top=[os.path.join(b) for b,ds,fs in os.walk(d.root) if "BRODALF.media" in fs][0]
    open(os.path.join(top,"Pictures" if kind!="hide" else os.listdir(top)[0],"holiday from another place.jpg"),"wb").write(R.randbytes(12345)) if kind=="plain" else None
    step(tag+"-recovering",go,[("Choose where to keep","Save"),("nter the passphrase","TYPE"),("nter its passphrase","TYPE"),("Restore them now","Restore them now"),("","OK"),("","Yes"),("","Close"),("","Not now")],120,texts=True)
    if False: step(tag+"-recovering2",None,[("","OK"),("","Close"),("","Not now")],120,texts=True)
    step(tag+"-status",lambda:S["a"].keys("^3"),texts=True); step(tag+"-drives",lambda:S["a"].keys("%d"),texts=True)
    try: _press(S["a"].win,"2 warnings") or _press(S["a"].win,"1 warning"); time.sleep(1); shot(tag+"-warnings"); print(S["a"].texts())
    except Exception as e: print(e)
    step(tag+"-restore",lambda:S["a"].button("Restore..."),[("","Close")],20)
    S["a"].close(); d.delete()
_press=press
import gui
def press2(w,t):
    if t=="TYPE":
        try: w.set_focus()
        except Exception: pass
        time.sleep(.4); S["a"].keys(PASS+"{ENTER}"); return True
    return _press(w,t)
gui.press=press2
for k,f in (("plain",False),("hide",True),("enc",False)):
    try: story(k,f)
    except Exception: traceback.print_exc(file=sys.stdout)
