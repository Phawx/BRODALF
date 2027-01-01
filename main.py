from ui import *
files(); cli("new", db, S, P, quiet=True); cli("target", db, "2", quiet=True)
G = {}
def start():
    a = G["a"] = UI(db, wait=6); a.idle(); a.newlog(); return a
def bye(): G["a"].esc(); G["a"].close(); time.sleep(1)
NEW = ("Set it up as a backup drive", "No, set it up as a new drive", "Back up now", "Yes, back up", "Close", "OK")
@step
def s01_first_drive():
    G["red"] = Drive("USB DISK", fs="exfat", mb=700); a = start(); flow(a, "first", NEW, "Red"); a.see("first-end"); truth(G["red"]); bye(); G["red"].unplug()
@step
def s02_second_alike():
    G["blue"] = Drive("USB DISK", fs="exfat", mb=700); a = start(); flow(a, "second", NEW, "Blue"); a.see("second-end"); truth(G["blue"]); bye(); G["blue"].unplug()
    cli("need", db)
@step
def s03_red_again():
    put(S/"novel.docx", "chapter two"); G["red"].plug(); a = start(); flow(a, "redagain", ("Back up now", "Back up", "Close", "OK")); a.see("redagain-open")
    try: a.keys("^b"); flow(a, "redagain-b", ("Back up now", "Back up", "Close", "OK"))
    finally: a.see("redagain-end"); bye(); G["red"].unplug(); cli("need", db)
@step
def s04_alien():
    G["cam"] = Drive("USB DISK", fs="exfat", mb=700); put(G["cam"].root + "DCIM/1.jpg", b"x" * 99999); a = start(); a.see("alien"); flow(a, "alien", ("No, it is another disk, not for backups", "Never ask about this drive")); a.see("alien-end"); bye(); cli("need", db); G["cam"].unplug()
@step
def s05_format_red():
    G["red"].plug(); vol(G["red"], "USB DISK"); a = start(); a.see("fmt")
    flow(a, "fmt", ("Set it up as a backup drive", "Set it up again as Red", "Red", "Yes, it was wiped", "Yes", "Back up now", "Close", "OK"), "Red"); a.see("fmt-end"); truth(G["red"]); bye(); G["red"].unplug(); cli("need", db)
@step
def s06_blue_again():
    G["blue"].plug(); a = start(); flow(a, "blue3", ("Back up now", "Close", "OK")); a.keys("^b"); flow(a, "blue3-b", ("Back up now", "Back up", "Close", "OK")); a.see("blue3-end"); clicktab(a, 3); a.see("blue3-local"); bye(); G["red"].plug(); truth(G["blue"], G["red"]); G["red"].unplug(); G["blue"].unplug(); cli("need", db)
@step
def s07_wrong_answer():
    """Blue is formatted and called a new drive, Green"""
    G["blue"].plug(); vol(G["blue"], "USB DISK"); a = start(); flow(a, "wrong", NEW, "Green"); a.see("wrong-end"); bye(); G["blue"].unplug(); cli("need", db)
@step
def s08_red_after_wrong():
    G["red"].plug(); a = start(); flow(a, "redw", ("Close", "OK")); a.keys("^b"); flow(a, "redw-b", ("Back up now", "Back up", "Close", "OK")); a.see("redw-end"); clicktab(a, 3); a.see("redw-local"); bye(); G["red"].unplug(); cli("need", db); cli("status", db)
@step
def s09_camera_again():
    G["cam"].plug(); a = start(); a.see("cam2"); bye(); cli("need", db)
