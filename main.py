from kit import *
P=W+r"\Photos"
R,B=base(120,4,rmb=5500,bmb=5500)
a=A(DB); a.maxi(); a.idle()
def fmt(d,s): return subprocess.Popen(["powershell","-NoProfile","-Command",f"Start-Sleep {s}; Get-Date -Format HH:mm:ss; $r=Format-Volume -DriveLetter {d.letters[0]} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false 2>&1; $r.FileSystemLabel; Get-Date -Format HH:mm:ss"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,creationflags=0x08000000)
def mid():
    for i in range(110): put(P+rf"\video\more{i}.mp4",os.urandom(1<<20)*32)
    a.scan(); a.tab(3); a.row(237,"Blue"); p=fmt(B,2); a.button("Back up to it"); print(p.communicate()[0]); print("busy",a.busy()); a.shot("c-0"); a.idle(t=300); a.see("c-end",30); a.clear(); a.see("c-after",30)
    try: a.button("Set it up again"); time.sleep(1); a.see("c-again")
    except Exception as e: print(e)
def multi():
    a.clear(); p=fmt(R,3); a.menu("Tools->Back up to every plugged-in drive"); print(p.communicate()[0]); a.idle(t=300); a.see("d-end")
step(mid); a.clear(); step(multi)
