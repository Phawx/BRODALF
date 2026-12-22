from kit import *
R,B=base(120,0); D=W+r"\Documents"; S=src(); T0=tree(D)
os.makedirs(r"C:\Users\Public\Moved",exist_ok=True)
def op():
    global a
    a=A(DB); a.maxi(); a.idle()
def moved():
    shutil.move(D,os.path.expanduser(r"~\Documents\MyDocs")); op(); a.see("a-0"); a.clear(); a.see("a-1"); print("a", a.alltext(130))
    a.kill(); 
def moved2():   # moved to a place not searched
    global D2
    src_=os.path.expanduser(r"~\Documents\MyDocs"); shutil.move(src_,r"C:\Elsewhere"); op(); a.see("b-0"); a.press("It is somewhere else"); time.sleep(1); a.folder(W+r"\Photos"); a.see("b-wrong"); a.press("Cancel",quiet=True); a.clear(); a.see("b-1")
    a.menu("Tools->Change where a backup root is..."); a.see("b-2"); a.folder(r"C:\Elsewhere"); a.see("b-3"); a.idle(); a.see("b-4"); a.clear(); a.see("b-5")
def restoreroot():
    shutil.rmtree(r"C:\Elsewhere"); a.scan(); a.see("c-0"); a.press("Restore it from"); a.see("c-1"); a.folder(out("back")); a.see("c-2"); a.press("Restore",quiet=True); a.idle(); a.see("c-3"); a.press("Use",quiet=True) or a.press("Yes",quiet=True); a.see("c-4"); a.idle(); a.see("c-5"); a.clear(); cmp(T0,W+r"\out\back","T0","back")
def badid():
    p=R.root+"BRODALF.media"; print(ps(f"Get-ChildItem -Force {R.root} | ft -a")); q=[os.path.join(b,f) for b,_,fs in os.walk(R.root) for f in fs if f=="BRODALF.media"]; print(q); 
    ps(f"attrib -h -r -s {q[0]}"); open(q[0],"wb").write(b"\0"*60); R.unplug(); time.sleep(2); R.plug(); time.sleep(5); a.see("d-0"); a.clear(); a.see("d-1"); a.button("Set it up") if False else None
    a.allback(); a.see("d-2"); a.clear(); a.cmd(108); a.see("d-3"); a.keys("{ESC}{ESC}")
def nofolder():
    q=[d for d in os.listdir(B.root) if d.startswith("BRODALF")]; print(q); os.rename(B.root+"BRODALF",B.root+"oldbackup"); B.unplug(); time.sleep(2); B.plug(); time.sleep(5); a.see("e-0"); a.clear(); a.see("e-1"); os.rename(B.root+"oldbackup",B.root+"BRODALF"); B.unplug(); time.sleep(2); B.plug(); time.sleep(5); a.see("e-2"); a.clear()
def copiesgone():
    k=[x for x in copies(B) if x.endswith("IMG_0000.jpg")][0]; p=os.path.dirname(B.root+k); shutil.rmtree(p); a.tab(1); a.see("f-0"); a.sel("Photos"); a.menu("Tools->Restore what is selected..."); a.folder(out("ph")); a.see("f-1"); a.press("Restore",quiet=True); a.idle(); a.see("f-2"); a.clear(); cmp(W+r"\Photos",W+r"\out\ph"); a.tab(3); a.row(237,"Blue"); a.button("Check every copy"); a.press("Check every",quiet=True); a.idle(); a.see("f-3"); a.press("Back up to Blue"); a.idle(); a.see("f-4"); a.clear()
def readonly():
    print(ps(f"Set-Partition -DriveLetter {B.root[0]} -IsReadOnly $true")); put(W+r"\Photos\new.jpg",b"n"*5000); a.scan(); a.clear(); a.menu("Tools->Back up to every plugged-in drive"); a.idle(); a.see("g-0"); a.clear(); print(ps(f"Set-Partition -DriveLetter {B.root[0]} -IsReadOnly $false"))
def wrongdb():  # older db restored on PC while drives are newer
    global a
    a.close(); shutil.copy(DB,W+r"\old.bak"); op(); put(W+r"\Photos\newer.jpg",b"z"*9000); a.scan(); a.allback(); a.clear(); a.close(); shutil.copy(W+r"\old.bak",DB); op(); a.see("h-0"); a.clear(); a.allback(); a.see("h-1"); a.clear()
for f in(moved,moved2,restoreroot,badid,nofolder,copiesgone,readonly,wrongdb): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
