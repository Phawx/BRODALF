from flow import *
import winreg, sys
class LUID(ctypes.Structure): _fields_=[("l",wintypes.DWORD),("h",wintypes.LONG)]
class HDR(ctypes.Structure): _fields_=[("type",ctypes.c_int),("size",ctypes.c_uint),("adapter",LUID),("id",ctypes.c_uint)]
class GETDPI(ctypes.Structure): _fields_=[("h",HDR),("mn",ctypes.c_int),("cur",ctypes.c_int),("mx",ctypes.c_int)]
class SETDPI(ctypes.Structure): _fields_=[("h",HDR),("rel",ctypes.c_int)]
def _src():
    np,nm=ctypes.c_uint(),ctypes.c_uint(); U.GetDisplayConfigBufferSizes(2,ctypes.byref(np),ctypes.byref(nm))
    P=(ctypes.c_byte*(72*np.value))(); M=(ctypes.c_byte*(64*nm.value))()
    e=U.QueryDisplayConfig(2,ctypes.byref(np),P,ctypes.byref(nm),M,None)
    l=LUID.from_buffer_copy(bytes(P)[0:8]); i=int.from_bytes(bytes(P)[8:12],"little"); return l,i,e
SC=[100,125,150,175,200,225,250,300,350,400,450,500]
def scale(pct):
    l,i,e=_src(); g=GETDPI(); g.h=HDR(-3,ctypes.sizeof(g),l,i); r=U.DisplayConfigGetDeviceInfo(ctypes.byref(g))
    rec=-g.mn; s=SETDPI(); s.h=HDR(-4,ctypes.sizeof(s),l,i); s.rel=SC.index(pct)-rec
    r2=U.DisplayConfigSetDeviceInfo(ctypes.byref(s)); time.sleep(2); g=GETDPI(); g.h=HDR(-3,ctypes.sizeof(g),l,i); U.DisplayConfigGetDeviceInfo(ctypes.byref(g))
    print("scale",pct,"get",r,"set",r2,"rel now",g.cur,"min",g.mn,"max",g.mx,flush=True)
def lang(code): 
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,code)
def theme(v):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Appearance",0,winreg.REG_DWORD,v)
G=ctypes.windll.gdi32
G.CreateFontW.restype=ctypes.c_void_p; U.GetDC.restype=ctypes.c_void_p; G.SelectObject.argtypes=[ctypes.c_void_p,ctypes.c_void_p]; U.DrawTextW.argtypes=[ctypes.c_void_p,ctypes.c_wchar_p,ctypes.c_int,ctypes.c_void_p,ctypes.c_uint]
def tight(h):
    """texts that do not fit their control, in a dialog drawn with Segoe UI 9"""
    dpi=U.GetDpiForWindow(h); dc=U.GetDC(None); f=G.CreateFontW(-round(9*dpi/72),0,0,0,400,0,0,0,1,0,0,5,0,"Segoe UI"); G.SelectObject(dc,f)
    CB=ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM); R=[]
    def cb(c,l):
        if not U.IsWindowVisible(c): return True
        b=ctypes.create_unicode_buffer(200); U.GetClassNameW(c,b,200); t=wtext(c); b=b.value
        if b not in("Static","Button") or not t: return True
        r=wintypes.RECT(); U.GetClientRect(c,ctypes.byref(r)); W,H=r.right,r.bottom; st=U.GetWindowLongW(c,-16)
        m=wintypes.RECT(0,0,W if b=="Static" else 10000,0)
        if b=="Button":
            ty=st&0xF
            if ty in(7,): return True
            pad=0
            if ty in(2,3,4,5,6,9): pad=round(18*dpi/96)
            if st&0x2000: m.right=W-pad; fl=0x410
            else: fl=0x420
            U.DrawTextW(dc,t,-1,ctypes.byref(m),fl)
            if m.right+pad>W or m.bottom>H+1: R.append((U.GetDlgCtrlID(c),b,(W,H),(m.right+pad,m.bottom),t))
        else:
            fl=0x400|(0x10 if (st&0x1f) in(0,1,2) else 0x20)|(0x800 if st&0x80 else 0)
            U.DrawTextW(dc,t,-1,ctypes.byref(m),fl)
            if m.bottom>H+2 or m.right>W: R.append((U.GetDlgCtrlID(c),b,(W,H),(m.right,m.bottom),t))
        return True
    U.EnumChildWindows(h,CB(cb),0); G.DeleteObject(ctypes.c_void_p(f)); return R
def menu_list(h=None):
    h=h or APP["h"]; out=[]
    def go(m,path):
        U.SendMessageW(h,0x117,m,0)
        for i in range(U.GetMenuItemCount(m)):
            b=ctypes.create_unicode_buffer(600); U.GetMenuStringW(m,i,b,600,0x400); s=U.GetSubMenu(m,i); st=U.GetMenuState(m,i,0x400)&3 if not s else 0
            if b.value: out.append((path+" > "+b.value.split("\t")[0].replace("&",""),0 if s else U.GetMenuItemID(m,i),bool(st),b.value))
            if s and len(path)<200: go(s,path+" > "+b.value.replace("&",""))
    U.GetMenu.restype=ctypes.c_void_p; U.GetSubMenu.restype=ctypes.c_void_p; U.GetSubMenu.argtypes=[ctypes.c_void_p,ctypes.c_int]; U.GetMenuItemCount.argtypes=[ctypes.c_void_p]; U.GetMenuStringW.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_wchar_p,ctypes.c_int,ctypes.c_uint]; U.GetMenuState.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_uint]; U.GetMenuItemID.argtypes=[ctypes.c_void_p,ctypes.c_int]; U.SendMessageW.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_void_p,ctypes.c_void_p]
    go(U.GetMenu(h),""); return out
def close_all(n=8):
    for _ in range(n):
        d=[x for x in tops(APP["pid"]) if x[1]=="#32770"]
        if not d: return
        front(d[0][0]); keys("{ESC}",.6)
def open_cmd(cid,name,texts=True):
    U.PostMessageW(APP["h"],0x111,cid,0); d=wait_dialog(APP["pid"],4); time.sleep(.5)
    if not d: print("  (no dialog)",name); return None
    shot(name)
    for h,c,t in tops(APP["pid"]):
        if c=="#32770":
            if texts: print(dump(h))
            r=wintypes.RECT(); U.GetWindowRect(h,ctypes.byref(r)); print("   rect",r.left,r.top,r.right,r.bottom,flush=True)
            for x in tight(h): print("   TIGHT",x,flush=True)
    return d
