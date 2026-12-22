from kit import *
import threading
R,B=base(120,20,rmb=2000,bmb=2000); D=W+r"\Documents"; S=src(); T0=tree(D)
def op(db=DB):
    global a
    a=A(db); a.maxi(); a.idle()
op()
def rot(p):
    st=os.stat(p)
    with open(p,"r+b") as h: h.seek(700); h.write(b"\0ROT\0")
    os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
def bitrot():
    p=W+r"\Photos\2024\IMG_0005.jpg"; rot(p); a.scan(); a.allback(); a.clear(); a.menu("Tools->Check files for damage: read every file again..."); a.see("a-0"); a.press("Check",quiet=True); a.press("Read",quiet=True); a.idle(); a.see("a-1"); a.clear(); a.see("a-2"); a.allback(); a.see("a-3"); a.clear(); a.menu("View->Damaged files (found by the damage check)..."); a.see("a-4")
    for w in a.dialogs():
        for c in w.descendants(class_name="SysListView32"): 
            if c.is_visible() and c.item_count(): c.get_item(0).select()
    time.sleep(.5); a.press("Put the good",quiet=False); a.see("a-5"); a.press("Put",quiet=True); a.idle(); a.see("a-6"); a.clear(); print("fixed",sha(p)==S[r"Photos\2024\IMG_0005.jpg"], [f for f in os.listdir(W+r"\Photos\2024") if "damaged" in f]); a.see("a-7")
def rotdrive():  # damaged on the drive AND on PC (no mtime change), then check+repair must not write bad data
    p=W+r"\Photos\2024\IMG_0007.jpg"; rot(p); damage_(R,("IMG_0007.jpg",)); a.tab(3); a.row(237,"Red"); a.button("Check every copy"); a.press("Check every",quiet=True); a.idle(); a.see("b-0"); a.press("Back up to Red",quiet=True); a.idle(); a.see("b-1"); a.clear(); a.see("b-2")
    for d in(R,B): print(d.label,[(k,sha(d.root+k)==S[r"Photos\2024\IMG_0007.jpg"]) for k in copies(d) if "IMG_0007" in k])
def delback():
    a.clear(); os.remove(D+r"\y1\doc 001.txt"); os.remove(D+r"\y1\doc 005.txt"); a.scan(); a.see("c-0"); a.clear(); a.sel("Documents","y1"); a.row(129,"doc 001"); a.menu("Tools->Restore what is selected..."); a.see("c-1"); a.press("Put it back") or a.press("Back where"); a.idle(); a.see("c-2"); a.press("Put",quiet=True); a.idle(); a.clear(); print("back",os.path.exists(D+r"\y1\doc 001.txt")); 
    a.menu("Tools->Restore deleted files..."); 
    for w in a.dialogs():
        for c in w.descendants(class_name="SysListView32"):
            if c.is_visible() and c.item_count(): print(c.item_count(),"deleted"); c.get_item(0).select()
    time.sleep(.5); a.see("c-3"); a.press("Restore"); a.see("c-4"); a.press("Put",quiet=True); a.press("Back",quiet=True); a.see("c-5"); a.idle(); a.see("c-6"); a.clear(); print("back",os.path.exists(D+r"\y1\doc 005.txt")); a.scan(); a.see("c-7"); a.clear()
def clone():
    B.unplug(); shutil.copy(B.vhd,str(B.vhd)+".old"); B.plug(); time.sleep(3); put(W+r"\Photos\after.jpg",b"q"*50000); put(D+r"\y0\doc 000.txt",b"after"*900); a.scan(); a.allback(); a.clear(); B.unplug(); shutil.copy(str(B.vhd)+".old",B.vhd); B.plug(); time.sleep(5); a.see("d-0"); a.clear(); a.see("d-1"); a.tab(3); a.row(237,"Blue"); print(a.alltext(238)); a.allback(); a.see("d-2"); a.clear(); a.see("d-3"); print([ (k) for k in copies(B) if "after" in k or "doc 000" in k])
def para():
    for i in range(12): put(rf"{W}\Photos\more\m{i}.mp4",os.urandom(1<<20)*32)
    a.scan(); a.clear(); a.menu("Tools->Settings..."); a.see("e-0"); a.press("Several"); a.press("OK"); a.press("Yes",quiet=True); a.press("Back up to several",quiet=True); a.see("e-0b"); a.clear(); threading.Timer(1.2,B.unplug).start(); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1.8); a.see("e-1"); a.idle(); a.see("e-2"); a.clear(); a.see("e-3")
for f in(bitrot,rotdrive,delback,clone,para): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
