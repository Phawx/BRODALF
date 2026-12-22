from util import *
M="C:\\work\\Many"
def mk():
    for d in range(100):
        os.makedirs(f"{M}\\d{d:03}")
        for i in range(100):
            with open(f"{M}\\d{d:03}\\f{i:03}.txt","w") as f: f.write(f"{d} {i} text"*50)
step("10,000 files",mk)
def go():
    d2="C:\\work\\many.brodalf"; cli("new",d2,M); cli("scan",d2)
    for fs in ("ntfs","exfat","fat32"):
        v=Drive("M"+fs,fs=fs,mb=3000); cli("drive",d2,v.root,"M"+fs)
        t=time.time(); r=subprocess.run(["robocopy",M,v.root+"plain","/e","/njh","/njs","/nfl","/ndl"],capture_output=True); a=time.time()-t
        t=time.time(); r,o=cli("backup",d2,v.root,timeout=1500); b=time.time()-t; print(f"### {fs}: robocopy {a:.1f}s, brodalf {b:.1f}s"); v.delete()
    v=Drive("Pexfat",fs="exfat",mb=3000); w=Drive("Pntfs",mb=3000); cli("drive",d2,v.root,"PE"); cli("drive",d2,w.root,"PN"); t=time.time(); cli("backup",d2,v.root,w.root,"--parallel",timeout=1500); print(f"### parallel exfat+ntfs {time.time()-t:.1f}s")
step("times",go)
