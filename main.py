# f2: a drive partitioned anew and set up as a new one; a disk for films; the real one after a wrong "wiped"
from ui import *
setup(); app=Ui(DB,wait=4)
def s1():
    global red; step("Red new, backed up; p20 then deleted on the PC"); red=Drive("Red",mb=1500); plugged["red"]=red; app.settle(pol("Red"),"r",10); (SRC/"Photos/p20.jpg").unlink(); unplug("red"); app.settle(pol("?"),"x",4)
def s2():
    step("Red partitioned anew, to be used as the second drive Photos 2; WRONG: No, set it up as a new drive (the default)"); red.plug(); fmt(red,"Photos 2",True); plugged["red"]=red; app.settle(pol("Photos 2"),"new",14); app.main("k1-wrong-new")
    app.menu("Tools->Drives..."); time.sleep(1.5); app.shot("k1-drives"); app.keys("{ESC}"); time.sleep(1)
def s3():
    global app
    step("away, app started again: what does it say"); unplug("red"); app.settle(pol("?"),"x",4); app.close(); says("only one disk exists"); cli("need",DB); cli("deleted",DB); app=Ui(DB,wait=6); app.main("k2")
def s4():
    step("restore the deleted file"); red.plug(); plugged["red"]=red; app.settle(pol("?"),"x",6); app.main("k3"); app.menu("Tools->Restore deleted files..."); time.sleep(2); w=app.dialogs()[0]; app.button("Restore all",w); app.settle([(r"deleted from your backup roots","Close")]+pol("?"),"rest",10); app.main("k4"); unplug("red")
for f in(s1,s2,s3,s4): tryit(f)
app.close(); says("end of f2")
# ---- films, and a wrong yes, in a database of its own
import ui
DB3=Path("C:/Users/Public/three.brodalf"); ui.DB=DB=DB3; truth.clear(); cli("new",DB3,SRC); app=Ui(DB3,wait=4)
def t1():
    global red3,film; step("Red new; a films disk of the same make: Never ask"); red3=Drive("Red",mb=1500); plugged["red3"]=red3; app.settle(pol("Red"),"t-red",10); unplug("red3"); app.settle(pol("?"),"x",4)
    film=Drive("Films",mb=1500); Path(film.root,"film.mkv").write_text("x"*5000); plugged["film"]=film
    app.settle([(r"Never ask about","Never ask about")]+pol("?"),"t-film",10); app.main("f1-never-ask"); says("never ask"); unplug("film"); app.settle(pol("?"),"x",6); app.main("f2-film-out")
    plug("red3",red3); app.settle(pol("?"),"x",8); app.main("f3-red-in"); unplug("red3"); plug("film",film); app.settle(pol("?"),"x",8); app.main("f4-film-again"); says("films again"); unplug("film")
def t2():
    global blue; step("an alike new disk; WRONG: it is Red, wiped"); (SRC/"Photos/p18.jpg").unlink(); edit(2); blue=Drive("Blue",mb=1500); plugged["blue"]=blue; app.settle(pol("?","Red"),"t-blue-as-red",12); app.main("g2-said-wiped"); cli("deleted",DB3)
def t3(): step("the true Red"); unplug("blue"); edit(3); plug("red3",red3); app.settle(pol("?"),"t-true-red",14); app.main("g3-true-red"); says("the true Red"); cli("deleted",DB3)
def t4():
    step("Blue in again, partitioned anew: asked, nothing answered; then drive-lost and found"); unplug("red3"); blue.plug(); fmt(blue,"Green",True); plugged["blue"]=blue; truth["blue"]=set(); app.settle([(r"Never ask about","Not now")]+pol("?"),"t-green",10); app.main("g4-asked"); says("Blue partitioned anew"); cli("need",DB3)
for f in(t1,t2,t3,t4): tryit(f)
app.close(); says("end"); cli("need",DB3); cli("drives",DB3)
