from setup import *
S={}
def a():
    fill(); S["red"]=Drive("Red",mb=900); S["blue"]=Drive("Blue",fs="exfat",mb=900)
    cli("new",DB,DOCS,PICS); cli("drive",DB,S["red"].root,"Red"); cli("drive",DB,S["blue"].root,"Blue")
    cli("backup",DB,"--plugged","--scan"); S["red"].unplug()
def b():
    for i in range(6): w(DOCS/f"Letters/letter {i}.txt",f"letter {i} SECOND ".encode()*60)
    os.rename(DOCS/"Letters/letter 10.txt",DOCS/"Letters/LETTER 10.txt")
    os.rename(DOCS/"Letters/letter 11.txt",DOCS/"Letters/to aunt.txt"); os.remove(DOCS/"Letters/letter 12.txt")
    w(DOCS/"new after red.txt","only on Blue")
    w(DOCS/"Budget.xlsx",R.randbytes(20000))
    cli("backup",DB,S["blue"].root,"--scan"); S["want"]=tree(DOCS); S["wantp"]=tree(PICS); S["blue"].unplug()
def c():
    wipe_pc(); S["red"].plug()
    app=S["app"]=App(None,wait=6); dump(app,"c1-start"); print(app.texts()); print(app.menus())
def d():
    app=S["app"]
    for m in ("File->Recover the database from a backup drive...","File->Recover"):
        try: app.menu(m); break
        except Exception as e: print("menu",m,e)
    time.sleep(3); dump(app,"d1")
def e():
    app=S["app"]; app.keys("{ENTER}"); time.sleep(4); dump(app,"e1"); app.keys("{ENTER}"); time.sleep(4); dump(app,"e2")
    app.keys("{ENTER}"); time.sleep(4); dump(app,"e3")
def f():
    app=S["app"]; S["blue"].plug(); time.sleep(6); dump(app,"f1"); print(app.texts())
for s in (a,b,c,d,e,f): step(s)
