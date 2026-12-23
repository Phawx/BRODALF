from flow import *
import winreg
k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize"); winreg.SetValueEx(k,"AppsUseLightTheme",0,winreg.REG_DWORD,0)
base=r"C:\Work & Play"; random.seed(1)
for i in range(120):
    p=os.path.join(base,["Übersicht","a & b","2024 [final]","long "+"x"*60][i%4]); os.makedirs(p,exist_ok=True)
    open(os.path.join(p,f"file & {i}.dat"),"wb").write(random.randbytes(12_000_000 if i%10==0 else 5000))
one=Drive("Small", fs="fat32", mb=700)
def wiz2():
    btn("New database"); d=dlg(); U.PostMessageW(child(d[0],1092)[0],0xF5,0,0); picker(base); U.PostMessageW(child(d[0],1)[0],0xF5,0,0); time.sleep(2.5)
    keys("^a",.3); typ(one.root+"db on the stick",.8); shot("saveas-typed"); keys("{ENTER}",4); look("created"); idle(); time.sleep(1)
def a(): start(); wiz2(); look("db-on-stick"); main_text()
step("inputs",a)
def passw(h):
    ids=[c for c in (1011,1012) if child(h,c)]; print("pass fields",ids)
    set_edit(h,1011,"abc"); set_edit(h,1012,"abd") if 1012 in ids else 0; look("bad-pass"); keys("{ENTER}",1); look("bad-pass-enter")
    set_edit(h,1011,"correct horse 9"); set_edit(h,1012,"correct horse 9") if 1012 in ids else 0; look("good-pass"); keys("{ENTER}",3)
def name(h):
    set_edit(h,1001,""); press(h,"Set up drive"); look("empty-name"); x=[y for y in tops(APP["pid"]) if y[1]=="#32770" and y[0]!=h]
    if x: front(x[0][0]); keys("{ENTER}",1)
    set_edit(h,1001,"x"*300); press(h,"Set up drive"); look("long-name"); x=[y for y in tops(APP["pid"]) if y[1]=="#32770" and y[0]!=h]
    if x: front(x[0][0]); keys("{ENTER}",1)
    if U.IsWindowVisible(h): set_edit(h,1001,"Small & red"); press(h,"Encrypt the files"); shot("enc-ticked"); press(h,"Set up drive")
SET=[("Name this drive",name),("assphrase",passw),("Test it first","Back up now"),("Set it up as a backup drive","Set it up as a backup drive")]
def b(): btn("Set up a drive"); time.sleep(1); print(menu_items()); pop_menu("SMALL","setup-menu"); answer("setup",SET); idle(150); time.sleep(1); look("backup"); main_text()
step("setup drive",b)
def d_():
    # away: the drive holds the database too
    one.unplug(); time.sleep(4); look("db-drive-away"); main_text(); front(APP["h"]); btn("Scan now"); time.sleep(3); look("scan-away"); answer("away",[("zzz","")],4,3); one.plug(); time.sleep(4); look("db-drive-back"); answer("back",[("zzz","")],4,3); main_text()
step("db drive pulled",d_)
def e():
    front(APP["h"]); quit_app(); start(); look("restart"); answer("restart",[("assphrase:",lambda h:(set_edit(h,1011,"wrong one 1"),keys("{ENTER}",3),look("wrong"),set_edit(h,1011,"correct horse 9"),keys("{ENTER}",3)))],4,4); main_text()
step("restart",e)
def rest():
    d=dlg(1)
    while d: look("in the way"); front(d[0]); keys("{ESC}",1); d=dlg(1)
    os.makedirs(r"C:\Users\Public\Back",exist_ok=True); front(APP["h"]); keys("^6",1); btn("Restore everything"); time.sleep(1); look("rest"); answer("rest",[("Folder:",lambda h:(picker(r"C:\Users\Public\Back"))),("assphrase:",lambda h:(set_edit(h,1011,"correct horse 9"),keys("{ENTER}",3))),("Restore","Restore")],5,3); idle(120); time.sleep(1); look("rest-done"); main_text()
    a,b=tree_hash(base),tree_hash(r"C:\Users\Public\Back"); print("restored equal:",a==b,len(a),len(b))
    p=base+r"\a & b"; f=os.path.join(p,os.listdir(p)[0]); os.remove(f); btn("Scan now"); time.sleep(3); idle(); look("one-gone"); keys("^6",1); btn("Restore deleted files"); d=dlg(4); L=child(d[0],1071)[0]; r=wintypes.RECT(); U.GetWindowRect(L,ctypes.byref(r)); click(r.left+120,r.top+38); time.sleep(.5); shot("del-sel"); btn("Restore selected files",d[0]); time.sleep(1.5); look("del-restore"); answer("del",[("Folder:",lambda h:picker(r"C:\Users\Public\One")),("Restore","Restore")],4,3); idle(); look("del-done"); print(tree_hash(r"C:\Users\Public\One") if os.path.exists(r"C:\Users\Public\One") else "nothing", os.path.exists(f))
step("restore",rest)
step("quit",quit_app); shot("end"); print(ps(r"Get-Content $env:LOCALAPPDATA\BRODALF\brodalf.log -Tail 60"))
