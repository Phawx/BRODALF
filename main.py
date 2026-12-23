from b4 import *
import winreg
base=own_files()
red=Drive("Red WD", mb=2500); stick=Drive("KINGSTON", fs="exfat", mb=1600)
print(red.root, stick.root)
# --- installer
def inst():
    p=subprocess.Popen([str(HERE/"setup.exe")]); time.sleep(4); shot("inst1")
    from pywinauto import Application
    d=[x for x in tops() if "Setup" in x[2] or "BRODALF" in x[2]]; print(d)
    h=d[0][0]; front(h); print(dump(h))
    for i in range(3):
        keys("{ENTER}",2.5); shot(f"inst{i+2}"); print([x for x in tops() if "BRODALF" in x[2]]); print(dump(h))
        if "Open BRODALF now" in dump(h): break
    time.sleep(2); shot("inst-finish"); keys("{ENTER}",5); shot("first-start")
    print(tops())
step("installer", inst)
print(ps(r"Get-ChildItem -Recurse $env:LOCALAPPDATA\Programs\BRODALF; Get-ChildItem $env:APPDATA\Microsoft\Windows\'Start Menu'\Programs; Get-ItemProperty HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\BRODALF; cmd /c assoc .brodalf"))
main=[x for x in tops() if x[1]=="BrodalfMain"]
print(main)
h=main[0][0]; pid=wintypes.DWORD(); U.GetWindowThreadProcessId(h,ctypes.byref(pid)); pid=pid.value
def first():
    front(h); shot("main"); print(dump(h)); say(pid)
    keys("^n",1.5); shot("ctrl-n"); say(pid)
step("first", first)
def newdb():
    d=wait_dialog(pid,3)
    if not d:
        keys("%f",.7); shot("file-menu"); keys("n",1.5); d=wait_dialog(pid,5)
    print("dialog",d); shot("newdb"); print(dump(d[0])); print(td(d[0]))
    press(d[0],"Add"); time.sleep(1); shot("add-folder"); say(pid)
    pick(base+r"\Documents"); shot("after-add"); say(pid)
    press(d[0],"Add"); pick(base+r"\Pictures"); shot("after-add2"); print(dump(d[0]))
    # OK with default
    for t in ("Next","OK","Create","Continue"):
        if press(d[0],t): break
    time.sleep(1.5); shot("save-as"); say(pid)
step("newdb", newdb)
def save():
    typ(r"C:\Users\Public\My backups"); shot("save-name"); keys("{ENTER}",3); shot("after-save"); say(pid)
    time.sleep(3); shot("after-save2"); print(dump(h)); say(pid)
step("save", save)
print(ps(r"Get-ChildItem C:\Users\Public\*.brodalf"))
