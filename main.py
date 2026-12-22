from common import *
d,e=story()
s=Drive("Stick",fs="fat32",mb=300)
a=App(DB,wait=6); 
def start():
    print(idle(a)); 
    for h in tops(a): print("AT START",dtext(h),uiatext(a,h)); snap(a,"00-start-dialog",h)
    a.shot("00-start"); closeall(a); print(a.texts())
step(start)
def tabs(pre):
    for n in range(1,7): tab(a,n); snap(a,f"{pre}-tab{n}"); clip(a.win.handle,f"{pre}-tab{n}")
def menu_walk():
    for i,(p,id,grey) in enumerate(menulist(a)):
        print(f"\n--- {i} {p} id={id} grey={grey}")
        l=p.replace("&","")
        if grey or any(k in l for k in("Exit","Language","Appearance","Stop the","Back up to every","Close database","Scan now","Show the app","Show saved","View > Files","Open the last")): continue
        cmd(a,id,f"m{i:02d}")
        if not a.alive(): print("DIED"); return
        idle(a,40)
    print(a.texts())
size(a,1500,960,40,20)
step(tabs,"mid")
win32gui.ShowWindow(a.win.handle,win32con.SW_MAXIMIZE); time.sleep(1); step(tabs,"max")
size(a,100,100); step(tabs,"min")
size(a,1920,100); step(tabs,"wide")
size(a,1500,960,40,20); tab(a,1)
step(menu_walk)
def keysonly():
    tab(a,1); 
    for i in range(30):
        a.keys("{TAB}")
        t=U.GetWindowThreadProcessId(a.win.handle,None)
        class G(ctypes.Structure): _fields_=[("cb",wintypes.DWORD),("fl",wintypes.DWORD),("act",wintypes.HWND),("foc",wintypes.HWND),("c",wintypes.HWND),("m",wintypes.HWND),("mv",wintypes.HWND),("car",wintypes.HWND),("r",wintypes.RECT)]
        g=G(cb=ctypes.sizeof(G)); U.GetGUIThreadInfo(t,ctypes.byref(g))
        h=g.foc; print("focus",h and (win32gui.GetClassName(h),wtext(h)[:60],win32gui.GetWindowRect(h)))
        if i in(3,8,14): snap(a,f"focus{i}")
step(keysonly)
a.shot("99-end"); a.close(); print("rc",a.p.poll())
print(ps("Get-Content $env:LOCALAPPDATA\\BRODALF\\brodalf.log -Tail 60"))
