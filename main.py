from kit import *
files(120,0)
os.makedirs(W+r"\out")
R=Drive("Red",mb=1500); B=Drive("Blue",mb=1500)
cli("new",DB,W+r"\Documents",W+r"\Photos"); cli("scan",DB)
cli("drive",DB,R.root,"Red","--location","Box 1"); cli("drive",DB,B.root,"Blue","--location","Box 2")
a=None
def s1():
    global a
    a=A(DB); a.idle(); a.see("01-open")
    a.button("Back up"); a.see("02-backupmenu"); a.keys("{ESC}")
    a.menu("Tools->Back up to every plugged-in drive"); a.idle(); a.see("03-backedup",20)
def s2():
    a.tab(6); a.see("04-restoretab"); print(a.texts())
    a.button("Restore..."); a.see("05-restore"); a.keys("{ESC}{ESC}")
def s3():
    a.tab(1); a.menu("Tools->Restore what is selected..."); a.see("06-restsel"); a.folder(W+r"\out"); a.see("07-aftersel")
def s4():
    time.sleep(1); 
    for i,b in enumerate(["Restore","Restore"]):
        if a.dialogs(): a.press(b); a.see(f"08-{i}")
    a.idle(); a.see("09"); cmp(W+r"\Documents",W+r"\out")
def s5():
    # change, delete, then list
    for i in range(3): put(rf"{W}\Documents\y0\doc {i*4:03}.txt",b"changed"*50)
    for i in range(3): os.remove(rf"{W}\Documents\y1\doc {i*4+1:03}.txt")
    a.menu("Tools->Scan the backup roots for changes now"); a.idle(); a.see("10-scan")
    for i in range(3):
        if a.dialogs(): print("press close"); a.keys("{ESC}")
    a.menu("Tools->Restore deleted files..."); a.see("11-restdel"); a.folder(W+r"\Documents"); a.see("12"); 
for f in(s1,s2,s3,s4,s5): step(f)
a.kill()
