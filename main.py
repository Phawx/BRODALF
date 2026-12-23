from h import *
W=Path("C:/w"); W.mkdir(); os.environ["BRODALF_LOG"]=str(OUT/"app.log")
def wr(p,t): p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t)
@step("case")
def _():
    R=W/"Docs"; DB=W/"case.brodalf"
    for n in ("Exports/kept.txt","Exports/gone.txt","Exports/2024/old.txt","b.txt"): wr(R/n,"contents of "+n)
    d=Drive("Case",mb=600); c("new",DB,R); c("option",DB,"reserve_mb","1"); c("target",DB,"1"); c("scan",DB); c("drive",DB,d.root,"Case"); c("backup",DB,"Case")
    (R/"Exports/gone.txt").unlink(); (R/"Exports/2024/old.txt").unlink(); (R/"Exports/2024").rmdir()
    c("scan",DB); os.rename(R/"Exports",R/"eXPORTS"); c("scan",DB); c("tree",DB); c("deleted",DB)
    c("restore",DB,W/"o1","--deleted","--path","Docs/eXPORTS"); print(sorted(str(p) for p in (W/"o1").rglob("*")))
    d.delete()
@step("words")
def _():
    R=W/"PC"; DB=W/"words.brodalf"
    for n in ("letter.txt","other.txt","Work/plan.txt","Work/notes.txt","Work/budget.txt","Fine/a.txt","Fine/b.txt","only-blue.txt"): wr(R/n,"first contents of "+n)
    red,blue=Drive("Red",mb=600),Drive("Blue",mb=600)
    c("new",DB,R); c("option",DB,"reserve_mb","1"); c("scan",DB)
    for d in (red,blue): c("drive",DB,d.root,d.label)
    c("backup",DB,"Red"); c("backup",DB,"Blue"); 
    wr(R/"letter.txt","a week of work"); wr(R/"Work/plan.txt","a week of plans"); wr(R/"Work/copy of notes.txt","first contents of Work/notes.txt"); wr(R/"Work/new.txt","brand new")
    c("scan",DB); c("tree",DB)
    red.unplug(); blue.unplug(); c("tree",DB); c("search",DB,"letter")
    for lang in ("en","de"):
        try: c("option",DB,"language",lang)
        except Exception as x: print(x)
        a=App(DB,wait=8); a.shot("away-start-"+lang); a.keys("^1"); time.sleep(1)
        tv=[x for x in a.win.descendants() if "TreeView" in x.class_name()][0]
        r=tv.roots()[0]; r.expand(); r.select(); time.sleep(1); a.shot("away-root-"+lang)
        lv=[x for x in a.win.descendants() if x.control_id()==129][0]
        for i in range(lv.item_count()):
            print([lv.item(i,k).text() for k in range(lv.column_count())])
        for name in ("letter.txt","other.txt"):
            for i in range(lv.item_count()):
                if lv.item(i).text()==name: lv.item(i).click(); time.sleep(1.5); a.shot("away-"+name.split(".")[0]+"-"+lang)
        for ch in r.children():
            if ch.text().startswith("Work"):
                ch.select(); time.sleep(1); a.shot("away-work-"+lang)
                for i in range(lv.item_count()): print([lv.item(i,k).text() for k in range(lv.column_count())])
                for i in range(lv.item_count()):
                    if "copy of" in lv.item(i).text(): lv.item(i).click(); time.sleep(1.5); a.shot("away-copy-"+lang)
        print(a.texts())
        if lang=="en":
            red.plug(); time.sleep(8); a.shot("red-back"); c("drives",DB) if 0 else None
            a.keys("^3"); time.sleep(1); a.shot("red-tab3"); a.keys("^6"); time.sleep(1); a.shot("red-tab6")
            red.unplug(); time.sleep(4)
        a.close()
    red.plug(); blue.plug(); c("drive-lost",DB,"Red","broken","--yes"); blue.unplug()
    a=App(DB,wait=8); a.keys("^1"); time.sleep(1); tv=[x for x in a.win.descendants() if "TreeView" in x.class_name()][0]; tv.roots()[0].select(); time.sleep(1)
    a.keys("^6"); time.sleep(2); a.shot("restore-doubt"); print(a.texts()); a.close()
print("done",time.time()-T0)
