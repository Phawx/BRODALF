from kit import *
import threading
R,B=base(120,40,rmb=2400,bmb=2400); D=W+r"\Documents"; S=src(); T0=tree(D)
def op(db=DB):
    global a
    a=A(db); a.maxi(); a.idle()
op()
def realt(d): return {k:v for k,v in tree2(d).items()}
def tree2(d):
    r={}
    for b,ds,fs in os.walk(d):
        ds[:]=[x for x in ds if x!="System Volume Information"]
        for f in fs: p=os.path.join(b,f); r[os.path.relpath(p,d)]=sha(p)
    return r
def destpull():
    F=Drive("Dest",mb=3000); time.sleep(5); a.press("Never ask"); a.tab(6); a.button("Restore everything"); time.sleep(1); 
    a.folder(F.root); threading.Timer(.1,F.unplug).start(); time.sleep(3); a.idle(); a.see("a-1"); a.clear(); a.tab(6); a.see("a-2"); print(a.alltext(271)); F.plug(); time.sleep(5); a.clear(); a.see("a-3"); t=tree2(F.root); print("on dest",len(t),"good",sum(1 for k in t if S.get(k)==t[k]),"tmp",[k for k in t if "tmp" in k])
    print("continue enabled",[c.is_enabled() for c in a.win.descendants(class_name="Button") if c.window_text().startswith("Continue the restore")]); 
    a.button("Restore everything"); a.press("Restore everything",quiet=True); a.folder(F.root); a.see("a-4"); a.press("Restore",quiet=True); a.idle(); a.see("a-5"); a.clear(); cmp(S,tree2(F.root),"S","dest"); F.unplug()
def wiped():
    a.sel("Documents","y0"); a.row(129,"doc 000"); L=B.root[0]; ps(f"Format-Volume -DriveLetter {L} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false"); B.unplug(); time.sleep(2); B.plug(); time.sleep(5); a.press("Not now"); time.sleep(2); a.row(129,"doc 004"); a.det(); a.scan(); a.sel("Documents","y1"); a.row(129,"doc 001"); a.see("b-1"); a.det(); a.det(101); a.sel("Documents"); a.see("b-2"); a.det(); a.menu("View->Status of every drive..."); a.see("b-3"); a.clear(); a.close(); 
    cli("at-risk",DB); cli("versions",DB,"Documents","y1/doc 001.txt"); cli("need",DB); op(); a.see("b-4"); a.clear()
def dbdrive():
    a.close(); E=Drive("Ext",mb=600); shutil.copy(DB,E.root+"ext.brodalf"); op(E.root+"ext.brodalf"); a.clear(); put(D+r"\new.txt",b"new"); E.unplug(); time.sleep(2); a.scan(); a.see("c-1"); a.win.post_message(0x10); time.sleep(3); a.see("c-2"); a.clear(); E.plug(); time.sleep(5); a.see("c-3"); a.clear(); a.see("c-4"); a.win.post_message(0x10); time.sleep(3); print("alive",a.alive()); cli("roots",E.root+"ext.brodalf"); cli("pending",E.root+"ext.brodalf","Red")
def partial():
    global a
    if a.alive(): a.kill()
    op(); a.clear(); n=0
    for b,_,fs in os.walk(D):
        for f in sorted(fs):
            n+=1
            if n%5<4: p=os.path.join(b,f); d=open(p,"rb").read(); open(p,"wb").write(bytes(x^0x5a for x in d)); os.rename(p,p+".locked")
    a.scan(); a.see("d-0"); a.clear(); a.see("d-1")
for f in(destpull,wiped,dbdrive,partial): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
