from lab import *; from story_setup import *; import traceback
def step(name,f):
    print("=====",name,flush=True)
    try: return f()
    except Exception: traceback.print_exc(); 
r=random.Random(7); W=Path("C:/life"); W.mkdir(); HOME=W/"me"; F=mk(HOME,200,r); db=W/"life.brodalf"; good=table(HOME)
cli("new",db,HOME/"Documents",HOME/"Pictures"); cli("scan",db)
red=Drive("Red"); blue=Drive("Blue")
for d in(red,blue): cli("drive",db,d.root,d.label); cli("backup",db,d.root,"--scan")
def say(a,n):
    a.shot(n); print(a.texts()[:6000])
    for w in a.dialogs():
        print("DIALOG",w.window_text(),w.class_name()); print(a.texts(w)[:3000])
        try: a.uia(w).print_control_identifiers(depth=4)
        except Exception as e: print("uia",e)
app=App(db,wait=6); step("open",lambda:say(app,"01-open")); print(app.menus())
bad=attack(r.sample(F,30),r,"random")
step("press back up",lambda:(app.button("Back up"),time.sleep(3),say(app,"02-backup-menu")))
step("menu choice",lambda:(app.keys("{DOWN}{ENTER}"),time.sleep(15),say(app,"03-after-backup")))
def tab(name):
    u=app.uia(); u.child_window(title_re=name+".*",control_type="TabItem").click_input(); time.sleep(1.5)
step("restore tab",lambda:(tab("Restore"),say(app,"04-restore-tab")))
step("restore everything",lambda:(app.button("Restore everything"),time.sleep(3),say(app,"05-restore-all")))
app.close(); red.unplug(); blue.unplug()
