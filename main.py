from lab import *
import time
P=str(HERE/"probe.exe")
import shutil
pub=Path("C:/pub"); pub.mkdir(exist_ok=True); shutil.copy(P,pub/"probe.exe")
print(ps("icacls C:\\pub /grant 'Everyone:(OI)(CI)F'"))
def run(*a):
    r=subprocess.run([str(pub/"probe.exe"),*a],capture_output=True); print(r.stdout.decode("utf-8","replace"),r.stderr.decode("utf-8","replace"))
print(ps("net user labuser 'Lab!User2026x' /add; Get-LocalGroupMember Administrators; whoami /groups"))
def asuser(*a):
    args=",".join("'"+x+"'" for x in a)
    print("--- as ordinary user:",a)
    print(ps(f"$p=ConvertTo-SecureString 'Lab!User2026x' -AsPlainText -Force; $c=New-Object System.Management.Automation.PSCredential('labuser',$p); Remove-Item C:\\pub\\o.txt,C:\\pub\\e.txt -ea 0; Start-Process -Credential $c -WorkingDirectory C:\\pub -FilePath C:\\pub\\probe.exe -ArgumentList {args} -RedirectStandardOutput C:\\pub\\o.txt -RedirectStandardError C:\\pub\\e.txt -Wait -NoNewWindow; Get-Content C:\\pub\\o.txt,C:\\pub\\e.txt"))
print(ps("Get-Disk|ft -auto Number,FriendlyName,SerialNumber,BusType,Size; Get-Volume|ft -auto"))
A=Drive("Alpha"); B=Drive("Beta","exfat"); F=Drive("Fatty","fat32")
# nested
vh=A.root+"inner.vhdx"
diskpart([f'create vdisk file="{vh}" maximum=300 type=expandable',f'select vdisk file="{vh}"',"attach vdisk","create partition primary","format fs=ntfs quick label=Inner","assign letter=J"])
time.sleep(3)
os.makedirs("C:/shr/in",exist_ok=True)
print(ps("New-SmbShare -Name labshr -Path C:\\shr -FullAccess Everyone; New-SmbShare -Name labex -Path "+B.root+" -FullAccess Everyone; New-SmbShare -Name labfat -Path "+F.root+" -FullAccess Everyone"))
host=os.environ["COMPUTERNAME"]
subprocess.run(["subst","K:","C:\\shr"]); 
vs="C:/shr/onshare.vhdx"
run("C:\\",A.root,B.root,"J:\\","K:\\")
run(f"\\\\{host}\\labshr\\in","\\\\localhost\\labshr","\\\\127.0.0.1\\C$\\shr",f"\\\\{host}\\labex",f"\\\\{host}\\labfat")
for d in (A,B,F): print(subprocess.run(["fsutil","dirty","set",d.letters[0]+":"],capture_output=True,text=True).stdout)
run(A.root,B.root,F.root)
asuser("C:\\",A.root,B.root,F.root,"J:\\",f"\\\\{host}\\labshr\\in",f"\\\\{host}\\labex")
B.unplug(); time.sleep(2); B.plug(); run(B.root); time.sleep(3); run(B.root)
# vhdx on a share, attached through it
try:
    diskpart([f'create vdisk file="\\\\{host}\\labshr\\net.vhdx" maximum=300 type=expandable',f'select vdisk file="\\\\{host}\\labshr\\net.vhdx"',"attach vdisk","create partition primary","format fs=ntfs quick label=Net","assign letter=L"])
    time.sleep(3); run("L:\\")
except Exception as e: print("net vhd",e)
print(ps("reg query HKLM\\SYSTEM\\CurrentControlSet\\Services\\LanmanServer\\Shares"))
