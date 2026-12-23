from c1lib import *
DB=U/"Documents"/"big.brodalf"; BIG=U/"Documents"/"Big"
t=time.time()
for d in range(60):
    p=BIG/f"Folder {d:03d}"; p.mkdir(parents=True)
    for i in range(1000): (p/f"document {i:04d} of {d}.txt").write_bytes(b"%d-%d"%(d,i)*5)
p=BIG/"One huge folder"; p.mkdir()
for i in range(30000): (p/f"picture {i:05d}.jpg").write_bytes(b"p%d"%i*3)
P("made 90000 files",round(time.time()-t))
cli("new",DB,BIG,quiet=True)
R=Drive("Big",mb=3500); cli("drive",DB,R.root,"Big"); S={}
def resp(a,what,f):
    """longest time the window did not answer while f's effect settles"""
    import ctypes
    f(); t0=time.time(); worst=0; last=time.time()
    res=ctypes.c_size_t()
    quiet=0
    while time.time()-t0<25:
        s=time.time(); ctypes.windll.user32.SendMessageTimeoutW(a.win.handle,0,0,0,0,20000,ctypes.byref(res)); d=time.time()-s
        worst=max(worst,d); quiet=0 if d>.05 else quiet+1
        if quiet>30 : break
        time.sleep(.05)
    P("RESP",what,"longest freeze",round(worst,2),"s; settled",round(time.time()-t0-1.5,2))
@step
def go():
    t=time.time(); a=S['a']=App(DB,wait=2); idle(a,300,1.5); P("open+first scan",round(time.time()-t,1)); snap(a,"big-open",True)
    if modal(a): a.keys("{ESC}")
    t=time.time(); ts=[x for c,x in bt(a.win) if x.startswith("Back up to")]; P(ts); a.button(ts[0]); time.sleep(3); snap(a,"big-running"); idle(a,600,2); P("backup",round(time.time()-t,1)); snap(a,"big-done",True); main(a)
    for _ in range(3):
        if modal(a): a.keys("{ESC}"); time.sleep(.5)
@step
def views():
    a=S['a']; a.win.set_focus()
    for i in(2,3,4,5,6,1): resp(a,f"tab {i}",lambda: a.keys(f"^{i}"))
    tr=a.win.descendants(class_name="SysTreeView32")[0]; tr.set_focus()
    resp(a,"huge folder",lambda:a.keys("{HOME}{RIGHT}{END}")); snap(a,"huge"); lnames(a)
    l=[x for x in a.win.descendants(class_name="SysListView32") if x.is_visible() and x.control_id()==129][0]; l.set_focus()
    resp(a,"end of list",lambda:a.keys("{END}")); resp(a,"select all",lambda:a.keys("^a")); snap(a,"huge-end")
    resp(a,"search common word",lambda:a.keys("^fpicture")); snap(a,"huge-search"); lnames(a); a.keys("{ESC}")
    for i,n in((726+0,"x"),): pass
    for k in("Status of every","Files at ris","Largest","Older versions","Deleted"):
        it=[x for x in a.win.menu().items()[1].sub_menu().items() if k in x.text().replace("&","")][0]; resp(a,k,lambda:a.win.post_message(0x111,it.item_id(),0)); snap(a,"dlg-"+k[:8]); a.keys("{ESC}"); time.sleep(.5)
@step
def mass():
    a=S['a']; import itertools
    for d in range(30): shutil.rmtree(BIG/f"Folder {d:03d}")
    t=time.time(); a.button("Scan now"); idle(a,300,1.5); P("rescan after 30000 deleted",round(time.time()-t,1)); snap(a,"mass-del",True); main(a)
    dump(a)
    for _ in range(3):
        if modal(a): a.keys("{ESC}"); time.sleep(.5)
    it=[x for x in a.win.menu().items()[1].sub_menu().items() if "Deleted" in x.text().replace("&","")][0]; resp(a,"deleted list 30000",lambda:a.win.post_message(0x111,it.item_id(),0)); snap(a,"deleted-30000",True)
    a.keys("{ESC}"); t=time.time(); a.close(); P("close",round(time.time()-t,1)); t=time.time(); a=App(DB,wait=1); idle(a,200,1); P("reopen + scan",round(time.time()-t,1)); snap(a,"reopen",True); a.close()
R.delete()
