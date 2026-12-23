"""GUI flow helpers on top of b4.py"""
from b4 import *
APP={}
def start(args=(), wait=4):
    p=subprocess.Popen([EXE,*args]); time.sleep(wait); APP["p"]=p; APP["pid"]=p.pid
    m=[x for x in tops(p.pid) if x[1]=="BrodalfMain"]; APP["h"]=m[0][0]; front(m[0][0]); return m[0][0]
def dlg(t=8, not_=()): return wait_dialog(APP["pid"], t, not_)
def look(name):
    """screenshot and every dialog's text"""
    shot(name); say(APP["pid"])
def pick_folder(path):
    time.sleep(1); 
    d=[x for x in tops(APP["pid"]) if x[1]=="#32770"][0]
    typ(path,.6); keys("{ENTER}",1.5)
    if U.IsWindow(d[0]) and U.IsWindowVisible(d[0]) and wtext(d[0])==d[2]: keys("{ENTER}",1.5)
def btn(text, h=None):
    """main window button by text (win32)"""
    h=h or APP["h"]; r=[]
    CB=ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(c,l):
        if U.IsWindowVisible(c) and U.IsWindowEnabled(c) and wtext(c).replace("&","").startswith(text): r.append(c)
        return True
    U.EnumChildWindows(h,CB(cb),0)
    if not r: print("NO BUTTON",text); return False
    b=wintypes.RECT(); U.GetWindowRect(r[0],ctypes.byref(b)); click((b.left+b.right)//2,(b.top+b.bottom)//2); time.sleep(.8); return True
def click(x,y,double=False,right=False):
    from pywinauto import mouse
    (mouse.right_click if right else mouse.double_click if double else mouse.click)(coords=(x,y))
def menu_items():
    """text of an open popup menu"""
    r=[]
    for h,c,t in [(h,c,t) for h,c,t in tops2()] :
        if c=="#32768":
            hm=U.SendMessageW(h,0x01E1,0,0); n=U.GetMenuItemCount(hm)
            for i in range(n):
                b=ctypes.create_unicode_buffer(500); U.GetMenuStringW(hm,i,b,500,0x400); st=U.GetMenuState(hm,i,0x400)
                r.append(("(grey) " if st&3 else "")+b.value)
    return r
def tops2():
    r=[]
    CB=ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(h,l):
        if U.IsWindowVisible(h):
            c=ctypes.create_unicode_buffer(200); U.GetClassNameW(h,c,200); r.append((h,c.value,wtext(h)))
        return True
    U.EnumWindows(CB(cb),0); return r
def main_text(): print(dump(APP["h"]), flush=True)
def idle(t=60):
    """waits until the job panel says nothing runs"""
    e=time.time()+t
    while time.time()<e:
        s=dump(APP["h"])
        if "Stop" not in [l.split("'")[1] if "'" in l else "" for l in s.splitlines()] : return True
        time.sleep(.5)
    print("still busy"); return False
def quit_app():
    U.PostMessageW(APP["h"],0x10,0,0)
    try: APP["p"].wait(12)
    except Exception: print("did not close"); look("not-closing"); APP["p"].kill()
def wiz_new(folders, db, tag):
    front(APP["h"]); keys("^n",1.5); d=dlg()
    for f in folders:
        press(d[0],"Add"); pick_folder(f)
    look(tag+"-folders"); press(d[0],"Next"); time.sleep(1.5); look(tag+"-saveas")
    typ(db); keys("{ENTER}",4); look(tag+"-created"); idle(); time.sleep(1); look(tag+"-scanned"); main_text()
# --- sturdier versions
def cls(h):
    b=ctypes.create_unicode_buffer(200); U.GetClassNameW(h,b,200); return b.value
def child(h,cid):
    r=[]
    CB=ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(c,l):
        if U.GetDlgCtrlID(c)==cid and U.IsWindowVisible(c): r.append(c)
        return True
    U.EnumChildWindows(h,CB(cb),0); return r
def picker(path, ok="Choose this folder", edit=1152, t=2.5):
    """fills in the folder (1152) or file (1001) dialog that is up and presses its button"""
    e=time.time()+8; d=None
    while time.time()<e and not d:
        d=[x[0] for x in tops(APP["pid"]) if x[1]=="#32770" and [c for c in child(x[0],edit) ]]; time.sleep(.3)
    if not d: print("NO PICKER"); return
    h=d[0]; time.sleep(.8)
    b=ctypes.create_unicode_buffer(path); c=[c for c in child(h,edit) if cls(c)=="Edit"][0]
    U.SendMessageW(c,0xC,0,b); time.sleep(.3); U.PostMessageW(child(h,1)[0],0xF5,0,0); time.sleep(t)
def pop_menu(text, tag=None, t=6):
    """clicks the item of the open popup menu that holds text"""
    e=time.time()+t
    while time.time()<e:
        for h,c,_ in tops2():
            if c!="#32768": continue
            U.SendMessageW.restype=ctypes.c_void_p; hm=U.SendMessageW(h,0x01E1,0,0); U.SendMessageW.restype=ctypes.c_int
            hm=ctypes.c_void_p(hm); n=U.GetMenuItemCount(hm); its=[]
            for i in range(n):
                b=ctypes.create_unicode_buffer(500); U.GetMenuStringW(hm,i,b,500,0x400); its.append(b.value)
            for i,s in enumerate(its):
                if text in s.replace("&","").replace("\t","  "):
                    print("menu:",its); 
                    if tag: shot(tag)
                    r=wintypes.RECT(); U.GetMenuItemRect(None,hm,i,ctypes.byref(r)); click((r.left+r.right)//2,(r.top+r.bottom)//2); time.sleep(1); return True
        time.sleep(.3)
    print("NO MENU ITEM",text, menu_items()); return False
def set_edit(h,cid,s): U.SendMessageW(child(h,cid)[0],0xC,0,ctypes.create_unicode_buffer(s)); time.sleep(.2)
def answer(tag, answers, n=10, t=5):
    """walks through the dialogs that come up; answers = [(text in the dialog, function(h) or button text)]"""
    for i in range(n):
        d=dlg(t)
        if not d: return
        time.sleep(.6); look(f"{tag}-{i}"); front(d[0]); txt=(dump(d[0])+td(d[0]))
        for k,a in answers:
            if k in txt:
                if callable(a): a(d[0])
                else: press(d[0],a)
                time.sleep(1); break
        else: print("UNANSWERED", wtext(d[0])); keys("{ESC}",1)
def wiz(folders, db, tag, shots=True):
    front(APP["h"]); btn("New database") or keys("^n"); d=dlg()
    if not d: keys("^n",1.5); d=dlg()
    for f in folders:
        U.PostMessageW(child(d[0],1092)[0],0xF5,0,0); picker(f)
        x=[y for y in tops(APP["pid"]) if y[1]=="#32770" and y[0]!=d[0]]
        if x: look(tag+"-refused"); front(x[0][0]); keys("{ENTER}",1)
    look(tag+"-folders"); U.PostMessageW(child(d[0],1)[0],0xF5,0,0); time.sleep(1.5); shot(tag+"-saveas")
    picker(db, edit=1001, t=4); look(tag+"-created"); idle(); time.sleep(1); 
def table(cid, h=None):
    """a list view's rows through UIA"""
    try:
        w=Desktop(backend="uia").window(handle=child(h or APP["h"],cid)[0])
        for it in w.descendants(control_type="ListItem")[:25]+w.descendants(control_type="DataItem")[:25]: print("  |", " | ".join(c.window_text() for c in it.descendants(control_type="Text")) or it.window_text())
    except Exception as e: print("table?",e)
