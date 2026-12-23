from setup_db import *
base,blue,red,tiny,green=make()
DLG=("Settings","Einstellungen","Configuraci","at risk","isiko","riesgo","leave out","ausgelassen","weglassen","excluir","omitir","shows","zeigt","muestra","Set up a drive","passphrase","Passphrase","contrase","Details","details","Detalles","New database","Neue Datenbank","Nueva base")
def conf(tag,lg,th,w,h,pct):
    res(w,h); scale(pct); lang(lg); theme(th); start([DB],5); print("dpi",U.GetDpiForWindow(APP["h"])); shot(tag+"-open"); close_all(); idle(30); time.sleep(1); close_all()
    for i in range(1,7): front(APP["h"]); keys("^%d"%i,.8); shot(f"{tag}-tab{i}")
    U.ShowWindow(APP["h"],3); time.sleep(1); keys("^3",.8); shot(tag+"-max3"); keys("^1",.8); shot(tag+"-max1")
    seen=set(); n=0
    for p,i,g,raw in menu_list():
        if g or not i or i in seen or n>16 or "..." not in raw or not any(x in p for x in DLG): continue
        seen.add(i); n+=1; print("== CMD",p,i,flush=True); open_cmd(i,f"{tag}-c{i}",False); close_all()
    quit_app()
for c in (("s125de","de",1,1366,768,125),("s100es","es",1,1366,768,100),("b175de","de",2,1920,1080,175),("b150es","es",1,1920,1080,150),("s125en","en",1,1366,768,125)): step(c[0],conf,*c)
