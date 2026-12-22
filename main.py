from kit import *
from datetime import datetime
ps("Set-TimeZone -Id 'Eastern Standard Time'"); ps("Stop-Service w32time -Force")
D=W+r"\Documents"; P=W+r"\Photos"
files(120,14); J=D+r"\y0\doc 000.txt"; os.utime(J,(1784550000,1784550000))
_f=files
def files(*a): _f(*a); os.utime(J,(1784550000,1784550000))
import kit; kit.files=files
R,B=base(120,14,rmb=2500,bmb=2500)
print("July file:",ps(f"(Get-Item '{J}').LastWriteTime.ToString()")); cli("versions",DB,J); cli("tree",DB)
REAL=time.time(); M0=time.monotonic()
def day(n):
    t=datetime.fromtimestamp(REAL+(time.monotonic()-M0)+n*86400); ps(f"Set-Date -Date '{t:%Y-%m-%d %H:%M:%S}' | Out-Null"); print("DAY",n,ps("Get-Date").strip())
a=A(DB); a.maxi(); a.idle()
def big():
    b=[c for c in a.win.descendants(class_name="Button") if c.control_id()==125][0]; print("BIG",repr(b.window_text())); b.click(); time.sleep(1)
def tz(): a.sel("Documents","y0"); a.row(129,"doc 000"); a.det(); a.shot("a-tz")
def checkmenu():
    a.tab(3); a.row(237,"Red"); a.button("Check every copy"); a.press("Check every",quiet=True); a.idle(); a.clear()
    for i in range(3): put(P+rf"\2024\extra{i}.jpg",b"%d"%i*5000)
    a.scan(); a.allback(); a.clear(); a.tab(1)
    [b for b in a.win.descendants(class_name="Button") if b.window_text().replace("&","").startswith("Check drive")][0].click_input(); time.sleep(1); a.shot("b-menu"); a.keys("{ESC}{ESC}")
def old():
    put(D+r"\known.docx",b"k"*50000); a.scan(); put(D+r"\later.docx",b"q"*50000); day(2); time.sleep(70); a.see("c-open"); big(); a.see("c-big"); a.press("Back up without",quiet=True); a.idle(); a.see("c-end"); a.clear()
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1); a.see("c-every"); a.press("Scan first",quiet=True); a.idle(); a.see("c-every-end"); a.clear()
def midformat():
    for i in range(12): put(P+rf"\video\more{i}.mp4",os.urandom(1<<20)*32)
    a.scan(); a.tab(3); a.row(237,"Blue"); a.button("Back up to it"); time.sleep(.6); print("busy",a.busy()); print(ps(f"Format-Volume -DriveLetter {B.letters[0]} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false")[-200:]); a.idle(); a.see("d-end"); a.clear(); a.see("d-after")
def risk():
    a.button("Files at ris"); time.sleep(1); a.see("e-risk"); a.press("Set it up again"); time.sleep(1.5); a.see("e-2"); a.clear()
def ransom():
    for b,_,fs in os.walk(D):
        for f in fs:
            p=os.path.join(b,f); d=open(p,"rb").read(); put(p+".locked",bytes(x^0x5a for x in d)); os.remove(p)
    for i in range(60): put(P+rf"\2024\IMG_{i:04}.jpg",os.urandom(200000))
    for b,_,fs in os.walk(P):
        for f in fs: put(os.path.join(b,f),os.urandom(60000))
    a.scan(); a.clear(); a.see("f-window")
    a.button("Review"); time.sleep(1.5); a.see("f-review"); a.press("Restore all of these"); time.sleep(1); a.folder(out("undo")); time.sleep(2); a.see("f-restore"); a.press("Restore",quiet=True); a.idle(); a.see("f-restored"); a.clear(); a.see("f-panel")
    print("undone",len(tree(W+r"\out\undo")))
    try: a.button("Restore it"); time.sleep(1); a.see("f-root")
    except Exception as e: print(e)
    a.clear()
for f in(tz,checkmenu,old,midformat,risk,ransom):
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill(); day(0); cli("need",DB); cli("at-risk",DB); cli("restore",DB,out("undo2"),"--changed"); cli("roots",DB)
