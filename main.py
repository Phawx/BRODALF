from ui import *
NEW=[(r"Is this disk (your|one of your)","No, set it up as a new drive"),(r"(?i)name.*\bName\b|What do you call|name for",None)]
setup()
red=Drive("Red",mb=1500); plugged["red"]=red
app=Ui(DB,wait=5); print(app.menus()[:3000])
def pol(name,which="No, set it up as a new drive"):
    return [(r"Set this disk up again as","Set it up again"),(r"Is this disk",which),(r"Never ask about","Set it up as a backup drive"),
            (r"You can test the drive later","OK",name),(r"Back up now","Back up now"),(r"Not now","Not now"),(r"","OK")]
def s1():
    step("Red, new, plugged in as the app starts"); app.settle(pol("Red"),"red-new"); app.main("a1"); says("Red set up")
def s2():
    step("Red out, week 2, Blue alike in"); unplug("red"); app.settle(pol("Red"),"red-out",4); app.main("a2"); edit(2)
    plugged["blue"]=Drive("Blue",mb=1500); app.settle(pol("Blue"),"blue-new",10); app.main("a3"); says("Blue set up as new")
def s3():
    step("Blue out, week 3, Red in, big button"); global blue; blue=unplug("blue"); edit(3); plug("red",red); app.settle(pol("?"),"red-again",8); app.main("a4"); says("Red back")
def s4():
    step("closed; Red formatted, opened again: wiped Red is the right answer"); app.close(); fmt(red,"Red"); says("before open"); go()
def go():
    global app; app=Ui(DB,wait=5); app.settle(pol("?","Red"),"red-wiped",8); app.main("a5"); says("Red wiped, set up again")
def s5():
    step("Red out, Blue in with Red's letter"); unplug("red"); blue.plug(); plugged["blue"]=blue; letter(blue,"G"); app.settle(pol("?"),"blue-G",8); app.main("a6"); says("Blue at G")
for f in(s1,s2,s3,s4,s5): tryit(f)
cli("status",DB); cli("need",DB)
app.close()
