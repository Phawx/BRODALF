from flow import *
base=own_files(); H=tree_hash(base)
red=Drive("Red WD", mb=2500); stick=Drive("KINGSTON", fs="exfat", mb=1600)
print(red.root, stick.root)
def a():
    start(); look("start"); wiz_new([base+r"\Documents",base+r"\Pictures"], r"C:\Users\Public\My backups","wiz")
step("wizard",a)
def dlgloop(tag, answers, n=8, t=6):
    """answers dialogs in turn, by the first matching button"""
    for i in range(n):
        d=dlg(t)
        if not d: print("no dialog"); return
        look(f"{tag}-{i}")
        txt=dump(d[0])+td(d[0]); done=False
        for a in answers:
            if a==("ENTER",): keys("{ENTER}",1.5); done=True; break
            if repr(a)[1:-1] in txt or a in txt:
                if press(d[0],a): done=True; time.sleep(1.2); break
        if not done: print("NO ANSWER for", wtext(d[0])); front(d[0]); keys("{ESC}",1)
def b():
    # whatever is on offer for the drives plugged in
    d=dlg(4)
    if not d: print("no offer by itself; press Back up"); btn("Back up"); time.sleep(1); shot("backup-menu"); print(menu_items()); keys("{DOWN}{ENTER}",2)
    dlgloop("setup",["Set it up as a backup drive","Set up drive","Back up now","Not now"])
    idle(120); time.sleep(1); look("backup1-done"); main_text()
step("first backup",b)
def c():
    front(APP["h"]); dlgloop("after1",["Not now","Close","OK"],3,3); btn("Back up"); time.sleep(1); shot("backup-menu2"); print(menu_items()); keys("{ESC}{ESC}",1)
    for i in range(1,7):
        front(APP["h"]); keys("^%d"%i,1.2); look(f"tab{i}"); main_text()
    keys("^1")
step("tabs",c)
print(ps(f"Get-ChildItem {red.root},{stick.root} -Recurse -Depth 2 | select FullName,Length | ft -auto | out-string -width 200"))
for r in (red.root,stick.root):
    for p in Path(r).glob("BRODALF/READ ME.txt"): print(p, "\n", p.read_text("utf-8-sig","replace"))
def d_():
    front(APP["h"]); btn("Check drive"); time.sleep(1); shot("check-menu"); print(menu_items()); keys("{DOWN}{ENTER}",2)
    dlgloop("check",["Check every copy"]); idle(120); look("check-done"); main_text()
step("check",d_)
def e():
    front(APP["h"]); keys("^6",1); btn("Restore everything"); time.sleep(1); look("restore-all"); keys("{ESC}",1); look("restore-esc"); main_text()
step("restore",e)
def f():
    front(APP["h"]); btn("Drives"); time.sleep(1); look("drives"); print(menu_items()); keys("{ESC}{ESC}"); btn("Settings"); look("settings"); keys("{ESC}"); btn("Files at risk"); look("risk"); keys("{ESC}")
step("others",f)
step("quit",quit_app); shot("end")
