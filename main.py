from jj import *
import stat
@step("catch-up by command line: read-only, in use, long path, not plugged in, letter case")
def _():
    src=Path("C:/Users/olga/Docs"); make(src,20,1,2); db="C:/Users/olga/o.brodalf"
    cli("new",db,src,quiet=True); cli("scan",db,quiet=True)
    R=Drive("REDo",mb=1300); B=Drive("BLUEo",mb=1300)
    cli("drive",db,R.root,"Red",quiet=True); cli("drive",db,B.root,"Blue",quiet=True); cli("backup",db,R.root,B.root,quiet=True)
    for i in range(6): (src/f"Folder {i%6}"/f"doc {i:03d}.txt").write_text(f"new version {i}")
    long=src/("L"*100)/("M"*100)
    lp="\\\\?\\"+str(long); os.makedirs(lp); open(lp+"\\"+"n"*60+".txt","w").write("deep and new")
    wfile(src/"New"/"a.txt","added later")
    cli("scan",db); cli("backup",db,B.root)
    T=tree(src); shutil.rmtree("\\\\?\\"+str(src)); os.remove(db); B.unplug()
    old="C:/Users/olga/old.brodalf"; cli("recover",R.root,old); nd="C:/Users/olga/Home"
    cli("restore",old,nd); 
    os.chmod(nd+"/Folder 0/doc 000.txt", stat.S_IREAD)
    B.plug(); db2="C:/Users/olga/new.brodalf"
    cli("recover",B.root,db2); cli("root-move",db2,"Docs",nd); cli("backup",db2,R.root); cli("scan",db2); cli("need",db2); cli("status",db2); cli("tree",db2)
    setapp(App(db2)); maxi(); idle(); closeall()
    print(cur().menus()[-1500:])
    for m in ("View->Language->Deutsch","Tools->Language->Deutsch","View->Language->Deutsch (German)"):
        try: cur().menu(m); print("menu",m); break
        except Exception as e: print(repr(e)[:80])
    time.sleep(2); idle(); closeall(); shot("german"); press("Auf den neuesten"); time.sleep(1); shot("german-ask"); dd(); closeall(); cur().close()
    f=open(nd+"/Folder 1/doc 001.txt","rb")   # python opens without delete sharing: in use
    cli("catch-up",db2); print("left aside:",[str(p) for p in Path(nd).rglob("*brodalf-older*")]); f.close()
    cli("scan",db2); cli("catch-up",db2); print("left aside:",[str(p) for p in Path(nd).rglob("*brodalf-older*")])
    cli("scan",db2); N=tree("\\\\?\\"+nd.replace("/","\\")); print("as before the PC was lost:", N==T, [k for k in set(N)|set(T) if N.get(k)!=T.get(k)][:5])
    cli("backup",db2,R.root); cli("need",db2)
    setapp(App(db2)); maxi(); idle(); closeall(); shot("green"); newlog(); cur().close(); R.unplug(); B.unplug()
