from common import *
IDS=[716,718,703,723,724,717,725,719,726,715,702,732,707,787,788,714,727,722,762,705,759,729]
d,e=story()
small=Drive("Klein",fs="exfat",mb=600); cli("drive",DB,small.root,"Klein","--location","Schublade")
cli("backup",DB,small.root)
cli("verify",DB,d.root,quiet=True)
# damage one copy on Blue WD and check it
import glob
vic=[p for p in glob.glob(d.root+"BRODALF/**/Letter 05.docx",recursive=True)]
print(vic[:2])
if vic: b=open(vic[0],"r+b"); st=os.stat(vic[0]); b.seek(10); b.write(b"XXXX"); b.close(); os.utime(vic[0],ns=(st.st_atime_ns,st.st_mtime_ns))
cli("verify",DB,d.root)
def nodb(lang):
    reg(Language=lang,LastTab=0); a=App(None,wait=3); showtops(a,f"{lang}-nodb"); closeall(a); snap(a,f"{lang}-nodb"); a.close()
def one(tag,lang,theme,sizes,dialogs=True):
    reg(Language=lang,Appearance=theme,LastTab=0)
    a=App(DB,wait=5); idle(a); time.sleep(1); showtops(a,tag+"-start"); closeall(a)
    if lang!="en" and dialogs: print("\n".join(p for p,i,g in menulist(a)))
    for sn,(w,h) in sizes.items():
        size(a,w,h,0,0)
        for n in range(1,7): tab(a,n); snap(a,f"{tag}-{sn}-t{n}"); clip(a.win.handle,f"{tag}-{sn}-t{n}")
    if dialogs:
        size(a,1400,900,0,0); tab(a,1)
        for i in IDS: print("--",i); cmd(a,i,f"{tag}-d{i}"); idle(a,20)
        print(loglines(a,25))
    a.close(); time.sleep(1)
for l in("de","es"): step(nodb,l)
step(one,"de100","de",1,{"mid":(1400,900),"min":(100,100)})
step(one,"es100","es",1,{"mid":(1400,900),"min":(100,100)})
step(scale,2); print("dpi now",mondpi())
step(one,"de150","de",2,{"max":(1920,1040),"min":(100,100)})
step(scale,4); print("dpi now",mondpi())
step(one,"es200","es",2,{"max":(1920,1040)},False)
step(one,"en200","en",1,{"max":(1920,1040)},True)
step(scale,1); print("dpi now",mondpi())
step(one,"en125","en",2,{"mid":(1400,900)},True)
# live change
def live():
    reg(Language="en",Appearance=1); a=App(DB,wait=5); size(a,1400,900,0,0); scale(3); a.shot("live-175"); scale(0); a.shot("live-100"); 
    cmd(a,707,"live-set",keep=True); scale(2); a.shot("live-set-150"); closeall(a); scale(0)
    cmd(a,765,"to-dark",keep=True); time.sleep(1); snap(a,"live-dark"); cmd(a,764,"to-light",keep=True); 
    # high contrast on
    class HC(ctypes.Structure): _fields_=[("cb",wintypes.UINT),("f",wintypes.DWORD),("s",wintypes.LPWSTR)]
    hc=HC(ctypes.sizeof(HC),1|0x1000 if False else 1,None); print("hc",U.SystemParametersInfoW(0x43,ctypes.sizeof(hc),ctypes.byref(hc),3)); time.sleep(6)
    for n in (1,2,3,5): tab(a,n); a.shot(f"hc-t{n}")
    cmd(a,707,"hc-set"); cmd(a,703,"hc-risk"); cmd(a,787,"hc-legend"); a.close()
    b=App(DB,wait=5); tab(b,1); b.shot("hc-new-t1"); tab(b,3); b.shot("hc-new-t3"); b.close()
    hc=HC(ctypes.sizeof(HC),0,None); U.SystemParametersInfoW(0x43,ctypes.sizeof(hc),ctypes.byref(hc),3)
step(live)
