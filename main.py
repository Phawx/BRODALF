from ui import *
setup(); app=Ui(DB,wait=4); Y="Yes, it was wiped"
def s1():
    global red,blue; step("Red, then alike Blue: both set up rightly, both hold all but week 2 files (Blue only) and p20 (Red only)"); red=Drive("Red",mb=1500); plugged["red"]=red; app.settle(pol("Red"),"r",10)
    (SRC/"Photos/p20.jpg").unlink(); edit(2); unplug("red"); app.settle(pol("?"),"x",4); blue=Drive("Blue",mb=1500); plugged["blue"]=blue; app.settle(pol("Blue"),"b",12); app.main("g1")
def s2():
    step("Blue partitioned anew; asked, the person picks the wrong one: Red"); unplug("blue"); app.settle(pol("?"),"x",4); blue.plug(); fmt(blue,"Blue",True); plugged["blue"]=blue; app.settle(pol("?","Red",Y),"mix",12); app.main("g2")
def s3():
    step("both away"); unplug("blue"); app.settle(pol("?"),"x",6); app.main("g3")
def s4():
    step("true Red in: Have them count"); plug("red",red); app.settle(pol("?"),"true",14); app.main("g4"); unplug("red"); app.settle(pol("?"),"x",5); app.main("g5")
def s5():
    step("week 5: a change; big button's advice; restore deleted in the window with the drive away, then in"); app.menu("Tools->Restore deleted files..."); app.settle([(r"",None)],"rd",8); 
    for w in app.dialogs(): print(app.texts(w)[:3000])
    app.keys("{ESC}"); time.sleep(1); app.main("g6")
def s6():
    global app
    step("Red marked lost (command line, app closed); weeks later it turns up and is plugged in"); app.close(); says("before lost"); cli("drive-lost",DB,"Red","lost","--yes"); cli("drives",DB); app=Ui(DB,wait=5); app.settle(pol("?"),"x",5); app.main("g7"); plug("red",red); app.settle([(r"(?i)lost","Not now")]+pol("?"),"found",10); app.main("g8")
for f in(s1,s2,s3,s4,s5,s6): tryit(f)
app.close(); says("end"); cli("need",DB); cli("drives",DB); cli("deleted",DB)
