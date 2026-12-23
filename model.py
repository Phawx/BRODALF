"""c2 model: random owner story; compares CLI views with bytes and own record.
usage: model.py SEED STEPS WORKDIR [opts]"""
from lab import CLI as LCLI, Drive, ps, diskpart
import msvcrt, ctypes
import os,sys,random,subprocess,json,shutil,time,hashlib,csv,signal,datetime,collections,traceback
CLI=LCLI
seed=int(sys.argv[1]); steps=int(sys.argv[2]); W=os.path.abspath(sys.argv[3]).replace("\\","/")
opts=set(sys.argv[4:])
R=random.Random(seed)
os.makedirs(W); PC=W+"/pc"; MED=W+"/plug"; OFF=W+"/drawer"; HOME=W+"/home"
for d in (PC,MED,OFF,HOME): os.makedirs(d)
DB=W+"/t.brodalf"
log=open(W+"/log.txt","w")
def L(*a):
    print(*a,file=log,flush=True)
clock=0; T0=time.time(); problems=[]
def now(): return time.time()+clock
class Drv:
    def __init__(s,name,enc=False,hide=False,size=None):
        s.name=name;s.enc=enc;s.hide=hide;s.size=None
        s.plugged=True;s.set=False;s.marked="";s.silent=set();s.unknown=False;s.cache={}
        s.fs=R.choice(["ntfs","exfat","exfat","ntfs"]) ; s.vol=Drive(name,fs=s.fs,mb=1500)
    @property
    def path(s): return s.vol.root[0]+":/"
    @property
    def cur(s): return s.path
drives={}
def env():
    e=dict(os.environ); e["BRODALF_PASSPHRASE"]="correct horse 1"; e["BRODALF_NEW_PASSPHRASE"]="correct horse 1"; e["LOCALAPPDATA"]=HOME; e["BRODALF_AUDIT"]="1"
    return e
def run(*a,kill=None,quiet=False):
    t=time.time()
    p=subprocess.Popen([CLI,a[0],DB,*a[1:]],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env(),cwd=W)
    if kill is not None:
        time.sleep(kill)
        try:p.kill()
        except Exception:pass
    try:o,e=p.communicate(timeout=200)
    except subprocess.TimeoutExpired:
        p.kill();o,e=p.communicate(); prob("HANG",a)
    o=o.decode("utf8","replace");e=e.decode("utf8","replace")
    if not quiet: L(f"$ {' '.join(a)}\n{o}{e}[{p.returncode}] {time.time()-t:.2f}s")
    if kill is None and p.returncode not in(0,1,2,3,4,5): prob("CRASH",a,p.returncode,e[-500:])
    if time.time()-t>15: prob("SLOW",a,time.time()-t)
    return p.returncode,o,e
def js(*a):
    rc,o,e=run(*a,"--json",quiet=True)
    try: return rc,json.loads(o)
    except Exception:
        L(f"$ {a} --json\n{o}{e}[{rc}]"); prob("BADJSON",a,rc,o[:200],e[:300]); return rc,None
seen=collections.Counter()
def prob(kind,*a):
    seen[kind]+=1
    m=f"!! step {step} {kind} {a}"[:1500]
    problems.append(m); L(m)
    if seen[kind]<=2: print(m[:700],flush=True)
step=0
def H(b): return hashlib.sha256(b).hexdigest()[:16]
def rd(p):
    with open(p,"rb") as f:return f.read()
# ---- PC
roots={}   # name-> dict(path,stopped)
skips=set() # (root, dirname)
unread=set()# abs paths chmod 000
K=ctypes.windll.kernel32; K.CreateFileW.restype=ctypes.c_void_p; K.CreateFileW.argtypes=[ctypes.c_wchar_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p]
K.CloseHandle.argtypes=[ctypes.c_void_p]
locks={}
def lock(p):
    h=H(rd(p)); k=K.CreateFileW(p,0xC0000000,0,None,3,0,None); locks[p]=(k,h)
def unlock(p):
    k,h=locks.pop(p); K.CloseHandle(k)
def walk(base):
    r={}
    for dp,dn,fn in os.walk(base):
        dp=dp.replace("\\","/")
        for f in fn:
            p=dp+"/"+f; rel=os.path.relpath(p,base).replace("\\","/")
            if p in locks: r[rel]=(locks[p][1],True)
            else: r[rel]=(H(rd(p)),False)
    return r
def pcstate():
    s={}
    for n,r in roots.items():
        if r["stopped"]: continue
        if not os.path.isdir(r["path"]): continue
        for rel,v in walk(r["path"]).items():
            if any((n,part) in skips for part in rel.split("/")[:-1]): continue
            s[(n,rel)]=v
    return s
known={}   # last scanned state: (root,rel)->(hash,unread)
lastread={} # (root,rel) -> last hash read (None if never)
history=[] # (time after scan, {(root,rel):hash or None-if-unread-new}, roots layout)
size={}
def dirs():
    out=[]
    for n,r in roots.items():
        if os.path.isdir(r["path"]):
            for dp,dn,fn in os.walk(r["path"]): out.append(dp.replace("\\","/"))
    return out
def files():
    return [dp.replace("\\","/")+"/"+f for d in roots.values() if os.path.isdir(d["path"]) for dp,_,fn in os.walk(d["path"]) for f in fn]
def newbytes():
    if R.random()<.05: return b""
    return (f"{R.random()}"*R.randint(1,30)).encode()
def put(p,b):
    with open(p,"wb") as f:f.write(b)
    size[H(b)]=len(b); t=now()-R.random()*600; os.utime(p,(t,t))
NAMES=["A.TXT","B.txt","a.txt","b.txt","c.doc","Ünï.txt","d e.jpg","x","y","z%1.txt","notes","k1"]
trash=[]
def op_files():
    fs=files(); ds=dirs()
    if not ds: return
    for _ in range(R.randint(1,5)):
        fs=files(); ds=dirs(); k=R.random()
        if not ds: return
        if k<.3 or len(fs)<6:
            p=R.choice(ds)+"/"+R.choice(NAMES)
            if not os.path.exists(p): put(p,newbytes()); L("new",p)
        elif k<.5:
            p=R.choice(fs)
            if p in unread: continue
            put(p,newbytes()); L("edit",p)
        elif k<.6:
            p=R.choice(fs); trash.append((p,rd(p))) if p not in unread else 0; unread.discard(p) or (unlock(p) if p in locks else 0); os.remove(p); unread.discard(p); L("del",p)
        elif k<.68 and trash:
            p,b=R.choice(trash)
            if os.path.isdir(os.path.dirname(p)) and not os.path.exists(p): put(p,b); L("return",p)
        elif k<.71:
            p=R.choice(fs); q=os.path.dirname(p)+"/"+os.path.basename(p).swapcase()
            if p not in unread: os.rename(p,q); L("case",p,q)
        elif k<.76:
            p=R.choice(fs); q=R.choice(ds)+"/"+R.choice(NAMES)
            if not os.path.exists(q) and p not in unread: os.rename(p,q); L("mv",p,q)
        elif k<.82:
            cand=[d for d in ds if d not in [r["path"] for r in roots.values()]]
            if cand:
                p=R.choice(cand); q=R.choice(ds)+"/"+R.choice(NAMES)
                if any(u.startswith(p+"/") for u in unread): continue
                if not os.path.exists(q) and not (q+"/").startswith(p+"/") and not any(u.startswith(p+"/") for u in unread):
                    os.rename(p,q); L("mvdir",p,q)
        elif k<.87:
            p=R.choice(fs)
            if p in unread: continue
            b=rd(p);os.remove(p);os.mkdir(p);put(p+"/"+R.choice(NAMES),b if R.random()<.5 else newbytes()); L("file->dir",p)
        elif k<.9:
            cand=[d for d in ds if d not in [r["path"] for r in roots.values()]]
            if cand:
                p=R.choice(cand)
                if not any(u.startswith(p+"/") for u in unread): shutil.rmtree(p); put(p,newbytes()); L("dir->file",p)
        elif k<.94:
            p=R.choice(fs);q=R.choice(ds)+"/"+R.choice(NAMES)
            if not os.path.exists(q) and p not in unread: put(q,rd(p)); L("cp",p,q)
        elif k<.97:
            d=R.choice(ds)+"/"+R.choice(NAMES)
            if not os.path.exists(d): os.mkdir(d); L("mkdir",d)
        elif "nounread" not in opts:
            if unread and R.random()<.6:
                p=R.choice(sorted(unread)); unlock(p); unread.discard(p); L("readable",p)
            else:
                p=R.choice(fs)
                if p not in unread:
                    if R.random()<.5: put(p,newbytes())
                    lock(p); unread.add(p); L("unreadable",p)
heldroots=set()
def op_scan(kill=None):
    global known
    ea=[]
    rc,o,e=run("scan",kill=kill)
    if kill is not None: return
    after_scan(rc,o,e)
def after_scan(rc,o,e):
    global known,clock
    s=pcstate()
    held={n for n in roots if f"backup root {roots[n]['path']} is there, but".replace("/","\\") in o+e}
    ns={k:v for k,v in known.items() if k[0] in held or (k[0] in roots and roots[k[0]]["stopped"]) or (k[0] in roots and not os.path.isdir(roots[k[0]]["path"]))}
    for k,v in s.items():
        if k[0] in held: continue
        if v[1]: ns[k]=(v[0],True); lastread.setdefault(k,None)
        else: ns[k]=v; lastread[k]=v[0]
    heldroots.clear(); heldroots.update(held)
    known=ns
    any_unread=0
    if rc==0 and held: prob("scan exit 0 with held root",held)
    if rc==1: prob("scan exit 1",o[-300:],e[-300:])
    history.append((now()+0,{k:(v[0],v[1]) for k,v in ns.items()},{n:(r["path"],r["stopped"]) for n,r in roots.items()}))
    L("history",len(history)); time.sleep(1.2)
def plugged(): return [d for d in drives.values() if d.set and d.plugged]
def holds(d):
    if not d.plugged: return d.cache
    base=d.cur+"BRODALF"; r={}
    for dp,_,fn in os.walk(base):
        dp=dp.replace("\\","/")
        for f in fn:
            if f.endswith(".brodalf-tmp"): continue
            p=dp+"/"+f
            if p[len(base)+1:].count("/")>=2: r[p]=H(rd(p))
    d.cache=r
    return r
def op_backup(kill=None):
    ps=[d for d in plugged() if not d.marked]
    if not ps: return
    a=["--plugged"] if R.random()<.5 else [d.name for d in R.sample(ps,R.randint(1,len(ps)))]
    if R.random()<.3: a.append("--parallel")
    scan=R.random()<.3
    if not scan and changed_since_scan(): op_scan()
    if scan: a.append("--scan")
    pre={}
    if not scan and kill is None and a[0]!="--plugged" and len([x for x in a if x in drives])==1:
        d=drives[a[0]]; pre=(d,js("preview",d.name)[1],js("pending",d.name)[1])
    rc,o,e=run("backup",*a,kill=kill)
    if kill is not None:
        if scan: known_unsure()
        return
    if rc==1: prob("backup exit 1",a,o[-300:],e[-500:])
    if rc==5: 
        rc,o,e=run("backup",*a,"--accept-changes")
    if scan: after_scan(2 if rc else 0,o,e)
    if pre and pre[1] and "files_to_copy" in pre[1]:
        d,pv,pe=pre
        import re
        m=re.search(r"(\d+) copied",o)
        if m and rc==0 and not changed_since_scan():
            c=int(m.group(1)); 
            if c!=pv["files_to_copy"]: prob("preview!=copied",pv["files_to_copy"],c,o[-300:])
            if pe and pe.get("total")!=pv["files_to_copy"]: prob("pending!=preview",pe.get("total"),pv["files_to_copy"])
    # exit 0 after a backup: everything on the named drives as scanned?
    if rc==0 and not changed_since_scan():
        for n in [x for x in a if x in drives] or [d.name for d in ps]:
            d=drives[n]
            if d.enc or encroot or not d.plugged or d.marked or d.size or n not in o and "--plugged" in a: continue
            h=set(holds(d).values())
            miss=[k for k,v in known.items() if v[0] not in h and not roots.get(k[0],{}).get("stopped") and not v[1]]
            if miss: prob("backup exit 0 but drive lacks",n,miss[:5],o[-400:])
def changed_since_scan():
    s=pcstate(); return s!={k:v for k,v in known.items() if k[0] in roots and not roots[k[0]]["stopped"]}
unsure=False
def known_unsure():
    # a killed scan: what is known is not known to us; scan again
    op_scan()
def op_drive():
    k=R.random(); ds=[d for d in drives.values() if d.set]
    if k<.2 and len(drives)<4:
        n=["Red","Blue","Gold","Grey","Jade"][len(drives)]
        enc=R.random()<.3 and "plain" not in opts; d=Drv(n,enc,enc and R.random()<.5, 600_000 if R.random()<.2 and "small" in opts else None); 0
        drives[n]=d
        a=["drive",d.path,n]+(["--encrypt"] if d.enc else [])+(["--hide-names"] if d.hide else [])
        rc,o,e=run(*a)
        if rc: prob("drive setup",rc,o,e)
        else: d.set=True
        return
    if not ds: return
    d=R.choice(ds)
    if k<.6:
        if d.plugged: holds(d); d.vol.unplug(); d.plugged=False; L("unplug",d.name)
        else: d.vol.plug(); d.plugged=True; L("plug",d.name)
    elif k<.68:
        if not d.plugged: return
        # damage or delete copies silently
        hs=[p for p in holds(d) if "/catalog-r" not in p and "BRODALF.media" not in p and "-r0" not in p and "READ ME" not in p]
        if hs:
            for p in R.sample(hs,min(len(hs),R.randint(1,2))):
                if R.random()<.5: os.remove(p); L("damage: delete",p)
                else:
                    b=bytearray(rd(p)); st=os.stat(p)
                    if not b: continue
                    b[R.randrange(len(b))]^=1
                    with open(p,"wb") as f:f.write(b)
                    os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns)); L("damage: flip",p)
                d.unknown=True
    elif k<.82:
        if d.plugged and not d.marked:
            rc,o,e=run("check",d.name)
            if rc in(0,2): d.unknown=False
    elif k<.86:
        if d.plugged:
            rc,o,e=run("verify",d.name,"--unread")
    elif k<.91:
        if not d.marked:
            run("drive-lost",d.name,R.choice(["lost","broken"]),"--yes"); d.marked="lost"
        else: run("drive-found",d.name); d.marked=""
    elif k<.95 and d.marked:
        run("drive-found",d.name); d.marked=""
    elif k<.97 and d.plugged and not d.marked:
        ps(f"Format-Volume -DriveLetter {d.path[0]} -FileSystem {d.fs} -NewFileSystemLabel {d.name} -Force -Confirm:$false"); L("wipe",d.name)
        views()
        rc,o,e=run("drive",d.path,d.name,"--wiped",d.name,"--yes")
        if rc: prob("wiped refused",rc,o,e)
        d.unknown=False
def op_roots():
    global known
    k=R.random()
    if k<.3 and len(roots)<3:
        n=["Docs","Pics","Work"][len(roots)]; p=PC+"/home/"+n if len(roots) else PC+"/home/"+n
        os.makedirs(p); 
        for i in range(R.randint(2,6)): put(p+"/"+R.choice(NAMES),newbytes())
        rc,o,e=run("add",p) if os.path.exists(DB) else run("new",p)
        if rc: prob("add",rc,o,e)
        roots[n]=dict(path=p,stopped=False)
        return
    if not roots: return
    n=R.choice(sorted(roots)); r=roots[n]
    if k<.45:
        for u in list(unread):
            if u.startswith(r["path"]+"/"): unlock(u); unread.discard(u)
        q=PC+f"/moved{step}/"+n; os.makedirs(os.path.dirname(q)); os.rename(r["path"],q); L("mv root",r["path"],q)
        old=r["path"]
        for u in []:
            if u.startswith(old+"/"): unread.discard(u); unread.add(q+u[len(old):])
        if R.random()<.5: views(light=True)
        r["path"]=q; rc,o,e=run("root-move",n,q)
        if rc not in (0,2): prob("root-move",rc,o,e)
        op_scan()
    elif k<.6:
        run("root-resume" if r["stopped"] else "root-stop",n); r["stopped"]=not r["stopped"]
        if not r["stopped"]: op_scan()
    elif k<.75 and not r["stopped"]:
        # emptied
        for u in list(unread):
            if u.startswith(r["path"]+"/"): unlock(u); unread.discard(u)
        fs=walk(r["path"]); keep=W+f"/away{step}"; shutil.move(r["path"],keep); os.mkdir(r["path"]); L("emptied",n)
        op_scan(); 
        if fs and known and any(kk[0]==n for kk in known) and n not in heldroots: L("note: not held",n)
        views()
        if R.random()<.5 or any(u.startswith(r["path"]) for u in unread):
            shutil.rmtree(r["path"]); shutil.move(keep,r["path"]); op_scan()
        else:
            rc,o,e=run("scan","--gone",n); after_scan(rc,o,e)
    elif k<.85:
        ds=[x for x in dirs() if x.startswith(r["path"]+"/")]
        if ds:
            nm=os.path.basename(R.choice(ds))
            if (n,nm) not in skips and '%' not in nm:
                rc,o,e=run("skip","--root",n,"--add",nm+"/"); 
                if rc==0: skips.add((n,nm))
                op_scan()
    elif skips and k<.95:
        n,_=R.choice(sorted(skips)); run("skip","--root",n,"--reset"); skips.difference_update({s for s in skips if s[0]==n}); op_scan()
    else:
        run("target",str(R.randint(1,3)))
def op_misc():
    k=R.random()
    if k<.4:
        n=R.choice(sorted(roots)); run("star",n)
    elif k<.6 and "plain" not in opts:
        n=R.choice(sorted(roots)); run("encrypt-folder",n); encroot.add(n)
    elif k<.7: run("deleted-ack","--all")
    else: run("target",str(R.randint(1,3)))
def views(light=False):
    st={}
    rc_need,need=js("need"); rc_ar,ar=js("at-risk"); rc_p,pend=js("pending"); _,sets=js("sets"); _,stat=js("status"); _,drv=js("drives"); _,tree=js("tree"); _,rts=js("roots"); _,dele=js("deleted"); _,sea=js("search","*"); _,lar=js("largest","1000")
    rc_e,o,e=run("export",W+"/e.csv","--replace",quiet=True)
    if None in(need,ar,pend,sets,stat,drv,tree,rts,dele,sea,lar): return
    tgt=ar["target_copies"]
    T=(need["files_total"],ar["files_total"],sum(r["files"] for r in rts if r["backed_up"]))
    if len(set(T))!=1: prob("totals differ need/at-risk/roots",T)
    if sets and sets[0]["files_total"]!=need["files_total"]: prob("sets total",sets[0]["files_total"],need["files_total"])
    if need["files_at_risk"]!=ar["files_at_risk"] or ar["files_at_risk"]!=len(ar["files"]): prob("at risk differ",need["files_at_risk"],ar["files_at_risk"],len(ar["files"]))
    if rc_need!=rc_ar: prob("exit need vs at-risk",rc_need,rc_ar,{k:v for k,v in need.items() if v})
    if rc_p!=rc_ar: prob("exit pending vs at-risk",rc_p,rc_ar,{k:v for k,v in need.items() if v})
    if rc_need==0 and need["files_at_risk"]: prob("need 0 but at risk",need["files_at_risk"])
    P={(f["root"],f["path"]) for f in pend["files"]}; A={(f["root"],f["path"]):f for f in ar["files"]}
    unr={k for k,f in A.items() if f["unread"]}
    if P|unr!=set(A)|unr: prob("pending vs at-risk files",sorted(P^set(A))[:6],pend["files_unread"])
    for c in [("need",need),("at-risk",ar),("pending",pend)]+([("sets",sets[0])] if sets else []):
        for k in ("files_could_not_read","roots_held","roots_stopped","roots_not_found","files_not_read_yet","folders_could_not_read","roots_to_scan","roots_not_scanned"):
            if c[1][k]!=need[k]: prob("figure differs",k,c[0],c[1][k],need[k])
    S={(f["root"],f["path"]):f for f in sea if not f["folder"]}
    for f in S.values(): f["drives"]=[x for x in f["drives"] if x not in f["drives_not_counting"] and not drives[x].marked]
    LA={(f["root"],f["path"]):f for f in lar}
    # tree flatten
    TR={}
    def go(n,root,pre):
        for c in n.get("children",[]):
            p=pre+c["name"]
            if c["folder"]: go(c,root,p+"/")
            else: TR[(root,p)]=c
    for r in tree: go(r,r["root"],"")
    ex={}
    byp={r["path"]:r["name"] for r in rts}
    for row in csv.DictReader(open(W+"/e.csv",encoding="utf-8-sig",newline="")): 
        ex[(byp.get(row["Folder"],row["Folder"]),row["File"])]=row
    D={d["label"]:d for d in drv}
    live={k for k,f in TR.items() if f["state"] not in("deleted","left out","left_out") and not f.get("deleted") }
    if set(k for k in S)!=set(TR): 
        x=sorted(set(S)^set(TR)); prob("search vs tree files",x[:6],[S.get(q) or TR.get(q) for q in x[:3]])
    for k,f in TR.items():
        if k in S and S[k]["state"]!=f["state"]: prob("state tree vs search",k,f["state"],S[k]["state"])
    # copies per file: at-risk, largest, export
    for k,f in LA.items():
        if k in A and (A[k]["copies"],A[k]["places"])!=(f["copies"],f["places"]): prob("copies at-risk vs largest",k,A[k],f)
        n=f["copies"]
        if (n<tgt)!=(k in A) and not f["unread"]: prob("largest copies vs listed at risk",k,f,k in A,tgt)
        if sets is not None and k in S:
            sd=[x for x in S[k]["drives"]]
            if len(sd)!=n and not f["unread"]: prob("search drives vs copies",k,S[k],f)
    if not need["roots_stopped"]:
        if ar["files_total"]!=len(LA): prob("largest count vs total",len(LA),ar["files_total"])
    nst={r["name"] for r in rts if not r["backed_up"]}
    if set(LA)!={k for k in known if k[0] not in nst} and not light and not hist_dirty:
        x=sorted(set(LA)^{k for k in known if k[0] not in nst}); prob("known files vs largest",x[:6],"brodalf has",[q in LA for q in x[:6]])
    for i,s in enumerate(sets):
        c=sum(1 for f in LA.values() if f["copies"]>=i+1 and not f["unread"])
        if c!=s["files_done"]: prob("sets done vs copies",i+1,s["files_done"],c)
    # truth against bytes
    H_={d.name:holds(d) for d in drives.values() if d.set}
    for k,f in LA.items():
        if k not in known: continue
        h,un=known[k]
        nm=set(S[k]["drives"]) if k in S else set()
        for n in nm:
            d=drives[n]
            if d.marked: prob("search counts a lost drive",k,n)
            if d.enc or d.unknown or encroot: continue
            if h not in H_[n].values() and not un and not f["unread"]: prob("CLAIMS COPY NOT THERE",k,n,f,h)
        if un and k not in A and lastread.get(k)!=h: prob("UNREADABLE CHANGED FILE CALLED SAFE",k,f)
        for d in drives.values():
            if d.set and not d.marked and not d.enc and not d.unknown and d.name not in nm and size.get(h) and h in H_[d.name].values() and not un and D[d.name]["uncounted"]==0 and not D[d.name]["wiped"]:
                nsame=sum(1 for v in known.values() if v[0]==h)
                if nsame==1 and len(roots) and list(H_[d.name].values()).count(h)==1 : 
                    note.setdefault("held not counted",[]).append((step,k,d.name))
    for s in stat:
        d=drives.get(s["drive"]); 
        if not d or d.marked or not s["counts"]: continue
        c=sum(1 for k,f in S.items() if k in LA and s["drive"] in f["drives"])
        if s["files_current"]!=c: prob("status files_current vs search",s["drive"],s["files_current"],c,s)
        t=s["files_current"]+s["files_behind"]+s["files_not_here"]
        if t!=need["files_total"]-need["files_could_not_read"] and t!=need["files_total"]: prob("status sum",s["drive"],t,need["files_total"],need["files_could_not_read"])
        if s["connected"]!=(d.plugged and os.path.isdir(d.path+"BRODALF")): prob("status connected",s["drive"],s["connected"],d.plugged)
        if D[s["drive"]]["copies_never_read_back"]!=s["copies_never_read"]: prob("never read drives vs status",s["drive"],D[s["drive"]]["copies_never_read_back"],s["copies_never_read"])
        if D[s["drive"]]["copies_damaged"]!=s["copies_bad"]: prob("bad drives vs status",s["drive"],D[s["drive"]]["copies_damaged"],s["copies_bad"])
    # tree states
    for k,f in S.items():
        if k in LA:
            on=any(drives[n].plugged for n in f["drives"]); any_=bool(f["drives"])
            un=bool(LA[k]["unread"])
            exp="available" if on else "offline" if any_ else None
            if not un and exp and f["state"]!=exp: prob("state vs drives",k,f,exp)
            if not un and not exp and f["state"] in("available","offline"): prob("state safe but no drives",k,f)
            if un and f["state"] in("available","offline"): prob("unread state",k,f,LA[k])
    # exports
    for k,row in ex.items():
        if k in S and row["Deleted from the folder"]=="no":
            a=set(x for x in row["Drives with the file as it is now"].split("; ") if x and "(" not in x)
            if a!=set(S[k]["drives"]): prob("export vs search",k,row,S[k]["drives"])
    exl={k for k,r in ex.items() if r["Deleted from the folder"]=="no"}
    if not nst and exl!=set(LA): prob("export files vs largest",sorted(exl^set(LA))[:5])
    # texts
    for c in ("need","at-risk","pending","sets","status","tree","deleted","changed"):
        rc,o,e=run(c,quiet=False)
        w={"need":rc_need,"at-risk":rc_ar,"pending":rc_p}.get(c,0)
        if rc!=w: prob("exit text vs json",c,rc,w)
    if rc_need==0:
        for k,(h,un) in known.items():
            if k[0] in nst: continue
            n=sum(1 for d in drives.values() if d.set and not d.marked and (d.enc or d.unknown or encroot or h in H_[d.name].values()))
            if n<tgt: prob("NEED SAYS 0 BUT FEWER COPIES",k,n,tgt)
    # versions of three files
    for k in R.sample(sorted(TR),min(3,len(TR))):
        rc,v=js("versions",k[0],k[1])
        if v is None or not isinstance(v,list): prob("versions",k,rc,v);continue
        cur={x["drive"] for x in v if x["current"] and x.get("copy")=="ok" and x["drive"] and not x["drive_lost"] and not x["drive_not_counted"]}
        if k in S and k in LA and cur!=set(S[k]["drives"]): prob("versions vs search",k,sorted(cur),S[k])
        for x in v:
            d=drives.get(x.get("drive"))
            if d and x.get("copy")=="ok" and not d.unknown and d.set and d.plugged:
                import glob
                g=glob.glob(d.cur+"BRODALF/*/"+glob.escape(x["path_on_drive"]))
                if not g: prob("versions names a path not on the drive",k,x)
    return S
note={}
encroot=set()
hist_dirty=False
def restore_all():
    """restore from every past scan and compare"""
    want=set()
    allp=[]
    idx=list(range(len(history)))
    if len(idx)>12: idx=sorted(R.sample(idx,12))
    HH=[holds(d) for d in plugged() if not d.marked]
    have=set(h for x in HH for h in x.values()); encp=any(d.enc for d in plugged())
    for i in idx:
        t,snap,rl=history[i]
        when=datetime.datetime.fromtimestamp(t+1).strftime("%Y-%m-%d %H:%M:%S")
        dest=W+f"/r{step}_{i}"
        rc0,pl=js("restore-plan","--before",when)
        rc,o,e=run("restore",dest,"--before",when)
        got={k:v[0] for k,v in walk(dest).items()} if os.path.isdir(dest) else {}
        # layouts
        a={(k[0]+"/"+k[1]):v for k,v in snap.items()}
        single={k[1]:v for k,v in snap.items()} if len({k[0] for k in snap})<=1 else None
        E=a
        if single is not None and not any(g in a for g in got): E=single
        lack=[p for p,(h,un) in E.items() if not un and h not in got.values() ]
        wrong=[(p,) for p,(h,un) in E.items() if p in got and got[p]!=h and not un]
        extra=[p for p in got if p not in E]
        lost=[p for p,(h,un) in E.items() if not un and p not in got]
        if extra: prob("restore --before gives a file not there then",when,i,extra[:5],o[-400:])
        avail=[p for p in lost if E[p][0] in have]
        if avail: prob("RESTORE --before lacks a file a plugged drive holds",when,i,avail[:5],o[-500:])
        w2=[p for (p,) in wrong if E[p][0] in have]
        if w2: prob("RESTORE --before gives other contents though held",when,i,w2[:5],o[-500:])
        if rc==0 and (lost or wrong): prob("RESTORE exit 0 but incomplete",when,i,lost[:5],wrong[:5],o[-500:])
        unk=[p for p,(h,un) in E.items() if un and got.get(p)!=h]
        if rc==0 and unk: note.setdefault("before: unread not said",[]).append((step,i,unk[:3]))
        if rc!=0 and not lost and not wrong and not any(un for h,un in E.values()): prob("restore exit nonzero but all there",rc,when,i,o[-500:],e[-300:])
        shutil.rmtree(dest,ignore_errors=True)
    dest=W+f"/n{step}"; rc,o,e=run("restore",dest)
    got={k:v[0] for k,v in walk(dest).items()} if os.path.isdir(dest) else {}
    E={k[0]+"/"+k[1]:v for k,v in known.items()}
    if len({k[0] for k in known})<=1 and not any(g in E for g in got): E={k[1]:v for k,v in known.items()}
    lost=[p for p,(h,un) in E.items() if p not in got and not un]; wrong=[p for p,(h,un) in E.items() if p in got and got[p]!=h and not un]
    if [p for p in lost+wrong if E[p][0] in have]: prob("RESTORE now lacks held",[p for p in lost+wrong if E[p][0] in have][:5],o[-400:])
    if rc==0 and(lost or wrong): prob("RESTORE now exit 0 incomplete",lost[:5],wrong[:5],o[-400:])
    if rc and not lost and not wrong and not any(un for h,un in E.values()): prob("restore now nonzero all there",rc,o[-400:])
    ex=[p for p in got if p not in E]
    if ex: prob("restore now extra",ex[:5])
    shutil.rmtree(dest,ignore_errors=True)
    # deleted
    dest=W+f"/d{step}"; rc,o,e=run("restore",dest,"--deleted"); _,dl=js("deleted")
    got={k:v[0] for k,v in walk(dest).items()} if os.path.isdir(dest) else {}
    E={}
    for x in dl or []:
        k=(x["root"],x["path"]); lh=None
        for t,s,_r in reversed(history):
            if k in s: lh=s[k]; break
        E[k[0]+"/"+k[1]]=lh
    if got and not any(g in E for g in got): got={"%s/%s"%(next(iter(roots)),g):v for g,v in got.items()}
    if [g for g in got if g not in E]: prob("restore --deleted extra",[g for g in got if g not in E][:5],o[-300:])
    bad=[p for p,l in E.items() if l and not l[1] and l[0] in have and got.get(p)!=l[0]]
    if bad: prob("RESTORE --deleted lacks or differs",bad[:5],o[-300:])
    inc=[p for p,l in E.items() if p not in got or (l and not l[1] and got[p]!=l[0])]
    if rc==0 and inc: prob("restore --deleted exit 0 incomplete",inc[:5],o[-300:])
    shutil.rmtree(dest,ignore_errors=True)
def main():
    global step,clock,roots
    random.seed(seed)
    r0=PC+"/home/Docs"; os.makedirs(r0); roots["Docs"]=dict(path=r0,stopped=False)
    for i in range(6): put(r0+"/"+NAMES[i],newbytes())
    rc,o,e=run("new",r0); op_scan()
    for step in range(1,steps+1):
        time.sleep(.05)
        L(f"==== step {step} {datetime.datetime.now()}")
        k=R.random()
        try:
            if k<.4: op_files()
            elif k<.55: op_scan()
            elif k<.72: op_backup()
            elif k<.9: op_drive()
            elif k<.96: op_roots()
            elif k<.98 and "nokill" not in opts:
                op_backup(kill=R.random()*.25) if R.random()<.5 else (op_scan(kill=R.random()*.15), op_scan())
            else: op_misc()
            if step%3==0: views()
            if step%25==0 or step==steps: restore_all()
        except Exception:
            prob("MODEL EXC",traceback.format_exc()[-900:])
    for u in unread:
        unlock(u)
    for d in drives.values():
        try: d.vol.delete()
        except Exception as e: print("delete",e)
    print("seed",seed,"done",dict(seen),"notes",{k:(len(v),v[:4]) for k,v in note.items()},f"{time.time()-T0:.0f}s")
main()
