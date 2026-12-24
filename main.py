from gui import *
R=random.Random(4)
def story(kind):
    print("\n################ pulled out mid-backup, plugged in again, then the PC is lost:",kind)
    U=rf"C:\Users\Public\{kind}"; P=U+r"\Pictures"; DB=U+r"\home.brodalf"; os.makedirs(P); os.environ["BRODALF_PASSPHRASE"]=os.environ["BRODALF_NEW_PASSPHRASE"]="correct horse battery"
    for i in range(20): open(P+rf"\old {i}.jpg","wb").write(R.randbytes(40000))
    d=Drive("Red"+kind[:3],mb=6000); cli("new",DB,P); cli("target",DB,1); cli("scan",DB,quiet=True); cli("drive",DB,d.root,"Red",*(["--encrypt"] if kind=="enc" else [])); cli("backup",DB,d.root)
    for i in range(1500): open(P+rf"\new {i}.jpg","wb").write(R.randbytes(2_000_000))
    openapp(DB,5); step(kind+"-open",None,[("","Not now"),("","Close")],60)
    def pull():
        S["a"].keys("^b"); time.sleep(.7); S["a"].keys("{DOWN}{ENTER}"); e=time.time()+8
        while time.time()<e and not job(): time.sleep(.05)
        time.sleep(3); shot(kind+"-mid"); print("job runs",job()); d.unplug()
    step(kind+"-pulled",pull,[("unplugged","Close"),("","Close")]); d.plug(); step(kind+"-back",None,[("","Not now"),("","Close")])
    try: press(S["a"].win,"2 warnings") or press(S["a"].win,"1 warning")
    except Exception as e: print(e)
    step(kind+"-local",lambda:S["a"].keys("^3"),texts=True)
    S["a"].close(); cli("need",DB); cli("status",DB); f=U+r"\l.csv"; cli("export",DB,f,"--replace","--yes",quiet=True)
    said=[r[1] for r in csv.reader(open(f,encoding="utf-8-sig")) if r[-1]=="1"]; truth=tree(P)
    on=set(tree(d.root).values()); print("SAID to be on Red:",len(said),"; their bytes are on it:",sum(truth[x] in on for x in said))
    shutil.rmtree(P); 
    for x in os.listdir(U): os.remove(U+"\\"+x) if os.path.isfile(U+"\\"+x) else None
    new=U+r"\recovered.brodalf"; cli("recover",d.root,new); cli("restore",new,U+r"\got"); got=tree(U+r"\got"); print("GIVEN BACK right:",sum(got.get(x)==truth[x] for x in said),"of",len(said))
    cli("check",new,d.root); cli("status",new); shutil.rmtree(U+r"\got",ignore_errors=True); d.delete()
for k in ("plain","enc"):
    try: story(k)
    except Exception: traceback.print_exc(file=sys.stdout)
try: import tz
except Exception: traceback.print_exc(file=sys.stdout)
