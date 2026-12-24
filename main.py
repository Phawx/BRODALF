from gui import *
P=r"C:\Users\Public\home"; DOC=P+r"\Documents"; PIC=P+r"\Pictures"; DB=r"C:\Users\Public\family.brodalf"; U=r"C:\Users\Public"
os.environ["BRODALF_PASSPHRASE"]="correct horse battery"
R=random.Random(9); ser=[0]
def w(p,n=None):
    ser[0]+=1; os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"wb").write(f"{p} {ser[0]} ".encode()+R.randbytes(n if n is not None else R.choice([50,3000,60000,400000])))
for i in range(80): w(DOC+rf"\Letters {i%4}\letter {i}.txt")
for i in range(60): w(PIC+rf"\{2024+i%2}\IMG {i}.jpg")
D={}
def same(tag,a,b):
    print(f"{'' if a==b else '!!! '}COMPARE {tag}: same={a==b} {len(a)} against {len(b)}; missing {[k for k in b if k not in a][:4]} other {[k for k in b if k in a and a[k]!=b[k]][:4]} extra {[k for k in a if k not in b][:4]}")
def folderdlg(path,secs=15,ans=()):
    """answers the questions before the folder dialog, then picks path"""
    a=S["a"]; e=time.time()+secs
    while time.time()<e:
        for x in a.dialogs():
            if x.class_name()=="#32770" and any(c.control_id()==1152 for c in x.descendants(class_name="Edit")): shot("pick"); os.makedirs(path,exist_ok=True); pick(path); return
            u=uiadump(x); print("BEFORE THE FOLDER:",u); shot("before-folder")
            for has,b in ans:
                if has in str(u) and press(x,b): print("  -> pressed",b); break
            time.sleep(1.2)
        time.sleep(.4)
    raise RuntimeError("no folder dialog")
def rest(button,dest,ans=(("Also restore","Only the files there now"),)):
    return lambda:(S["a"].button(button),time.sleep(1),folderdlg(dest,ans=ans))
GO=[("cannot be found","Leave it for now"),("","Restore now"),("","Restore"),("","Continue"),("","Start"),("","OK"),("","Close")]
cli("new",DB,DOC,PIC); cli("scan",DB,quiet=True)
for n,fs in (("Red","ntfs"),("Blue","exfat")): D[n]=Drive(n,fs=fs,mb=1300); cli("drive",DB,D[n].root,n,*(["--new"] if n=="Blue" else [])); cli("backup",DB,D[n].root,quiet=True)
for i in range(6): w(DOC+rf"\Letters 1\letter {4*i+1}.txt"); w(PIC+rf"\new\N{i}.jpg")
os.remove(DOC+r"\Letters 3\letter 3.txt"); os.rename(PIC+r"\2024",PIC+r"\Summer"); cli("scan",DB,quiet=True); cli("backup",DB,D["Red"].root)
full=tree(P)
# everything, into a new folder
openapp(DB,4); step("tab",lambda:S["a"].keys("^6")); step("restore-all",rest("Restore everything",U+r"\back"),GO,120,texts=True); same("everything into a new folder",tree(U+r"\back"),full)
# a folder, then a file, from the Files tab
def sel(find): 
    a=S["a"]; a.keys("^1"); time.sleep(.5); a.keys("^f"); time.sleep(.3); a.keys(find.replace(" ","{SPACE}")); time.sleep(2); a.keys("{TAB}{DOWN}{SPACE}"); time.sleep(1); shot("selected-"+find); a.keys("^6"); time.sleep(1)
step("restore-file",lambda:(sel("letter 5.txt"),rest("Restore what is selected",U+r"\onefile")()),GO,60); print("ONE FILE:",tree(U+r"\onefile"), full[r"Documents\Letters 1\letter 5.txt"])
step("restore-folder",lambda:(sel("Summer"),rest("Restore what is selected",U+r"\onefolder")()),GO,60); t=tree(U+r"\onefolder"); print("ONE FOLDER:",len(t),"files; all right:",set(t.values())=={v for k,v in full.items() if "Summer" in k},list(t)[:3])
S["a"].close()
# the folders are gone: Blue first, Red later, back to where they were
D["Red"].unplug(); os.rename(P,P+".kept"); os.makedirs(P); openapp(DB,4); step("gone",None,GO)
step("tab2",lambda:S["a"].keys("^6")); step("orig-blue",rest("Restore everything",P),GO,150,texts=True); t=tree(P); print("BACK SO FAR:",len(t),"wrong ones:",[k for k in t if t[k]!=full.get(k)][:5])
w(DOC+r"\written meanwhile.txt"); mine=sha(DOC+r"\written meanwhile.txt")
step("rescan",lambda:S["a"].button("Scan now"),[("cannot be found","Leave it for now"),("","Close")]); 
D["Red"].plug(); step("red-back",None,[("Continue","Continue"),("restore","Restore"),("","Not now"),("","Close")],60)
step("continue",lambda:(S["a"].keys("^6"),S["a"].button("Continue the restore")),GO,120,texts=True)
t=tree(P); x=t.pop(r"Documents\written meanwhile.txt",None); print("mine kept:",x==mine); same("into the original folders, Blue then Red",t,full); shot("after")
S["a"].close(); cli("status",DB); cli("need",DB); cli("deleted",DB)
# "restore it from my backup drives" for a root that is gone
os.rename(PIC,U+r"\pics.kept"); keep=tree(U+r"\pics.kept"); openapp(DB,4)
step("root-gone",None,[("cannot be found","Restore it from my backup drives")]+GO,120,texts=True); print(os.path.exists(PIC)); 
if os.path.exists(PIC): same("one root restored from the question",tree(PIC),keep)
S["a"].close(); 
if not os.path.exists(PIC): os.rename(U+r"\pics.kept",PIC)
cli("scan",DB); 
# an encrypted drive, set up in the window; it alone gives everything back
openapp(DB,4); step("open-v",None,GO); D["Vault"]=Drive("Vault",mb=1300)
def vault():
    a=S["a"]; e=time.time()+15; done=0
    while time.time()<e and done<3:
        for x in a.dialogs():
            u=str(uiadump(x)); print("VAULT",u[:900])
            if "Use this drive" in u: press(x,"Set it up as a backup drive")
            elif "Give the drive a name" in u: press(x,"Encrypt the files"); time.sleep(.5); shot("vault-ticked"); press(x,"Set up drive")
            else:
                es=[c for c in x.descendants(class_name="Edit") if c.is_visible() and c.is_enabled()]
                if es:
                    print(a.texts(x)); [c.set_edit_text("correct horse battery") for c in es]; time.sleep(.5); shot("vault-pass"); press(x,"OK") or press(x,"Set") or press(x,"Use") or press(x,"Encrypt"); done=3
            time.sleep(1.5); break
        else: time.sleep(.3)
step("vault",vault,[("","Back up now"),("","Later"),("","Not now"),("","Close")],120,texts=True); D["Red"].unplug(); D["Blue"].unplug(); time.sleep(2); S["a"].close()
cli("status",DB); cli("restore",DB,U+r"\vaultback"); same("the encrypted drive alone",tree(U+r"\vaultback"),tree(P)); 
raw=tree(D["Vault"].root); print("plain bytes on the encrypted drive:",len(set(raw.values())&set(tree(P).values())))
# check, a flipped byte, in the window
D["Red"].plug(); D["Vault"].unplug(); f=next(os.path.join(d,x) for d,_,fs in os.walk(D["Red"].root+"BRODALF") for x in fs if x=="letter 8.txt"); s=os.stat(f); b=bytearray(open(f,"rb").read()); b[20]^=1; open(f,"r+b").write(b); os.utime(f,ns=(s.st_atime_ns,s.st_mtime_ns)); D["Red"].unplug(); D["Red"].plug()
openapp(DB,4); step("open-c",None,GO); step("check-red",lambda:S["a"].menu("Tools->Check a drive..."),[("","Check every copy"),("","OK"),("","Close")],90,texts=True); S["a"].close(); cli("at-risk",DB); cli("backup",DB,D["Red"].root); cli("versions",DB,"Documents","Letters 0/letter 8.txt")
# a small drive that fills up
for i in range(30): w(PIC+rf"\big\V{i}.mov",15_000_000)
D["Red"].unplug(); D["Small"]=Drive("Small",mb=760); openapp(DB,4); step("open-s",None,GO); D["Small"].unplug(); time.sleep(2); D["Small"].plug()
step("small",None,[("Give the drive a name","Set up drive"),("","Set it up as a backup drive"),("","Back up now"),("","Close"),("","OK")],150,texts=True); step("small-menu",lambda:(S["a"].keys("^b"),time.sleep(1),shot("menu"),S["a"].keys("{ESC}"))); S["a"].close()
cli("status",DB,"Small"); cli("need",DB); pc=set(tree(P).values()); on=set(tree(D["Small"].root).values()); print("PC contents on Small:",len(pc&on),"of",len(pc))
for d in D.values(): d.delete()
