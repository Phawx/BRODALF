from common import *
import lab
def deleted_ui(a):
    it=[x for x in a.win.menu().items()[2].sub_menu().items() if "eleted" in x.text()] if len(a.win.menu().items())>2 else []
    for m in a.win.menu().items():
        s=m.sub_menu()
        for x in (s.items() if s else []):
            if x.text().replace("&","").startswith("Deleted files"): it=[x]
    a.win.post_message(0x111,it[0].item_id(),0); time.sleep(2)
@step
def deleted_all():
    fresh(); OLD=tree(DOC); OLDP=tree(PIC); D=setup("Red")
    gone=[p for p in sorted((DOC/"2024").rglob("*")) if p.is_file()][:7]+[DOC/"thesis.docx"]
    for p in gone: p.unlink()
    cli("scan",DB); a=App(DB,wait=6); idle(a); esc(a)
    deleted_ui(a); snap(a,"del-list",True); press(a,"Restore all"); snap(a,"del-where",True); press(a,"Put them back"); show(a,"del-done"); esc(a); print(log(a)[-1200:])
    cmp(OLD,tree(DOC),"Work after restore all"); cmp(OLDP,tree(PIC),"Family untouched")
    # whole folders, from both roots
    shutil.rmtree(DOC/"2023"); shutil.rmtree(PIC/"Baby"); a.button("Scan now"); idle(a); esc(a)
    deleted_ui(a); a.keys("^a"); time.sleep(.5); snap(a,"fol-list",True); press(a,"Restore their folders"); snap(a,"fol-where",True); press(a,"Put them back"); show(a,"fol-done"); esc(a); print(log(a)[-1200:])
    cmp(OLD,tree(DOC),"Work after folders"); cmp(OLDP,tree(PIC),"Family after folders"); a.close(); D["Red"].delete()
@step
def two_pcs():
    fresh(); D=setup("Red","Blue"); other=U/"Documents"/"family-laptop.brodalf"; shutil.copy(DB,other)
    mine={p:p.read_bytes() for p in sorted((DOC/"2025").glob("*.docx"))[:6]}
    # on the other PC: files changed, renamed and deleted there, backed up to Red
    P2=sorted((DOC/"2025").glob("*.docx"))
    for p in P2[:3]: p.write_bytes(b"from the laptop "+p.name.encode())
    P2[3].rename(P2[3].with_name("Renamed on the laptop.docx")); mk(DOC/"2025"/"new on the laptop.docx",4000)
    cli("scan",other,quiet=True); cli("backup",other,D["Red"].root)
    # back here: as this PC has them, one of them edited here
    for p,b in mine.items(): p.write_bytes(b)
    (DOC/"2025"/"Renamed on the laptop.docx").unlink(); (DOC/"2025"/"new on the laptop.docx").unlink()
    P2[0].write_bytes(b"edited at home"); D["Red"].unplug()
    # Blue is hit while it is plugged in, Red comes after
    lock(Path(D["Blue"].root)/"BRODALF")
    a=App(DB,wait=7); show(a,"tk-blue-hit"); esc(a); D["Red"].plug(); time.sleep(7); show(a,"tk-red-in"); esc(a); show(a,"tk-red-in-main")
    for d in D.values(): d.unplug()
    time.sleep(4); esc(a); big(a); press(a,"This PC is clean"); show(a,"tk-clean"); esc(a)
    D["Red"].plug(); time.sleep(7); show(a,"tk-offer"); press(a,"Bring in"); time.sleep(2); show(a,"tk-took"); print(log(a)[-2500:])
    if not press(a,"Put the other version",wait=4,must=False): esc(a); big(a); time.sleep(1); snap(a,"tk-big",True); press(a,"Put the other version",wait=4,must=False)
    show(a,"tk-both"); esc(a); show(a,"tk-both-main"); print(log(a)[-2500:]); print(sorted(p.name for p in (DOC/"2025").glob("*") if "Bericht" not in p.name or "(" in p.name))
    big(a); time.sleep(1); snap(a,"tk-next",True); press(a,"Bring them up to date",wait=4,must=False); show(a,"tk-uptodate"); esc(a); print(log(a)[-2500:])
    print(sorted(p.name for p in (DOC/"2025").glob("*") if "Bericht" not in p.name or "(" in p.name)); P("home edit stays", P2[0].read_bytes()[:20])
    a.close(); cli("drives",DB); cli("need",DB,D["Red"].root); cli("take-in",DB,"Red")
    for d in D.values(): d.delete()
@step
def folder_restore():
    """a restore of a folder with deleted files in it: plans beside the window"""
    fresh(); D=setup("Red"); OLD=tree(DOC)
    for p in sorted((DOC/"2024").glob("*.docx"))[:5]: p.unlink()
    cli("scan",DB,quiet=True); a=App(DB,wait=6); idle(a); esc(a); w=Watch(a) if "Watch" in globals() else None
    click_tree(a,"Work"); from_=[x for m in a.win.menu().items() if m.sub_menu() for x in m.sub_menu().items() if x.text().replace("&","").startswith("Restore what is selected")]
    a.win.post_message(0x111,from_[0].item_id(),0); time.sleep(2); snap(a,"fr-also",True); press(a,"Restore them too"); time.sleep(1); snap(a,"fr-where",True); esc(a); a.close(); D["Red"].delete()
