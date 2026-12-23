from t import *
random.seed(8);big=random.randbytes(1<<20)
W=Path("C:/work");DB="C:/work/fam.brodalf";S=W/"Docs"
def joe(lines,tag):
    p=W/f"{tag}.cmd";p.write_text("\r\n".join(["@echo on","cd /d C:\\work","set BRODALF_TEST_IMAGE_AS_DISK=1","set C=C:\\app\\brodalf-cli.exe"]+lines)+"\r\n")
    ps("icacls C:\\work /grant joe:F /t /q")
    ps(f"$p=ConvertTo-SecureString 'Str0ngPass.99' -AsPlainText -Force;$c=New-Object PSCredential('joe',$p);Start-Process cmd -ArgumentList '/c C:\\work\\{tag}.cmd > C:\\work\\{tag}.txt 2>&1' -Credential $c -WorkingDirectory C:\\work -Wait")
    print(f"--- as joe {tag}\n"+(W/f"{tag}.txt").read_bytes().decode("utf8","replace"))
@step("admin then ordinary user")
def _():
    for i in range(80):wr(S/f"f{i}.txt",random.randbytes(3000))
    shutil.copytree(os.path.dirname(CLI),"C:/app",dirs_exist_ok=True);print(ps("net user joe Str0ngPass.99 /add; icacls C:\\work /grant joe:F /t /q; Get-Disk|ft Number,FriendlyName,SerialNumber,Size"))
    A=Drive("Ann","ntfs",1500);B=Drive("Bob","exfat",1500);os.makedirs("D:/bak",exist_ok=True);ps(f"icacls {A.root} /grant joe:F /t; icacls D:\\bak /grant joe:F /t")
    cli("new",DB,S,quiet=True);cli("scan",DB,quiet=True)
    for r,n in((A.root,"Ann"),(B.root,"Bob"),("D:\\bak","Dee")):cli("drive",DB,r,n)
    cli("backup",DB,"--plugged");cli("drives",DB);cli("need",DB)
    joe(["%C% drives fam.brodalf","%C% need fam.brodalf","%C% status fam.brodalf","echo x> Docs\\joe.txt","%C% backup fam.brodalf --plugged --scan","%C% need fam.brodalf"],"j1")
    cli("need",DB);cli("drives",DB);cli("backup",DB,"--plugged");joe(["%C% need fam.brodalf","%C% drives fam.brodalf"],"j2")
@step("drive set up by ordinary user, then admin")
def _():
    A=Drive("Cat","ntfs",1500);ps(f"icacls {A.root} /grant joe:F /t")
    joe(["%C% new j.brodalf Docs","%C% scan j.brodalf",f"%C% drive j.brodalf {A.root} Cat","%C% drive j.brodalf D:\\bak Dee","%C% backup j.brodalf --plugged","%C% need j.brodalf","%C% drives j.brodalf"],"j3")
    cli("need","C:/work/j.brodalf");cli("scan","C:/work/j.brodalf","--shadow-copy");cli("backup","C:/work/j.brodalf","--plugged");cli("drives","C:/work/j.brodalf");joe(["%C% need j.brodalf","%C% status j.brodalf"],"j4")
free=lambda r:shutil.disk_usage(r).free/1e6
@step("room on a compressed drive")
def _():
    for i in range(4):
        with open(LP(W/f"Vid/v{i}.bin") if (W/"Vid").exists() or not os.makedirs(W/"Vid") else "", "wb") as f:
            for k in range(400):f.write(big[k:]+big[:k])
    X=Drive("Zip","ntfs",4000);db="C:/work/z.brodalf";cli("new",db,W/"Vid",quiet=True);cli("scan",db,quiet=True);cli("drive",db,X.root,"Zip",quiet=True);cli("compress",db,"Zip","on")
    print("free before",free(X.root));cli("preview",db,"Zip");cli("backup",db,"Zip");print("free after",free(X.root));print(ps(f"Get-ChildItem -Recurse -Force -File {X.root} | ft Length,FullName -auto -wrap; cmd /c compact /s:{X.root}BRODALF"))
    X.unplug();X.plug();print("free after replug",free(X.root));print(ps(f"fsutil volume allocationreport {X.letters[0]}:"))
    Y=Drive("Plain","ntfs",4000);cli("drive",db,Y.root,"Plain",quiet=True);print("plain free before",free(Y.root));cli("backup",db,"Plain");print("free after",free(Y.root))
    q=X.root+"byhand";os.makedirs(q);subprocess.run(["compact","/c",q],capture_output=True);a=free(X.root);shutil.copyfile(W/"Vid/v0.bin",q+"\\v0.bin");print("by hand into compressed folder took",a-free(X.root))
@step("small files on fat32/exfat vs robocopy")
def _():
    src="C:/work/Many"
    for i in range(10000):wr(f"{src}/d{i%50}/{i}.bin",random.randbytes(6000))
    db="C:/work/m.brodalf";tcli("new",db,src,show=0);tcli("scan",db,show=0)
    for fs in("ntfs","exfat","fat32"):
        X=Drive("M"+fs,fs,1500)
        t=time.time();subprocess.run(["robocopy",src.replace("/","\\"),X.root+"rob","/E","/NFL","/NDL","/NP","/MT:1"],capture_output=True);a=time.time()-t;X.unplug();X.plug();print(fs,"ROBO",a,"with unplug",time.time()-t)
        tcli("drive",db,X.root,"M"+fs,show=0);tcli("backup",db,"M"+fs,show=0);X.unplug();X.plug();tcli("check",db,"M"+fs,show=0);tcli("restore",db,"C:/work/rr"+fs,"--drive",X.root,show=0);X.unplug()
