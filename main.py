from lab import *
import traceback, hashlib, random, shutil, glob, threading
sys.stdout.reconfigure(line_buffering=True, encoding="utf-8")
def step(f):
    print("\n##########", f.__name__, "##########", flush=True)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
P=Path("C:/pc"); P.mkdir(exist_ok=True); rnd=random.Random(3)
def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def tree(d): return {str(p.relative_to(d)): sha(p) for p in Path(d).rglob("*") if p.is_file()}
PW="Tr0ub4dor-sekret-Zz\n"
def short(o,n=1500): print(o[-n:])
G={}
def setup():
    G["Red"]=Drive("Red",mb=900); G["Blue"]=Drive("Blue",fs="exfat",mb=900); G["Stick"]=Drive("Stick",fs="fat32",mb=400)
    D=P/"Docs"; (D/"sub").mkdir(parents=True)
    for i in range(120): (D/f"d{i}.txt").write_text(f"doc {i} v1")
    for i in range(12): (D/"sub"/f"big{i}.bin").write_bytes(rnd.randbytes(6_000_000))
    cli("new",P/"fam.brodalf",D); cli("option",P/"fam.brodalf","reserve_mb","40",quiet=True); cli("scan",P/"fam.brodalf")
    cli("drive",P/"fam.brodalf",G["Red"].root,"Red","--new"); cli("backup",P/"fam.brodalf","Red")
    shutil.copytree(D,P/"v1")
    G["Red"].unplug()
    for i in range(5): (D/f"d{i}.txt").write_text(f"doc {i} v2 newer")
    (D/"new.txt").write_text("only on blue"); (D/"sub"/"big1.bin").write_bytes(rnd.randbytes(6_000_001))
    cli("drive",P/"fam.brodalf",G["Blue"].root,"Blue","--new"); cli("backup",P/"fam.brodalf","Blue","--scan")
    shutil.copytree(D,P/"v2"); shutil.copy(P/"fam.brodalf",P/"fam-keep.brodalf")
def pc_gone_catchup_window():
    D=P/"Docs"; shutil.rmtree(D); shutil.copytree(P/"v1",D); (P/"fam.brodalf").unlink()
    G["Red"].plug()
    cli("recover",G["Blue"].root,P/"rec.brodalf")
    (D/"d4.txt").write_text("doc 4 v1 AND two weeks of my own work")
    shutil.copy(P/"rec.brodalf",P/"rec0.brodalf")
    # a file held open by another program, one read-only
    os.chmod(D/"d1.txt",0o444)
    ps("attrib +h +r C:\\pc\\Docs\\d1.txt")
    a=App(P/"rec.brodalf",wait=8); a.shot("w01-open"); print(a.texts()[:7000])
    for d in a.dialogs(): print("DIALOG",a.texts(d)[:1500])
    print(a.menus()[:5000])
    G["app"]=a
def window_bring():
    a=G["app"]; h=open("C:/pc/Docs/d2.txt","rb")
    import ctypes; k=ctypes.windll.kernel32; H=k.CreateFileW("C:\\pc\\Docs\\d3.txt",0x80000000,0,None,3,0,None); print("held exclusively",H)
    try: a.button("Bring")
    except Exception as e:
        print(e)
    time.sleep(4); a.shot("w02-bring")
    for d in a.dialogs():
        print("DIALOG",a.texts(d)[:2500]); 
        try: print([ (c.window_text(),c.element_info.control_type) for c in a.uia(d).descendants()][:40])
        except Exception as e: print(e)
    G["H"]=H; G["h"]=h
def window_bring2():
    a=G["app"]; a.keys("{ENTER}"); time.sleep(6); a.shot("w03-after")
    for d in a.dialogs(): print("DIALOG",a.texts(d)[:2500])
    print(a.texts()[:5000])
    print({f:Path("C:/pc/Docs/"+f).read_text() for f in ("d0.txt","d1.txt","d2.txt","d4.txt","new.txt") if Path("C:/pc/Docs/"+f).exists()}, [p.name for p in Path("C:/pc/Docs").rglob("*older*")])
    print(ps("attrib C:\\pc\\Docs\\d*.txt | select -first 6"))
    ctypes.windll.kernel32.CloseHandle(G["H"]); G["h"].close()
    a.close()
    cli("scan",P/"rec.brodalf"); cli("catch-up",P/"rec.brodalf"); cli("need",P/"rec.brodalf")
    cli("versions",P/"rec.brodalf","Docs","d4.txt")
def kills():
    # kill each job at random moments, then see what the next command says and whether bytes are right
    db=P/"k.brodalf"; keep=P/"k0.brodalf"
    G["Stick2"]=s=Drive("Kill",mb=900)
    src=P/"K"; src.mkdir()
    for i in range(300): (src/f"k{i}.bin").write_bytes(rnd.randbytes(rnd.choice([50,4000,300000])))
    cli("new",db,src,quiet=True); cli("option",db,"reserve_mb","40",quiet=True); cli("scan",db,quiet=True); cli("drive",db,s.root,"Kill","--new",quiet=True)
    want=tree(src)
    for t in range(8):
        for i in range(40): (src/f"k{rnd.randrange(300)}.bin").write_bytes(rnd.randbytes(rnd.choice([50,4000,300000])))
        want=tree(src)
        p=subprocess.Popen([CLI,"backup",str(db),"Kill","--scan","--accept-changes"],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        time.sleep(rnd.uniform(.05,1.0)); fin=p.poll(); p.kill(); p.wait()
        c,o=cli("status",db,quiet=True)
        if t<2: print(o[:1500])
        c1,o1=cli("check",db,"Kill",quiet=True)
        c2,o2=cli("backup",db,"Kill","--scan","--accept-changes",quiet=True); c3,o3=cli("check",db,"Kill",quiet=True)
        dst=P/f"kr{t}"; pr=subprocess.Popen([CLI,"restore",str(db),str(dst)],stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL); time.sleep(rnd.uniform(.05,.6)); rf=pr.poll(); pr.kill(); pr.wait()
        part=tree(dst) if dst.exists() else {}; torn=[k for k in part if part[k]!=want.get(k) and "brodalf-tmp" not in k]
        c4,o4=cli("restore",db,dst,quiet=True); got=tree(dst); 
        print(t,"backup finished",fin,"codes",c,c1,c2,c3,"restore fin",rf,"torn",torn,"restore",c4,"same",got==want, [k for k in got if got[k]!=want.get(k)][:4]); 
        if c4 or got!=want: print(o1[-600:],o2[-900:],o3[-600:],o4[-900:])
        shutil.rmtree(dst)
def pull_mid_write():
    s=G["Stick"]; db=Path("C:/pc/p.brodalf"); src=P/"K"
    cli("new",db,src,quiet=True); cli("option",db,"reserve_mb","40",quiet=True); cli("scan",db,quiet=True); cli("drive",db,s.root,"Stick","--new",quiet=True)
    for t in range(2):
        p=subprocess.Popen([CLI,"backup",str(db),"Stick"],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        time.sleep(.6+t*.5); s.unplug(); o=p.communicate(timeout=120)[0].decode("utf8","replace"); print("exit",p.returncode,o[-1500:])
        s.plug(); cli("status",db)
    cli("backup",db,"Stick"); cli("check",db,"Stick")
def db_on_stick():
    s=G["Stick"]; shutil.copy("C:/pc/p.brodalf",s.root+"on.brodalf"); db=s.root+"on.brodalf"; r=G["Red"]
    cli("drive",db,r.root,"Red2","--new")
    p=subprocess.Popen([CLI,"backup",db,"Red2"],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(.7); s.unplug()
    try: o=p.communicate(timeout=200)[0].decode("utf8","replace"); print("exit",p.returncode,o[-2000:])
    except Exception as e: print("HANG",e); p.kill()
    s.plug(); print(os.listdir(s.root)); cli("status",db); cli("backup",db,"Red2"); cli("check",db,"Red2")
    a=App(db,wait=6); a.shot("w10-stick"); 
    try: a.menu("Tools->Scan now")
    except Exception as e: print(e)
    s.unplug(); time.sleep(8); a.shot("w11-stick-gone"); print(a.texts()[:3000]); [print("DIALOG",a.texts(d)[:1500]) for d in a.dialogs()]
    s.plug(); time.sleep(8); a.shot("w12-stick-back"); print(a.texts()[:2500]); [print("DIALOG",a.texts(d)[:1500]) for d in a.dialogs()]
    a.close()
def share_two():
    ps("New-SmbShare -Name lab -Path C:\\pc -FullAccess Everyone")
    u="\\\\localhost\\lab\\p.brodalf"
    cli("status",u,quiet=True); a=App(u,wait=6); a.shot("w20-share")
    cli("status","C:\\pc\\p.brodalf"); cli("backup","C:\\pc\\p.brodalf","Stick"); cli("scan",u)
    a.close()
    H=ctypes.windll.kernel32.CreateFileW("C:\\pc\\p.brodalf",0x80000000,1,None,3,0,None); cli("scan","C:\\pc\\p.brodalf"); ctypes.windll.kernel32.CloseHandle(H)
for f in (setup,pc_gone_catchup_window,window_bring,window_bring2,kills,pull_mid_write,db_on_stick,share_two): step(f)
