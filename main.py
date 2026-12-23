from jj import *
src=Path("C:/Users/anna/Files"); D=src/"Documents"; P=src/"Pictures"
make(D); make(P,30,3,5); (D/"Empty folder").mkdir()
db="C:/Users/anna/family.brodalf"
cli("new",db,D,P,quiet=True); cli("scan",db,quiet=True)
R=Drive("RED",mb=1300); B=Drive("BLUE",mb=1300)
cli("drive",db,R.root,"Red"); cli("drive",db,B.root,"Blue"); cli("backup",db,R.root,B.root)
v1=sha(D/"Folder 0"/"doc 000.txt")
wfile(D/"Folder 0"/"doc 000.txt","edited v2"); (P/"Folder 2").rename(P/"Holiday 2026"); (D/"Folder 3"/"doc 003.txt").unlink()
for i in range(4): wfile(D/"New"/f"n{i}.txt",f"new {i}")
cli("scan",db); cli("backup",db,B.root)     # only Blue has the latest
T=tree(src)
setapp(App(db,5)); maxi(); idle()
@step("restore a folder in place, some there")
def _():
    shot("open"); dd(); closeall()
    (D/"Folder 0"/"doc 006.txt").unlink(); wfile(D/"Folder 0"/"doc 012.txt","I spoiled this one")
    tab(1); treesel("Documents"); lvselect(129,"Folder 0"); press("Restore..."); time.sleep(1); shot("r1"); dd()
    pick(D); time.sleep(1); shot("r2"); dd()
    end("r3"); 
    for t in ("Restore","Continue","OK","Close"):
        if dlg(): press(t)
    time.sleep(1); end("r4"); closeall(); tab(6); shot("restore tab"); body(allb=True); head()
    print(ps(f"Get-ChildItem -Recurse '{D}' | ? Name -like 'doc 0*' | ? FullName -like '*Folder 0*' | select -exp FullName"))
@step("restore everything elsewhere, only Red in")
def _():
    B.unplug(); time.sleep(2); tab(6); body(); press("Restore everything"); time.sleep(1); shot("e1"); dd()
    out=Path("C:/restored"); out.mkdir(); pick(out); time.sleep(1); shot("e2"); dd()
    for i in range(3):
        if dlg(): press("Restore") or press("Continue") or press("OK"); time.sleep(1); idle(); shot(f"e3{i}"); dd()
    end("e4"); closeall(); body(); head(); cmp(T,out)
    B.plug(); time.sleep(4); shot("blue back"); dd(); body(); head()
    press("Continue the restore") if not dlg() else None
    time.sleep(1); end("e5"); 
    for i in range(3):
        if dlg(): press("Restore") or press("Continue") or press("OK"); time.sleep(1); idle(); shot(f"e6{i}"); dd()
    closeall(); body(); cmp(T,out)
@step("one older version")
def _():
    tab(1); treesel("Documents"); lvselect(129,"Folder 0"); cur().keys("{ENTER}"); time.sleep(1); lvselect(129,"doc 000"); body()
    lvselect(104,"v1"); 
    from pywinauto import mouse
    cur().keys("+{F10}"); time.sleep(.8); shot("version menu"); menupop(); choose("Restore"); time.sleep(1); shot("vr"); dd()
    o=Path("C:/oldver"); o.mkdir(); pick(o); end("vr2"); closeall(); print(tree(o), "v1 is", v1)
@step("new PC: no database, other user, only Red")
def _():
    closeall(); cur().close(); os.remove(db); shutil.rmtree(os.path.expandvars(r"%LOCALAPPDATA%\BRODALF"),ignore_errors=True)
    shutil.rmtree(src); B.unplug()
    setapp(App(None)); maxi(); shot("np0"); dd()
    cur().menu("File->Recover the database from a backup drive..."); time.sleep(2); shot("np1"); dd()
    if not dlg(): return
    nd=Path("C:/Users/bob/Documents"); nd.mkdir(parents=True,exist_ok=True)
    for i in range(5):
        if any(c.class_name()=="DUIViewWndClassName" for w in dlg() for c in w.descendants()): pick(nd/"family.brodalf")
        else: press("Open it") or press("Recover") or press("Use") or press("OK") or press("Yes") or press("Save")
        time.sleep(1.5); idle(); shot(f"np2{i}"); dd()
        if not dlg(): break
    closeall(); body(); head(); tab(6); body(); shot("np restore")
@step("then blue")
def _():
    B.plug(); time.sleep(5); shot("np blue"); dd(); body(); head()
@step("restore all on the new pc")
def _():
    press("Restore everything"); time.sleep(1); shot("nr1"); dd(); o=Path("C:/Users/bob/Back"); o.mkdir(); pick(o); time.sleep(1); shot("nr2"); dd()
    for i in range(3):
        if dlg(): press("Restore") or press("Continue") or press("OK"); time.sleep(1); idle(); shot(f"nr3{i}"); dd()
    end("nr4"); body(); head(); cmp(T,o)
@step("scan after")
def _():
    closeall(); scan("ns"); closeall(); body(); head(); tab(1); shot("nsf"); body()
