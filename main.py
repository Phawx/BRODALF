from h import *
W=Path("C:/w"); W.mkdir()
PC=W/"pc"; DB=W/"f.brodalf"
P1="first pass 1"; os.environ["BRODALF_PASSPHRASE"]=P1; os.environ["BRODALF_NEW_PASSPHRASE"]=P1
mkfiles(PC/"Docs",500,4)
(PC/"Vid").mkdir()
for i in range(20): (PC/"Vid"/f"v{i}.bin").write_bytes(os.urandom(12_000_000))
N=Drive("NTF",mb=2500); X=Drive("EXF",fs="exfat",mb=2500); F=Drive("FAT",fs="fat32",mb=2500)
def bg(*a):
    return subprocess.Popen([CLI,*map(str,a)],stdin=subprocess.DEVNULL,stdout=open(W/"bg.txt","wb"),stderr=subprocess.STDOUT)
def tailbg(k=6): print("   | "+"\n   | ".join(open(W/"bg.txt",encoding="utf-8",errors="replace").read().replace("\r","\n").strip().splitlines()[-k:]),flush=True)
@step("setup")
def _():
    c("new",DB,PC/"Docs",PC/"Vid",n=4); c("scan",DB,n=4)
    for d,nm,x in((N,"Ntfs",[]),(X,"Exfat",["--encrypt"]),(F,"Fat",[])): c("drive",DB,d.root,nm,*x,n=4)
@step("kills in backup")
def _():
    for d,nm in((N,"Ntfs"),(X,"Exfat"),(F,"Fat")):
        for s in(.15,.4,.9,1.8,3):
            p=bg("backup",DB,d.root); time.sleep(s); p.kill(); p.wait(); print(nm,"killed at",s,"exit",p.returncode)
    c("status",DB,n=60); c("backup",DB,"--plugged",n=40)
    for d in(N,X,F): c("check",DB,d.root,n=10)
    c("leftovers",DB,N.root)
@step("unplug mid backup, really")
def _():
    for i in range(20): (PC/"Vid"/f"w{i}.bin").write_bytes(os.urandom(12_000_000))
    for d,nm in((X,"Exfat"),(F,"Fat"),(N,"Ntfs")):
        p=bg("backup",DB,d.root,"--scan"); time.sleep(1.6); 
        try: d.unplug()
        except Exception as x: print("unplug",str(x)[:200])
        try: p.wait(90)
        except Exception: print("HANG"); p.kill()
        print(nm,"exit",p.returncode); tailbg(9)
        d.plug(); c("status",DB,nm,n=30); c("backup",DB,d.root,n=16); c("check",DB,d.root,n=8)
@step("unplug mid check / restore")
def _():
    p=bg("check",DB,N.root); time.sleep(.5); N.unplug(); 
    try: p.wait(60)
    except Exception: print("HANG"); p.kill()
    print("exit",p.returncode); tailbg(); N.plug(); c("need",DB,n=10)
    p=bg("restore",DB,W/"r1","--drive",N.root); time.sleep(1); N.unplug()
    try: p.wait(90)
    except Exception: print("HANG"); p.kill()
    print("exit",p.returncode); tailbg(8); N.plug(); c("need",DB,n=10)
    c("restore",DB,W/"r1",n=12); cmp(sums(PC),sums(W/"r1"),"restore after unplug")
    D=Drive("DEST",mb=300); c("restore",DB,D.root+"r",n=14); print([f for f in os.listdir(D.root+"r")][:5]); D.delete()
@step("database on a share that goes away")
def _():
    s=W/"srv"; s.mkdir(); print(ps(f"New-SmbShare -Name jd -Path {s} -FullAccess Everyone | Out-String"))
    sd="\\\\localhost\\jd\\s.brodalf"; c("new",sd,PC/"Docs",n=4); c("scan",sd,n=4); c("drive",sd,N.root,"N2",n=4)
    p=bg("backup",sd,N.root); time.sleep(.4); print(ps("Remove-SmbShare -Name jd -Force; Get-SmbSession | Close-SmbSession -Force"))
    try: p.wait(90)
    except Exception: print("HANG"); p.kill()
    print("exit",p.returncode); tailbg(10)
    c("status",sd); print(ps(f"New-SmbShare -Name jd -Path {s} -FullAccess Everyone | Out-String")); c("status",sd,n=20); c("backup",sd,N.root,n=12); print(os.listdir(s))
    a=App(sd,wait=5); idle(a); print(ps("Remove-SmbShare -Name jd -Force")); a.button("Scan now"); idle(a); time.sleep(6); dd(a,"share-gone"); a.keys("{ESC}"); time.sleep(1); a.close(); dd(a,"share-close"); 
    if a.alive(): a.p.kill()
@step("read-only database; clock on Windows; two windows")
def _():
    a=App(DB,wait=4); c("status",DB,n=6); b2=subprocess.Popen([EXE,str(DB)]); time.sleep(4); a.shot("two-windows"); print("second",b2.poll()); 
    try: b2.kill()
    except Exception: pass
    a.close()
    print(ps("Set-Date -Date (Get-Date).AddYears(1) | Out-String")); (PC/"Docs"/"folder 0"/"file 1.txt").write_text("edited while the clock was a year ahead"); c("backup",DB,N.root,"--scan",n=6); print(ps("Set-Date -Date (Get-Date).AddYears(-1) | Out-String"))
    time.sleep(62); (PC/"Docs"/"folder 0"/"file 2.txt").write_text("edited with the clock right again"); c("backup",DB,N.root,"--scan",n=6); c("versions",DB,"Docs","folder 0/file 2.txt"); time.sleep(62)
    w=time.strftime("%Y-%m-%d %H:%M"); c("restore",DB,W/"bef","--root","Docs","--before",w,n=8); print("now file 2:",(PC/"Docs"/"folder 0"/"file 2.txt").read_text()[:60]); print("--before now:",(W/"bef"/"folder 0"/"file 2.txt").read_text()[:60])
    a=App(DB,wait=5); idle(a); a.win.set_focus(); a.keys("^3"); time.sleep(1); a.shot("clock-local"); a.close()
print("done",time.time()-T0)
