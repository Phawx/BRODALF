from ui import *
YES="Yes, it was wiped"
def sign(d,sig):
    diskpart([f'select vdisk file="{d.vhd}"',f"uniqueid disk id={sig}"]); time.sleep(1)
    print(ps("Get-Disk | select Number,FriendlyName,SerialNumber,Signature,Size | ft -auto | out-string"))
def lt(d,l=None):
    for _ in range(20):
        o=ps(f"(Get-DiskImage -ImagePath '{d.vhd}' | Get-Disk | Get-Partition | ? DriveLetter | select -First 1).DriveLetter").strip()
        if len(o)==1: break
        time.sleep(.5)
    d.letters[0]=o; print("Windows gave it",d.root,os.path.exists(d.root))
def plugl(n,d):
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(1); lt(d); plugged[n]=d
setup()
# both sticks as they come from one factory: same disk signature, other volume number, always at one letter
L="U"
blue=Drive("STICK",mb=1500); sign(blue,"C3072E18"); diskpart([f'select vdisk file="{blue.vhd}"',"detach vdisk"]); time.sleep(2)
red=Drive("STICK",mb=1500); sign(red,"C3072E18"); diskpart([f'select vdisk file="{red.vhd}"',"detach vdisk"]); time.sleep(2)
plugl("blue",blue); unplug("blue"); plugl("red",red); unplug("red"); truth.clear()
app=Ui(DB,wait=4)
def s1(): step("Red new"); plugl("red",red); app.settle(pol("Red"),"red-new",10); app.main("c1"); None
def s2():
    step("p20 deleted on the PC, week 2; Red out, the second stick in, nothing answered"); (SRC/"Photos/p20.jpg").unlink(); edit(2);
    app.button("Scan now"); time.sleep(4);     unplug("red"); app.settle(pol("?"),"red-out",4); plugl("blue",blue); app.settle([(r"wiped",None)]+pol("?"),"second",10); app.main("c2"); None
def s3():
    step("answer: Yes, it was wiped"); w=app.dialogs()
    if not w: app.button("Set it up again")
    app.settle(pol("Blue","Red",YES),"yes-wiped",12); app.main("c3"); None
def s4():
    step("true Red back"); unplug("blue"); app.settle(pol("?"),"blue-out",4); plugl("red",red); app.settle(pol("Old Red","No",extra=[(r"(?i)another disk|different disk|cloned|copy of","Not now")]),"red-back",12); app.main("c4"); None
    app.close(); says("end"); cli("deleted",DB); cli("restore",DB,"C:/lab-out","--deleted"); print("on the stick:",[str(p) for p in Path(red.root).rglob("p20*")]); cli("need",DB)
for f in(s1,s2,s3,s4): tryit(f)
