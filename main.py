from ui import *
setup(); app=Ui(DB,wait=4)
def s1():
    global red; step("Red new, plugged in while the app is open"); red=Drive("Red",mb=1500); plugged["red"]=red; app.settle(pol("Red"),"red-new",10); app.main("d1"); says("Red set up")
def s2():
    global blue; step("week 2: Red out; alike new Blue in; right answer: new"); (SRC/"Photos/p20.jpg").unlink(); edit(2); unplug("red"); app.settle(pol("?"),"red-out",4)
    blue=Drive("Blue",mb=1500); plugged["blue"]=blue; app.settle(pol("Blue"),"blue-new",12); app.main("d2"); says("Blue set up as new")
def s3():
    step("week 3: Blue out, Red in, big button"); unplug("blue"); edit(3); plug("red",red); app.settle(pol("?"),"red-again",8); app.main("d3"); says("Red in, before backup"); big(app); app.settle(pol("?"),"red-bk",12); app.main("d3b"); says("Red backed up")
def s4():
    step("Red formatted in Explorer while away; right answer: it was wiped"); fmt(red,"Red"); snap(); app.settle([(r"Yes, it was wiped",None)]+pol("?"),"fmt",10); app.main("d4"); says("formatted, nothing said yet")
    app.settle(pol("?","Red","Yes, it was wiped"),"fmt2",12); app.main("d4b"); says("said: wiped")
def s5():
    step("a films disk alike, never to be a backup drive: Never ask"); unplug("red"); global film; film=Drive("Films",mb=1500); Path(film.root,"film.mkv").write_text("x"*5000); plugged["film"]=film
    app.settle([(r"Never ask about","Never ask about")]+pol("?"),"film",10); app.main("d5"); says("films disk in, never ask"); unplug("film"); app.settle(pol("?"),"film-out",5); app.main("d5b"); says("films disk out")
    plug("film",film); app.settle(pol("?"),"film-again",8); app.main("d5c"); says("films disk in again"); unplug("film")
def s6():
    step("Blue in at another letter, then Red too; both backed up"); blue.plug(); plugged["blue"]=blue; time.sleep(2); letter(blue,"G"); app.settle(pol("?"),"blue-G",8); plug("red",red); app.settle(pol("?"),"both",8); app.main("d6"); app.menu("Tools->Back up to every plugged-in drive"); app.settle(pol("?"),"both-bk",12); app.main("d6b"); says("both in")
def s7():
    step("letters swapped"); unplug("red"); unplug("blue"); blue.plug(); plugged["blue"]=blue; time.sleep(1); letter(blue,"R"); letter(blue,"Z") if red.letters[0]!="Z" else None; plug("red",red); app.settle(pol("?"),"swap",8); app.main("d7"); says("letters changed")
for f in(s1,s2,s3,s4,s5,s6,s7): tryit(f)
app.close(); cli("need",DB); cli("status",DB); cli("deleted",DB); cli("restore",DB,"C:/lab-out")
d={p.relative_to(SRC).as_posix():p.read_bytes() for p in SRC.rglob("*") if p.is_file()}
r={p.relative_to("C:/lab-out").as_posix():p.read_bytes() for p in Path("C:/lab-out").rglob("*") if p.is_file()}
print("restore vs PC: same",sum(r.get(k,r.get("Family/"+k))==v for k,v in d.items()),"of",len(d),"restored",len(r))
