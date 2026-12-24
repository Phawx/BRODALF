import os,sys,random,json,hashlib,shutil,subprocess,time,csv,io,datetime,collections,traceback
WIN=os.name=="nt"
LP=(lambda p:p if p.startswith("\\\\?") else "\\\\?\\"+os.path.abspath(p)) if WIN else (lambda p:p)
def H(p):
    with open(LP(p),"rb") as f: return hashlib.sha1(f.read()).hexdigest()
def walk(base):
    r={}
    for dp,dn,fn in os.walk(LP(base)):
        dn[:]=[x for x in dn if x not in("lost+found","System Volume Information","$RECYCLE.BIN")]
        for f in fn:
            p=os.path.join(dp,f); rel=os.path.relpath(p,LP(base)).replace("\\","/")
            r[rel]=H(p)
    return r
class LinuxDrive:
    n=0
    def __init__(s,base,label,fs,mb):
        LinuxDrive.n+=1; s.label=label; s.id=LinuxDrive.n+100; s.img=f"{base}/{label}.img"; s.root=f"{base}/mnt/{label}"; os.makedirs(s.root)
        subprocess.run(["truncate","-s",f"{mb}M",s.img],check=True)
        subprocess.run((["mkfs.ext4","-q"] if fs=="ext4" else ["mkfs.vfat"])+[s.img],check=True,stdout=subprocess.DEVNULL)
        s.mb=mb; s.fs=fs; s.on=False; s.plug()
    def plug(s):
        os.makedirs(s.root,exist_ok=True); subprocess.run(["mount","-o","loop"+(",utf8=1" if s.fs=="vfat" else ""),s.img,s.root],check=True); s.on=True
    def unplug(s):
        subprocess.run(["umount",s.root],check=True); os.rmdir(s.root); s.on=False
    def delete(s):
        if s.on: s.unplug()
        os.unlink(s.img)
    def hw(s): return f"{s.root}=Model{s.id}|SER{s.id}|{s.mb<<20}|VOL{s.id}|{s.id}"
if WIN:
    from lab import Drive as LD
    class WinDrive:
        def __init__(s,base,label,fs,mb):
            s.d=LD(label,fs=fs,mb=mb); s.label=label; s.root=s.d.root; s.on=True; s.fs=fs
        def plug(s): s.d.plug(); s.on=True
        def unplug(s): s.d.unplug(); s.on=False
        def delete(s): s.d.delete(); s.on=False
class Flag(Exception): pass
WORDS=["Rechnung","holiday","Résumé","notes","Budget 2026","IMG_01","tax","Übersicht","letter to Sam","report (final)","list","photo","a","B","song","data","plan & cost","100%","x,y"]
EXT=[".txt",".docx",".jpg",".pdf","",".csv",".tar.gz"]
class Sim:
    def __init__(s,seed,cli,base,log,target=2):
        s.r=random.Random(seed); s.seed=seed; s.cli=cli; s.base=base; s.log=log; s.flags=[]; s.soft=collections.Counter(); s.n=0; s.cnt=collections.Counter()
        os.makedirs(base+"/pc"); os.makedirs(base+"/out"); s.clock=0
        s.roots={"Documents":base+"/pc/Documents","Pictures":base+"/pc/Pictures"}
        for p in s.roots.values(): os.makedirs(p)
        s.db=base+"/family.brodalf"; s.dbn=0; s.drives={}; s.lost={}; s.good={}; s.dam={}; s.damp={}; s.foreign={}; s.view={}; s.hist=collections.defaultdict(set); s.snap=[]; s.dbview={}
        s.fresh=False; s.orph=set(); s.under=False; s.target=target; s.restn=0; s.names=["Red","Blue","Green Box","Tiny","Grey","White","Black","Gold","Pink","Teal"]
        for i in range(25): s.newfile()
        s.run("new",s.db,*s.roots.values()); s.run("option",s.db,"reserve_mb","8"); s.run("target",s.db,str(target))
        s.do_scan()
        for i in range(3 if s.r.random()<.7 else 2): s.add_drive()
        s.audit("start")
    # --- commands
    def env(s):
        e=dict(os.environ); 
        if not WIN:
            e["BRODALF_TEST_HW"]=";".join(d.hw() for d in s.drives.values() if d.on); e["TZ"]="UTC"
            if s.clock: e["BRODALF_TEST_CLOCK"]=str(int(s.clock))
        return e
    def run(s,*a,ok=(0,),kill=None):
        t=time.time()
        if WIN: a=[str(x).replace("/","\\") if str(x)[1:3] in(":/",":\\") else x for x in a]
        p=subprocess.Popen([s.cli,*map(str,a)],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=s.env())
        if kill is not None:
            try: p.wait(kill)
            except subprocess.TimeoutExpired: p.kill()
        try: o,e=p.communicate(timeout=300)
        except subprocess.TimeoutExpired:
            p.kill(); o,e=p.communicate(); s.flag("HANG "+str(a))
        o=o.decode("utf-8","replace"); e=e.decode("utf-8","replace"); s.rc=p.returncode; s.err=e
        dt=time.time()-t
        if dt>20: s.flag(f"SLOW {dt:.0f}s {a}")
        s.lastout=o+e; quiet=a[0] in("export","tree","status","need","at-risk","sets","versions") 
        if not quiet or s.rc not in(0,2): s.L(f"  $ {' '.join(map(str,a))}  [{s.rc}]\n"+"".join("      "+x+"\n" for x in (o+e).splitlines()[:30]))
        if s.rc not in(0,2,3,4,5) and kill is None and 1 not in ok: s.flag(f"exit {s.rc}: {a}: {(o+e)[-400:]}")
        return o
    def js(s,*a,**k):
        o=s.run(*a,"--json",**k); 
        try: return json.loads(o[min([i for i in(o.find("{"),o.find("[")) if i>=0]):])
        except Exception as x:
            if k.get("kill") is None: s.flag(f"bad json {a}: {o[:300]} {s.err[:300]}")
            return {}
    def L(s,t): s.log.write(t+"\n"); s.log.flush()
    def flag(s,t):
        s.flags.append((s.n,t)); s.L(f"!!!! seed {s.seed} step {s.n}: {t}"); print(f"!!!! seed {s.seed} step {s.n}: {t}"[:900],flush=True)
        if len(s.flags)>12: raise Flag()
    # --- PC
    def src(s):
        r={}
        for n,b in s.roots.items():
            for k,v in walk(b).items(): r[(n,k)]=v
        return r
    def P(s,k): return LP(s.roots[k[0]]+"/"+k[1])
    def data(s):
        r=s.r; q=r.random()
        n=0 if q<.02 else r.randint(1,300) if q<.35 else r.randint(300,60000) if q<.93 else r.randint(60000,900000)
        return r.randbytes(n) if r.random()<.6 else (b"line %d\n"%r.randint(0,10**9))*(n//12)
    def write(s,k,b):
        p=s.P(k); os.makedirs(os.path.dirname(p),exist_ok=True)
        with open(p,"wb") as f: f.write(b)
        t=time.time()+s.clock-s.r.random()*3; os.utime(p,(t,t))
    def name(s): return s.r.choice(WORDS)+(" "+str(s.r.randint(1,40)) if s.r.random()<.7 else "")+s.r.choice(EXT)
    def dirs(s,n):
        b=LP(s.roots[n]); return [""]+[os.path.relpath(os.path.join(d,x),b).replace("\\","/")+"/" for d,ds,_ in os.walk(b) for x in ds]
    def freshname(s,n=None):
        n=n or s.r.choice(list(s.roots)); ds=s.dirs(n); d=s.r.choice(ds)
        if s.r.random()<.2 and d.count("/")<4: d+=s.r.choice(["2025","2026","Trip","Old","Work","Año"])+"/"
        for _ in range(20):
            k=(n,d+s.name()); 
            if not os.path.lexists(s.P(k)):
                q=os.path.dirname(s.P(k))
                if os.path.exists(q) and not os.path.isdir(q): continue
                return k
        return (n,d+"f%d.bin"%s.r.randint(0,10**9))
    def newfile(s): k=s.freshname(); s.write(k,s.data()); return k
    def pcedit(s):
        r=s.r; f=list(s.src()); q=r.random(); 
        if len(f)<12: q=0
        if q<.25:
            ks=[s.newfile() for _ in range(r.randint(1,5))]; s.L(f"  new {ks}")
        elif q<.55:
            for k in r.sample(f,min(len(f),r.randint(1,4))):
                m=r.random(); 
                with open(s.P(k),"rb") as fh: old=fh.read()
                if m<.4: b=s.data()
                elif m<.7: b=old+s.r.randbytes(r.randint(1,50))
                elif m<.85 and old: i=r.randrange(len(old)); b=old[:i]+bytes([old[i]^1])+old[i+1:]
                else:
                    o=r.choice(f); b=open(s.P(o),"rb").read() # copy of another's content
                ot=os.stat(s.P(k)); s.write(k,b); keep=r.random()<.15
                if keep: os.utime(s.P(k),ns=(ot.st_atime_ns,ot.st_mtime_ns))
                s.L(f"  edit{' (date kept)' if keep else ''} {k} -> {len(b)} {hashlib.sha1(b).hexdigest()[:8]}")
        elif q<.72:
            for k in r.sample(f,min(len(f),r.randint(1,3))):
                m=r.random(); t=s.freshname(k[0] if m<.7 else None)
                if m<.1:
                    d,_,b=k[1].rpartition("/"); t=(k[0],(d+"/" if d else "")+b.swapcase())
                    if t==k or (os.path.lexists(s.P(t)) and not WIN): continue
                os.makedirs(os.path.dirname(s.P(t)),exist_ok=True); os.rename(s.P(k),s.P(t)); s.L(f"  move {k} -> {t}")
        elif q<.8:
            n=r.choice(list(s.roots)); ds=[d for d in s.dirs(n) if d]
            if ds:
                a=r.choice(ds); b=a.rstrip("/").rpartition("/")[0]; b=(b+"/" if b else "")+r.choice(["Moved","Archive","Neu","Fotos"])+str(r.randint(1,99))
                if not os.path.exists(s.P((n,b))): os.rename(s.P((n,a)),s.P((n,b))); s.L(f"  folder {n}/{a} -> {b}")
        elif q<.92:
            for k in r.sample(f,min(len(f),r.randint(1,3))): os.unlink(s.P(k)); s.L(f"  delete {k}")
        elif q<.95:
            a,b=r.sample(f,2); t=s.P(a)+".swp~"; os.rename(s.P(a),t); os.rename(s.P(b),s.P(a)); os.rename(t,s.P(b)); s.L(f"  swap {a} {b}")
        elif q<.97:
            k=r.choice(f); os.unlink(s.P(k)); s.write((k[0],k[1]+"/inside.txt"),s.data()); s.L(f"  file->folder {k}")
        else:
            k=r.choice(f); t=s.freshname(); os.makedirs(os.path.dirname(s.P(t)),exist_ok=True); shutil.copy2(s.P(k),s.P(t)); s.L(f"  copy {k} -> {t}")
        s.fresh=False
    # --- drives
    def plugged(s): return [d for d in s.drives.values() if d.on]
    def add_drive(s):
        nm=s.names[len(s.good)%len(s.names)]+("" if len(s.good)<len(s.names) else str(len(s.good)))
        tiny=nm=="Tiny"; fs=s.r.choice(["ntfs","exfat","ntfs"] if WIN else ["ext4"]); mb=(40 if WIN else 24) if tiny else s.r.choice([60,90,120])
        if WIN and not tiny: mb=900
        d=(WinDrive if WIN else LinuxDrive)(s.base,nm,fs,mb); s.drives[nm]=d; s.good[nm]=set(); s.dam[nm]={}; s.damp[nm]={}; s.foreign[nm]={}
        with open(d.root+"/mine.txt","w") as f: f.write("my own "+nm)
        s.foreign[nm]["mine.txt"]=H(d.root+"/mine.txt")
        o=s.run("drive",s.db,d.root,nm,"--new"); s.L(f"  drive {nm} {fs} {mb}MB")
    def content(s,d):  # path->sha of copies (not BRODALF's own)
        r={}
        for p,h in walk(d.root).items():
            q=p.split("/")
            if q[0]!="BRODALF": continue
            if len(q)<=3 and (len(q)<3 or q[2].startswith(("catalog-","checksums-","newest-copies-","BRODALF.media","READ ME"))): continue
            if p.endswith(".brodalf-tmp"): continue
            r[p]=h
        return r
    def refresh(s,why):
        for d in s.plugged():
            c=s.content(d); have=set(c.values()); nm=d.label
            for q in list(s.damp[nm]):
                if c.get(q)!=s.damp[nm][q]: del s.damp[nm][q]
            gone=s.good[nm]-have-set(s.dam[nm])
            if gone: s.flag(f"LOST on drive {nm} after {why}: {[ (k,h[:8]) for k,v in s.hist.items() for h in v if h in gone][:5]} {gone}")
            s.good[nm]=(s.good[nm]&have)|have
            for h in list(s.dam[nm]):
                if h in have: del s.dam[nm][h]
            w=None
            for p,h in s.foreign[nm].items():
                try: x=H(d.root+"/"+p)
                except OSError: x=None
                if x!=h: s.flag(f"FOREIGN file changed on {nm}: {p}")
    def truth(s,nm): return s.good[nm]|set(s.dam[nm])
    # --- app steps
    def do_scan(s):
        s.pre=s.src(); j=s.js("scan",s.db); 
        if s.src()!=s.pre: s.flag("scan changed the PC's files")
        held=j.get("roots_emptied",0)+j.get("roots_missing",0)
        if held: s.L("   held"); s.soft["scan_held"]+=1; s.fresh=False; return j
        s.view={k:{v} for k,v in s.pre.items()}
        for k,v in s.pre.items(): s.hist[k].add(v)
        s.snap.append((time.time()+s.clock,{k:set(v) for k,v in s.view.items()})); s.fresh=True
        if s.rc!=0: s.L(f"   scan rc {s.rc}")
        return j
    def do_backup(s,names,extra=(),kill=None):
        S=s.src(); scan="--scan" in extra
        for k,v in S.items(): s.hist[k].add(v)
        o=s.run("backup",s.db,*names,*extra,kill=kill); rc=s.rc
        if s.src()!=S: s.flag("backup changed the PC's files")
        if scan and "is not where" not in o+s.err and rc in(0,2,5): 
            s.view={k:{v} for k,v in S.items()}; s.fresh=True; s.snap.append((time.time()+s.clock,{k:set(v) for k,v in s.view.items()}))
        else:
            for k in s.view:
                if k in S and S[k] not in s.view[k]: s.view[k]=s.view[k]|{S[k]}
            s.snap.append((time.time()+s.clock,{k:set(v) for k,v in s.view.items()}))
        s.refresh("backup")
        if kill is None and rc in(0,2): s.orph-=set(d.label for d in s.plugged() if names==['--plugged'] or d.label in names or d.root in names)
        elif rc not in(0,2,5): s.orph|=set(s.drives)
        if kill is None and rc==0:
            for nm in (names if names!=["--plugged"] else []):
                nm=[d.label for d in s.drives.values() if d.root==nm or d.label==nm][0]
                miss=[k for k,v in s.view.items() if not (v&s.truth(nm))]
                if miss and "did not fit" not in o: s.flag(f"backup to {nm} exit 0 but not on drive: {miss[:5]}")
        for nm in [d.label for d in s.plugged()]:
            if (names==["--plugged"] or nm in names or s.drives[nm].root in names) and rc in(0,2): s.dbview[nm]=(s.n,{k:set(v) for k,v in s.view.items()})
        return rc,o
    def step(s):
        s.n+=1; r=s.r; s.clock+=r.choice([0,0,3600,86400,86400*5]) if not WIN else 0
        acts=dict(edit=30,scan=12,backup=16,backscan=10,plug=10,unplug=8,check=5,verify=2,restore_all=4,restore_folder=4,restore_file=3,restore_before=2,restore_deleted=2,putback=3,damage=3,lose=.6,found=.8,adddrive=.8,fill=1.2,unfill=1.5,kill=2,need=1.5,disaster=.35,catchup=1.5,yank=6,conflict=2,version=2,ack=1,rename_drive=.4,plan=2.5)
        a=r.choices(list(acts),list(acts.values()))[0]; s.cnt[a]+=1
        s.L(f"--- step {s.n} {a}  plugged={[d.label for d in s.plugged()]} t={time.strftime('%F %T',time.gmtime(time.time()+s.clock))}")
        getattr(s,"a_"+a)(); s.refresh(a); s.audit(a)
    def a_edit(s): s.pcedit()
    def a_scan(s): s.do_scan()
    def a_backup(s,extra=()):
        p=s.plugged()
        if not p: s.a_plug(); p=s.plugged()
        if not p: return
        q=s.r.random(); names=["--plugged"] if q<.3 else [s.r.choice([d.root,d.label]) for d in s.r.sample(p,s.r.randint(1,len(p)))]
        ex=list(extra)+(["--parallel"] if s.r.random()<.25 else [])
        rc,o=s.do_backup(names,ex)
        if (rc==5 or "accept-changes" in o+s.err) and s.r.random()<.8: s.cnt["accept"]+=1; s.do_backup(names,ex+["--accept-changes"])
    def a_backscan(s): s.a_backup(["--scan"])
    def a_kill(s):
        p=s.plugged()
        if p: s.do_backup([p[0].label],["--scan"] if s.r.random()<.5 else [],kill=s.r.uniform(.004,.08) if not WIN else s.r.uniform(.05,.5))
        # what the scan got is unknown: rescan
        s.do_scan()
    def a_plug(s):
        o=[d for d in s.drives.values() if not d.on]
        if o: d=s.r.choice(o); d.plug(); s.L(f"  plug {d.label}")
    def a_unplug(s):
        o=s.plugged()
        if o: d=s.r.choice(o); d.unplug(); s.L(f"  unplug {d.label}")
    def a_check(s,nm=None):
        p=s.plugged()
        if not p: return
        d=s.drives[nm] if nm else s.r.choice(p); nm=d.label; pend=set(s.dam[nm].values()); j=s.js("check",s.db,d.root); rc=s.rc
        bad=j.get("damaged",0)+j.get("missing",0)
        if pend and (rc!=2 or bad<len(pend)): s.soft["check_fewer"]+=1; s.flag(f"check {nm} found {bad} bad, I damaged {len(pend)}: {pend}")
        if not pend and bad and not s.everdam.get(nm): s.flag(f"check {nm} says {bad} bad, none damaged by me: {j}")
        s.dam[nm]={}; s.damp[nm]={}; s.last=bad
    everdam={}
    def a_verify(s):
        p=s.plugged()
        if p: s.js("verify",s.db,s.r.choice(p).root,*s.r.choice([["--unread"],["--days","30"]]))
    def a_damage(s):
        p=[d for d in s.plugged()]
        if not p: return
        d=s.r.choice(p); c=s.content(d); 
        if not c: return
        q=s.r.choice(sorted(c)); h=c[q]; f=LP(d.root+"/"+q); m=s.r.random(); st=os.stat(f)
        if m<.7 and st.st_size:
            i=s.r.randrange(st.st_size)
            with open(f,"r+b") as fh: fh.seek(i); b=fh.read(1); fh.seek(i); fh.write(bytes([b[0]^0x55]))
            os.utime(f,ns=(st.st_atime_ns,st.st_mtime_ns)); w="flip"
        elif m<.85 and st.st_size: 
            with open(f,"r+b") as fh: fh.truncate(st.st_size//2)
            w="cut"
        else: os.unlink(f); w="removed"
        s.damp[d.label][q]=None; s.everdam={**s.everdam,d.label:1}
        c2=set(s.content(d).values())
        if h not in c2: s.dam[d.label][h]=q; s.good[d.label].discard(h)
        s.L(f"  damage {d.label} {q} {w} {h[:8]}"); s.good[d.label]=c2; s.damp[d.label][q]=s.content(d).get(q)
    def dest(s): s.restn+=1; return s.base+f"/out/r{s.restn}"
    def srcdrives(s): return [d.label for d in s.plugged() if d.label not in s.orph]
    def avail(s,shas): return any(shas&s.good[n] for n in s.srcdrives())
    def expect(s,view,dest,single=None,j=None,rc=0,what="",strict=True):
        got=walk(dest) if os.path.exists(dest) else {}
        m=0
        for k,v in view.items():
            rel=k[1] if single else k[0]+"/"+k[1]
            g=got.get(rel)
            if g is None or not (g in v):
                m+=1
                if g is not None and g not in s.hist[k] and strict: s.flag(f"{what}: {k} came back with bytes it never had")
                if s.avail(v) and strict and not s.under: s.flag(f"{what}: {k} {[x[:8] for x in v]} is on a plugged drive but came back {g and g[:8]} rc {rc}")
        if rc==0 and m: s.flag(f"{what}: exit 0 but {m} files not restored as now")
        ex=set(got)-{(k[1] if single else k[0]+"/"+k[1]) for k in view}
        if ex and strict: s.flag(f"{what}: extra files {list(ex)[:4]}")
        return got
    def a_restore_all(s):
        for d in s.drives.values():
            if not d.on and s.r.random()<.7: d.plug()
        s.refresh("plug"); t=s.dest(); o=s.run("restore",s.db,t); s.expect(s.view,t,rc=s.rc,what="restore all"); shutil.rmtree(LP(t),ignore_errors=True)
    def a_plan(s):
        if s.orph or s.under or not s.view: s.js("restore-plan",s.db); return
        j=s.js("restore-plan",s.db); was=[d.label for d in s.plugged()]; names=[d["drive"] for d in j["drives"]]; s.L(f"   plan {names} {j['files']}")
        for n in names:
            if n not in s.drives: s.flag(f"restore-plan names {n}, not in use")
        for d in s.plugged(): d.unplug()
        t=s.dest(); s.rc=2; done=set()
        for n in names:
            if n in s.drives: d=s.drives[n]; d.plug(); s.refresh("plug"); s.run("restore",s.db,t); d.unplug(); done.add(n)
        got=walk(t) if os.path.exists(t) else {}
        for k,v in s.view.items():
            have=[n for n in s.drives if v&s.good[n]]
            if have and got.get(k[0]+"/"+k[1]) not in v and not any(s.dam[n] or s.damp[n] for n in s.drives): s.flag(f"restore by plan {names}: {k} not back, is on {have}")
        if names and s.rc==0 and any(got.get(k[0]+"/"+k[1]) not in v for k,v in s.view.items()): s.flag("restore by plan: exit 0, not all back")
        shutil.rmtree(LP(t),ignore_errors=True)
        for n in was: s.drives[n].plug()
    def a_restore_folder(s):
        n=s.r.choice(list(s.roots)); ds=sorted({k[1].rpartition("/")[0] for k in s.view if k[0]==n and "/" in k[1]})
        t=s.dest()
        if not ds: return
        d=s.r.choice(ds); v={k:x for k,x in s.view.items() if k[0]==n and k[1].startswith(d+"/")}
        s.run("restore",s.db,t,"--root",n,"--path",d); s.expect(v,t,single=1,rc=s.rc,what=f"restore folder {n}/{d}"); shutil.rmtree(LP(t),ignore_errors=True)
    def a_restore_file(s):
        if not s.view: return
        k=s.r.choice(sorted(s.view)); t=s.dest(); s.run("restore",s.db,t,"--path",k[0]+"/"+k[1]); s.expect({k:s.view[k]},t,rc=s.rc,what=f"restore file {k}"); shutil.rmtree(LP(t),ignore_errors=True)
    def a_restore_before(s):
        if len(s.snap)<3: return
        i=s.r.randrange(len(s.snap)-1); a,b=s.snap[i][0],s.snap[i+1][0]
        if b-a<4: return
        w=time.strftime("%Y-%m-%d %H:%M:%S",time.localtime(int(a)+2)) if WIN else time.strftime("%Y-%m-%d %H:%M:%S",time.gmtime(int(a)+2)); t=s.dest()
        s.run("restore",s.db,t,"--before",w); s.expect(s.snap[i][1],t,rc=s.rc,what=f"restore before {w} (snap {i})"); shutil.rmtree(LP(t),ignore_errors=True)
    def a_restore_deleted(s):
        rows=[x for x in s.export() if x[4]=="yes"]; t=s.dest(); s.run("restore",s.db,t,"--deleted"); got=walk(t) if os.path.exists(t) else {}
        m=0
        for x in rows:
            k=(x[0],x[1]); g=got.get(k[0]+"/"+k[1])
            if g is None: m+=1
            elif g not in s.hist[k]: s.flag(f"restore --deleted {k}: bytes it never had")
            if g is None and x[6] and 'a folder is there' not in s.lastout and set(x[6].split("; "))&set(s.srcdrives()):
                nm=set(x[6].split("; "))&set(s.srcdrives())
                if not any(s.dam[z] for z in nm): s.flag(f"restore --deleted {k}: listed on plugged {nm}, not restored")
        if s.rc==0 and m: s.flag(f"restore --deleted exit 0, {m} of {len(rows)} not restored")
        shutil.rmtree(LP(t),ignore_errors=True)
    def a_putback(s):
        S=s.src(); 
        if not S: return
        k=s.r.choice(sorted(S)); 
        if k not in s.view: return
        m=s.r.random()
        if m<.6: os.unlink(s.P(k)); w="deleted"
        else: s.write(k,s.data()); w="overwrote"
        s.fresh=False; S=s.src(); s.L(f"  {w} {k}, put back"); ex=["--keep-both"] if s.r.random()<.4 else []
        s.run("restore",s.db,s.roots[k[0]],"--root",k[0],"--path",k[1],*ex); rc=s.rc; S2=s.src()
        ch={x for x in S if S2.get(x)!=S[x]}; nw=set(S2)-set(S)
        if ch: s.flag(f"restore in place overwrote {ch}")
        if w=="deleted" and s.avail(s.view[k]) and S2.get(k) not in s.view[k] and not s.under: s.flag(f"restore in place: {k} not back though on plugged drive rc {rc}")
        for x in nw: s.hist[x].add(S2[x])
        if any(S2[x] not in s.hist[k] for x in nw): s.flag("in place: strange bytes")
    def a_conflict(s):
        t=s.dest(); ks=s.r.sample(sorted(s.view),min(5,len(s.view)))
        for k in ks:
            p=LP(t+"/"+k[0]+"/"+k[1]); os.makedirs(os.path.dirname(p),exist_ok=True)
            with open(p,"wb") as f: f.write(b"in the way "+k[1].encode())
        b=walk(t); ex=["--keep-both"] if s.r.random()<.5 else []; s.run("restore",s.db,t,*ex); a=walk(t)
        if any(a.get(x)!=b[x] for x in b): s.flag("restore overwrote a file in the way")
        if s.rc==0 and any(True for k in ks) and not ex: s.flag("restore with files in the way: exit 0")
        for k in s.view:
            if k not in ks and s.avail(s.view[k]) and a.get(k[0]+"/"+k[1]) not in s.view[k] and not s.under: s.flag(f"conflict restore: {k} not restored")
        if ex and len(a)<len([k for k in s.view if s.avail(s.view[k])]) and not s.under: s.flag("keep-both: fewer files than expected")
        shutil.rmtree(LP(t),ignore_errors=True)
    def a_version(s):
        if not s.view: return
        k=s.r.choice(sorted(s.view)); vs=s.js("versions",s.db,k[0],k[1])
        if not isinstance(vs,list): return
        for v in vs:
            if v.get("connected") and v.get("copy")=="ok":
                t=s.dest(); s.run("restore-version",s.db,k[0],k[1],v["version"],t); g=walk(t) if os.path.exists(t) else {}
                if s.rc==0 and not g: s.flag(f"restore-version {k} v{v['version']} exit 0 nothing")
                if any(h not in s.hist[k] and not s.anyhist(h) for h in g.values()): s.flag(f"restore-version {k}: strange bytes")
                if s.rc!=0 and not s.dam[v["drive"]]: s.flag(f"restore-version {k} v{v['version']} failed, no damage")
                shutil.rmtree(LP(t),ignore_errors=True); break
    def anyhist(s,h): return any(h in v for v in s.hist.values())
    def a_catchup(s):
        S=s.src(); s.run("catch-up",s.db,*s.r.choice([[],[],["--both"],["--keep"]])); T=s.src()
        for k in T:
            if k not in S and not any(T[k] in s.hist[z] for z in s.hist): s.flag(f"catch-up: strange bytes {k}")
            if S.get(k)!=T[k]: s.hist[k].add(T[k]); s.L(f"  catch-up wrote {k}")
        for k,h in S.items():
            if T.get(k)!=h and not any(h in s.good[n] for n in s.drives): s.flag(f"catch-up replaced {k} {h[:8]}, on no drive")
        s.do_scan()
    def a_yank(s):
        p=[d for d in s.plugged() if d.label!="Tiny"]
        if not p: return
        d=s.r.choice(p); ks=[]
        for i in range(8):
            k=("Pictures","Video/clip %d-%d.mp4"%(s.n,i)); s.write(k,s.r.randbytes(s.r.randint(500000,5000000))); ks.append(k)
        for i in range(60): k=("Pictures","Video/still %d-%d.jpg"%(s.n,i)); s.write(k,s.r.randbytes(s.r.randint(100,30000))); ks.append(k)
        s.do_scan(); S=s.src(); import threading
        w=s.r.uniform(.15,1.4); th=threading.Thread(target=lambda:(time.sleep(w),d.unplug())); th.start()
        rc=0
        o=s.run("backup",s.db,d.label,"--accept-changes"); rc=s.rc; th.join(); s.L(f"  yanked {d.label} after {w:.2f}s, exit {rc}"); s.cnt[f"yank_exit_{rc}"]+=1
        if s.src()!=S: s.flag("yank: PC files changed")
        # what is really on it is known when it is back
        s.unk=d.label; told=s.export(); s.unk=None
        d.plug(); s.refresh("yank"); s.audit("yank"); s.a_check(d.label)
        bad=s.last
        s.audit("yank+check"); s.do_backup([d.label],["--accept-changes"]); s.audit("yank+backup")
        for k in ks: os.unlink(s.P(k))
        s.do_scan()
    def a_ack(s): s.run("deleted-ack",s.db,"--all",ok=(0,1))
    def a_lose(s):
        if len(s.drives)<2: return
        d=s.r.choice(list(s.drives.values())); 
        if d.on: d.unplug()
        s.run("drive-lost",s.db,d.label,s.r.choice(["lost","broken"]),"--yes"); del s.drives[d.label]; s.lost[d.label]=d
        if len(s.drives)<2: s.add_drive()
    def a_found(s):
        if s.lost:
            nm=s.r.choice(list(s.lost)); d=s.lost.pop(nm); s.drives[nm]=d; d.plug(); s.run("drive-found",s.db,nm)
    def a_adddrive(s):
        if len(s.drives)<4: s.add_drive()
    def a_fill(s):
        p=s.plugged()
        if not p: return
        d=s.r.choice(p); fr=shutil.disk_usage(d.root).free; n=int(fr*s.r.choice([.5,.8,.97,1])) 
        if "movie.bin" in s.foreign[d.label]: return
        try:
            with open(d.root+"/movie.bin","wb") as f:
                left=max(0,n-200000)
                while left>0: f.write(b"M"*min(left,1<<20)); left-=1<<20
        except OSError as e: s.L(f"  fill: {e}")
        s.foreign[d.label]["movie.bin"]=H(d.root+"/movie.bin"); s.L(f"  fill {d.label} left {shutil.disk_usage(d.root).free}")
    def a_unfill(s):
        for d in s.plugged():
            if s.foreign[d.label].pop("movie.bin",None): os.unlink(d.root+"/movie.bin"); s.L(f"  unfill {d.label}")
    def a_rename_drive(s): pass
    def a_need(s):
        last=None
        for i in range(8):
            j=s.js("need",s.db); p=j.get("plug_in")
            s.L("   need: "+json.dumps({k:v for k,v in j.items() if v}))
            if not j.get("files_at_risk") or not p: break
            if last==(p["drive"],j["files_at_risk"]): s.flag(f"need sends to {p} again, nothing gained"); break
            last=(p["drive"],j["files_at_risk"]); d=s.drives.get(p["drive"])
            if not d: s.flag(f"need names drive {p['drive']}, not in use"); break
            if not d.on: d.plug(); s.refresh("plug")
            rc,o=s.do_backup([d.label],["--scan"])
            if "accept-changes" in o+s.err: s.do_backup([d.label],["--scan","--accept-changes"])
    def a_disaster(s):
        p=s.plugged()
        if not p: s.a_plug(); p=s.plugged()
        p=[d for d in p if d.label in s.dbview]
        if not p: return
        s.do_backup([d.label for d in p],["--scan","--accept-changes"]) if s.r.random()<.5 else None
        for b in s.roots.values(): shutil.rmtree(LP(b)); os.makedirs(b)
        s.dbn+=1; new=s.base+f"/family{s.dbn}.brodalf"; s.run("recover",*[d.root for d in p],new)
        if s.rc not in(0,2) or not os.path.exists(new): s.flag("recover failed"); return
        best=max((s.dbview[d.label] for d in p),key=lambda x:x[0])[1]; old=s.view; s.db=new; s.under=False
        for n,b in s.roots.items():
            s.run("restore",s.db,b,"--root",n)
        S=s.src(); m=[k for k,v in best.items() if s.avail(v) and S.get(k) not in v]
        if m: s.flag(f"after disaster: on plugged drives but not back: {m[:6]} of {len(best)}")
        for k,h in S.items():
            if h not in s.hist[k] : s.flag(f"after disaster: {k} strange bytes")
        s.L(f"   disaster: {len(S)} back of {len(best)}"); s.under=True; s.snap=[]
        s.run("catch-up",s.db); s.do_scan()
        if not s.fresh:
            for n in s.roots: s.run("scan",s.db,"--gone",n)
            s.do_scan()
        for d in s.drives.values():
            if d.on: s.run("take-in",s.db,d.root,ok=(0,1))
        x=s.js("status",s.db)
        for q in x if isinstance(x,list) else []:
            if q["lost"] and q["drive"] in s.drives: s.run("drive-found",s.db,q["drive"])
        for nm in s.lost: 
            x=s.js("status",s.db)
            if isinstance(x,list) and any(q["drive"]==nm and not q["lost"] for q in x): s.run("drive-lost",s.db,nm,"lost","--yes")
        s.dbview={}
        s.do_scan()
    # --- what the app says
    def export(s):
        f=s.base+"/e.csv"; s.run("export",s.db,f,"--replace"); rows=list(csv.reader(io.StringIO(open(f,encoding="utf-8-sig",newline="").read())))[1:]
        inv={os.path.normcase(os.path.normpath(v)):k for k,v in s.roots.items()}
        for x in rows: x[0]=inv.get(os.path.normcase(os.path.normpath(x[0])),x[0]); x[1]=x[1].replace("\\","/")
        return rows
    def view_flag(s,t):
        if any(s.damp.values()): s.soft["views_differ_while_undiscovered_damage"]+=1; s.L("   ~"+t)
        else: s.flag(t)
    def audit(s,why):
        s.run("status",s.db); s.held={q.strip() for q in ()}
        rows=s.export(); cur={(x[0],x[1]):x for x in rows if x[4]!="yes"}
        if s.fresh:
            ex=set(cur)-set(s.view)
            if ex and not set(s.view)-set(cur):
                n=s.js("need",s.db).get("files_missing_here",0)
                if n==len(ex) and all(s.hist[k] for k in ex):
                    s.soft["restore_unfinished_file"]+=1; s.L(f"   waiting for a restore: {ex}")
                    for k in ex: s.view[k]=set(s.hist[k]); s.snap[-1][1][k]=set(s.hist[k])
            if set(cur)!=set(s.view): s.flag(f"after {why}: list differs from the PC: missing {list(set(s.view)-set(cur))[:5]} extra {list(set(cur)-set(s.view))[:5]}")
        claims={}; nc={}
        for k,x in cur.items():
            v=s.view.get(k)
            if v is None: continue
            cl={q for q in x[6].split("; ") if q and "(" not in q}; claims[k]=cl; nc[k]={q.split(" (")[0] for q in x[6].split("; ") if "(" in q}
            t={n for n in s.good if v&s.truth(n)}
            if cl-t: s.flag(f"after {why}: export says {k} as now {[h[:8] for h in v]} on {cl}, really on {t}")
            if not s.under and (t-set(s.lost))-cl and s.fresh:
                n2=[n for n in (t-set(s.lost))-cl if v&s.good[n]]
                if n2: s.soft["under_claim"]+=1; s.L(f"   ~under: {k} on {n2}, app says {cl}")
        act=set(s.drives)
        def cnt(cl): return len(cl&act)
        short={k for k,c in claims.items() if cnt(c)<s.target}; none={k for k,c in claims.items() if cnt(c)==0}
        j=s.js("need",s.db); a=s.js("at-risk",s.db,"--all"); rcA=s.rc
        if len(claims)==len(cur):
            if j.get("files_at_risk")!=len(short): s.view_flag(f"after {why}: need says {j.get('files_at_risk')} at risk, export says {len(short)}")
            ar={(f["root"],f["path"]):f for f in a.get("files",[])}
            if set(ar)!=short: s.view_flag(f"after {why}: at-risk differs from export: {list(set(ar)^short)[:5]}")
            for k,f in ar.items():
                if f["copies"]>len({n for n in act if s.view.get(k,set())&s.truth(n)}): s.flag(f"after {why}: at-risk says {f['copies']} copies of {k}")
            if a.get("files_no_copy",0)!=len(none): s.view_flag(f"after {why}: at-risk no_copy {a.get('files_no_copy')} export {len(none)}")
            if rcA==0 and short: s.flag("at-risk exit 0 with files short")
            z=s.js("sets",s.db)
            for i,q in enumerate(z):
                e=len([1 for c in claims.values() if cnt(c)>i])
                if q["files_done"]>e: s.view_flag(f"after {why}: sets {i+1} says {q['files_done']}, export {e}")
                if q["files_done"]<e: s.soft["sets_lower"]+=1; s.L(f"   ~sets {i+1}: {q} export {e} short {len(short)}")
            for q in s.js("status",s.db):
                n=q["drive"]
                if n in s.good:
                    e=len([1 for c in claims.values() if n in c])
                    if q["files_current"]!=e: s.view_flag(f"after {why}: status {n} files_current {q['files_current']} export {e}")
                    if q["connected"]!=(n in s.drives and s.drives[n].on): s.flag(f"after {why}: status {n} connected {q['connected']}")
                    if q["lost"] and n in act or (n in s.lost and not q["lost"]): s.flag(f"after {why}: {n} lost={q['lost']}")
        on={d.label for d in s.plugged()}
        def tr(n,root,pre):
            for c in n.get("children",[]):
                p=pre+c["name"]
                if c["folder"]: tr(c,root,p+"/"); continue
                k=(root,p); st=c["state"]; s.states[st]+=1
                if k in claims:
                    cl=claims[k]
                    if st=="available" and not (cl and (cl|nc[k])&on): s.view_flag(f"after {why}: tree {k} available, export {cl}, plugged {on}")
                    if st!="available" and cl&on: s.view_flag(f"after {why}: tree {k} {st}, export {cl}, plugged {on}")
                    if st=="offline" and not (cl&act): s.view_flag(f"after {why}: tree {k} offline, export {cl}")
                    if st in("no copy",) and cl&act: s.view_flag(f"after {why}: tree {k} no copy, export {cl}")
        for n in s.js("tree",s.db): tr(n,n["root"],"")
        if WIN and s.n%4: return
        for k in s.r.sample(sorted(claims),min(3,len(claims))):
            vs=s.js("versions",s.db,k[0],k[1])
            for v in vs if isinstance(vs,list) else []:
                n=v.get("drive"); 
                if v.get("copy")=="ok" and n in on and v.get("path_on_drive"):
                    ps=[d for d in s.drives.values() if d.label==n][0].root
                    idd=[x for x in os.listdir(ps+"/BRODALF") if os.path.isdir(ps+"/BRODALF/"+x)]
                    rel=v["path_on_drive"].replace("\\","/"); f=[ps+"/BRODALF/"+i+"/"+rel for i in idd]
                    f=[q for q in f if os.path.exists(LP(q))]
                    if any("BRODALF/"+i+"/"+rel in s.damp[n] for i in idd): continue
                    if not f: s.flag(f"after {why}: versions {k} v{v['version']} ok on {n} at {rel}: no such file"); continue
                    if os.path.getsize(LP(f[0]))!=v["bytes"] : s.flag(f"after {why}: versions {k} v{v['version']} size differs at {rel}")
                    if v["current"] and s.fresh and H(f[0]) not in s.view[k]: s.flag(f"after {why}: versions {k} current ok on {n} at {rel}: other bytes")
    states=collections.Counter()
    def close(s):
        for d in list(s.drives.values())+list(s.lost.values()):
            try: d.delete()
            except Exception as e: print("close",e)
def go(seed,steps,cli,base,logp,target=2,until=None):
    base=base+f"/s{seed}"; os.makedirs(base); f=open(logp,"w",encoding="utf-8"); s=None; t=time.time()
    try:
        s=Sim.__new__(Sim); s.__init__(seed,cli,base,f,target)
        while s.n<steps and not(until and time.time()>until): s.step()
    except Flag: pass
    except Exception: print(f"HARNESS seed {seed} step {s.n}"); traceback.print_exc(); traceback.print_exc(file=f)
    s.L(f"END {s.n} {dict(s.cnt)} soft {dict(s.soft)} states {dict(s.states)}")
    print(f"seed {seed}: {s.n} steps {time.time()-t:.0f}s flags {len(s.flags)} soft {dict(s.soft)}",flush=True); s.close(); f.close()
    shutil.rmtree(LP(base),ignore_errors=True)
    return s
if __name__=="__main__":
    a,b,steps=map(int,sys.argv[1:4])
    for x in range(a,b): go(x,steps,os.path.dirname(os.path.abspath(__file__))+"/../bh","/home/claude/blind/e1/run",f"/home/claude/blind/e1/evidence/seed{x}.log",[2,2,3,1][x%4])
