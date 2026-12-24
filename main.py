from lab import *
import sim,random,time,threading,json,hashlib,csv,io
R=random.Random(7); os.makedirs(r"C:\y\pc\Videos"); DB=r"C:\y\v.brodalf"; t0=time.time()
def mk(n,k):
    for i in range(k): open(rf"C:\y\pc\Videos\r{n}-{i:03}.bin","wb").write(R.randbytes(R.choice([20000,300000,9000000])))
mk(0,90)
d=Drive("Red",fs="ntfs",mb=6000); e=Drive("Blue",fs="exfat",mb=6000)
cli("new",DB,r"C:\y\pc\Videos"); cli("scan",DB); cli("drive",DB,d.root,"Red","--new"); cli("drive",DB,e.root,"Blue","--new")
def pc(): return {f:sim.H(rf"C:\y\pc\Videos\{f}") for f in os.listdir(r"C:\y\pc\Videos")}
def claims():
    cli("export",DB,r"C:\y\e.csv","--replace",quiet=True); return {x[1]:set(x[6].split("; "))-{""} for x in list(csv.reader(io.StringIO(open(r"C:\y\e.csv",encoding="utf-8-sig",newline="").read())))[1:]}
def compare(what):
    P=pc(); c=claims(); 
    for x in (d,e):
        if not os.path.exists(x.root): continue
        on=set(h for p,h in sim.walk(x.root+"BRODALF").items() if not p.endswith("tmp")); said={f for f,n in c.items() if x.label in n}
        lie=[f for f in said if P[f] not in on]; print(f"## {what}: {x.label}: app says {len(said)} of {len(P)}, truth {sum(1 for h in P.values() if h in on)}, FALSE CLAIMS {len(lie)} {lie[:3]}")
for i,(x,w) in enumerate([(d,0),(e,0),(d,.6),(e,.6),(d,1.2),(e,.3)]):
    if time.time()-t0>200: break
    try:
        mk(i+1,60); cli("scan",DB,quiet=True); P=pc()
        th=threading.Thread(target=lambda:(time.sleep(w),x.unplug())); th.start()
        cli("backup",DB,x.label,"--accept-changes"); th.join(); n=claims(); print("## while away app says",x.label,sum(1 for v in n.values() if x.label in v))
        x.plug(); compare("replugged"); cli("check",DB,x.root); compare("after check"); cli("backup",DB,x.label,"--accept-changes"); compare("after next backup")
        if pc()!=P: print("## PC FILES CHANGED")
    except Exception as ex: print("ERR",ex)
rc,o=cli("restore",DB,r"C:\y\out"); g={f:sim.H(rf"C:\y\out\{f}") for f in os.listdir(r"C:\y\out")}; print("## restore equal:",g==pc(),len(g))
