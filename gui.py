from lab import *
import traceback, hashlib, os, shutil, random, csv, io, json
S={"n":0,"a":None}
def sha(p): return hashlib.sha256(open(p,'rb').read()).hexdigest()
def tree(r):
    o={}
    for d,_,fs in os.walk("\\\\?\\"+r):
        for f in fs:
            p=os.path.join(d,f)
            try: o[os.path.relpath(p,"\\\\?\\"+r)]=sha(p)
            except Exception as e: o[os.path.relpath(p,"\\\\?\\"+r)]='ERR '+str(e)
    return o
def shot(tag): S["n"]+=1; S["a"].shot(f"{S['n']:03d}-{tag}"[:60].replace("?","").replace(":","").replace("/","").replace('"',""))
def uiadump(w):
    try: return [(c.element_info.control_type,c.window_text()[:600]) for c in S["a"].uia(w).descendants() if c.window_text() and c.element_info.control_type in("Text","Button","Hyperlink","CheckBox","RadioButton","Edit","ListItem")][:45]
    except Exception as e: return repr(e)
def press(w,t):
    """a button, link, choice of dialog w whose text starts with t"""
    for c in w.descendants():
        if c.class_name()=="Button" and c.is_visible() and c.is_enabled() and c.window_text().replace("&","").startswith(t): c.click(); return True
    try: cs=S["a"].uia(w).descendants()
    except Exception: return False
    for c in cs:
        if c.element_info.control_type in("Button","Hyperlink","RadioButton","CheckBox") and c.window_text().replace("&","").startswith(t) and c.is_enabled():
            try: c.invoke()
            except Exception: c.click_input()
            return True
    return False
def job():
    a=S["a"]
    for c in a.win.descendants(class_name="Button"):
        if c.is_visible() and c.is_enabled() and c.window_text().replace("&","").startswith("Stop"): return True
    return False
def log(): 
    a=S["a"]
    for c in a.win.descendants(class_name="Edit"):
        if c.control_id()==102: return c.window_text()
    return ""
def settle(answers=(),secs=40,tag="dlg",calm=2.5):
    """answers the dialogs that come up; answers: list of (text in the dialog or '', button) tried in order"""
    a=S["a"]; end=time.time()+secs; quiet=time.time(); n=0
    while time.time()<end:
        if not a.alive(): print("APP GONE"); return False
        ds=[w for w in a.dialogs() if w.class_name() not in("tooltips_class32",) and w.window_text()+w.class_name()!="#32768"]
        if ds:
            quiet=time.time(); w=ds[0]; time.sleep(.6); u=uiadump(w); print(f"DIALOG {w.window_text()!r}: {u}"); shot(tag+"-"+w.window_text()[:25]); s=str(u)+w.window_text(); hit=False
            for has,b in answers:
                if has in s and press(w,b): print("   -> pressed",b); hit=True; break
            n+=1
            if not hit:
                print("   -> NO ANSWER, Esc"); 
                if n>12: print("giving up"); return False
                try: w.set_focus()
                except Exception: pass
                a.keys("{ESC}")
            time.sleep(1.2)
        elif job(): quiet=time.time(); time.sleep(.3)
        elif time.time()-quiet>calm: break
        else: time.sleep(.3)
    else: print("settle: time is up")
    return True
def pick(path):
    """answers the open folder dialog"""
    a=S["a"]; w=[x for x in a.dialogs() if x.class_name()=="#32770" and any(c.control_id()==1152 for c in x.descendants(class_name="Edit"))][0]
    e=[c for c in w.descendants(class_name="Edit") if c.control_id()==1152][0]; e.set_edit_text(path); time.sleep(.5); press(w,"Choose this folder"); time.sleep(1.5)
def step(tag,fn=None,answers=(),secs=60,texts=False):
    print("\n=====",tag,time.strftime('%H:%M:%S')); l0=len(log()) if S["a"] and S["a"].alive() else 0
    try:
        if fn: fn()
        time.sleep(.8); settle(answers,secs,tag)
    except Exception: traceback.print_exc(file=sys.stdout)
    try:
        shot(tag); print("LOG+",log()[l0:])
        if texts: print(S["a"].texts())
    except Exception: traceback.print_exc(file=sys.stdout)
def openapp(db=None,wait=3): S["a"]=App(db,wait); return S["a"]
