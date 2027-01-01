from ui import *
files()
cli("new", db, S, P); cli("target", db, "2")
G = {}
@step
def open_():
    a = G["a"] = UI(db, wait=6); a.idle(); a.see("open", main=True); a.newlog(); print(a.menus())
a = G["a"]
pre = ("Set it up as a backup drive", "Set up as", "Set it up", "Back up now", "OK", "Continue", "Close")
@step
def plug1():
    G["red"] = Drive("USB DISK", fs="exfat", mb=600); time.sleep(3); a.drive("plug1", pre); a.see("after1", main=True)
@step
def second():
    G["red"].unplug(); a.idle(); a.newlog(); a.see("unplugged", main=True)
    G["blue"] = Drive("USB DISK", fs="exfat", mb=600); time.sleep(3); a.drive("plug2", pre); a.see("after2", main=True)
@step
def check():
    cli("status", db); print("red tree?"); print({k: v for k, v in list(tree(G["blue"].root).items())[:5]})
@step
def week2():
    put(S/"novel.docx", "chapter two"); (S/"Letters"/"letter 01.txt").unlink(); put(S/"Letters"/"new.txt", "n")
    a.button("Scan now"); a.idle(); a.newlog(); a.see("scan2", main=True)
    G["blue"].unplug(); G["red"].plug(); time.sleep(3); a.drive("plugred", pre); a.see("red-again", main=True)
    a.button("Back up"); a.idle(); a.see("backupbutton", main=True); a.newlog()
@step
def alien():
    G["cam"] = Drive("USB DISK", fs="exfat", mb=600); put(G["cam"].root + "DCIM/1.jpg", b"x" * 9999)
    time.sleep(3); a.idle(); a.see("cam", main=True); a.newlog()
@step
def end():
    a.esc(); a.close()
