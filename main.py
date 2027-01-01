from ui import *
import lab
files(); cli("new", db, S, P, quiet=True); cli("target", db, "2", quiet=True)
G = {}
def start():
    a = G["a"] = UI(db, wait=6); a.idle(); a.newlog(); return a
def bye(): G["a"].esc(); G["a"].close(); time.sleep(1)
def need(): print("  NEED:", cli("need", db, quiet=True)[1][:900])
def newdrive():
    lab._given.clear(); d = Drive("USB DISK", fs="exfat", mb=700); print("  letter", d.letters); time.sleep(4); return d
def plug(k): attach(G[k]); time.sleep(4)
NEW = ("Set it up as a backup drive", "No, set it up as a new drive", "Back up now", "Yes, back up", "Set it up", "Close", "OK")
BK = ("Back up now", "Back up", "Close", "OK")
@step
def s01_first_drive():
    a = start(); G["red"] = newdrive(); flow(a, "first", NEW, "Red"); a.see("first-end"); truth(G["red"]); bye(); G["red"].unplug()
@step
def s02_second_alike():
    a = start(); G["blue"] = newdrive(); flow(a, "second", NEW, "Blue"); a.see("second-end"); truth(G["blue"]); bye(); G["blue"].unplug(); need()
@step
def s03_red_again():
    put(S/"novel.docx", "chapter two"); a = start(); plug("red"); flow(a, "redagain", BK); a.see("redagain-open"); a.button("Back up"); time.sleep(1); flow(a, "redagain-b", BK); a.see("redagain-end"); bye(); G["red"].unplug(); need()
@step
def s04_alien():
    a = start(); G["cam"] = newdrive(); put(G["cam"].root + "DCIM/1.jpg", b"x" * 99999); a.see("alien"); flow(a, "alien", ("Not now",)); a.see("alien-end"); bye(); need()
    a = start(); a.see("alien-before-start"); bye(); G["cam"].unplug(); need()
@step
def s05_blue():
    a = start(); plug("blue"); flow(a, "blue2", BK); a.see("blue2-open"); a.keys("^b"); time.sleep(1); a.see("menu"); a.keys("{DOWN}{ENTER}"); flow(a, "blue2-b", BK); a.see("blue2-end"); bye(); truth(G["blue"]); G["blue"].unplug(); need()
    a = start(); plug("red"); flow(a, "red3", BK); a.see("red3-end"); bye(); G["red"].unplug(); need()
@step
def s06_format_red():
    attach(G["red"]); vol(G["red"], "USB DISK"); G["red"].unplug(); a = start(); plug("red"); a.see("fmt"); flow(a, "fmt", ("Set it up as a backup drive", "Red", "Yes, it was wiped", "Yes", "Set up again", "Set it up again", "Back up now", "Close", "OK"), "Red"); a.see("fmt-end"); truth(G["red"]); bye(); G["red"].unplug(); need()
    a = start(); plug("blue"); flow(a, "fmt-blue", BK); a.see("fmt-blue-end"); clicktab(a, 3); a.see("fmt-blue-local"); bye(); G["blue"].unplug(); need()
@step
def s07_wrong_answer():
    """Blue is formatted and called a new drive, Green"""
    attach(G["blue"]); vol(G["blue"], "USB DISK"); G["blue"].unplug(); a = start(); plug("blue"); flow(a, "wrong", NEW, "Green"); a.see("wrong-end"); bye(); G["blue"].unplug(); need()
@step
def s08_red_after_wrong():
    a = start(); plug("red"); flow(a, "redw", BK); a.see("redw-end"); clicktab(a, 3); a.see("redw-local"); bye(); G["red"].unplug(); need(); cli("status", db)
    a = start(); plug("blue"); flow(a, "green", BK); a.see("green-end"); clicktab(a, 3); a.see("green-local"); bye(); G["blue"].unplug(); need()
