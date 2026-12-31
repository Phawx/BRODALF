from ui import *
setup(); app=Ui(DB,wait=4)
def s1():
    global red; step("Red new, backed up; p20 then deleted on the PC"); red=Drive("Red",mb=1500); plugged["red"]=red; app.settle(pol("Red"),"r",10); (SRC/"Photos/p20.jpg").unlink(); unplug("red"); app.settle(pol("?"),"x",4)
def s2():
    step("Red partitioned anew, to be used as the second drive Photos 2; answered: No, set it up as a new drive (the default)"); red.plug(); fmt(red,"Photos 2",True); plugged["red"]=red; app.settle(pol("Photos 2"),"new",14); app.main("k1")
def s3():
    global app
    step("away, app started again: what does it say"); unplug("red"); app.settle(pol("?"),"x",4); app.close(); says("only one disk exists"); cli("need",DB); cli("deleted",DB); app=Ui(DB,wait=6); app.main("k2")
def s4():
    step("restore the deleted file"); red.plug(); plugged["red"]=red; app.settle(pol("?"),"x",6); app.main("k3"); app.menu("Tools->Restore deleted files..."); time.sleep(2); w=app.dialogs()[0]; app.button("Restore all",w); app.settle([(r"deleted from your backup roots","Close")]+pol("?"),"rest",10); app.main("k4")
for f in(s1,s2,s3,s4): tryit(f)
app.close()
