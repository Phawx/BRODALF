from h import *
import winreg
W=Path("C:/w"); W.mkdir(); os.environ["BRODALF_LOG"]=str(OUT/"app.log")
def wr(p,t): p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t)
def lang(l):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,l)
def tree(a): return [x for x in a.win.descendants() if "TreeView" in x.class_name()][0]
def files(a): return [x for x in a.win.descendants() if x.control_id()==129][0]
def pick(a,name):
    lv=files(a)
    for i in range(lv.item_count()):
        if lv.item(i).text()==name: lv.item(i).click(); time.sleep(1.5); return
    print("no",name)
@step("words")
def _():
    R=W/"PC"; DB=W/"words.brodalf"
    for n in ("letter.txt","other.txt","Work/plan.txt","Work/notes.txt","starred.txt"): wr(R/n,"first contents of "+n)
    red,blue=Drive("Red",mb=600),Drive("Blue",mb=600); (W/"Dropbox").mkdir()
    c("new",DB,R); c("option",DB,"reserve_mb","1"); c("scan",DB)
    for d in (red,blue): c("drive",DB,d.root,d.label)
    c("place",DB,W/"Dropbox","Dropbox folder on this PC")
    wr(R/"Work/late.txt","only on blue"); c("scan",DB); c("backup",DB,"Blue"); (R/"Work/late.txt").rename(W/"late.txt"); c("backup",DB,"Red"); (W/"late.txt").rename(R/"Work/late.txt")
    wr(R/"star2.txt","only starred"); c("star",DB,"PC/star2.txt"); c("scan",DB); c("backup",DB,"Dropbox folder on this PC")
    wr(R/"letter.txt","a week of work"); wr(R/"Work/copy of notes.txt","first contents of Work/notes.txt"); c("scan",DB); c("tree",DB); c("versions",DB,"PC/star2.txt")
    c("drive-lost",DB,"Red","broken","--yes"); c("restore-plan",DB)
    for l in ("en","de","es"):
        lang(l); a=App(DB,wait=8); dd(a); press(a,"Not now") or a.keys("{ESC}"); time.sleep(5)
        a.keys("^1"); time.sleep(1); r=tree(a).roots()[0]; r.expand(); r.select(); time.sleep(1); a.shot("root-"+l)
        pick(a,"star2.txt"); a.shot("star2-"+l); pick(a,"letter.txt"); a.shot("letter-"+l)
        r.select(); time.sleep(1); a.keys("^6"); time.sleep(2); a.shot("restore-"+l)
        for x in a.win.descendants():
            if x.is_visible() and "Red" in x.window_text(): print(l,repr(x.window_text()[:900]))
        a.keys("^2"); time.sleep(2); a.shot("next-"+l); a.close()
    red.unplug(); blue.unplug(); c("tree",DB); lang("de"); a=App(DB,wait=8); a.keys("^1"); time.sleep(1); r=tree(a).roots()[0]; r.expand(); r.select(); time.sleep(1); pick(a,"letter.txt"); a.shot("away-de"); a.close()
print("done",time.time()-T0)
