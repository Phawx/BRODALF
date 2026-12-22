from kit import *
from datetime import datetime
ps("Set-TimeZone -Id 'Eastern Standard Time'"); ps("Stop-Service w32time -Force")
R,B=base(120,14,rmb=2500,bmb=2500,backup=False); D=W+r"\Documents"; T=Drive("Third",mb=2500); cli("drive",DB,T.root,"Third",quiet=True)
os.utime(D+r"\y0\doc 000.txt",(1784550000,1784550000)); print("July file:",ps(f"(Get-Item '{D}\\y0\\doc 000.txt').LastWriteTime.ToString()"))
REAL=time.time(); M0=time.monotonic()
def day(n):
    t=datetime.fromtimestamp(REAL+(time.monotonic()-M0)+n*86400); ps(f"Set-Date -Date '{t:%Y-%m-%d %H:%M:%S}' | Out-Null"); print("DAY",n,ps("Get-Date").strip())
a=A(DB); a.maxi(); a.idle()
def big():
    b=[c for c in a.win.descendants(class_name="Button") if c.control_id()==125][0]; print("BIG",repr(b.window_text())); b.click(); time.sleep(1)
def pull():
    a.allback() if False else a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1.0); a.see("a-0"); B.unplug()
    for i in range(3): time.sleep(.7); a.shot(f"a-{i+1}")
    a.idle(); a.see("a-end"); a.clear(); a.see("a-after"); a.tab(3); a.see("a-local"); B.plug(); time.sleep(4); a.see("a-replug"); a.clear()
    try: a.button("Back up to Blue again")
    except Exception as e: print(e); a.allback()
    a.idle(); a.see("a-again"); a.clear()
def check():
    a.tab(3); a.row(237,"Third"); a.button("Check every copy"); a.press("Check every",quiet=True,wait=.1); time.sleep(.3); print("busy",a.busy()); T.unplug(); a.idle(); a.see("b-pull"); a.clear(); T.plug(); time.sleep(4); a.clear()
    try: a.tab(1); [b for b in a.win.descendants(class_name="Button") if b.window_text().replace("&","").startswith("Check drive")][0].click_input(); time.sleep(1); a.shot("b-menu"); a.keys("{ESC}{ESC}")
    except Exception as e: print(e)
def tz():
    a.sel("Documents","y0"); a.row(129,"doc 000"); a.det(); a.shot("c-tz"); cli("history",DB,D+r"\y0\doc 000.txt"); cli("status",DB)
def old():
    a.scan(); a.allback(); a.clear(); a.see("d-now"); put(D+r"\later.docx",b"q"*50000); day(2); time.sleep(75); a.shot("d-left-open"); a.see("d-open"); put(D+r"\y0\doc 001.txt",b"new"*400)
    a.tab(3); a.see("d-local"); a.tab(2); a.see("d-next"); a.tab(1)
    big(); a.see("d-big"); a.clear(); a.idle(); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1); a.see("d-every"); a.press("Back up without",quiet=True); a.idle(); a.see("d-every-end"); a.clear(); cli("need",DB); cli("at-risk",DB)
for f in(pull,check,tz,old):
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill(); day(0)
