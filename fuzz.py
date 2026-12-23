import os,sys,random,subprocess,hashlib,json,csv,io,shutil,time,re,datetime
WIN=os.name=="nt"
def sha(b): return hashlib.sha256(b).hexdigest()
def rd(p):
    with open(p,"rb") as f: return f.read()
class LDrive:
    def __init__(s,W,label,space=None):
        s.W,s.label,s.space=W,label,space; s.root=os.path.join(W,"e",label); os.makedirs(s.root); s.plugged=True
    def unplug(s): os.rename(s.root,os.path.join(s.W,"off-"+s.label)); s.plugged=False
    def plug(s): os.rename(os.path.join(s.W,"off-"+s.label),s.root); s.plugged=True
    def where(s): return s.root if s.plugged else os.path.join(s.W,"off-"+s.label)
class F:
    def __init__(s,W,cli,seed,mk,log):
        s.W,s.cli,s.r,s.mk,s.log=W,cli,random.Random(seed),mk,log; s.seed=seed; s.clock=0; s.step=0
        s.drv={}; s.truth={}; s.hid={}; s.enc=set(); s.lost=set(); s.db=os.path.join(W,"my.brodalf"); s.n=0
        s.scanned={}; s.snaps=[]; s.bad=[]; s.trace=[]; s.everdb=0; s.pending_mass=False; s.wiped=set(); s.recov=False; s.killed=False
        s.roots={"Docs":os.path.join(W,"pc","Docs"),"Pics":os.path.join(W,"pc","Pics")}
        for p in s.roots.values(): os.makedirs(p)
    def say(s,*a):
        t=" ".join(map(str,a)); s.log.write(t+"\n"); s.log.flush()
    def env(s):
        e=dict(os.environ,BRODALF_PASSPHRASE="correct horse 1",BRODALF_NEW_PASSPHRASE="correct horse 1")
        if not WIN:
            hw=[f"{s.W}/pc=WD|PC|1000000000000|AAAA|8:0"]
            for i,(k,d) in enumerate(s.drv.items()): hw.append(f"{d.root}=Mk{k}|S{k}|2000000000000|V{k}|8:{16*(i+1)}")
            e["BRODALF_TEST_HW"]=";".join(hw); e["BRODALF_TEST_VOLUMES"]=";".join(d.root for d in s.drv.values())
            sp=";".join(f"{d.root}={d.space}" for d in s.drv.values() if d.space)
            if sp: e["BRODALF_TEST_SPACE"]=sp
            e["BRODALF_TEST_CLOCK"]=str(s.clock); e["TZ"]="UTC"
        return e
    def run(s,*a,ok=(0,2),quiet=False,kill=None):
        t=time.time(); a=[str(x) for x in a]
        p=subprocess.Popen([s.cli]+a,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=s.env())
        if kill is not None:
            try: p.wait(kill)
            except subprocess.TimeoutExpired: p.kill()
        try: o,er=p.communicate(timeout=100)
        except subprocess.TimeoutExpired: p.kill(); o,er=p.communicate(); s.fail("HANG",a)
        o=o.decode("utf-8","replace"); er=er.decode("utf-8","replace"); dt=time.time()-t
        if not quiet: s.say(f"[{s.step}] $",*a,f"-> {p.returncode} ({dt:.2f}s)\n"+("\n".join("    "+l for l in (o+er).splitlines()[:40])))
        if not WIN and s.clock and a[0] in("backup","drive","recover","take-in","catch-up","check","drive-lost"):
            nw=time.time()
            for d in s.drv.values():
                if not d.plugged: continue
                for dd,_,fs in os.walk(os.path.join(d.root,"BRODALF")):
                    if dd.count(os.sep)>d.root.count(os.sep)+2: continue
                    for f in fs:
                        q=os.path.join(dd,f)
                        if f.startswith("catalog-") and os.stat(q).st_mtime<nw+1 and nw-os.stat(q).st_mtime<dt+.5: os.utime(q,(nw+s.clock,os.stat(q).st_mtime+s.clock))
        if kill is None and p.returncode not in ok: s.fail("EXIT",a,p.returncode,(o+er)[-600:])
        return p.returncode,o,er
    def fail(s,*a):
        t=f"!! seed {s.seed} step {s.step} "+" ".join(map(str,a)); s.bad.append(t); s.say(t); print(t,flush=True)
    # ---- the PC
    def pc(s):
        r={}
        for n,p in s.roots.items():
            for d,_,fs in os.walk(p):
                for f in fs: q=os.path.join(d,f); r[n+"/"+os.path.relpath(q,p).replace(os.sep,"/")]=sha(rd(q))
        return r
    def P(s,k): n,x=k.split("/",1); return os.path.join(s.roots[n],*x.split("/"))
    def content(s):
        x=s.r.random()
        if x<.03: return b""
        if x<.05:
            l=list(s.pc())
            if l: return rd(s.P(s.r.choice(l)))
        return s.r.randbytes(s.r.choice([10,500,5000,40000,150000]))
    def newname(s):
        s.n+=1; d=s.r.choice(["","","a/","b/","a/sub/","Ürlaub 2024/"]); return s.r.choice(list(s.roots))+"/"+d+s.r.choice(["file","Bericht ","img_","été-"])+str(s.n)+s.r.choice([".txt",".jpg","",".v2.doc"])
    def put(s,k,b):
        q=s.P(k); os.makedirs(os.path.dirname(q),exist_ok=True)
        with open(q,"wb") as f: f.write(b)
        t=time.time()+s.clock+s.r.random(); os.utime(q,(t,t))
    def edit(s):
        l=sorted(s.pc())
        for _ in range(s.r.choice([1,1,2,4])):
            op=s.r.choice("aaaeeeeeddrrmcts")
            if op=="a" or len(l)<30: s.put(s.newname(),s.content()); continue
            k=s.r.choice(l)
            if not os.path.exists(s.P(k)): continue
            if op=="e": s.say(" edit",k); s.put(k,s.content())
            elif op=="d": s.say(" del",k); os.remove(s.P(k))
            elif op=="r":
                k2=s.newname(); q=s.P(k2); os.makedirs(os.path.dirname(q),exist_ok=True); s.say(" mv",k,k2); shutil.move(s.P(k),q)
            elif op=="s": # two files swap names
                k2=s.r.choice(l)
                if k2!=k and os.path.exists(s.P(k2)): s.say(" swap",k,k2); os.rename(s.P(k),s.P(k)+".tmpx"); os.rename(s.P(k2),s.P(k)); os.rename(s.P(k)+".tmpx",s.P(k2))
            elif op=="m":
                d=os.path.dirname(s.P(k))
                if d not in s.roots.values():
                    s.n+=1; s.say(" mvdir",d); os.rename(d,d+f" neu{s.n}")
            elif op=="c": k2=s.newname(); s.say(" cp",k,k2); s.put(k2,rd(s.P(k)))
            elif op=="t": t=time.time()+s.clock; os.utime(s.P(k),(t,t))
    # ---- the drives
    def look(s,L,first=False):
        d=s.drv[L]; r={}
        if WIN and not d.plugged: return s.truth.get(L,{})
        b=os.path.join(d.where() if not WIN else d.root,"BRODALF")
        for dd,_,fs in os.walk(b):
            for f in fs:
                rel=os.path.relpath(os.path.join(dd,f),b).replace(os.sep,"/")
                if rel.count("/")<1 or f.endswith(".brodalf-tmp"): continue
                r[rel]=sha(rd(os.path.join(dd,f)))
        return r
    def user(s,t): return {k:v for k,v in t.items() if not re.search(r"/(catalog-r|checksums-r|newest-copies-r|BRODALF\.media)[^/]*$",k)}
    def grown(s):
        for L,d in s.drv.items():
            if not d.plugged and WIN: continue
            n=s.look(L); o=s.truth.get(L,{})
            for k,v in o.items():
                if n.get(k)!=v:
                    if k in s.hid.get(L,{}) or any(k==x for x in s.hid.get(L,{})):
                        if v is not None and v not in n.values(): s.fail("DAMAGED COPY NOT KEPT",L,k)
                        s.hid[L].pop(k,None); s.say("  set aside",L,k); continue
                    s.fail("OVERWRITTEN/LOST ON DRIVE",L,k,v[:8],str(n.get(k))[:8])
            s.truth[L]=n
    # ---- claims
    def claims(s):
        f=os.path.join(s.W,"x.csv"); s.run("export",s.db,f,"--replace","--yes",quiet=True)
        rows=list(csv.reader(io.StringIO(rd(f).decode("utf-8-sig")))); r={}
        inv={os.path.normcase(p):n for n,p in s.roots.items()}
        for x in rows[1:]:
            n=inv.get(os.path.normcase(x[0]),x[0]); r[(n+"/"+x[1].replace("\\","/"),x[4])]=[y for y in x[6].split("; ") if y and "(" not in y]; r[("(",n+"/"+x[1])]=x[6]
        return r
    def verify(s):
        now=s.pc()
        if now!=s.pcwas: s.fail("PC FILES CHANGED BY APP",[k for k in set(now)|set(s.pcwas) if now.get(k)!=s.pcwas.get(k)][:5])
        s.grown()
        c=s.claims()
        fresh={k for k in now if s.scanned.get(k)==now[k]}
        rc,o,_=s.run("at-risk",s.db,"--all","--json",quiet=True); ar=json.loads(o)
        risk={x["root"]+"/"+x["path"]:x["copies"] for x in ar["files"]}
        if rc==0 and ar["files_at_risk"]: s.fail("at-risk exit 0 with files",ar["files_at_risk"])
        rcn,on,_=s.run("need",s.db,"--json",quiet=True); nd=json.loads(on)
        if nd["files_at_risk"]!=ar["files_at_risk"]: s.fail("need/at-risk differ",nd["files_at_risk"],ar["files_at_risk"])
        rct,ot,_=s.run("tree",s.db,"--json",quiet=True); st={}
        def go(n,pre):
            for x in n.get("children",[]):
                if x.get("folder"): go(x,pre+x["name"]+"/")
                else: st[pre+x["name"]]=x
        for t in json.loads(ot): go(t,t["root"]+"/")
        for k in fresh:
            ds=c.get((k,"no"))
            if ds is None: s.fail("LIVE FILE NOT LISTED",k); continue
            real=set(); 
            for L in ds:
                if L not in s.drv: 
                    s.fail("claim on unknown drive",L,k); continue
                if L in s.enc: real.add(L); continue
                u=s.user(s.truth[L])
                if now[k] in u.values(): real.add(L)
                elif any(s.hid.get(L,{}).get(p)==now[k] for p in s.hid.get(L,{})): s.say("  hidden damage still claimed",L,k); real.add(L)
                else: s.fail("FALSE SAFE: claimed on",L,k,now[k][:8])
            cnt=len([L for L in ds if L not in s.lost])
            if k in risk and risk[k]!=min(cnt,9) : s.fail("at-risk copies",risk[k],"csv",ds,"lost",s.lost,k)
            if k not in risk and cnt<ar["target_copies"]: s.fail("NOT AT RISK BUT",ds,k,"lost",s.lost)
            x=st.get(k)
            if x is None: s.fail("not in tree",k)
            else:
                if x["state"] in("available","offline") and cnt==0: s.fail("tree says",x["state"],"no copy",k)
                if x["state"]=="available" and not any(s.drv[L].plugged for L in ds if L in s.drv): s.fail("tree available, none plugged",k,ds)
                if cnt and x["state"] not in("available","offline") and not (x["state"]=="copy missing or damaged" and not any(s.drv[L].plugged for L in ds if L in s.drv and now[k] not in s.hid[L].values())): s.fail("tree",x["state"],"but copies",ds,k)
        s.c=c; return c,now,fresh
    def restore_all(s,only=None,extra=()):
        out=os.path.join(s.W,"out"); shutil.rmtree(out,ignore_errors=True)
        a=["restore",s.db,out]+(["--drive",s.drv[only].root] if only else [])+list(extra)
        rc,o,e=s.run(*a,ok=(0,1,2)); g={}
        for d,_,fs in os.walk(out):
            for f in fs: q=os.path.join(d,f); g[os.path.relpath(q,out).replace(os.sep,"/")]=sha(rd(q))
        return rc,g
    def rcheck(s):
        c,now,fresh=s.verify()
        for only in [None]+[L for L in s.drv if s.drv[L].plugged and s.r.random()<.6]:
            if not any(d.plugged for d in s.drv.values()): break
            rc,g=s.restore_all(only)
            for k in fresh:
                ds=[L for L in c.get((k,"no"),[]) if L in s.drv and s.drv[L].plugged and (only is None or L==only)]
                good=[L for L in ds if L in s.enc or now[k] in s.user(s.truth[L]).values()]
                if good and g.get(k)!=now[k]: s.fail("RESTORE DID NOT GIVE BACK",k,"from",good,"only",only,"got",str(g.get(k))[:8],"want",now[k][:8])
                if k in g and g[k]!=now[k] and rc==0: s.fail("RESTORE GAVE OTHER CONTENT, exit 0",k)
                if k not in g and rc==0 and only is None: s.fail("RESTORE MISSED, exit 0",k,"claims",c.get((k,"no")))
            hist={}
            for k,h in g.items():
                if h not in s.allsha: s.fail("RESTORE GAVE BYTES NEVER THERE",k,h[:8])
        # deleted
        rc,g=s.restore_all(None,["--deleted"])
        for k,h in g.items():
            if s.lastseen.get(k) not in (None,h) and rc==0: s.fail("DELETED restore other content exit 0",k)
        for (k,dl),ds in c.items():
            if k=="(": continue
            if dl!="no" and k in s.lastseen and k not in s.pcwas:
                good=[L for L in ds if L in s.drv and s.drv[L].plugged and (L in s.enc or s.lastseen[k] in s.user(s.truth[L]).values())]
                if good and g.get(k)!=s.lastseen[k]: s.fail("DELETED NOT GIVEN BACK",k,good,str(g.get(k))[:8])
        # before
        if s.snaps and not WIN and s.r.random()<.7:
            when,snap,recd=s.r.choice(s.snaps)
            t=datetime.datetime.utcfromtimestamp(when+120).strftime("%Y-%m-%d %H:%M")
            rc,g=s.restore_all(None,["--before",t])
            if rc==0:
                x=[k for k in set(g)|set(snap) if g.get(k)!=snap.get(k)]
                if x: s.fail("BEFORE",t,"exit 0 but differs",[(k,str(g.get(k))[:8],str(snap.get(k))[:8]) for k in x[:4]],len(x))

    # ---- second set of steps
    def step2(s,pl):
        x=s.r.random(); live=[L for L in pl if L not in s.lost]
        if x<.2 and live and len(live)>1: # wiped by accident, set up again
            L=s.r.choice(live); d=s.drv[L]; s.say(" WIPE",L); shutil.rmtree(d.root if not WIN else d.root+'BRODALF'); os.makedirs(d.root,exist_ok=True); 
            s.run("need",s.db,ok=(0,2)); s.run("status",s.db,ok=(0,2)); s.truth[L]={}; s.hid[L]={}
            s.run("drive",s.db,d.root,L,"--wiped",L,*(["--encrypt"] if L in s.enc else []))
        elif x<.5 and live: # PC database lost, only one drive at hand, maybe an old one
            L=s.r.choice(live); off=[y for y in s.drv if y!=L and s.drv[y].plugged]
            for y in off: s.drv[y].unplug()
            nd=os.path.join(s.W,f"rec{s.step}.brodalf"); rc,o,e=s.run("recover",s.drv[L].root,nd,ok=(0,2))
            for y in off: s.drv[y].plug()
            if not os.path.exists(nd): s.fail("nothing recovered",L); return
            for f in os.listdir(s.W):
                if f.startswith(os.path.basename(s.db)): os.remove(os.path.join(s.W,f))
            s.db=nd; s.recov=True; s.snaps=[]
            for n,p in s.roots.items(): s.run("root-move",s.db,n,p,ok=(0,1,2))
            s.scan(); s.known(); s.catch=True
            if s.r.random()<.8:
                for y in list(s.drv):
                    if y!=L and s.drv[y].plugged: s.run("take-in",s.db,s.drv[y].root,ok=(0,1,2))
                s.scan(); s.run("catch-up",s.db,ok=(0,2)); s.run("catch-up",s.db,"--keep",ok=(0,1,2)); s.known()
        elif x<.75 and live: # the PC's disk dies: everything restored to its place
            want=dict(s.scanned); c=s.claims(); s.say(" PC DISK DIES")
            for n,p in s.roots.items():
                shutil.rmtree(p); os.makedirs(p)
            for n,p in s.roots.items(): s.run("restore",s.db,p,"--root",n,ok=(0,1,2))
            g=s.pc()
            for k,h in want.items():
                ds=[L for L in c.get((k,"no"),[]) if s.drv[L].plugged]; good=[L for L in ds if L in s.enc or h in s.user(s.truth[L]).values()]
                if good and g.get(k)!=h: s.fail("PC RESTORE LOST",k,good,str(g.get(k))[:8])
            s.pcwas=g; s.run("scan",s.db,ok=(0,2)); s.allsha|=set(g.values()); s.scanned={}
            if sum(1 for k in want if g.get(k)==want[k])>=len(want)*.5: s.scan()
            else: s.scan(["--gone","Docs","--gone","Pics"])
        elif x<.88: # a root moves
            n=s.r.choice(list(s.roots)); q=os.path.join(s.W,"pc",f"{n}-neu{s.step}"); os.rename(s.roots[n],q); s.roots[n]=q
            s.run("scan",s.db,ok=(0,2)); s.run("root-move",s.db,n,q); s.pcwas=s.pc(); s.scan()
        else:
            s.run("deleted-forget",s.db,"--all","--yes",ok=(0,1,2)); s.snaps=[]
    def pull(s,pl):
        L=s.r.choice(pl); d=s.drv[L]
        for i in range(8 if not WIN else 25): s.put(s.newname(),s.r.randbytes(400000 if not WIN else 3000000))
        s.scan(); s.pcwas=s.pc(); s.say(" PULL",L,"during backup")
        a=[s.cli,"backup",s.db,"--plugged","--accept-changes"]
        p=subprocess.Popen(a,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=s.env())
        time.sleep(s.r.random()*(.06 if not WIN else 1.5)); d.unplug()
        try: o=p.communicate(timeout=90)[0]
        except subprocess.TimeoutExpired: s.fail("HANG after pull"); p.kill(); o=p.communicate()[0]
        s.say("  ->",p.returncode,o.decode("utf-8","replace")[:1500]); 
        s.run("status",s.db,L); time.sleep(.2); d.plug(); s.truth[L]=dict(s.look(L),**{k:v for k,v in s.truth[L].items()}); s.verify()
        for k in [k for k in s.pc() if os.path.getsize(s.P(k)) in(400000,3000000)][:-5]: os.remove(s.P(k))
        s.scan(); s.pcwas=s.pc()
    def known(s):
        rc,o,e=s.run("drives",s.db,"--json",quiet=True); q=json.loads(o); s.lost={d["label"] for d in q if d["lost"]}
        for d in list(s.drv):
            if d not in {y["label"] for y in q}: s.say(" drive unknown to recovered",d); s.truth.pop(d); s.drv.pop(d); s.lost.discard(d)
    # ---- steps
    def scan(s,extra=()):
        now=s.pc(); s.allsha|=set(now.values())
        rc,o,e=s.run("scan",s.db,*extra)
        m=re.search(r"held|not where|holds other",o+e)
        s.scanned=dict(now); s.lastseen.update(now); s.snaps.append((time.time()+s.clock,dict(now),s.recov))
    def backup(s,args,kill=None):
        rc,o,e=s.run("backup",s.db,*args,ok=(0,1,2,4,5),kill=kill)
        if kill is None and rc==1: s.fail("backup exit 1",(o+e)[-400:])
        if kill is None and ("--accept-changes" not in args) and (rc==5 or "many" in e+o and "changed" in e+o):
            if s.r.random()<.7: s.backup(list(args)+["--accept-changes"]); return
        if kill is None and rc==0 and s.scanned==s.pc():
            c=s.claims(); names=[L for L in s.drv if s.drv[L].plugged and L not in s.lost and ("--plugged" in args or L in args)]
            for k in s.scanned:
                for L in names:
                    if "until a check reads every" in o+e: continue
                    if L not in c.get((k,"no"),[]): s.fail("backup exit 0 but not claimed",L,k)
                    elif L not in s.enc and s.scanned[k] not in s.user(s.look(L)).values() and s.scanned[k] not in s.hid.get(L,{}).values(): s.fail("BACKUP EXIT 0, BYTES NOT THERE",L,k)
    def adddrive(s,L,enc=False,space=None):
        s.drv[L]=s.mk(s.W,L,space); s.truth[L]={}; s.hid[L]={}
        rc,o,e=s.run("drive",s.db,s.drv[L].root,L,*(["--encrypt"] if enc else []),"--new")
        if enc: s.enc.add(L)
    def damage(s):
        L=s.r.choice([x for x in s.drv]); d=s.drv[L]
        if WIN and not d.plugged: return
        u=s.user(s.truth.get(L,{}))
        if L in s.enc or not u: return
        k=s.r.choice(sorted(u)); q=os.path.join(d.where() if not WIN else d.root,"BRODALF",*k.split("/")); st=os.stat(q); b=rd(q)
        op=s.r.choice(["flip","flip","trunc","gone"]) if b else "gone"; s.say(" DAMAGE",op,L,k)
        if op=="gone": os.remove(q); s.truth[L].pop(k); 
        else:
            b=b[:-1] if op=="trunc" else b[:len(b)//2]+bytes([b[len(b)//2]^255])+b[len(b)//2+1:]
            with open(q,"r+b") as f: f.write(b); f.truncate()
            os.utime(q,ns=(st.st_atime_ns,st.st_mtime_ns)); s.truth[L][k]=sha(b)
        s.hid[L][k]=u[k]
    def go(s,N):
        s.allsha=set(); s.lastseen={}
        for _ in range(45): s.put(s.newname(),s.content())
        s.allsha|=set(s.pc().values())
        s.run("new",s.db,*s.roots.values()); s.run("option",s.db,"reserve_mb","1"); s.scan(); 
        s.adddrive("Red"); s.adddrive("Blue"); s.pcwas=s.pc(); s.backup(["--plugged"])
        pend=["Green","Vault","Tiny","White","Black"]
        for s.step in range(1,N+1):
            s.clock+=s.r.choice([600,86400,3*86400,20*86400]); x=s.r.random(); pl=[L for L in s.drv if s.drv[L].plugged and L not in s.lost]
            if time.time()>getattr(s,'tmax',9e18): break
            s.pcwas=s.pc()
            try:
                if x<.03 and pl: s.pull(pl)
                elif x<.10 and s.r.random()<.8: s.step2(pl); s.pcwas=s.pc()
                elif x<.30: s.edit(); s.pcwas=s.pc(); s.r.random()<.75 and s.scan()
                elif x<.50 and pl:
                    a=["--plugged"] if s.r.random()<.5 else [s.r.choice(pl)]
                    if s.r.random()<.2: a.append("--parallel")
                    if s.r.random()<.5: s.scan()
                    s.backup(a)
                elif x<.56 and pl: s.scan(); s.backup(["--plugged"],kill=s.r.random()*.12); s.say(" KILLED"); s.killed=True
                elif x<.68:
                    L=s.r.choice(list(s.drv)); d=s.drv[L]
                    s.say(" ","unplug" if d.plugged else "plug",L); d.unplug() if d.plugged else d.plug()
                elif x<.75: s.damage()
                elif x<.83 and pl:
                    L=s.r.choice(pl); rc,o,e=s.run("check",s.db,L)
                    h=dict(s.hid[L]); left=[k for k in h if s.look(L).get(k)!=h[k]]
                    if left and rc==0: s.say("  check exit 0 with damage known",L,left)
                    c=s.claims(); now=s.pc(); u=s.user(s.look(L))
                    for k in now:
                        if s.scanned.get(k)==now[k] and L in c.get((k,"no"),[]) and L not in s.enc and now[k] not in u.values(): s.fail("CHECKED, STILL CLAIMED",L,k)
                elif x<.93: s.pcwas=s.pc(); s.rcheck()
                elif x<.95 and pend and len([L for L in s.drv if L not in s.lost])<4:
                    L=pend.pop(0); s.adddrive(L,enc=(L=="Vault"),space=(9000000 if L=="Tiny" else None))
                elif x<.965 and len([L for L in s.drv if L not in s.lost])>2:
                    L=s.r.choice([L for L in s.drv if L not in s.lost])
                    if s.drv[L].plugged: s.drv[L].unplug()
                    s.run("drive-lost",s.db,L,s.r.choice(["lost","broken"]),"--yes"); s.lost.add(L)
                elif x<.97 and s.lost:
                    L=s.r.choice(sorted(s.lost)); 
                    if not s.drv[L].plugged: s.drv[L].plug()
                    s.run("drive-found",s.db,L); s.lost.discard(L)
                elif x<.985 and pl and not s.pc()!=s.scanned:
                    s.scan(); s.backup(["--plugged"]); nd=os.path.join(s.W,f"rec{s.step}.brodalf")
                    rc,o,e=s.run("recover",*[s.drv[L].root for L in pl],nd,ok=(0,2))
                    if os.path.exists(nd):
                        for x_ in os.listdir(s.W):
                            if x_.startswith(os.path.basename(s.db)): os.remove(os.path.join(s.W,x_))
                        s.db=nd; s.recov=True
                        rc,o,e=s.run("drives",s.db,"--json",quiet=True); s.lost={d["label"] for d in json.loads(o) if d["lost"]}
                        for d in list(s.drv):
                            if d not in {q["label"] for q in json.loads(o)}: s.say(" drive unknown to recovered",d); s.dropped=1; s.truth.pop(d); s.drv.pop(d); 
                        s.scan()
                else: continue
                s.verify()
            except Exception as ex:
                import traceback; s.fail("HARNESS",repr(ex),traceback.format_exc()[-700:]); 
                if len(s.bad)>40: break
            if len(s.bad)>25: s.say("too many"); break
        print("seed",s.seed,"steps",s.step,"problems",len(s.bad),"drives",list(s.drv),"files",len(s.pc()),flush=True)
if __name__=="__main__" and not WIN:
    seed,N=int(sys.argv[1]),int(sys.argv[2]); W=f"/home/claude/blind/d1/w{seed}"
    assert not os.path.exists(W); os.makedirs(W)
    f=F(W,"/home/claude/build-cli/brodalf-cli-hw",seed,LDrive,open(f"/home/claude/blind/d1/evidence/log{seed}.txt","w")); f.go(N)
    if not f.bad: shutil.rmtree(W)
