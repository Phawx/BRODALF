from flow import *
import winreg
k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize"); winreg.SetValueEx(k,"AppsUseLightTheme",0,winreg.REG_DWORD,0)
base=r"C:\Work & Play"; random.seed(1)
for i in range(120):
    p=os.path.join(base,["Übersicht","a & b","2024 [final]","long "+"x"*60][i%4]); os.makedirs(p,exist_ok=True)
    open(os.path.join(p,f"file & {i}.dat"),"wb").write(random.randbytes(12_000_000 if i%10==0 else 5000))
one=Drive("Small", fs="fat32", mb=700)
def a(): start(); wiz([base,base,base+r"\a & b",r"C:"+"\\Work & Play\\2024 [final]",one.root,"C:\\Windows"],one.root+"db on the stick","inputs"); look("db-on-stick"); main_text()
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
def b(): btn("Set up a drive"); time.sleep(1); print(menu_items()); pop_menu("Small","setup-menu"); answer("setup",SET); idle(150); time.sleep(1); look("backup"); main_text()
step("setup drive",b)
def c():
    for i in range(1,7): front(APP["h"]); keys("^%d"%i,1.2); shot(f"dark-tab{i}")
    btn("Settings"); d=dlg(4); look("settings")
    for v in ("0","99","","abc"):
        set_edit(d[0],1125,v); shot(f"copies-{v}"); keys("{ENTER}",1); x=[y for y in tops(APP["pid"]) if y[1]=="#32770"]; look(f"copies-{v}-ok")
        y=[y for y in x if y[0]!=d[0]]
        if y: front(y[0][0]); keys("{ENTER}",1)
        if not U.IsWindow(d[0]) or not U.IsWindowVisible(d[0]): btn("Settings"); d=dlg(4); print("reopened; copies field now:", dump(d[0])[:400])
    keys("{ESC}",1)
step("settings",c)
def d_():
    # away: the drive holds the database too
    one.unplug(); time.sleep(4); look("db-drive-away"); main_text(); front(APP["h"]); btn("Scan now"); time.sleep(3); look("scan-away"); answer("away",[("zzz","")],4,3); one.plug(); time.sleep(4); look("db-drive-back"); answer("back",[("zzz","")],4,3); main_text()
step("db drive pulled",d_)
def e():
    front(APP["h"]); quit_app(); start(); look("restart"); answer("restart",[("assphrase:",lambda h:(set_edit(h,1011,"wrong one 1"),keys("{ENTER}",3),look("wrong"),set_edit(h,1011,"correct horse 9"),keys("{ENTER}",3)))],4,4); main_text()
step("restart",e)
step("quit",quit_app); shot("end"); print(ps(r"Get-Content $env:LOCALAPPDATA\BRODALF\brodalf.log -Tail 60"))
