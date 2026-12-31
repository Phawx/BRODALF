from ui import *
import ui
def lt(d):
    for _ in range(20):
        o=ps(f"(Get-DiskImage -ImagePath '{d.vhd}' | Get-Disk | Get-Partition | ? DriveLetter | select -First 1).DriveLetter").strip()
        if len(o)==1: break
        time.sleep(.5)
    d.letters[0]=o; print("Windows gave it",d.root)
def plug(n,d): diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(1); lt(d); plugged[n]=d
def unplug(n): snap(); d=plugged[n]; diskpart([f'select vdisk file="{d.vhd}"',"detach vdisk"]); plugged[n]=None; time.sleep(1); os.system("mountvol /R"); print("unplugged",n)
setup(); app=Ui(DB,wait=4); Y="Yes, it was wiped"
# both disks made beforehand and given one letter, as in one dock
app.close(); red=Drive("Red",mb=1500); plugged["red"]=red; unplug("red"); blue=Drive("Blue",mb=1500); plugged["blue"]=blue; unplug("blue"); truth.clear(); app=Ui(DB,wait=4)
def s1():
    step("Red, then alike Blue at the same letter: both set up rightly"); plug("red",red); app.settle(pol("Red"),"r",10); edit(2); unplug("red"); app.settle(pol("?"),"x",4); plug("blue",blue); app.settle(pol("Blue"),"b",12); app.main("h1")
def s2():
    global app
    step("Blue partitioned anew; the person picks the wrong one: Red"); unplug("blue"); app.settle(pol("?"),"x",4); app.close(); says("two drives"); app=Ui(DB,wait=4); app.settle(pol("?"),"x",4)
    blue.vhd.exists(); diskpart([f'select vdisk file="{blue.vhd}"',"attach vdisk","clean","create partition primary",'format fs=ntfs quick label="Blue"',"assign"]); lt(blue); plugged["blue"]=blue; app.settle(pol("?","Red",Y),"mix",12); app.main("h2")
def s3():
    global app
    step("both away"); unplug("blue"); app.settle(pol("?"),"x",6); app.main("h3"); app.close(); says("mixed up"); cli("need",DB)
def s4():
    global app
    step("true Red in, not counted / counted"); app=Ui(DB,wait=4); plug("red",red); app.settle(pol("?"),"true",14); app.main("h4"); unplug("red"); app.settle(pol("?"),"x",5); app.main("h5"); app.close(); says("true Red counted"); cli("need",DB); cli("drives",DB)
for f in(s1,s2,s3,s4): tryit(f)
