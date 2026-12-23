import os,time,traceback,glob
from lab import *
def step(f):
    print("=====",f.__name__)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
def w(p,s): os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"w").write(s)
os.makedirs(r"C:\t",exist_ok=True)
def flip():
    db=r"C:\t\f.brodalf"
    for i in range(60): w(rf"C:\f\Docs\d{i}.txt",f"document number {i}")
    cli("new",db,r"C:\f\Docs"); cli("target",db,"1"); cli("scan",db)
    for fs in ("ntfs","exfat"):
        a=Drive("Red"+fs[0],fs=fs,mb=1500); cli("drive",db,a.root,a.label); cli("backup",db,a.label)
        p=glob.glob(a.root+"BRODALF/*/Docs/d5.txt")[0]; st=os.stat(p); b=bytearray(open(p,"rb").read()); b[3]^=1; open(p,"wb").write(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
        a.unplug(); a.plug()
        codes=[]; shown=0
        for i in range(60):
            rc,o=cli("need",db,quiet=True); codes.append(rc)
            if "damaged" in o and not shown:
                shown=1; print("need, try",i,o,"[exit",rc,"]"); rc,o=cli("need",db); codes.append(rc); cli("status",db,a.label); cli("sets",db)
        print(fs,"exit codes of need:",codes)
        cli("drive-lost",db,a.label,"lost","--yes"); a.delete()
def skipmove():
    db=r"C:\t\s.brodalf"; w(r"C:\s\Docs\a.txt","a"); w(r"C:\s\Docs\notes\n.txt","n"); w(r"C:\s\Work\w.txt","w"); os.makedirs(r"C:\s\Work\sub")
    cli("new",db,r"C:\s\Docs",r"C:\s\Work"); cli("target",db,"1"); cli("skip",db,"--root","Docs","--add","notes/"); cli("scan",db); a=Drive("Gold",mb=1500); cli("drive",db,a.root,"Gold"); cli("backup",db,"Gold")
    os.rename(r"C:\s\Docs\notes",r"C:\s\Work\sub\project"); cli("scan",db); w(r"C:\s\Work\sub\project\thesis.txt","important"); cli("backup",db,"Gold","--scan"); cli("need",db); cli("tree",db); print(glob.glob(a.root+"BRODALF/*/Work/**",recursive=True)); a.delete()
def same():
    db=r"C:\t\d.brodalf"; [w(rf"C:\d\Docs\d{i}.txt",f"doc{i}") for i in range(3)]
    cli("new",db,r"C:\d\Docs"); cli("target",db,"2"); cli("scan",db); a=Drive("One",mb=1500); b=Drive("Two",fs="exfat",mb=1700); cli("drive",db,a.root,"One"); cli("drive",db,b.root,"Two"); cli("backup",db,"--plugged")
    w(r"C:\d\Docs\letter.txt","doc1"); cli("scan",db); os.remove(r"C:\d\Docs\letter.txt"); cli("scan",db); cli("deleted",db); cli("versions",db,"Docs","letter.txt"); cli("restore",db,r"C:\dd","--deleted")
    os.remove(glob.glob(a.root+"BRODALF/*/Docs/d1.txt")[0]); b.unplug(); cli("check",db,"One"); cli("tree",db); cli("search",db,"d1"); cli("search",db,"d1","--json"); a.delete(); b.delete()
step(flip); step(skipmove); step(same)
