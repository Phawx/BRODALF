from flow import *
# second stranger: messy folder names, small stick, dark mode, dialogs with wrong input
print(ps(r"Set-ItemProperty HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize AppsUseLightTheme 0"))
base=r"D:\Work & Play" if os.path.exists("D:\\") else r"C:\Work & Play"
random.seed(1)
for i in range(120):
    p=os.path.join(base,["Übersicht","a & b","2024 [final]","long "+"x"*60][i%4]); os.makedirs(p,exist_ok=True)
    open(os.path.join(p,f"file & {i}.dat"),"wb").write(random.randbytes(12_000_000 if i%10==0 else 5000))
one=Drive("Small", fs="fat32", mb=700)
def a():
    start(); look("start")
    keys("^n",1.5); d=dlg(); 
    press(d[0],"Add"); pick_folder(base); press(d[0],"Add"); pick_folder(base); look("same-twice"); 
    x=dlg(1,(d[0],)); 
    if x: keys("{ENTER}",1)
    press(d[0],"Add"); pick_folder(base+r"\a & b"); look("nested"); 
    x=dlg(1,(d[0],)); 
    if x: keys("{ENTER}",1)
    press(d[0],"Add"); pick_folder(one.root); look("stick-as-root")
    x=dlg(1,(d[0],)); 
    if x: keys("{ENTER}",1)
    press(d[0],"Add"); pick_folder("C:\\"); look("whole-C")
    x=dlg(1,(d[0],)); 
    if x: keys("{ESC}",1)
    look("list"); keys("{ESC}",1); look("esc-out")
step("inputs",a)
def b():
    if not tops(APP["pid"])[0][1]=="BrodalfMain": print(tops(APP["pid"]))
    wiz_new([base],one.root+"db on the stick","wiz")
step("db on stick",b)
def c():
    for i in range(6):
        d=dlg(4)
        if not d: break
        look(f"offer{i}"); front(d[0])
        t=dump(d[0])+td(d[0])
        if "Name this drive" in t:
            U.SendMessageW(U.GetDlgItem(d[0],1001),0xC,0,ctypes.c_wchar_p("")); press(d[0],"Set up drive"); look("empty-name")
            x=dlg(1,(d[0],)); 
            if x: keys("{ENTER}",1)
            U.SendMessageW(U.GetDlgItem(d[0],1001),0xC,0,ctypes.c_wchar_p("x"*300)); press(d[0],"Set up drive"); look("long-name")
            x=dlg(1,(d[0],)); 
            if x: keys("{ENTER}",1)
            if U.IsWindowVisible(d[0]):
                U.SendMessageW(U.GetDlgItem(d[0],1001),0xC,0,ctypes.c_wchar_p("Small & red")); press(d[0],"Encrypt the files"); look("enc-ticked"); press(d[0],"Set up drive")
        elif "assphrase" in t:
            keys("abc{TAB}abd",.5); look("bad-pass"); keys("{ENTER}",1); look("bad-pass-enter")
            keys("+{TAB}^a",.2); typ("correct horse 9"); keys("{TAB}^a",.3); typ("correct horse 9"); look("good-pass"); keys("{ENTER}",3)
        elif not press(d[0],"Set it up as a backup drive") and not press(d[0],"Back up now"): keys("{ENTER}",2)
    idle(120); time.sleep(1); look("backup-done"); main_text()
step("setup drive",c)
def e():
    d=dlg(2)
    while d: look("late"); front(d[0]); keys("{ESC}",1); d=dlg(1)
    for i in range(1,7): front(APP["h"]); keys("^%d"%i,1.2); look(f"dark-tab{i}")
    btn("Settings"); look("dark-settings"); d=dlg(2)
    U.SendMessageW(U.GetDlgItem(d[0],1125),0xC,0,ctypes.c_wchar_p("0")); keys("{ENTER}",1); look("copies-0"); 
    x=dlg(1,(d[0],)); 
    if x: keys("{ENTER}",1)
    if U.IsWindowVisible(d[0]): U.SendMessageW(U.GetDlgItem(d[0],1125),0xC,0,ctypes.c_wchar_p("99")); keys("{ENTER}",1); look("copies-99")
    x=dlg(1,(d[0],)); 
    if x: keys("{ENTER}",1)
    keys("{ESC}",1)
step("dark",e)
print(main_text()); step("quit",quit_app); shot("end")
