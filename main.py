from t import *
random.seed(3)
S=Path("C:/Users/Public/Src/Docs"); DB="C:/Users/Public/fam.brodalf"
big=random.randbytes(1<<20)
def popcli(*a):
    print("START",*a);return subprocess.Popen([CLI,*map(str,a)],stdin=subprocess.DEVNULL,stdout=open("C:/pop.txt","wb"),stderr=subprocess.STDOUT)
def fin(p,to=120,show=2500):
    t=time.time()
    try:p.wait(to)
    except Exception:print("!!!! HANG after",to);p.kill();p.wait()
    o=open("C:/pop.txt","rb").read().decode("utf8","replace");print(f"ended {p.returncode} {time.time()-t:.1f}s after pull; output {len(o)}");o=o.replace("\r","\n")
    print("   | "+"\n   | ".join((o if len(o)<show else o[:show//3]+"\n....\n"+o[-show*2//3:]).splitlines()));return p.returncode
def pull(d):
    t=time.time();
    # yank without dismount: offline the disk first is a dismount; detach is what a surprise removal looks like
    diskpart([f'select vdisk file="{d.vhd}"',"detach vdisk noerr"]);print(f"pulled in {time.time()-t:.1f}s")
D={}
@step("setup")
def _():
    for i in range(3000): wr(S/f"normal/d{i%17}/file {i}.txt",random.randbytes(random.randint(0,20000)),1.6e9+i*1000)
    for i in range(6): wr(S/f"big/v{i}.bin",b"".join((big,)*400)+bytes([i]))
    cli("new",DB,S,quiet=True); cli("scan",DB)
    for n,fs,mb in(("Ann","ntfs",8000),("Eve","exfat",8000)):
        D[n]=Drive(n,fs,mb);cli("drive",DB,D[n].root,n,quiet=True)
@step("pull during backup, small and big")
def _():
    for n,w in(("Ann",1.0),("Ann",6),("Eve",3)):
        p=popcli("backup",DB,n);time.sleep(w);pull(D[n]);fin(p);cli("status",DB,n);D[n].plug()
    cli("backup",DB,"--plugged");cli("leftovers",DB,"Ann");cli("leftovers",DB,"Eve");cli("check",DB,"Ann")
    have=set(tree(D["Ann"].root+"BRODALF").values());print("not on Ann:",[k for k,v in tree(S).items() if v not in have][:9])
@step("pull during check")
def _():
    p=popcli("check",DB,"Ann");time.sleep(1.5);pull(D["Ann"]);fin(p);cli("need",DB);cli("status",DB,"Ann");D["Ann"].plug();cli("need",DB)
@step("pull source of restore; pull restore target")
def _():
    D["Eve"].unplug()
    p=popcli("restore",DB,"C:/Users/Public/r1");time.sleep(2.5);pull(D["Ann"]);fin(p);D["Ann"].plug();cli("restore",DB,"C:/Users/Public/r1");cmp(S,"C:/Users/Public/r1","after replug")
    shutil.rmtree("C:/Users/Public/r1")
    T=Drive("Target","ntfs",8000);p=popcli("restore",DB,T.root+"back");time.sleep(3);pull(T);fin(p);T.plug();cli("restore",DB,T.root+"back");cmp(S,T.root+"back","target");
    print("tmp left",[k for k in tree(T.root+"back") if "tmp" in k]); T.delete(); D["Eve"].plug()
@step("root on a drive pulled during scan and backup")
def _():
    R=Drive("Rootdisk","ntfs",4000)
    for i in range(3000):wr(R.root+f"Photos/p{i}.jpg",random.randbytes(9000))
    for i in range(3):wr(R.root+f"Photos/v{i}.mov",big*300+bytes([i]))
    cli("add",DB,R.root+"Photos",quiet=True);p=popcli("scan",DB);time.sleep(.6);pull(R);fin(p);cli("need",DB);cli("deleted",DB)
    R.plug();cli("scan",DB);p=popcli("backup",DB,"Ann");time.sleep(1.5);pull(R);fin(p);cli("need",DB);cli("deleted",DB)
    cli("scan",DB);cli("deleted",DB);cli("backup",DB,"Ann");R.plug();cli("scan",DB);cli("backup",DB,"--plugged");cli("need",DB)
    p=popcli("scan",DB,"--bitrot");time.sleep(1);pull(R);fin(p);cli("need",DB);R.plug();cli("scan",DB,"--bitrot")
@step("pull during drive-test, compress, parallel, recover")
def _():
    X=Drive("Xen","ntfs",1500);D["Xen"]=X;cli("drive",DB,X.root,"Xen",quiet=True)
    p=popcli("drive-test",DB,"Xen","write","--yes");time.sleep(1);pull(X);fin(p);X.plug();cli("drive-test",DB,"Xen");cli("drive-test",DB,"Xen","read");cli("drive-test",DB,"Xen","remove")
    p=popcli("compress",DB,"Ann","on");time.sleep(1);pull(D["Ann"]);fin(p);D["Ann"].plug();cli("compress",DB,"Ann");cli("compress",DB,"Ann","on");cli("check",DB,"Ann")
    for i in range(800): wr(S/f"new/n{i}.bin",random.randbytes(200000))
    cli("scan",DB,quiet=True);p=popcli("backup",DB,"--plugged","--parallel");time.sleep(1.5);pull(D["Eve"]);fin(p);cli("need",DB);D["Eve"].plug();cli("backup",DB,"--plugged","--parallel");cli("need",DB)
    p=popcli("recover",D["Ann"].root,"C:/Users/Public/rec.brodalf");time.sleep(.2);pull(D["Ann"]);fin(p);D["Ann"].plug();print(os.path.exists("C:/Users/Public/rec.brodalf"))
    cli("recover",D["Ann"].root,"C:/Users/Public/rec2.brodalf")
@step("subst, share, mounted folder")
def _():
    subprocess.run(["subst","B:","C:\\Users\\Public\\Src\\Docs"]);cli("add",DB,"B:\\");cli("add",DB,"B:\\normal")
    print(ps("New-SmbShare -Name docs -Path C:\\Users\\Public\\Src -FullAccess Everyone|out-null; New-SmbShare -Name ann -Path "+D["Ann"].root+" -FullAccess Everyone|out-null; net use N: \\\\localhost\\docs"))
    cli("add",DB,"N:\\Docs");cli("add",DB,"\\\\localhost\\docs\\Docs");cli("add",DB,"\\\\127.0.0.1\\docs\\Docs\\big")
    cli("drives",DB);cli("backup",DB,"\\\\localhost\\ann\\");cli("drive",DB,"\\\\localhost\\ann\\sub","AnnShare")
    os.makedirs("C:/mnt/eve2",exist_ok=True);print(ps(f"Get-Partition -DriveLetter {D['Eve'].letters[0]} | Add-PartitionAccessPath -AccessPath C:\\mnt\\eve2"))
    cli("status",DB,"Eve");cli("backup",DB,"C:\\mnt\\eve2");
    print(ps(f"Get-Partition -DriveLetter {D['Eve'].letters[0]} | Remove-PartitionAccessPath -AccessPath {D['Eve'].root}"));cli("status",DB,"Eve");wr(S/"mnt.txt","m");cli("backup",DB,"Eve","--scan");cli("backup",DB,"C:\\mnt\\eve2","--scan");cli("drives",DB)
@step("two partitions, clone, vhd in a drive")
def _():
    P=Drive("Pair","ntfs",4000,parts=2);cli("drive",DB,P.roots[0],"PairOne",quiet=True);cli("drive",DB,P.roots[1],"PairTwo");cli("drives",DB);cli("backup",DB,"PairOne","PairTwo");cli("need",DB);cli("sets",DB);P.unplug()
    X=D["Xen"];cli("backup",DB,"Xen");X.unplug();v2=VH/"clone.vhdx";shutil.copy(X.vhd,v2);X.plug()
    print(diskpart([f'select vdisk file="{v2}"',"attach vdisk"]));print(ps("Get-Disk|ft Number,OperationalStatus,OfflineReason,IsOffline; Get-Disk|? IsOffline|Set-Disk -IsOffline $false; Get-Volume|ft"))
    cli("drives",DB);cli("need",DB);cli("backup",DB,"--plugged");cli("check",DB,"Xen")
    diskpart([f'select vdisk file="{v2}"',"detach vdisk"]);cli("check",DB,"Xen");cli("need",DB)
@step("ordinary user")
def _():
    print(ps("net user joe Str0ngPass.99 /add; net localgroup"))
    shutil.copytree(os.path.dirname(CLI),"C:/app",dirs_exist_ok=True)
    wr("C:/Users/Public/joe/docs/a.txt","joe a");wr("C:/Users/Public/joe/docs/closed.txt","joe closed");print(ps("icacls C:\\Users\\Public\\joe /grant joe:F /t; icacls C:\\Users\\Public\\joe\\docs\\closed.txt /deny 'joe:(R)'; icacls C:\\app /grant joe:RX /t | out-null; icacls C:\\Users\\Public\\fam.brodalf /inheritance:r /grant 'joe:R' /grant 'Administrators:F'"))
    Path("C:/Users/Public/joe/run.cmd").write_text("\r\n".join(["cd /d C:\\Users\\Public\\joe","set C=C:\\app\\brodalf-cli.exe","whoami","%C% new j.brodalf docs","%C% scan j.brodalf","%C% drives j.brodalf",f"%C% drive j.brodalf {D['Ann'].root} Joey",f"%C% backup j.brodalf {D['Ann'].root}","%C% need j.brodalf",f"%C% check j.brodalf {D['Ann'].root}","%C% scan j.brodalf --shadow-copy",f"%C% status C:\\Users\\Public\\fam.brodalf","%C% new C:\\Windows\\x.brodalf docs","%C% restore j.brodalf C:\\Windows\\zz","%C% restore j.brodalf back","%C% drives j.brodalf"])+"\r\n")
    print(ps("$p=ConvertTo-SecureString 'Str0ngPass.99' -AsPlainText -Force;$c=New-Object PSCredential('joe',$p);Start-Process cmd -ArgumentList '/c C:\\Users\\Public\\joe\\run.cmd > C:\\Users\\Public\\joe\\out.txt 2>&1' -Credential $c -WorkingDirectory C:\\Users\\Public\\joe -Wait"))
    print(open("C:/Users/Public/joe/out.txt","rb").read().decode("utf8","replace"))
@step("code pages")
def _():
    wr("C:/cp/dócs/Résumé – naïve 日本.txt","x")
    for cp in(437,850,1252,65001,932):
        r=subprocess.run(f'chcp {cp}>nul & "{CLI}" new C:\\cp\\{cp}.brodalf "C:\\cp\\dócs" & "{CLI}" scan C:\\cp\\{cp}.brodalf & "{CLI}" tree C:\\cp\\{cp}.brodalf & "{CLI}" search C:\\cp\\{cp}.brodalf Résumé',shell=True,capture_output=True);print(cp,r.stdout[-700:],r.stderr[-200:])

@step("locked on exFAT root and C: together")
def _():
    X=Drive("ExRoot","exfat",1000);wr(X.root+"Stuff/lock1.bin","ex"*9000);wr("C:/Src2/lockc.bin","c"*9000);wr("C:/Src2/free.txt","f")
    db="C:/Users/Public/two.brodalf";cli("new",db,"C:/Src2",X.root+"Stuff",quiet=True);cli("drive",db,D["Ann"].root,"AnnTwo",quiet=True)
    k=ctypes.windll.kernel32;k.CreateFileW.restype=ctypes.c_void_p
    hs=[k.CreateFileW(p,0xC0000000,0,None,3,0,None) for p in (X.root+"Stuff\\lock1.bin","C:\\Src2\\lockc.bin")]
    cli("scan",db);cli("scan",db,"--shadow-copy");cli("backup",db,"AnnTwo","--shadow-copy","--scan");cli("need",db)
    for h in hs:k.CloseHandle(ctypes.c_void_p(h))
