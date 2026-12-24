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
def dtexts(app):
    r=[]
    from pywinauto import Desktop
    for w in app.dialogs():
        try: u=Desktop(backend="uia").window(handle=w.handle); cs=u.descendants()
        except Exception as e: print("dt",e); continue
        seen=[]
        for c in cs:
            t=(c.window_text() or "").strip(); k=c.element_info.control_type
            if t and k in("Text","Button","Hyperlink","CheckBox","RadioButton","Edit","ListItem","ComboBox","Document") and t not in seen: seen.append(t); r.append((k,t,c))
    return r
def showd(app,name):
    N[0]+=1; app.shot(f"{N[0]:02}-{name}")
    for k,t,c in dtexts(app)[:60]: print("   ",k,":",re.sub(r"[A-Z0-9]{4,8}(-[A-Z0-9]{4,8}){4,}","[key]",t)[:1500].replace("\r"," ").replace("\n"," / "))
    sys.stdout.flush()
def pd(app,*pats,wait=2):
    L=dtexts(app)
    for p in pats:
        for k,t,c in L:
            if k in("Button","Hyperlink","RadioButton","CheckBox") and re.search(p,t.replace("&","")):
                print(f"* press {t[:90]!r}",flush=True)
                try: c.invoke()
                except Exception:
                    try: c.click_input()
                    except Exception as e: print(e); continue
                time.sleep(wait); return t
    print("* none of",pats,"in dialogs",flush=True); return None
def pm(app,text,wait=2):
    for c in app.win.descendants(class_name="Button"):
        if c.is_visible() and c.is_enabled() and re.search(text,c.window_text().replace("&","")): print("* main button",repr(c.window_text())); c.post_message(0x00F5) ; time.sleep(wait); return True
    print("* no main button",text); return False
def mi(app,top,sub,wait=2):
    for m in app.win.menu().items():
        if m.text().replace("&","")==top:
            for i in m.sub_menu().items():
                if i.text().replace("&","").startswith(sub): print("* menu",i.text(),i.is_enabled()); app.win.post_message(0x111,i.item_id(),0); time.sleep(wait); return True
    print("* no menu",top,sub); return False
def idle2(app,sec=90):
    time.sleep(2)
    for _ in range(sec):
        if app.dialogs(): return
        b=[c.window_text() for c in app.win.descendants(class_name="Button") if c.is_visible() and c.is_enabled()]
        if not any(x.replace("&","")=="Stop" for x in b): return
        time.sleep(1)
def talk(app,name,*pats,n=6):
    """answers what it asks, by the first pattern that fits, until it asks no more"""
    for i in range(n):
        idle2(app)
        if not app.dialogs(): break
        showd(app,f"{name}-q{i}")
        if not pd(app,*pats): break
def mt(app,name,n=700):
    N[0]+=1; app.shot(f"{N[0]:02}-{name}")
    for c in app.win.descendants():
        t=c.window_text().strip()
        if c.is_visible() and t and len(t)>14: print("   |",t.replace("\r","").replace("\n"," / ")[-n:])
    sys.stdout.flush()
def folder(app,path):
    from pywinauto.keyboard import send_keys
    time.sleep(1); showd(app,"folderpick"); send_keys(path.replace(" ","{SPACE}"),with_spaces=True); time.sleep(.6); send_keys("{ENTER}"); time.sleep(2)
    for _ in range(2):
        if any(t in("Select Folder","Select folder","Choose this folder") for k,t,c in dtexts(app)): pd(app,r"^Select [Ff]older$|^Choose this folder$")
