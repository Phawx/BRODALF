from lab import *
import re, time
from pathlib import Path
N=[0]
def allwins(app):
    from pywinauto import Desktop
    return [w for w in Desktop(backend="uia").windows() if w.process_id()==app.p.pid]
def dump(app,name,full=False):
    N[0]+=1; app.shot(f"{N[0]:02}-{name}")
    for w in allwins(app):
        main=w.handle==app.win.handle
        print(f"--- window {w.window_text()!r} main={main}")
        if main and not full: continue
        seen=[]
        try:
            for c in w.descendants():
                t=c.window_text().strip(); k=c.element_info.control_type
                if t and k in("Text","Button","Hyperlink","CheckBox","RadioButton","Edit","ListItem","DataItem","ComboBox","TreeItem","TabItem","Document") and (k,t) not in seen: seen.append((k,t)); 
        except Exception as e: print("  dump:",e)
        for k,t in seen[:90]: print("   ",k,":",re.sub(r"[A-Z0-9]{4,8}(-[A-Z0-9]{4,8}){4,}","[key]",t)[:900].replace("\r"," ").replace("\n"," / "))
    sys.stdout.flush()
def dlgs(app): return [w for w in allwins(app) if w.handle!=app.win.handle and w.window_text()!=""]
def press(app,*pats,where=None,wait=2):
    ws=[*dlgs(app),*[w for w in allwins(app) if w.handle==app.win.handle]]
    for p in pats:
        for w in ws:
            try: cs=w.descendants()
            except Exception: continue
            for c in cs:
                k=c.element_info.control_type
                if k in("Button","Hyperlink","RadioButton","CheckBox","ListItem","MenuItem","TabItem") and re.search(p,c.window_text().replace("&","")):
                    print(f"* press [{k}] {c.window_text()[:80]!r}",flush=True)
                    try: c.invoke()
                    except Exception:
                        try: c.click_input()
                        except Exception as e: print("  press failed",e); continue
                    time.sleep(wait); return True
    print("* nothing to press for",pats,flush=True); return False
def savedlg(app,path,ok="Save"):
    app.keys("%n"); app.keys("^a"); 
    from pywinauto.keyboard import send_keys
    send_keys(str(path).replace("(","{(}").replace(")","{)}"),with_spaces=True); time.sleep(.5); send_keys("{ENTER}"); time.sleep(3)
def idle(app,sec=60):
    time.sleep(2)
    for _ in range(sec):
        t=" ".join(c.window_text() for c in app.win.descendants() if c.is_visible() and c.class_name()=="Button" and c.is_enabled())
        if "Stop" not in t: return
        time.sleep(1)
def maintext(app):
    return "\n".join("   | "+c.window_text().replace("\r","").replace("\n"," / ")[:700] for c in app.win.descendants() if c.is_visible() and c.window_text().strip() and c.class_name() not in("ComboLBox",))
