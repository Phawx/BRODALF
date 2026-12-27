from setup import *
S={}; n=[0]
def sh(m): n[0]+=1; show(S["app"],f"{n[0]:02}-{m}")
def a():
    fill(); S["red"]=Drive("Red",mb=900); S["blue"]=Drive("Blue",fs="exfat",mb=900)
    cli("new",DB,DOCS,PICS,quiet=True); cli("drive",DB,S["red"].root,"Red",quiet=True); cli("drive",DB,S["blue"].root,"Blue",quiet=True)
    cli("backup",DB,"--plugged","--scan"); S["red"].unplug()
    for i in range(6): w(DOCS/f"Letters/letter {i}.txt",f"letter {i} SECOND ".encode()*60)
    os.rename(DOCS/"Letters/letter 10.txt",DOCS/"Letters/LETTER 10.txt")
    os.rename(DOCS/"Letters/letter 11.txt",DOCS/"Letters/to aunt.txt"); os.remove(DOCS/"Letters/letter 12.txt")
    w(DOCS/"new after red.txt","only on Blue"); w(DOCS/"Budget.xlsx",R.randbytes(20000))
    cli("backup",DB,S["blue"].root,"--scan"); S["want"]=tree(DOCS); S["wantp"]=tree(PICS); S["blue"].unplug()
    wipe_pc(); S["red"].plug()
def recover():
    app=S["app"]=App(None,wait=6); app.menu("File->Recover the database from a backup drive..."); time.sleep(3)
    press(app,"Recover it"); time.sleep(2); app.keys("{ENTER}"); time.sleep(5); sh("after-recover")
    press(app,"Restore it from my backup drives"); sh("restore-q")
def go():
    app=S["app"]
    for i in range(10):
        if not app.dialogs(): break
        d=app.dialogs()[0]; t=d.window_text()
        if not press(app,"Restore it from my","Restore to its old place","Put it back","Restore","Continue","Yes","OK","Close"): app.keys("{ENTER}"); time.sleep(3)
        idle(app); sh(f"go{i}")
    print("files now",len(tree(PC)))
    if DOCS.exists(): diff(S["want"],tree(DOCS),"Docs after Red")
    if PICS.exists(): diff(S["wantp"],tree(PICS),"Pictures after Red")
def blue():
    app=S["app"]; S["blue"].plug(); time.sleep(8); sh("blue-in"); print(app.texts()[:6000])
def blue2():
    app=S["app"]
    for i in range(8):
        if not press(app,"Bring in what","Bring it in","Bring them up to date","Bring","Continue the restore"): break
        idle(app); time.sleep(2); sh(f"blue{i}")
    diff(S["want"],tree(DOCS),"Docs end"); diff(S["wantp"],tree(PICS),"Pictures end")
    print(ps("Get-ChildItem -Force C:\\Users\\Public\\pc\\Docs | ft Mode,Length,LastWriteTime,Name | out-string -width 200"))
def ransom():
    app=S["app"]; S["pre"]=tree(DOCS)
    for p in list(tree(DOCS)):
        q=lp(DOCS/p); subprocess.run(["attrib","-r","-h",str(DOCS/p)]); b=open(q,"rb").read()
        try: open(q+".locked","wb").write(hashlib.sha256(b).digest()*(len(b)//32+1)); os.remove(q)
        except Exception as e: print(e)
    press(app,"Scan now"); idle(app); time.sleep(3); sh("ransom-scan"); print(app.texts()[:5000])
def ransom2():
    app=S["app"]; app.keys("{ESC}"); time.sleep(1); app.keys("^6"); sh("restore-tab"); print(app.texts()[:5000])
for s in (a,recover,go,blue,blue2,ransom,ransom2): step(s)
