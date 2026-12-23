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
