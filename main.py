from lab import *
from world import contents, TYPES
import random, shutil, traceback, stat
def L(p): return "\\\\?\\"+os.path.abspath(str(p))
def tree(top):
    out={}
    for d,ds,ns in os.walk(L(top)):
        for n in ns:
            p=os.path.join(d,n); st=os.stat(p); out[p[len(L(top))+1:].replace("\\","/")]=(open(p,"rb").read(),int(st.st_mtime),st.st_file_attributes&7)
        for n in ds:
            p=os.path.join(d,n); out[p[len(L(top))+1:].replace("\\","/")+"/"]=(b"",0,os.stat(p).st_file_attributes&7)
    return out
def cmp(what,want,got):
    bad=[]
    for p in sorted(set(want)|set(got)):
        a,b=want.get(p),got.get(p)
        if a==b: continue
        bad.append((p[-60:],"missing" if b is None else "extra" if a is None else "contents" if a[0]!=b[0] else "date" if a[1]!=b[1] else f"marks {a[2]}->{b[2]}"))
    print(f"RESULT {what}: {len(want)} expected, {len(got)} there, {len(bad)} differ {bad[:12]}")
def story(red_fs,blue_fs,k):
    T=Path(f"C:/w{k}"); D=T/"Docs"; D.mkdir(parents=True); db=T/"x.brodalf"; r=random.Random(k)
    def w(rel,b):
        p=L(D/rel); os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"wb").write(b)
    for i in range(60): w(f"d{i%5}/f{i}.{TYPES[i%8]}",contents(r,TYPES[i%8],4000))
    w("/".join(["a long folder name that goes on and on %d"%i for i in range(8)])+"/deep.txt",b"deep"); w("x"*240+".txt",b"long name"); w("caf\u00e9.txt",b"nfc"); w("cafe\u0301.txt",b"nfd"); w("Case/Readme.TXT",b"case"); w("emoji \U0001F600.txt",b"smile"); w("ro/read only.txt",b"ro"); w("ro/hidden.txt",b"hid"); w("ro/system.txt",b"sys"); w(" lead.txt",b"lead"); w("empty.dat",b""); w("a;b&c%d'e.txt",b"signs"); w("noext",b"noext")
    os.makedirs(L(D/"an empty folder")); os.makedirs(L(D/"only/empty/inside")); ps(f'attrib +r "{D}\\ro\\read only.txt"; attrib +h "{D}\\ro\\hidden.txt"; attrib +s +h "{D}\\ro\\system.txt"; attrib +h "{D}\\Case"')
    old=time.time()-9e7; os.utime(L(D/"d0/f0.txt"),(old,old))
    # a name only the long form can hold: trailing dot
    try: open("\\\\?\\"+str(D)+"\\dot.","wb").write(b"dot")
    except OSError as e: print(e)
    red,blue=Drive(f"R{k}",fs=red_fs,mb=700),Drive(f"B{k}",fs=blue_fs,mb=700)
    cli("new",db,D); cli("drive",db,red.root,"Red"); cli("drive",db,blue.root,"Blue"); cli("backup",db,"--plugged","--scan"); one=tree(D); t1=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(2)
    # later: edits, a rename in case only, a read-only file edited, a folder renamed, deleted ones, two names swapped
    blue.unplug(); w("d1/f1.jpg",contents(r,"jpg")); os.rename(L(D/"Case/Readme.TXT"),L(D/"Case/README.txt")); os.rename(L(D/"d2"),L(D/"D2")); os.rename(L(D/"d3"),L(D/"Urlaub")); os.remove(L(D/"d4/f4.pdf")) if os.path.exists(L(D/"d4/f4.pdf")) else None
    os.remove(L(D/"noext")); a,b=L(D/"d0/f0.txt"),L(D/"d0/f5.c") ; b=L(D/"d0")+"\\"+sorted(os.listdir(L(D/"d0")))[-1]; os.rename(a,a+"~t"); os.rename(b,a); os.rename(a+"~t",b)
    cli("backup",db,"--plugged","--scan"); two=tree(D); red.unplug(); blue.plug()
    o=T/"o1"; cli("restore",db,o); red.plug(); cli("restore",db,o); cmp(f"{red_fs}/{blue_fs} now, two goes",two,tree(o))
    o=T/"o2"; cli("restore",db,o,"--before",t1); cmp("before",one,tree(o))
    o=T/"o3"; cli("restore",db,o,"--path","Docs/d0"); print("RESULT one folder",sorted(tree(o))[:20]); o=T/"o4"; cli("restore",db,o,"--path","Docs/ro/read only.txt"); print("RESULT one file",sorted(tree(o)))
    # in place, with files open, changed and gone
    for p in list(two)[::3]:
        if not p.endswith("/"): os.chmod(L(D/p),stat.S_IWRITE); os.remove(L(D/p))
    w("d0/f10.txt" if False else "mine.txt",b"mine"); left=[p for p in tree(D) if p.endswith(".jpg")][:2]
    for p in left: w(p,b"my newer edit")
    cli("restore",db,D); t=tree(D); want=dict(two); want["mine.txt"]=t["mine.txt"]
    for p in left: want[p]=t[p]; assert t[p][0]==b"my newer edit"
    cmp("in place (own edits stay)",want,t); cli("restore",db,D,"--keep-both"); x=[p for p in tree(D) if "restored" in p]; print("RESULT keep both:",x,[tree(D)[p][0]==two[q][0] for p,q in zip(sorted(x),sorted(left))])
    for p in x: os.chmod(L(D/p),stat.S_IWRITE); os.remove(L(D/p))
    cli("scan",db); cli("deleted",db); cli("backup",db,"--plugged")
    # cut off, twice, then again; onto a small stick that fills
    big=T/"o5"; 
    p=subprocess.Popen([CLI,"restore",str(db),str(big)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL); time.sleep(.15); p.kill(); p.wait(); print("there after the kill:",len(tree(big)) if big.exists() else 0); cli("restore",db,big); g=tree(big); cmp("after a kill",{p:v for p,v in tree(D).items()},g)
    red.unplug(); blue.unplug(); shutil.rmtree(L(T),ignore_errors=True); T.mkdir(exist_ok=True); red.plug(); cli("recover",red.root,db); blue.plug(); cli("restore",db,D); cmp("new PC",{p:v for p,v in g.items()},tree(D)); cli("backup",db,"--plugged","--scan"); cli("need",db)
    red.delete(); blue.delete()
for a in (("ntfs","ntfs",1),("exfat","fat32",2),("exfat","exfat",3)):
    try: print("\n=======",a); story(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
