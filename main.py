from lab import *
import json, shutil, random
bad=[]
def ck(name, ok, more=""):
    print(("ok   " if ok else "FAIL ")+name, "" if ok else more, flush=True)
    if not ok: bad.append(name)
src=Path("C:/work/Docs"); src.mkdir(parents=True)
for i in range(12): (src/f"f{i}.txt").write_bytes(random.randbytes(3000))
host=os.environ["COMPUTERNAME"]
def fresh(name):
    db=f"C:\\work\\{name}.brodalf"; cli("new",db,str(src),quiet=True); cli("option",db,"reserve_mb","1MB",quiet=True); cli("scan",db,quiet=True); return db
def need(db): return cli("need",db)
# ---- a7-2: subst, own shares
for d in ("fold","shr","shr2\\in"): os.makedirs("C:\\"+d,exist_ok=True)
subprocess.run(["subst","R:","C:\\fold"])
print(ps("New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone | Out-Null"))
ex=Drive("Exf","exfat"); print(ps(f"New-SmbShare -Name exs -Path {ex.root} -FullAccess Everyone | Out-Null"))
subprocess.run(["net","use","N:",f"\\\\{host}\\bk"])
ip=ps("(Get-NetIPAddress -AddressFamily IPv4 | ? {$_.IPAddress -notlike '127*'} | select -First 1).IPAddress").strip()
for nm,root in (("subst","R:\\"),("mapped","N:\\in"),("unc",f"\\\\{host}\\bk\\in"),("ip",f"\\\\{ip}\\bk\\in"),("admin",f"\\\\127.0.0.1\\C$\\shr")):
    db=fresh("s_"+nm); c,o=cli("drive",db,root,"One"); ck("a7-2 "+nm+": told it is on the files' disk","on the same disk as your files" in o,o)
    cli("backup",db,"One",quiet=True); c,o=need(db); ck("a7-2 "+nm+": need counts none",c==2 and "12 of 12" in o,o); cli("drives",db)
    shutil.rmtree(Path(root)/"BRODALF")
# ---- a7-3: virtual disks on C:, on D:, nested, on a share
A=Drive("Vault A"); B=Drive("Vault B")
db=fresh("vhd"); c,o=cli("drive",db,A.root,"A"); ck("a7-3 A on the files' disk","on the same disk as your files" in o,o)
c,o=cli("drive",db,B.root,"B"); cli("backup",db,"A","B",quiet=True); c,o=need(db); ck("a7-3 none counts",c==2 and "12 of 12" in o,o); cli("drives",db)
vh=A.root+"inner.vhdx"
diskpart([f'create vdisk file="{vh}" maximum=200 type=expandable',f'select vdisk file="{vh}"',"attach vdisk","create partition primary","format fs=ntfs quick label=Inner","assign letter=J"]); time.sleep(3)
db=fresh("nested"); c,o=cli("drive",db,"J:\\","Inner"); ck("a7-3 nested","on the same disk as your files" in o,o); cli("drives",db)
diskpart([f'create vdisk file="\\\\{host}\\bk\\net.vhdx" maximum=200 type=expandable',f'select vdisk file="\\\\{host}\\bk\\net.vhdx"',"attach vdisk","create partition primary","format fs=ntfs quick label=Net","assign letter=L"]); time.sleep(3)
db=fresh("netvhd"); c,o=cli("drive",db,"L:\\","Net"); ck("a7-3 on a share of this PC","on the same disk as your files" in o,o); cli("drives",db)
diskpart(['create vdisk file="D:\\other.vhdx" maximum=300 type=expandable','select vdisk file="D:\\other.vhdx"',"attach vdisk","create partition primary","format fs=ntfs quick label=Other","assign letter=M"]); time.sleep(3)
db=fresh("dvhd"); c,o=cli("drive",db,"M:\\","Other"); ck("a7-3 on the other disk: not the files' disk","same disk" not in o,o); cli("backup",db,"Other",quiet=True); cli("option",db,"copies","1",quiet=True); cli("drives",db); c,o=cli("sets",db); ck("a7-3 on the other disk counts","100%" in o,o)
c,o=cli("drive",db,"\\\\"+host+"\\exs","ExShare"); ck("exFAT share of this PC","on the same disk as your files" in o,o)
# ---- a7-4: the dirty mark, administrator and ordinary user
F=Drive("Fatty","fat32"); E=Drive("Exo","exfat"); N=Drive("Nt")
db=fresh("dirty")
for d,n in ((F,"F"),(E,"E"),(N,"N")): cli("drive",db,d.root,n,quiet=True)
cli("backup",db,"F","E","N",quiet=True)
c,o=cli("status",db,quiet=True); ck("a7-4 clean: nothing said","not closed properly" not in o,o)
for d in (F,E,N): subprocess.run(["fsutil","dirty","set",d.letters[0]+":"],capture_output=True)
c,o=cli("status",db); ck("a7-4 three marked drives said",o.count("not closed properly")==3,o)
left=next(Path(E.root+"BRODALF").glob("*-*"))/"Docs"/"new.txt.brodalf-tmp"; left.write_bytes(b"half"*100)
(src/"new.txt").write_text("new file"); cli("scan",db,quiet=True)
c,o=cli("backup",db,"E"); ck("a7-4 leftover kept by the backup",left.exists(),o)
c,o=cli("leftovers",db,"E","--remove","--yes"); ck("a7-4 leftover kept by leftovers",left.exists(),o)
ps("net user labuser 'Lab!User2026x' /add"); print(ps("icacls C:\\work /grant 'Everyone:(OI)(CI)F' /T /Q; icacls '"+str(HERE)+"' /grant 'Everyone:(OI)(CI)RX' /T /Q"))
def asuser(*a):
    args=",".join("'"+x.replace("'","''")+"'" for x in a)
    r=ps(f"$p=ConvertTo-SecureString 'Lab!User2026x' -AsPlainText -Force; $c=New-Object System.Management.Automation.PSCredential('labuser',$p); Remove-Item C:\\work\\o.txt,C:\\work\\e.txt -ea 0; Start-Process -Credential $c -WorkingDirectory C:\\work -FilePath C:\\pub\\brodalf-cli.exe -ArgumentList {args} -RedirectStandardOutput C:\\work\\o.txt -RedirectStandardError C:\\work\\e.txt -Wait -NoNewWindow; Get-Content C:\\work\\o.txt,C:\\work\\e.txt")
    print("--- ordinary user:",*a); print(r); return r
os.makedirs("C:\\pub",exist_ok=True); shutil.copy(CLI,"C:\\pub\\brodalf-cli.exe"); print(ps("icacls C:\\pub /grant 'Everyone:(OI)(CI)RX' /T"))
u=asuser("status",db); ck("a7-4 ordinary user told of three",u.count("not closed properly")==3,u)
u=asuser("drives",f"C:\\work\\vhd.brodalf"); ck("a7-3 ordinary user: same disk","on the same disk as your files" in u and "virtual disk file" in u,u)
u=asuser("drives",f"C:\\work\\s_mapped.brodalf")
for d in (F,E,N): ps(f"chkdsk {d.letters[0]}: /f /x")
c,o=cli("status",db,quiet=True); ck("a7-4 checked: nothing said","not closed properly" not in o,o)
# ---- a5-13
T=Drive("Tst",mb=200); db=fresh("test"); cli("drive",db,T.root,"T",quiet=True)
cli("drive-test",db,"T","write"); c,o=cli("drive-test",db,"T","read"); ck("a5-13 not unplugged said","was not unplugged since" in o,o)
cli("drive-test",db,"T","write"); T.unplug(); T.plug(); c,o=cli("drive-test",db,"T","read"); ck("a5-13 unplugged: nothing said","unplugged" not in o,o)
c,o=cli("drive",db,f"\\\\{host}\\bk\\in","Sh"); 
print("\nFAILED:" if bad else "\nALL OK", bad)
