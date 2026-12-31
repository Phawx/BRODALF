# f1: sticks of one factory: one partition table ID, no serial number; wrong answer first, then right ones
from ui import *
def sign(d,sig):
    diskpart([f'select vdisk file="{d.vhd}"',f"uniqueid disk id={sig}"]); time.sleep(1)
def lt(d):
    for _ in range(20):
        o=ps(f"(Get-DiskImage -ImagePath '{d.vhd}' | Get-Disk | Get-Partition | ? DriveLetter | select -First 1).DriveLetter").strip()
        if len(o)==1: break
        time.sleep(.5)
    d.letters[0]=o; print("Windows gave it",d.root,os.path.exists(d.root))
def plugl(n,d):
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(1); lt(d); plugged[n]=d
def stick(name):
    d=Drive("STICK",mb=1500); sign(d,"C3072E18"); diskpart([f'select vdisk file="{d.vhd}"',"detach vdisk"]); time.sleep(2); return d
WHICH=r"Is this disk"
setup()
blue=stick("blue"); red=stick("red")
plugl("blue",blue); unplug("blue"); plugl("red",red); unplug("red"); truth.clear()
print(ps("Get-Disk | select Number,FriendlyName,SerialNumber,Signature,Size | ft -auto | out-string"))
app=Ui(DB,wait=4)
def s1(): step("Red new"); plugl("red",red); app.settle(pol("Red"),"red-new",10)
def s2():
    step("p20 deleted on the PC, week 2; Red out, the second stick in, nothing answered"); (SRC/"Photos/p20.jpg").unlink(); edit(2)
    app.button("Scan now"); time.sleep(4); app.settle(pol("?"),"x",3); unplug("red"); app.settle(pol("?"),"red-out",4); plugl("blue",blue); app.settle([(r"Never ask about","Not now")]+pol("?"),"second",8); app.main("a2-not-answered")
    cli("deleted",DB); cli("need",DB)
def s3():
    step("WRONG answer: it is Red, wiped"); app.menu("Tools->Drives..."); time.sleep(1.5); app.shot("a3-drives"); app.keys("{ESC}"); time.sleep(1)
    app.button("Say what that disk is"); app.settle([(WHICH,"Red")]+pol("?"),"wiped",12); app.main("a3-said-wiped")
def s4():
    step("true Red back"); unplug("blue"); app.settle(pol("?"),"blue-out",4); plugl("red",red); app.settle([(r"(?i)have them count",None)]+pol("?"),"red-back",12); app.main("a4-red-back")
    app.settle(pol("?"),"count",12); app.main("a4-counts")
    app.close(); says("the real Red, after a wrong answer"); cli("deleted",DB); cli("restore",DB,"C:/lab-out","--deleted"); print("on the stick:",[str(p) for p in Path(red.root).rglob("p20*")]); cli("need",DB)
for f in(s1,s2,s3,s4): tryit(f)
unplug("red")
# ---- the right answer
DB2=Path("C:/Users/Public/two.brodalf"); truth.clear()
cli("new",DB2,SRC)
red2=stick("red2"); blue2=stick("blue2"); film=stick("film")
import ui; ui.DB=DB=DB2
app=Ui(DB2,wait=4)
def r1(): step("Red new"); plugl("red",red2); app.settle(pol("Red"),"r-red-new",10); (SRC/"Photos/p19.jpg").unlink(); unplug("red"); app.settle(pol("?"),"x",4)
def r2(): step("RIGHT answer: a new drive"); plugl("blue",blue2); app.settle(pol("Blue"),"r-blue",14); app.main("b2-new-drive"); app.menu("Tools->Drives..."); time.sleep(1.5); app.shot("b2-drives"); app.keys("{ESC}"); time.sleep(1); says("a new drive"); cli("deleted",DB2)
def r3(): step("away; Red in once"); unplug("blue"); app.settle(pol("?"),"x",5); app.main("b3-both-away"); plugl("red",red2); app.settle(pol("?"),"r-red-in",8); app.main("b3-red-in"); unplug("red"); app.settle(pol("?"),"x",5); says("Red was there"); app.main("b3-settled")
def r4(): step("a stick for films, set up by mistake: not for backups"); plugl("film",film); Path(film.root,"film.mkv").write_text("x"*5000); app.settle([(WHICH,"No, it is another disk")]+pol("Films"),"r-film",10); app.main("b4-films"); says("films in, not for backups")
def r5(): step("each drive in once, then the films again"); unplug("film"); plugl("red",red2); app.settle(pol("?"),"x",6); unplug("red"); plugl("blue",blue2); app.settle(pol("?"),"x",6); unplug("blue"); plugl("film",film); app.settle(pol("?"),"x",8); app.main("b5-films-again"); says("films in again"); cli("need",DB2)
for f in(r1,r2,r3,r4,r5): tryit(f)
app.close(); says("end")
