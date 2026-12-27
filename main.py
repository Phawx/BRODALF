from setup import *
# random stories on real Windows volumes, command line; own record of contents
def sha(b): return hashlib.sha256(b).hexdigest()
def story(seed):
    r=random.Random(seed); root=Path(f"C:/s{seed}"); D=root/"Docs"; db=root/"my.brodalf"; bad=[]
    drv={n:Drive(f"{n}{seed}",fs=fs,mb=1300) for n,fs in (("Red","ntfs"),("Blue",r.choice(["exfat","fat32","ntfs"])))}
    on={n:True for n in drv}
    def plug(names):
        for n in drv:
            if (n in names)!=on[n]: (drv[n].plug if n in names else drv[n].unplug)(); on[n]=n in names
    names=["a.txt","Über uns.docx","B.TXT","résumé.pdf","my notes .txt","x"*120+".txt","日本.txt","100% & more;.txt","~tmp$.txt",".hidden","no ext","CON1.txt","a b  c.txt","#1 (copy).txt","e\u0301.txt","\u00e9.txt"]
    k=[0]
    def new(p):
        k[0]+=1; b=(f"{p} {k[0]} {r.random()} ").encode()*r.choice([0,1,5,400]) or b""; q=lp(p); 
        if os.path.exists(q): subprocess.run(["attrib","-r","-h",str(p)])
        w(p,b)
    def files(): return [D/p for p in tree(D)]
    def life(m):
        for _ in range(m):
            f=files(); x=r.random()
            if x<.4 or len(f)<6: new(D/r.choice(["","sub","Sub2/deep","OneFolder"])/(r.choice(names) if r.random()<.6 else f"n{k[0]}.txt"))
            elif x<.65: new(r.choice(f))
            elif x<.75: q=r.choice(f); subprocess.run(["attrib","-r","-h",str(q)]); os.remove(lp(q))
            elif x<.85: q=r.choice(f); t=q.with_name(q.name.upper() if r.random()<.5 else f"r{k[0]}.txt"); k[0]+=1; (os.path.exists(lp(t)) and t.name.lower()!=q.name.lower()) or os.rename(lp(q),lp(t))
            elif x<.93: q=r.choice(f); subprocess.run(["attrib",r.choice(["+r","+h","+r +h"]).split()[0],str(q)])
            else:
                s=D/"sub"
                if s.exists(): os.rename(lp(s),lp(D/r.choice([f"moved{k[0]}","SUB"]))); k[0]+=1
    life(20); cli("new",db,D,quiet=True)
    for n in drv: cli("drive",db,drv[n].root,n,quiet=True)
    snaps=[]
    def backup(ns):
        plug(ns); st=tree(D); c,o=cli("backup",db,"--plugged","--scan","--accept-changes",quiet=True)
        if c: print("backup exit",c,o)
        snaps.append((time.strftime("%Y-%m-%d %H:%M:%S",time.localtime(time.time()+1)),st)); time.sleep(2.2)
    def chk(what,want,got,c,o):
        for p in set(want)|set(got):
            if want.get(p)!=got.get(p): bad.append(f"{what}: {p} want {str(want.get(p))[:8]} got {str(got.get(p))[:8]} exit {c}")
    backup(["Red","Blue"])
    for i in range(4): life(r.randint(2,9)); backup([r.choice(["Red","Blue"])])
    plug(["Red","Blue"])
    for j,(t,s) in enumerate(snaps):
        out=root/f"o{j}"; c,o=cli("restore",db,out,"--before",t,quiet=True); chk(f"before#{j}",s,tree(out),c,o)
        if bad and len(bad)<30: print(o)
    want=snaps[-1][1]; os.rename(D,root/"Lost"); os.rename(db,root/"lost.brodalf")
    a,b=r.sample(["Red","Blue"],2); plug([a]); cli("recover",drv[a].root,db,quiet=True); cli("restore",db,D,quiet=True)
    busy=None; fs=files()
    if fs: busy=open(lp(r.choice(fs)),"rb")
    plug([a,b]); c1,o1=cli("take-in",db,b); c,o=cli("catch-up",db); 
    if busy: busy.close()
    c,o=cli("catch-up",db); got=tree(D)
    for p in want:
        if got.get(p)!=want[p]: bad.append(f"catch-up {p} want {want[p][:8]} got {str(got.get(p))[:8]} exit {c}")
    for p in got:
        if p not in want and p.replace("\\","/") not in o: bad.append(f"catch-up extra {p} not named, exit {c}")
    c,o=cli("restore",db,root/"end",quiet=True); e=tree(root/"end"); 
    for p in want:
        if e.get(p)!=want[p]: bad.append(f"end restore {p} want {want[p][:8]} got {str(e.get(p))[:8]} exit {c}")
    c,o=cli("need",db)
    print("STORY",seed,"first",a,"BAD" if bad else "ok"); [print("   !!!",x) for x in bad[:20]]
    for d in drv.values(): d.delete()
T=time.time()
for s in range(1,40):
    if time.time()-T>900: break
    f=lambda s=s: story(s); f.__name__=f"story{s}"; step(f)
