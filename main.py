from setup_db import *
base,blue,red,tiny,green=make()
def ok_extra(h):
    x=[y for y in tops(APP["pid"]) if y[1]=="#32770" and y[0]!=h]
    if x: front(x[0][0]); keys("{ENTER}",1)
start([DB],5); close_all(); idle(30); time.sleep(1); close_all()
def sett():
    btn("Settings"); d=dlg(4); 
    for v in ("0","99","","-3"):
        set_edit(d[0],1125,v); keys("{ENTER}",1); look(f"copies-{v}")
        ok_extra(d[0])
        if not U.IsWindow(d[0]) or not U.IsWindowVisible(d[0]): btn("Settings"); d=dlg(4); print("reopened with", [wtext(c) for c in child(d[0],1125)], ctypes.create_unicode_buffer(8).value)
    keys("{ESC}",1); main_text()
step("settings values",sett)
def skip():
    front(APP["h"]); keys("^1",.8); btn("What to leave out"); time.sleep(1); print(menu_items()); shot("skip-press"); d=dlg(2)
    if not d: keys("{DOWN}{ENTER}",1.5); d=dlg(3)
    look("skip"); 
    if d: set_edit(d[0],1040,"/\r\n   \r\n*.docx\r\n"); press(d[0],"OK") or press(d[0],"Save"); look("skip-bad"); 
    close_all()
step("skip",skip)
def damage():
    p=[os.path.join(a,f) for a,_,fs in os.walk(blue.root) for f in fs if f=="photo 10.jpg"][0]; st=os.stat(p); b=bytearray(open(p,"rb").read()); b[100]^=255; open(p,"wb").write(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns)); print("damaged",p)
    q=[os.path.join(a,f) for a,_,fs in os.walk(blue.root) for f in fs if f=="photo 20.jpg"][0]; os.remove(q)
    front(APP["h"]); btn("Check drive"); time.sleep(.5); pop_menu("Blue WD","check-menu"); time.sleep(.5); print(menu_items()); answer("chk",[("Check every copy","Check every copy")],3,3); idle(90); time.sleep(1); look("check-damaged"); main_text(); answer("chk-end",[("zzz","")],3,2)
    keys("^3",1); shot("local-damaged"); main_text(); btn("Back up to Blue WD") or btn("Back up to it"); time.sleep(2); answer("repair",[("Back up anyway","Back up anyway")],2,3); idle(90); time.sleep(1); look("repaired"); main_text()
    print(ps(f"Get-ChildItem {blue.root}BRODALF -Recurse -Filter 'photo ?0*' | select FullName,Length | ft -auto | out-string -width 250"))
step("damage",damage)
def place():
    front(APP["h"]); keys("^4",1); btn("Add an extra place"); os.makedirs(r"C:\Users\Public\OneDrive",exist_ok=True); picker(r"C:\Users\Public\OneDrive"); look("place"); d=dlg(3)
    if d:
        set_edit(d[0],1101,"One"); keys("{ENTER}",1); look("place-short"); ok_extra(d[0]); set_edit(d[0],1101,"OneDrive on the desktop PC"); press(d[0],"Encrypt") ; shot("place-enc"); front(d[0]); keys("{ENTER}",2); look("place-next"); answer("place-pass",[("assphrase",lambda h:(set_edit(h,1011,"wrong one 1"),keys("{ENTER}",3),look("wrong-pass"),set_edit(h,1011,"correct horse 9"),keys("{ENTER}",4)))],3,3)
    idle(60); look("place-done"); main_text(); close_all()
step("extra place",place)
def enc():
    front(APP["h"]); keys("^5",1); btn("Change the passphrase"); look("chpass"); d=dlg(3)
    if d: keys("{ENTER}",1); look("chpass-empty"); ok_extra(d[0]); close_all()
    btn("Make a new recovery key"); look("newkey"); close_all(); btn("Encrypt the database file"); look("encdb"); close_all(); btn("Set up an encrypted drive"); time.sleep(1); print(menu_items()); shot("encdrive"); keys("{ESC}{ESC}"); close_all()
step("encryption",enc)
def pull():
    for i in range(6): open(base+rf"\Pictures\film {i}.mp4","wb").write(os.urandom(150_000_000))
    front(APP["h"]); btn("Scan now"); time.sleep(3); idle(60); close_all(); 
    btn("Back up"); time.sleep(.5); pop_menu("Green","bk-green") ; time.sleep(3); look("running"); green.unplug(); time.sleep(6); look("pulled"); answer("pulled",[("zzz","")],3,2); idle(30); look("pulled-end"); main_text(); green.plug(); time.sleep(4); look("replugged"); answer("replugged",[("zzz","")],3,2); main_text()
step("pulled mid backup",pull)
def lost():
    front(APP["h"]); keys("^3",1); btn("Drives"); time.sleep(1); print(menu_items()); shot("drives-menu"); pop_menu("Red SanDisk"); time.sleep(1); print(menu_items()); shot("drive-sub"); keys("{ESC}{ESC}{ESC}"); look("red-details"); d=dlg(2)
    if d: btn("Mark it lost",d[0]) or press(d[0],"Lost") ; look("mark-lost"); 
    close_all()
step("lost",lost)
step("quit",quit_app); shot("end"); print(ps(r"Get-Content $env:LOCALAPPDATA\BRODALF\brodalf.log -Tail 100"))
