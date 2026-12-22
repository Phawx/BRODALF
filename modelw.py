#!/usr/bin/env python3
"""Random model test: edits/scans/backups/unplugs; then restores to past dates and now, every byte compared."""
import os,sys,random,subprocess,hashlib,json,time,shutil,datetime,traceback
from lab import CLI, Drive
seed=int(sys.argv[1]); steps=int(sys.argv[2]); ROOT=sys.argv[3]
R=random.Random(seed); EV=os.path.dirname(os.path.abspath(__file__))
os.makedirs(ROOT)
NB=int(sys.argv[4]) if len(sys.argv)>4 else 40
SRC=ROOT+'/src'; DB=ROOT+'/c.brodalf'; off=0
base=time.time()
def now(): return time.time()+off
log=open(ROOT+'/log','w',encoding='utf8')
def cli(*a):
    e=dict(os.environ)
    r=subprocess.run([CLI,*a],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=e,timeout=100)
    o=r.stdout.decode('utf8','replace'); log.write(f"[{datetime.datetime.fromtimestamp(now())}] $ {' '.join(a)}\n{o}[exit {r.returncode}]\n"); log.flush()
    if r.returncode<0 or r.returncode==1: print('SEED',seed,'BAD EXIT',r.returncode,a,o[-600:])
    return r.returncode,o
roots=['Docs','Pics']
for r in roots: os.makedirs(f'{SRC}/{r}')
drives=['A','B','C']; plugged={}
DR={}
def plug(d): DR[d].plug(); plugged[d]=1
def unplug(d): DR[d].unplug(); plugged[d]=0
for d,fs in zip(drives,['ntfs','exfat','fat32']): DR[d]=Drive('M'+d,fs=fs,mb=1300); plugged[d]=1
def snap():
    s={}
    for r in roots:
        for dp,dn,fn in os.walk(f'{SRC}/{r}'):
            for f in fn:
                p=dp+'/'+f; s[os.path.relpath(p,SRC).replace('\\','/')]=(hashlib.sha256(open(p,'rb').read()).hexdigest(),os.stat(p).st_mtime_ns)
    return s
def files(): return sorted(snap())
seen=[]  # contents ever used
def content():
    k=R.random()
    if seen and k<.25: return R.choice(seen)
    if k<.32: return b''
    c=R.randbytes(R.choice([3,3,10,4096,4097,20000])); seen.append(c); return c
def w(p,c,keep=False):
    f=f'{SRC}/{p}'; os.makedirs(os.path.dirname(f),exist_ok=True); st=os.stat(f) if keep else None
    open(f,'wb').write(c)
    if keep: os.utime(f,ns=(st.st_atime_ns,st.st_mtime_ns))
    else: t=int(now()*1e9)-R.randrange(1,30000)*10**9; os.utime(f,ns=(t,t))
hist={}
names=['a.txt','b.txt','c d.txt','é.doc','E.jpg','x.v2.txt','x.txt','-r.txt','new\\n.txt'.replace('\\n','_'),'q (restored).txt','%s.txt',"it's.txt",'日本.txt','.hidden']
dirs=['','t/u/v','t/w','zz','s1','s1/s2','s3','.versions','k k']
def newname():
    d=R.choice(dirs); return R.choice(roots)+'/'+(d+'/' if d else '')+R.choice(names)
def freepath():
    for _ in range(50):
        p=newname(); f=f'{SRC}/{p}'; q=f; ok=not os.path.lexists(f)
        while ok and len(q)>len(SRC)+1:
            q=os.path.dirname(q)
            if os.path.isfile(q): ok=False
        if ok: return p
def op():
    fs=files(); k=R.choice('new new edit edit edit back back del del recreate ren ren swap rendir touch keepm copy deldir typeswap'.split())
    try:
        if k=='new' or not fs:
            p=freepath(); 
            if p: w(p,content()); hist.setdefault(p,[]).append(1)
            return ('new',p)
        p=R.choice(fs); f=f'{SRC}/{p}'
        if k=='edit': w(p,content())
        elif k=='back':
            old=[s[1][p][0] for s in states if p in s[1]]
            if old:
                h=R.choice(old); c=[x for x in seen+[b''] if hashlib.sha256(x).hexdigest()==h]
                if c: w(p,c[0])
        elif k=='del': os.remove(f)
        elif k=='recreate':
            gone=sorted({q for s in states for q in s[1]}-set(fs))
            if gone:
                p=R.choice(gone)
                if not any(os.path.isfile(SRC+'/'+'/'.join(p.split('/')[:i])) for i in range(1,len(p.split('/')))) and not os.path.lexists(SRC+'/'+p): w(p,content())
        elif k=='ren':
            q=freepath()
            if q: os.makedirs(os.path.dirname(f'{SRC}/{q}'),exist_ok=True); os.rename(f,f'{SRC}/{q}'); return (k,p,q)
        elif k=='swap':
            q=R.choice(fs); g=f'{SRC}/{q}'
            if p!=q: os.rename(f,f+'.zz'); os.rename(g,f); os.rename(f+'.zz',g); return (k,p,q)
        elif k=='rendir':
            d=os.path.dirname(p)
            if '/' in d:
                q=d+R.choice(['x','y'])
                if not os.path.lexists(f'{SRC}/{q}'): os.rename(f'{SRC}/{d}',f'{SRC}/{q}'); return(k,d,q)
        elif k=='touch': t=int(now()*1e9); os.utime(f,ns=(t,t))
        elif k=='keepm':
            n=os.path.getsize(f)
            if n: c=R.randbytes(n); seen.append(c); w(p,c,True)
        elif k=='copy':
            q=freepath()
            if q: os.makedirs(os.path.dirname(f'{SRC}/{q}'),exist_ok=True); shutil.copy2(f,f'{SRC}/{q}'); return (k,p,q)
        elif k=='deldir':
            d=os.path.dirname(p)
            if '/' in d and R.random()<.3: shutil.rmtree(f'{SRC}/{d}'); return (k,d)
        elif k=='typeswap' and R.random()<.4: os.remove(f); w(p+'/in.txt',content())
        return (k,p)
    except OSError as e: return (k,'ERR',str(e))
states=[] # (time after scan, state)
cur=ondrive={} ; bad=0
D={d:set() for d in drives}
def tick(h): 
    time.sleep(1.2)
for _ in range(NB):
    p=freepath()
    if p: w(p,content())
cli('new',DB,*[f'{SRC}/{r}' for r in roots])
for d in drives: cli('drive',DB,DR[d].root,'D'+d,'--new')
def dump(t): return datetime.datetime.fromtimestamp(t).strftime('%Y-%m-%d %H:%M:%S')
def compare(tag,dest,want,rc,o,allcopied):
    global bad
    got={}
    for dp,dn,fn in os.walk(dest):
        for f in fn:
            p=dp+'/'+f; got[os.path.relpath(p,dest).replace('\\','/')]=(hashlib.sha256(open(p,'rb').read()).hexdigest(),os.stat(p).st_mtime_ns)
    miss=[p for p in want if p not in got]; extra=[p for p in got if p not in want]
    diff=[p for p in want if p in got and got[p][0]!=want[p][0]]; tm=[p for p in want if p in got and got[p][0]==want[p][0] and abs(got[p][1]-want[p][1])>10**9*2]
    try: j=json.loads(o[o.index('{'):o.rindex('}')+1])
    except Exception: j={}
    ns=[x.get('root',x.get('source',''))+'/'+x.get('path','')+'|'+x.get('path_given','') if isinstance(x,dict) else x for x in j.get('not_sure',[])]
    unn=[p for p in miss+extra+diff if not any(p in n for n in ns)]
    older=j.get('files_older_version',0)
    if miss or extra or diff or rc not in(0,):
        s=f"SEED {seed} {tag}: rc={rc} want={len(want)} miss={miss} extra={extra} diff={diff} not_sure={ns} older={older} unnamed={unn}"
        log.write('CMP '+s+'\n')
        if (rc==0 and (miss or extra or diff)) or (allcopied and unn) : bad+=1; print('**',s)
    if tm and tag.startswith('now'): print(f'-- SEED {seed} {tag} mtime', tm[:4])
copied=[] # per state: contents-path pairs on a drive
have=set()
backs=0
for st in range(steps):
    tick(R.uniform(1,60))
    for _ in range(R.randrange(0,8)): log.write(str(op())+'\n')
    for d in drives:
        if R.random()<.3: (unplug if plugged[d] else plug)(d)
    if R.random()<.12: continue
    s=snap(); rc,o=cli('scan',DB)
    states.append((now(),s,None)); tick(.2)
    ds=[d for d in drives if plugged[d] and R.random()<.7]
    if ds:
        rc,o=cli('backup',DB,*[DR[d].root for d in ds],'--accept-changes'); backs+=1
        if rc: print('SEED',seed,'backup rc',rc,o[-500:])
        for p,(h,_) in s.items(): have.add(h)
    if R.random()<.15:
        d=R.choice(drives)
        if plugged[d]:
            rc,o=cli('check',DB,DR[d].root)
            if rc: print('SEED',seed,'check',rc,o[-500:])
for d in drives:
    if not plugged[d]: plug(d)
tick(5)
def restore(tag,want,*a):
    dest=ROOT+'/out/'+tag; rc,o=cli('restore',DB,dest,*a,'--json')
    compare(tag,dest,want,rc,o,all(h in have for h,_ in want.values())); shutil.rmtree(dest,ignore_errors=True)
pick=sorted(R.sample(range(len(states)),min(10,len(states))))
for i in pick:
    restore(f'before{i}',states[i][1],'--before',dump(states[i][0]+1))
s=snap(); cli('scan',DB); states.append((now(),s,None)); tick(.1); cli('backup',DB,DR['A'].root,'--accept-changes')
for h,_ in s.values(): have.add(h)
restore('now',s)
unplug('B'); unplug('C'); restore('nowA',s)
p=R.choice(sorted(s)); cli('restore',DB,ROOT+'/out/one','--path',p)
f=[os.path.join(a,x) for a,_,y in os.walk(ROOT+'/out/one') for x in y]
if len(f)!=1 or hashlib.sha256(open(f[0],'rb').read()).hexdigest()!=s[p][0]: print('**SEED',seed,'one',p,f)
unplug('A')
print('SEED',seed,'done states',len(states),'backs',backs,'bad',bad)
DR[d].plug() if 0 else None
for d in drives: DR[d].delete()
