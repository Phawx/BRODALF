#!/usr/bin/env python3
from lab import *
SEEDS=range(100,112); TOTAL=600; BUDGET=170
import sys,os,random,subprocess,hashlib,json,shutil,time,traceback
def run_story(seed,steps,budget):
  global R,W,DB,roots,DR,drives,plugged,step,snaps,skipped,past,states,held,nbad,story,clock,tend
  R=random.Random(seed); W=f'C:\\st{seed}'; os.makedirs(W+'\\pc'); clock=0; DB=W+'\\db.brodalf'; tend=time.time()+budget
  DR={'Red':Drive(f'Red{seed}',fs='ntfs',mb=900),'Blue':Drive(f'Blue{seed}',fs='exfat',mb=900),'Green':Drive(f'Green{seed}',fs='fat32',mb=900)}
  global PICS; pf=R.choice(['exfat','ntfs','fat32','exfat']); PICS=Drive(f'Pics{seed}',fs=pf,mb=300); PICS.fs=pf
  roots={'docs':W+'\\pc\\docs','pics':PICS.root+'pics'}
  drives=list(DR); plugged=set(drives); snaps=[]; skipped=set(); past=[]; states={}; held={d:{} for d in drives}; nbad=0; step=0
  story=open(OUT/f'story{seed}.txt','w',encoding='utf8')
  main_story(steps)
def sha(b): return hashlib.sha256(b).hexdigest()
def say(*a): print(*a,file=story,flush=True)
def cli(*a,ok=(0,2),inp=None):
    r=subprocess.run([CLI,*a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,stdin=subprocess.DEVNULL,env=dict(os.environ,BRODALF_AUDIT='1'),timeout=200)
    o=r.stdout.decode('utf8','replace'); say('$',*a,f'[{r.returncode}]'); say(o)
    if r.returncode not in ok: bad(f'exit {r.returncode} from {a}: {o[-400:]}')
    return r.returncode,o
def cj(*a):
    r=subprocess.run([CLI,*a,'--json'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=200)
    say('$',*a,'--json',r.returncode); return json.loads(r.stdout)
nbad=0
def bad(m):
    global nbad; nbad+=1; print(f'[{W}] step {step}: {m}',flush=True); say('!!!!',m)
def disk(root):
    r={}
    for d,ds,fs in os.walk(root):
        for f in fs: p=os.path.join(d,f); r[os.path.relpath(p,root).replace(os.sep,'/')]=open(p,'rb').read()
    return r
def ddir(d): return DR[d].root+'BRODALF'
DC={}
def dshas(d):
    if d not in plugged: return DC.get(d,{})
    r={}
    for dd,ds,fs in os.walk(ddir(d)):
        for f in fs:
            p=os.path.join(dd,f)
            if any(x in f for x in('catalog-r','newest-copies','checksums-r','BRODALF.media','READ ME','brodalf-cli','.zip','read-again')): continue
            r.setdefault(sha(open(p,'rb').read()),[]).append(os.path.relpath(p,ddir(d)))
    DC[d]=r; return r
held={d:{} for d in drives}
TK=[time.time()-90000]
def tick(): TK[0]+=4
def content():
    n=R.choice([0,1,5,20,300,3000]); return R.randbytes(n) if n>5 else bytes(R.choice(b'ab') for _ in range(n))
def allfiles(): return [(r,p) for r in roots for p in disk(roots[r])]
names=['a.txt','b.txt','B.doc','c.doc','photo.jpg','x','y','notes.md','é.txt','big.bin']; dirs=['','sub','sub/deep','work','work/2024','x','old stuff']
def newp(): return os.path.join(R.choice(dirs),R.choice(names))
def write(r,p,b,mt=None):
    f=os.path.join(roots[r],*p.split('/')); d=os.path.dirname(f)
    q=d
    while len(q)>len(roots[r]):
        if os.path.isfile(q): return None
        q=os.path.dirname(q)
    if os.path.isdir(f): return None
    os.makedirs(d,exist_ok=True); open(f,'wb').write(b); tick(); mt=mt or TK[0]; os.utime(f,(mt,mt)); return f
past=[] # contents seen earlier
def edit():
    fs=allfiles(); k=R.choice(['new','new','edit','edit','edit','samesize','samesizedate','del','ren','ren','rendir','copy','swap','back','deldir','f2d','movedir','touch','over'])
    if not fs: k='new'
    if k=='new': r=R.choice(list(roots)); p=newp(); b=content(); 
    else: r,p=R.choice(fs); b=open(roots[r]+'/'+p,'rb').read(); past.append(b)
    f=roots[r]+'/'+p; st=os.stat(f) if os.path.exists(f) else None
    say(k,r,p)
    if k=='new': write(r,p,b)
    elif k=='edit': write(r,p,content())
    elif k in('samesize','samesizedate'):
        if r=='pics' and PICS.fs!='ntfs': k='samesize'
        if b: write(r,p,bytes([b[0]^1])+b[1:],st.st_mtime if k=='samesizedate' else None)
    elif k=='del': os.remove(f)
    elif k in('ren','over'):
        r2=R.choice([r,r,r2 if (r2:=R.choice(list(roots))) else r]); q=newp() if k=='ren' else R.choice(fs)[1]
        if (r2,q)!=(r,p) and write(r2,q,b,st.st_mtime): os.remove(f); say(' ->',r2,q)
    elif k in('rendir','movedir','deldir'):
        ds=[os.path.relpath(x[0],roots[r]) for x in os.walk(roots[r]) if x[0]!=roots[r]]
        if ds:
            d=R.choice(ds); say(' dir',d)
            if k=='deldir': shutil.rmtree(roots[r]+'/'+d)
            else:
                r2=r if k=='rendir' else R.choice(list(roots)); t=roots[r2]+'/'+R.choice(['sub','work','new dir','x','old stuff/in'])
                if not os.path.exists(t) and not t.startswith(roots[r]+'/'+d+'/'):
                    os.makedirs(os.path.dirname(t),exist_ok=True); shutil.move(roots[r]+'/'+d,t); say(' ->',t)
    elif k=='copy': q=newp(); say(' ->',q); write(r,q,b,st.st_mtime)
    elif k=='swap':
        r2,q=R.choice(fs); g=roots[r2]+'/'+q; say(' <->',r2,q)
        if g!=f: shutil.move(f,W+'/t'); shutil.move(g,f); shutil.move(W+'/t',g)
    elif k=='back' and past: write(r,p,R.choice(past))
    elif k=='f2d': os.remove(f); os.makedirs(f); open(f+'/a.txt','wb').write(b)
    elif k=='touch': (tick(),os.utime(f,(TK[0],)*2))
snaps=[]; skipped=set()  # (clock, {root:{path:bytes}})
def walk(n,pre=''):
    for c in n.get('children',[]):
        if c['folder']: yield from walk(c,pre+c['name']+'/')
        else: yield pre+c['name'],c
SAFE=('backed up','available','offline','same')
states={}
def isskip(p): return any(p==s or p.startswith(s+'/') or p.split('/')[-1]==s for s in skipped)
def after_scan(o):
    if 'was left as it was' in o or 'left as it was (nothing' in o:
        states['*held root']=states.get('*held root',0)+1
        cli('scan',DB,*[x for r in roots for x in('--gone',r)])
    snaps.append((time.time(),{r:{p:{b} for p,b in disk(roots[r]).items() if not isskip(p)} for r in roots})); check_tree()
def reread():
    now={r:disk(roots[r]) for r in roots}
    for r in roots:
        for p,s in snaps[-1][1][r].items():
            if p in now[r]: s.add(now[r][p])
def check_tree():
    """judge the tree against the last scan's contents"""
    now=snaps[-1][1]; on={d:dshas(d) for d in drives}
    t=cj('tree',DB)
    seen=set()
    for n in t:
        r=n['root']
        for p,c in walk(n):
            st=c['state']; states[st]=states.get(st,0)+1
            if p in now[r]:
                seen.add((r,p)); w=[d for d in drives if any(sha(b) in on[d] for b in now[r][p])]
                safe=st in GOOD
                if safe and not w: bad(f'SAFE LIE {r}/{p} {st}')
                if not safe and w: say('   (held yet state',st,r,p,w,')'); states['*held:'+st]=states.get('*held:'+st,0)+1
    for r in roots:
        for p in now[r]:
            if (r,p) not in seen: bad(f'not in tree: {r}/{p}')
GOOD=('available','offline','backed up','not plugged in')
def on_drive_check():
    for d in drives:
        n=dshas(d)
        for h in held[d]:
            if h not in n: bad(f'LOST FROM DRIVE {d}: {held[d][h]}')
        held[d]=n
def restore(kind='now'):
    global plugged
    away=set(drives)-plugged
    for d in away: DR[d].plug()
    plugged|=away
    dest=W+'/dest'; shutil.rmtree(dest,ignore_errors=True); os.mkdir(dest)
    on={h for d in drives for h in dshas(d)}
    if kind=='now': t,want=snaps[-1]; rc,o=cli('restore',DB,dest,'--yes',ok=(0,2,4))
    else:
        g=[i for i in range(len(snaps)) if (snaps[i+1][0] if i+1<len(snaps) else time.time())//60>snaps[i][0]//60+1 or i+1==len(snaps) and time.time()//60>snaps[i][0]//60]
        if not g: return
        i=R.choice(g); t,want=snaps[i]; w=time.strftime('%Y-%m-%d %H:%M',time.localtime(t+60)); rc,o=cli('restore',DB,dest,'--before',w,'--yes',ok=(0,2,4))
    got={r:(disk(dest+'/'+r) if os.path.isdir(dest+'/'+r) else {}) for r in roots}
    # one root only: straight in
    if len(roots)==1 or not any(got.values()): got[list(roots)[0]]=disk(dest) if not any(got.values()) else got[list(roots)[0]]
    miss=[];old=[]
    for r in roots:
        for p,b in want[r].items():
            g=got[r].get(p)
            if g is None: miss.append(f'{r}/{p}'+('' if any(sha(x) in on for x in b) else ' (on no drive)'))
            elif g not in b: old.append(f'{r}/{p}'+('' if any(sha(x) in on for x in b) else ' (on no drive)'))
    if (miss or old):
        q=[x for x in miss+old if 'on no drive' not in x]
        say(f'restore {kind} t={t}: missing {miss} old {old}')
        if rc==0: bad(f'restore {kind} exit 0 but missing {miss} old {old}')
        if q: bad(f'restore {kind} rc={rc} not given though held: missing {[x for x in miss if x in q]} old {[x for x in old if x in q]}')
    extra=[f'{r}/{p}' for r in roots for p in got[r] if p not in want[r] and not isskip(p)]
    if extra: say('extra',extra); states['extra '+kind]=states.get('extra '+kind,0)+1; 
    if extra and kind=='now': bad(f'restore now gives extra {extra}')
    for r in roots:
        for p in got[r]:
            if p in want[r]: pass
def main_story(steps):
  global step,plugged
  for r in roots:
      os.makedirs(roots[r])
  for _ in range(12): r=R.choice(list(roots)); write(r,newp(),content())
  for r in roots: write(r,'keep.txt',b'keep'+r.encode())
  cli('new',DB,*roots.values()); cli('option',DB,'reserve_mb','0',ok=(0,1,2)); rc,o=cli('scan',DB); after_scan(o)
  for d in drives: cli('drive',DB,DR[d].root,d,'--yes')
  for step in range(1,steps+1):
      if time.time()>tend: break
      say(f'--- step {step} clock {clock}')
      before=None
      for _ in range(R.choice([1,2,4,8])): edit()
      x=R.random()
      if x<.35:
          d=R.choice(drives); 
          if d in plugged: DR[d].unplug(); plugged.discard(d)
          else: DR[d].plug(); plugged.add(d)
          say('plug change',d,d in plugged)
      x=R.random(); pre={r:disk(roots[r]) for r in roots}
      if x<.25:
          rc,o=cli('scan',DB); after_scan(o)
          if R.random()<.6: 
              for _ in range(2): edit()
              if plugged: reread(); cli('backup',DB,'--plugged','--accept-changes'); check_tree()
          pre=None
      elif plugged:
          ds=R.sample(sorted(plugged),R.randint(1,len(plugged))); rc,o=cli('backup',DB,*ds,'--scan','--accept-changes'); after_scan(o)
          if rc==0:
              on={d:dshas(d) for d in ds}
              for d in ds:
                  for r in roots:
                      for p,b in snaps[-1][1][r].items():
                          if not any(sha(x) in on[d] for x in b): bad(f'backup exit 0 but {r}/{p} not on {d}')
      if pre is not None and pre!={r:disk(roots[r]) for r in roots}: bad('PC FILES CHANGED')
      on_drive_check()
      if R.random()<.1: cli('check',DB,*([R.choice(sorted(plugged))] if plugged else ['Red']),ok=(0,2,4))
      if R.random()<.15:
          if skipped and R.random()<.6: skipped.clear(); cli('skip',DB,'--reset')
          else:
              s=R.choice(['photo.jpg','work','sub/deep','x']); skipped.add(s); cli('skip',DB,'--add',s if '/' not in s else '/'+s)
          rc,o=cli('scan',DB); after_scan(o)
      if R.random()<.25: restore('now')
      if R.random()<.25: restore('before')
  for d in drives:
      if d not in plugged: DR[d].plug(); plugged.add(d)
  cli('backup',DB,'--plugged','--scan','--accept-changes'); after_scan(''); restore('now')
  for _ in range(4): restore('before')
  print(f'[{W}] done, {nbad} bad',dict(sorted(states.items())))
t0=time.time()
for seed in SEEDS:
    if time.time()-t0>TOTAL: break
    try: run_story(seed,60,BUDGET)
    except Exception: traceback.print_exc()
    for d in list(DR.values())+[PICS]:
        try: d.delete()
        except Exception as e: print(e)
