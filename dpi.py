import ctypes as C
from ctypes import wintypes as W
u=C.WinDLL("user32")
def paths():
    n=C.c_uint32();m=C.c_uint32(); u.GetDisplayConfigBufferSizes(2,C.byref(n),C.byref(m))
    p=(C.c_ubyte*(72*n.value))(); q=(C.c_ubyte*(64*m.value))()
    r=u.QueryDisplayConfig(2,C.byref(n),p,C.byref(m),q,None)
    out=[]
    for i in range(n.value):
        b=bytes(p[i*72:i*72+72]); out.append((b[0:8],int.from_bytes(b[8:12],"little")))
    return r,out
def set_scale(pct):
    vals=[100,125,150,175,200]
    r,ps=paths()
    if not ps: return ("no paths",r)
    lu,sid=ps[0]
    g=(C.c_int32*8)(-3,32,0,0,0,0,0,0); C.memmove(C.byref(g,8),lu,8); g[4]=sid
    r1=u.DisplayConfigGetDeviceInfo(g); mn,cur,mx=g[5],g[6],g[7]
    rel=vals.index(pct)+mn
    s=(C.c_int32*6)(-4,24,0,0,0,rel); C.memmove(C.byref(s,8),lu,8); s[4]=sid
    r2=u.DisplayConfigSetDeviceInfo(s)
    return dict(get=r1,min=mn,cur=cur,max=mx,set=r2)
