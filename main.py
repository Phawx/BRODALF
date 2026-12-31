from ui import *
setup(); app=Ui(DB,wait=4)
def s1():
    global red; step("Red new"); red=Drive("Red",mb=1500); plugged["red"]=red; app.settle(pol("Red"),"red-new",10); None
def s1b():
    global film; step("a films disk of the same make, never a backup drive: Never ask; then out; then in again"); unplug("red"); app.settle(pol("?"),"x",4); film=Drive("Films",mb=1500); Path(film.root,"film.mkv").write_text("x"*5000); plugged["film"]=film
    app.settle([(r"Never ask about","Never ask about")]+pol("?"),"film",10); app.main("f1"); unplug("film"); app.settle(pol("?"),"film-out",6); app.main("f2")
    plug("red",red); app.settle(pol("?"),"red-after-film",8); app.main("f3"); unplug("red"); plug("film",film); app.settle(pol("?"),"film-again",8); app.main("f4"); app.button("Set that disk up"); app.settle([(r"",None)],"setthat",6); app.keys("{ESC}"); unplug("film"); plug("red",red); app.settle(pol("?"),"red2",6)
def s2():
    global blue; step("p20 deleted; Red out; alike new Blue in; WRONG: it is Red, wiped"); (SRC/"Photos/p20.jpg").unlink(); edit(2); unplug("red"); app.settle(pol("?"),"red-out",4)
    blue=Drive("Blue",mb=1500); plugged["blue"]=blue; app.settle(pol("?","Red","Yes, it was wiped"),"blue-as-red",12); app.main("b2"); None; cli("deleted",DB)
def s3():
    step("Blue out, true Red in: question left open"); unplug("blue"); edit(3); plug("red",red); app.settle([(r"(?i)have them count",None)]+pol("?"),"true-red",10); app.main("b3"); None
def s3b(): step("say: have them count"); app.settle(pol("?"),"count",12); app.main("b3b"); None; cli("deleted",DB)
def s4(): step("Red out, Blue in"); unplug("red"); plug("blue",blue); app.settle(pol("?"),"blue-again",8); big(app); app.settle(pol("?"),"blue-bk",10); app.main("b4"); None
def s5():
    step("Blue partitioned anew (diskpart clean) and put back; WRONG: a new drive, Green"); unplug("blue"); blue.plug(); fmt(blue,"Green",True); plugged["green"]=blue; plugged["blue"]=None; truth["blue"]=set(); app.settle(pol("Green"),"green",12); app.main("b5"); None
def s6(): step("Red in too, back up both, then all away"); plug("red",red); app.settle(pol("?"),"red+green",8); app.menu("Tools->Back up to every plugged-in drive"); app.settle(pol("?"),"both-bk",12); app.main("b6"); None; unplug("red"); app.settle(pol("?"),"x",5); app.main("b6b")
for f in(s1,s1b,s2,s3,s3b,s4,s5,s6): tryit(f)
app.close(); says("end"); cli("need",DB); cli("drives",DB)
