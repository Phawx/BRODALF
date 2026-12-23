from g import *
import lab
lab.VH=Path("D:/lab-vhd");lab.VH.mkdir(exist_ok=True)
rb=random.Random(5);pool=rb.randbytes(1<<22)
S="C:\\Src\\Home";DB="C:\\Src\\big.brodalf"
def mk(i,d):
    n=int(rb.expovariate(1/9000))+20;o=(i*7919)%(1<<21)
    with open(d,"wb",0) as f:f.write(pool[o:o+n]+str(i).encode())
D={}
@step("setup")
def _():
    k=0
    for a in range(10):
        for b in range(50):
            d=f"{S}\\tree\\proj{a}\\folder {b}";os.makedirs(d)
            for c in range(100):mk(k,f"{d}\\document {c}.dat");k+=1
    os.makedirs(S+"\\onefolder")
    for c in range(50000):mk(k,f"{S}\\onefolder\\IMG_{c:06d}.jpg");k+=1
    os.makedirs(S+"\\video")
    for j in range(4):
        with open(f"{S}\\video\\v{j}.mp4","wb") as f:
            for x in range(512):f.write(b"%08d%d"%(x,j)+pool)
    tcli("new",DB,S)
    for i,(n,fs,mb) in enumerate([("Blue","ntfs",20000),("Red","ntfs",20000)]+[(f"Stick{i}","ntfs" if i%2 else "exfat",600) for i in range(8)]):
        D[n]=Drive(n,fs,mb);tcli("drive",DB,D[n].root,n,show=0)
g=None
@step("open the window with 10 drives, first scan")
def _():
    global g
    g=G(DB,1);g.a.shot("open");g.job("first-scan",shots=(1,));g.dlg(shot="after-scan");g.a.shot("scanned")
    print(g.a.texts())
@step("backup to Blue")
def _():
    g.esc();g.click(108,"Back up menu");g.a.shot("backup-menu");g.a.keys("{ESC}")
    g.cmd(752,"tab Local backups");g.a.shot("local")
    g.click(125,"big button");time.sleep(1);g.a.shot("bigbutton");g.dlg()
    g.job("backup-Blue",900,shots=(5,20,40,80))
    g.a.shot("backed");g.dlg()
@step("tabs and lists")
def _():
    g.esc()
    for i,n in enumerate(("Files","Next","Local","Starred","Encryption","Restore")):g.cmd(750+i,"tab "+n);g.a.shot("tab-"+n)
    g.cmd(750,"Files");
    t=g.ctl(100)
    from pywinauto.controls.common_controls import TreeViewWrapper
    try:
        tv=TreeViewWrapper(t.handle)
        for r in tv.roots():
            print("root",r.text());r.expand();time.sleep(.5);print([c.text() for c in r.children()][:9])
            for c in r.children():
                if "onefolder" in c.text():
                    g.act="open folder of 50000";x=time.time();c.select();g.idle();print("select 50k folder",time.time()-x);time.sleep(1);g.a.shot("50k")
    except Exception:traceback.print_exc(file=sys.stdout)
    fl=g.ctl(129);print("list",fl.class_name())
    try:
        hdr=[c for c in fl.descendants() if c.class_name()=="SysHeader32"][0]
        r=hdr.rectangle()
        for k,x in enumerate((20,220,420,620,760)):
            g.act=f"sort col at {x}";z=time.time();hdr.click(coords=(x,8));time.sleep(.05);g.idle();print(f"sort at {x}: {time.time()-z:.2f}s");time.sleep(.6)
        g.a.shot("sorted")
        g.act="select all + end";fl.set_focus();g.a.keys("^a");time.sleep(1);g.idle();g.a.shot("selectall");g.a.keys("{HOME}{END}");time.sleep(.5);g.a.shot("listend")
    except Exception:traceback.print_exc(file=sys.stdout)
    s=g.ctl(114);
    for q in("I","IMG_01","document 7","*.mp4","zzzz",""):
        g.act="search "+q;z=time.time();s.set_text(q);time.sleep(.05);g.idle();a=time.time()-z;time.sleep(1.5);g.idle();print(f"search {q!r}: {a:.2f}s");g.a.shot("search-"+q.replace("*","").strip(".").replace(" ","_"))
@step("windows")
def _():
    for i,n in((720,"Export"),(706,"Drives"),(707,"Settings"),(703,"Risk"),(717,"Deleted"),(718,"Status"),(723,"Largest"),(724,"Versions"),(714,"About")):
        g.cmd(i,"window "+n,1);g.a.shot("win-"+n);g.dlg();g.esc()
@step("pull a drive in the middle of a backup in the window")
def _():
    g.act="pull";g.cmd(752,"Local");lv=g.ctl(200+35)
    g.cmd(758,"Back up to every plugged-in drive",1);g.dlg(shot="every");g.job("every",6)
    D["Red"].unplug();print("pulled Red");g.job("every-after-pull",400,shots=(2,10));g.a.shot("after-pull");g.dlg();g.esc();D["Red"].plug();time.sleep(4);g.a.shot("replug");g.dlg(shot="replug-d")
    g.esc();g.cmd(758,"Back up every again",1);g.dlg();g.job("every2",600,shots=(5,30));g.a.shot("every2-end");g.dlg()
@step("check in the window")
def _():
    g.esc();g.cmd(759,"Check a drive");g.a.shot("checkmenu");g.dlg();g.a.keys("{DOWN}{ENTER}");time.sleep(1);g.dlg(shot="checkq");g.a.keys("{ENTER}");g.job("check",400,shots=(3,15));g.a.shot("check-end");g.dlg()
    print(g.mem());g.esc()
    g.cmd(755,"restore tab");g.cmd(200+70,"x") if 0 else None;g.a.shot("restoretab");g.end();cli("status",DB);cli("need",DB)

@step("a share that stops answering")
def _():
    H="C:\\Windows\\System32\\drivers\\etc\\hosts"
    open(H,"a").write("\n127.0.0.1 fakenas\n");ps("ipconfig /flushdns; Set-SmbServerConfiguration -EnableStrictNameChecking $false -Force; New-ItemProperty HKLM:\\SYSTEM\\CurrentControlSet\\Control\\Lsa -Name DisableLoopbackCheck -Value 1 -PropertyType DWord")
    for i in range(50):wr(f"C:/nas/docs/{i}.txt",f"nas {i}")
    os.makedirs("C:/nas/place",exist_ok=True);print(ps("New-SmbShare -Name nas -Path C:\\nas -FullAccess Everyone"));print(os.path.exists("\\\\fakenas\\nas\\docs"))
    db="C:/Src/nas.brodalf";wr("C:/loc/a.txt","a")
    tcli("new",db,"C:/loc","\\\\fakenas\\nas\\docs");tcli("scan",db);tcli("place",db,"\\\\fakenas\\nas\\place","the NAS in the hall");tcli("star",db,"docs");tcli("drive",db,D["Stick0"].root,"SN");tcli("backup",db,"SN");tcli("backup",db,"the NAS in the hall")
    t=open(H).read().replace("127.0.0.1 fakenas","10.255.255.1 fakenas");open(H,"w").write(t);print(ps("ipconfig /flushdns|out-null; Get-SmbConnection|ft; net use * /delete /y; Restart-Service LanmanWorkstation -Force"))
    t=time.time();print(os.path.exists("\\\\fakenas\\nas\\docs"),"plain look took",time.time()-t)
    for a in("status","need","places","scan"):tcli(a,db)
    global g
    g=G(db,3);g.a.shot("nas-open");g.job("nas-scan",120);g.dlg(shot="nas-d");g.esc();g.cmd(753,"starred tab");g.a.shot("nas-star");g.cmd(752,"local");g.click(108,"backup menu");g.a.shot("nas-menu");g.a.keys("{ESC}");g.end()
