from ui import *
def pol(name,which="No, set it up as a new drive"):
    return [(r"Set this disk up again as","Set it up again"),(r"Is this disk",which),(r"Never ask about","Set it up as a backup drive"),
            (r"You can test the drive later","OK",name),(r"Have them count","Have them count"),(r"Back up now","Back up now"),(r"Not now","Not now"),(r"","OK")]
setup()
red=Drive("Red",mb=1500); plugged["red"]=red
app=Ui(DB,wait=5)
def s1():
    step("Red new"); app.settle(pol("Red"),"red-new"); says("Red set up")
def s2():
    step("Red out; the alike new Blue is said (wrongly) to be Red, wiped"); unplug("red"); (SRC/"Photos/p20.jpg").unlink(); edit(2)
    global blue; blue=plugged["blue"]=Drive("Blue",mb=1500); app.settle(pol("Blue","Red"),"blue-as-red",10); app.main("b1"); says("Blue taken for Red")
def s3():
    step("Blue out, true Red in"); unplug("blue"); edit(3); plug("red",red); app.settle([(r"(?i)older copies|count again",None)]+pol("?"),"true-red",10); app.main("b2"); says("true Red back, left open")
def s3b():
    step("say: have them count"); app.settle(pol("?"),"true-red2",10); app.main("b3"); says("true Red counted")
def s4():
    step("Red out, Blue in"); unplug("red"); plug("blue",blue); app.settle(pol("?"),"blue-again",8); app.main("b4"); says("both")
def s5():
    step("Blue re-partitioned, said (wrongly) to be a new drive Green"); app.close(); fmt(blue,"Green",True); says("before")
    global app2; go()
def go():
    global app; app=Ui(DB,wait=5); app.settle(pol("Green"),"green",8); app.main("b5"); says("wiped Blue called new"); cli("need",DB); cli("status",DB)
def s6():
    step("Red in too, backup all"); plug("red",red); app.settle(pol("?"),"red+green",8); app.main("b6"); says("red+green")
for f in(s1,s2,s3,s3b,s4,s5,s6): tryit(f)
app.close()
