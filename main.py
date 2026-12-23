from setup_db import *
base,blue,red,tiny,green=make(); H=tree_hash(base)
def clr():
    d=dlg(1); n=0
    while d and n<6: look("in-way"); front(d[0]); keys("{ESC}",1); d=dlg(1); n+=1
start([DB],5); clr(); idle(30); clr()
PW=lambda h:(set_edit(h,1011,"correct horse 9"),keys("{ENTER}",4))
def allback():
    os.makedirs(r"C:\Users\Public\Back",exist_ok=True); front(APP["h"]); keys("^6",1); btn("Restore everything"); time.sleep(1.5); look("rest"); 
    answer("rest",[("Folder:",lambda h:picker(r"C:\Users\Public\Back")),("Enter the passphrase",PW),("Continue","Continue"),("Restore","Restore")],6,4); idle(120); time.sleep(1); look("rest-done"); main_text()
    b=tree_hash(r"C:\Users\Public\Back"); print("restored",len(b),"of",len(H),"differs:",[k for k in H if b.get(k)!=H[k]][:10])
step("restore all",allback); clr()
def again():
    front(APP["h"]); keys("^6",1); open(r"C:\Users\Public\Back\Documents\budget 9.docx","wb").write(b"mine"); btn("Restore everything"); time.sleep(1.5); answer("again",[("Folder:",lambda h:picker(r"C:\Users\Public\Back")),("Enter the passphrase",PW),("Restore","Restore")],6,4); idle(60); time.sleep(1); look("again-done"); main_text(); print(open(r"C:\Users\Public\Back\Documents\budget 9.docx","rb").read())
step("restore again",again); clr()
def one():
    front(APP["h"]); btn("Restore everything") if 0 else None; keys("^6",1); btn("Restore deleted files"); time.sleep(1); d=dlg(4); L=child(d[0],1071)[0]; r=wintypes.RECT(); U.GetWindowRect(L,ctypes.byref(r)); click(r.left+160,r.top+42); time.sleep(.6); shot("del-sel"); btn("Restore selected files",d[0]); time.sleep(1.5); look("del-restore")
    answer("del",[("Folder:",lambda h:picker(r"C:\Users\Public\One")) ,("Restore them","Restore them"),("Enter the passphrase",PW)],4,3); idle(); time.sleep(1); look("del-done"); main_text(); print(ps(r"Get-ChildItem C:\Users\Public\One,C:\Users\Public\Home\Documents\tax* -Recurse | select FullName | ft -auto | out-string -width 200"))
step("deleted",one); clr()
def lost():
    keys("^3",1); btn("More"); time.sleep(.6); shot("more"); pop_menu("lost"); look("lost"); clr()
    U.PostMessageW(APP["h"],0x111,0,0)
    L=menu_list(); m=[(p,i) for p,i,g,r in L if "Mark it lost" in p and "Red" in p]; print(m); U.PostMessageW(APP["h"],0x111,m[0][1],0); time.sleep(1.5); look("lost-red"); answer("lost-red",[("Mark it lost","Mark it lost"),("Lost","Lost")],3,3); time.sleep(1); look("lost-done"); main_text()
step("lost",lost); clr()
def enc():
    front(APP["h"]); keys("^5",1); btn("Change the passphrase"); d=dlg(3); look("chpass"); keys("{ENTER}",1); look("chpass-empty"); 
    set_edit(d[0],1112,"nope nope"); set_edit(d[0],1011,"abc"); set_edit(d[0],1012,"abd"); shot("ch-bad"); keys("{ENTER}",3); look("ch-bad-ok"); clr()
    btn("Make a new recovery key"); time.sleep(1); look("newkey-dialog"); clr(); btn("Encrypt the database file"); time.sleep(1); look("encdb"); clr(); btn("Choose a folder to encrypt"); time.sleep(1); shot("encfolder"); clr()
step("encryption",enc); clr()
def dbl():
    # double clicks on everything pressable
    front(APP["h"]); keys("^1",.5)
    for t in ("Settings","Files at risk","Scan now"):
        r=[]; 
        c=[c for c in [x for x in range(100,114) for x in child(APP["h"],x)] if wtext(c).replace("&","").startswith(t)][0]; b=wintypes.RECT(); U.GetWindowRect(c,ctypes.byref(b)); click((b.left+b.right)//2,(b.top+b.bottom)//2,double=True); time.sleep(1.5); print(t,[x for x in tops(APP["pid"])]); clr()
step("double clicks",dbl)
def recov():
    quit_app(); os.rename(DB,DB+".gone"); start([],5); look("no-db"); answer("nodb",[("Recover the database","Recover the database")],1,3); time.sleep(3); look("recover"); 
    for i in range(6):
        d=dlg(4)
        if not d: break
        t=dump(d[0])+td(d[0])
        if "Enter the passphrase" in t: PW(d[0])
        elif "Save" in t and child(d[0],1001): keys("{ENTER}",3)
        else: keys("{ENTER}",2)
        look(f"recover-{i}")
    idle(60); look("recovered"); main_text()
step("recover",recov)
step("quit",quit_app); shot("end"); print(ps(r"Get-Content $env:LOCALAPPDATA\BRODALF\brodalf.log -Tail 60"))
