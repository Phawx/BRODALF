from story import *
sys.stderr=sys.stdout
DBP.parent.mkdir(parents=True,exist_ok=True)
for i in range(12): w(f"Documents/doc{i}.txt",f"doc {i} v1\n"*20)
for i in range(6): w(f"Pictures/2024/img{i}.jpg",os.urandom(300000))
w("Documents/Work/thesis.docx",b"thesis v1"*500); w("Documents/Work/budget.xlsx",b"budget v1"*300)
A={}
@step
def first():
    cli("new",DBP,PC/"Documents",PC/"Pictures")
    A["s"]=S(); s=A["s"]; s.settle(); s.shot("open"); s.say("open"); print(s.app.menus()); print(s.app.texts())
@step
def plug_red():
    s=A["s"]; A["red"]=Drive("Red",mb=1500); time.sleep(4); s.shot("red-plugged"); s.settle(["Set it up","Back up now","OK"]); s.shot("after-red"); s.say("after red"); drivecheck([A["red"]],"")
    print(truth())
@step
def plug_blue():
    s=A["s"]; A["blue"]=Drive("Blue",mb=900,fs="exfat"); time.sleep(4); s.shot("blue-plugged"); s.settle(["Set it up","Back up now","OK"]); s.shot("after-blue"); s.say("after blue"); drivecheck([A["red"],A["blue"]],""); print(truth())
@step
def unplug_edit():
    s=A["s"]; A["red"].unplug(); time.sleep(2); w("Documents/Work/thesis.docx",b"thesis v2"*500); (PC/"Documents/doc3.txt").unlink(); os.rename(PC/"Documents/doc4.txt",PC/"Pictures/doc4.txt")
    s.app.button("Scan now"); s.settle(); s.shot("scan"); s.say("scan")
    for t in ("^2","^3","^4","^5","^6","^1"): s.app.win.set_focus(); s.app.keys(t); time.sleep(1.5); s.shot("tab"+t[1])
@step
def ask_backup():
    s=A["s"]; s.app.button("Back up"); time.sleep(1); s.shot("backup-menu"); s.app.keys("{ESC}")
    print(uiatexts(s.app.win.handle)[0]); print([b.window_text() for b in uiatexts(s.app.win.handle)[1]])
@step
def end():
    A["s"].app.close(); cli("status",DBP); cli("need",DBP)
runall()
