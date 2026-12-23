from setup_db import *
base,blue,red,tiny,green=make()
def session(tag, lg, th, full):
    lang(lg); theme(th); start([DB],5); 
    look(tag+"-open"); close_all(); idle(30); time.sleep(1); close_all()
    for i in range(1,7): front(APP["h"]); keys("^%d"%i,.8); shot(f"{tag}-tab{i}"); 
    if full:
        for x in tight(APP["h"]): print("   MAINTIGHT",x)
    L=menu_list(); 
    if full: print("\n".join(f"{'(grey) ' if g else ''}{p}  [{i}]" for p,i,g,_ in L))
    seen=set(); n=0
    for p,i,g,raw in L:
        if g or not i or i in seen or not ("..." in raw or "\u2026" in raw or i==9999): continue
        seen.add(i); print("== CMD",p,i,flush=True)
        if any(w in p for w in ("Exit","Beenden","Salir")): continue
        if not full and n>14: continue
        n+=1
        d=open_cmd(i,f"{tag}-c{i}"); close_all()
        if not tops(APP["pid"]): print("APP GONE after",p); start([DB],5); close_all()
        idle(20)
    keys("^1"); quit_app()
step("en", session, "en", "en", 1, True)
step("de", session, "de", "de", 1, True)
step("es-dark", session, "esD", "es", 2, True)
print(ps(r"Get-Content $env:LOCALAPPDATA\BRODALF\brodalf.log -Tail 60"))
