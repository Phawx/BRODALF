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
    B.unplug(); cli("catch-up",db2); cli("catch-up",db2,"--json"); B.plug()
    f=open(nd+"/Folder 1/doc 001.txt","rb")   # python opens without delete sharing: in use
    cli("catch-up",db2); print("left aside:",[str(p) for p in Path(nd).rglob("*brodalf-older*")]); f.close()
    cli("scan",db2); cli("catch-up",db2); print("left aside:",[str(p) for p in Path(nd).rglob("*brodalf-older*")])
    cli("scan",db2); N=tree("\\\\?\\"+nd.replace("/","\\")); print("as before the PC was lost:", N==T, [k for k in set(N)|set(T) if N.get(k)!=T.get(k)][:5])
    cli("backup",db2,R.root); cli("need",db2)
    setapp(App(db2)); maxi(); idle(); closeall(); shot("green"); newlog(); cur().close(); R.unplug(); B.unplug()
@step("dates, names and the clock on Windows")
def _():
    src=Path("C:/Users/pia/Docs"); make(src,12,0); db="C:/Users/pia/p.brodalf"
    cli("new",db,src,quiet=True); R=Drive("REDp",mb=1300); cli("drive",db,R.root,"Red",quiet=True); cli("backup",db,R.root,"--scan",quiet=True)
    T1=tree(src); M1={k:int(os.stat(src/k).st_mtime) for k in T1}; time.sleep(2); w1=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(2)
    (src/"Folder 0").rename(src/"Folder ZERO"); (src/"Folder 1/doc 001.txt").write_text("other"); os.utime(src/"Folder 2/doc 002.txt",(1500000000,1500000000)); os.remove(src/"Folder 3/doc 003.txt")
    (src/"Folder 4/doc 004.txt").rename(src/"Folder 4/DOC 004.txt")
    print(ps("Stop-Service w32time; Set-Date (Get-Date).AddDays(300)")); cli("backup",db,R.root,"--scan"); print(ps("Set-Date (Get-Date).AddDays(-300)"))
    (src/"Folder 5/doc 005.txt").write_text("after the clock was set right"); cli("backup",db,R.root,"--scan"); T3=tree(src); time.sleep(2); w3=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(2)
    (src/"Folder 5/doc 005.txt").write_text("last"); cli("backup",db,R.root,"--scan")
    cli("restore",db,"C:/Users/pia/r1","--before",w1); G=tree("C:/Users/pia/r1"); print("then 1:",G==T1,{k:(os.stat("C:/Users/pia/r1/"+k).st_mtime,M1[k]) for k in G if k in M1 and int(os.stat("C:/Users/pia/r1/"+k).st_mtime)!=M1[k]})
    cli("restore",db,"C:/Users/pia/r3","--before",w3); print("then 3:",tree("C:/Users/pia/r3")==T3); cli("status",db)
