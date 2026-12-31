from ui import *
YES="Yes, it was wiped"
def pol(name,which):
    return [(r"Set this disk up again as","Set it up again"),(r"wiped\?.*Yes, it was wiped",YES),(r"Is this disk",which),(r"Never ask about","Set it up as a backup drive"),
            (r"You can test the drive later","OK",name),(r"Have them count","Have them count"),(r"Back up now","Back up now"),(r"Not now","Not now"),(r"","OK")]
def sign(d,sig):
    diskpart([f'select vdisk file="{d.vhd}"',f"uniqueid disk id={sig}","uniqueid disk"]); time.sleep(1)
    print(ps(f"Get-Disk | select Number,FriendlyName,SerialNumber,Signature,Size | ft -auto | out-string"))
setup()
red=Drive("STICK",mb=1500); plugged["red"]=red; sign(red,"C3072E18")
app=Ui(DB,wait=5)
def s1(): step("Red new"); app.settle(pol("Red",""),"red-new"); says("Red set up")
def s2():
    global blue
    step("p20 deleted on the PC; scanned; Red out; second stick with the same factory disk signature in, at the same letter")
    (SRC/"Photos/p20.jpg").unlink(); edit(2); unplug("red"); app.settle(pol("",""),"red-out",4)
    L=red.letters[0]; blue=Drive("STICK",mb=1500); 
    app.settle([(r"","Not now")],"new-stick",5)
    plugged["blue"]=blue; blue.unplug(); 
    blue.plug(); sign(blue,"C3072E18"); letter(blue,L); app.settle([(r"Is this disk",None),(r"","OK")],"same-sign",8); app.main("c2"); says("same signature stick in, nothing said yet")
def s3():
    step("open again with that stick in: what does it say and ask; answer as it leads"); app.close(); go()
def go():
    global app; app=Ui(DB,wait=6); app.shot("c3a"); app.settle(pol("Blue","Red"),"as-led",10); app.main("c3"); says("answered as led")
def s4():
    step("true Red back"); unplug("blue"); time.sleep(3); plug("red",red); app.settle([(r"","Not now")]+pol("Old Red","?"),"red-back",10); app.main("c4"); says("Red back"); app.close()
    cli("deleted",DB); cli("restore",DB,"C:/lab-out","--deleted"); print("restored:",[str(p) for p in Path("C:/lab-out").rglob("*.jpg")] if Path("C:/lab-out").exists() else None)
    print("on the stick:",[str(p) for p in Path(red.root).rglob("p20*")])
    cli("need",DB); cli("status",DB)
for f in(s1,s2,s3,s4): tryit(f)
