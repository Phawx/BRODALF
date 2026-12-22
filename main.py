from kit import *
import winreg
D=W+r"\Documents"; P=W+r"\Photos"
R,B=base(120,4,rmb=3500,bmb=3500)
a=A(DB); a.maxi(); a.idle()
def fmt(d): return subprocess.Popen(["powershell","-NoProfile","-Command",f"Start-Sleep 2; Get-Date; Format-Volume -DriveLetter {d.letters[0]} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false; Get-Date"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,creationflags=0x08000000)
def front():
    a.win.set_focus(); p=fmt(B); print(p.communicate()[0]); time.sleep(1); a.shot("a-0"); time.sleep(66); a.see("a-minute")
def risk():
    a.button("Files at ris"); time.sleep(1); a.see("b-risk"); a.press("Set it up again"); time.sleep(1.5); a.see("b-2"); a.press("Yes, it was",quiet=True); a.press("Set it up again",quiet=True); a.see("b-3"); a.press("Set it up again",quiet=True); a.idle(); a.see("b-end"); a.clear()
def mid():
    for i in range(80): put(P+rf"\video\more{i}.mp4",os.urandom(1<<20)*32)
    a.scan(); a.tab(3); a.row(237,"Blue"); p=fmt(B); a.button("Back up to it"); print(p.communicate()[0]); a.shot("c-0"); a.idle(); a.see("c-end"); a.clear(); a.see("c-after")
def german():
    a.close()
    for l in ("de","es"):
        k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,l)
        for b,_,fs in os.walk(D):
            for f in fs:
                if not f.endswith(".locked"):
                    p=os.path.join(b,f); put(p+".locked",b"x"*999); os.remove(p)
        g=A(DB); g.maxi(); g.idle(); g.shot("d-"+l); g.clear(); g.shot("d2-"+l); g.kill()
for f in(front,risk,mid,german):
    step(f)
    try: a.clear()
    except Exception as e: print(e)
