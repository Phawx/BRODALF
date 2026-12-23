from jj import *
src=Path("C:/Users/Public/Anna"); make(src/"Documents"); make(src/"Pictures",40,4,8)
a=App(None); setapp(a)
@step("start")
def _(): shot("start"); maintext(); print(a.menus())
@step("new")
def _():
    a.menu("File->New database..."); shot("new"); dd()
@step("cli db and open")
def _():
    a.keys("{ESC}"); time.sleep(1); dd(); a.close()
    db=str(src.parent/"family.brodalf")
    cli("init",db); cli("add",db,str(src/"Documents"),str(src/"Pictures"))
    setapp(App(db,5)); idle(); shot("open"); dd(); maintext(); print(A.menus()); log()
R=Drive("RED",mb=2500); 
@step("plugged red")
def _():
    time.sleep(3); shot("red plugged"); dd()
@step("set it up")
def _():
    press("Set it up"); shot("setup1"); dd()
@step("ok")
def _():
    for i in range(6):
        if not dlg(): break
        a=dlg()[0]
        for t in ("OK","Set it up","Set up","Back up now","Continue","Yes"):
            if press(t): break
        shot(f"next{i}"); dd()
    idle(); shot("after"); dd(); maintext(); log()
vis(R,src=src)
