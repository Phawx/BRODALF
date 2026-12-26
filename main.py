import os, sys, random, subprocess, hashlib, shutil, json, re, csv, io, time, threading, traceback
from lab import *
import lab

seed=0; R=None; W=''; LOG=None; fails=[]; PW=['first pass 1']; db=''
def say(*a): print(*a,file=LOG); LOG.flush()
def fail(kind,msg): fails.append((kind,msg)); say('!!!!',kind,msg)
def rmtree(p):
    for _ in range(40):
        try: shutil.rmtree(p); return
        except FileNotFoundError: return
        except OSError: time.sleep(.25)
    shutil.rmtree(p)
contents={}  # length -> bytes hash
clen=[1000]
def sealed(n): return 40+n+16*max(1,(n+65535)//65536)
byseal={}
def newbytes(big=False):
    clen[0]+=R.randint(1,400)
    n=clen[0]+(R.randint(6,24)*65536*2 if big else 0)
    while n in contents or sealed(n) in byseal: n+=1
    b=R.randbytes(n) if n<100000 or R.random()<.7 else (b'text %d '%n*(n//6))[:n]
    contents[n]=hashlib.sha256(b).hexdigest(); byseal[sealed(n)]=n
    return b
class D:
    def __init__(s,name,fs,mb,kind):
        s.name,s.fs,s.kind=name,fs,kind; s.v=lab.Drive({'Grün':'Gruen'}.get(name,name),fs=fs,mb=mb); s.mnt=s.v.root; s.on=True; s.held={}; s.dead=False; s.setup=False
    def plug(s):
        if not s.on: s.v.plug(); s.on=True
    def unplug(s):
        if s.on: s.v.unplug(); s.on=False
    def look(s,why):
        """what is whole here now; nothing whole that was here may be gone"""
        now={}
        for dp,dn,fn in os.walk(s.mnt+'/BRODALF'):
            for f in fn:
                p=dp+'/'+f; p=p.replace(chr(92),'/'); rel=p.split('/BRODALF/',1)[1]
                if f.endswith('.brodalf-tmp') or rel.count('/')<2 : continue
                n=os.path.getsize(p)
                if f.endswith('.bdenc'):
                    if n in byseal: now.setdefault(byseal[n],[]).append(rel)
                    elif n: say('   (sealed of no known length)',s.name,rel,n)
                elif n in contents:
                    h=hashlib.sha256(open(p,'rb').read()).hexdigest()
                    if h==contents[n]: now.setdefault(n,[]).append(rel)
                    else: say('   (not whole)',s.name,rel)
                elif 0: say('   (of no known length)',s.name,rel,n)
        for n in s.held:
            if n not in now: fail('DRIVE-LOST',f'{why}: {s.name} held {n} at {s.held[n]} and does not any more')
        s.held=now
drives=[]; roots={}  # name->folder
def tree():
    t={}
    for r,f in roots.items():
        for dp,dn,fn in os.walk(f):
            for x in fn:
                p=dp+'/'+x; b=open(p,'rb').read(); t[(r,os.path.relpath(p,f).replace(chr(92),'/'))]=len(b) if contents.get(len(b))==hashlib.sha256(b).hexdigest() else -len(b)-1
    return t
def rename_ok(): pass
def run(*a,cut=None,how=None,drv=None,pw=None,timeout=120):
    env=dict(os.environ); env.pop('BRODALF_PASSPHRASE',None); env.pop('BRODALF_NEW_PASSPHRASE',None)
    p=PW[-1] if pw is None else pw
    if p: env['BRODALF_PASSPHRASE']=p; env['BRODALF_NEW_PASSPHRASE']=p
    before=tree(); a=[str(x).replace('/','\\') if x.startswith(W) else x for x in a]
    P=subprocess.Popen([CLI,*a],env=env,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,cwd=W)
    th=None
    if cut:
        def go():
            if how=='pull':
                try: drv.v.unplug(); drv.on=False
                except Exception as e: say('unplug',e)
            else: P.kill()
        th=threading.Timer(cut/1000,go); th.start()
    try: o,_=P.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        P.kill(); o,_=P.communicate(); fail('HANG',' '.join(a)+o.decode('utf8','replace')[-300:])
    if th: th.cancel(); th.join()
    o=o.decode('utf8','replace')
    say(f'\n$ {" ".join(a)}'+(f'   [cut {how} at {cut} ms]' if cut else '')+('' if p else '  [no passphrase]'))
    if a[0] not in('versions','export'): say(o.rstrip().replace(W.replace('/','\\'),'~'))
    rc=P.returncode; say(f'[exit {rc}]')
    if rc not in range(0,7) and not(cut and how=='kill'): fail('CRASH',f'{a} {rc}')
    if cut and how=='pull' and not drv.on:
        say(f'   ({drv.name} was pulled out)'); drv.plug()
        if R.random()<.4: say(subprocess.run(['chkdsk',drv.mnt[:2],'/f','/x'],capture_output=True,stdin=subprocess.DEVNULL,text=True).stdout[-600:])
    if cut and how=='kill': rc=-9 if rc==1 and not o.strip().startswith('brodalf:') else rc
    after=tree(); have=set(after.values())
    for d in drives:
        if d.on: d.look(' '.join(a))
    for k,n in before.items():
        if n<0: continue
        if after.get(k)!=n and n not in have:
            on=[d.name for d in drives if d.on and n in d.held]
            say(f'   (PC: {k} {n} -> {after.get(k)}; on {on})')
            if not on: fail('PC-LOST',f'{a}: {k} {n} gone from the PC, on no plugged-in drive')
    for k,n in after.items():
        if n<0 and '.brodalf-tmp' not in k[1]: fail('PC-TORN',f'{a}: {k} has {-n-1} bytes that are no version')
    return rc,o
def user_edit(k=None):
    t=tree(); k=k or R.randint(1,6)
    for _ in range(k):
        r=R.choice(list(roots)); f=roots[r]
        if not os.path.isdir(f): continue
        fs=[p for (q,p) in t if q==r and os.path.exists(f+'/'+p) and '.brodalf' not in p]
        x=R.random()
        def put(p,b,ap=False):
            os.makedirs(os.path.dirname(f+'/'+p) or f,exist_ok=True); open(f+'/'+p,'wb').write(b)
            tm=time.time()-R.randint(0,10**6); os.utime(f+'/'+p,(tm,tm)); say(f'  user: {r}/{p} = {len(b)}')
        if x<.35 or not fs:
            p=R.choice(['','sub/','sub/deep/','Ünï/','a b/'])+R.choice(['note','photo','tax','Brief'])+str(R.randint(1,40))+R.choice(['.txt','.jpg','','.v2.txt'])
            try: put(p,newbytes(R.random()<.12))
            except OSError: pass
        elif x<.7: put(R.choice(fs),newbytes(R.random()<.1))
        elif x<.8: p=R.choice(fs); os.remove(f+'/'+p); say(f'  user: deleted {r}/{p}')
        elif x<.93:
            p=R.choice(fs); q=R.choice(['','sub/','moved/'])+'re'+str(R.randint(1,99))+os.path.basename(p)
            if not os.path.exists(f+'/'+q): os.makedirs(os.path.dirname(f+'/'+q) or f,exist_ok=True); os.rename(f+'/'+p,f+'/'+q); say(f'  user: {r}/{p} -> {q}')
        else:
            p=R.choice(fs); b=open(f+'/'+p,'rb').read(); put('copy%d-'%R.randint(1,99)+os.path.basename(p),b)
def versions_known():
    """content -> list of (root,path,version,drive,copy,...) by the app"""
    rc,o=run('export',db,W+'/x.csv','--replace')
    known={}
    if rc: fail('EXPORT',o); return known
    f2r={v.replace('/',chr(92)):k for k,v in roots.items()}
    for row in csv.reader(io.StringIO(open(W+'/x.csv',encoding='utf-8-sig').read())):
        if row[0]=='Folder': continue
        r=f2r.get(row[0]); 
        if r is None: r=os.path.basename(row[0])
        rc,o=run('versions',db,r,row[1],'--json'); i=o.find('[{')
        if i<0: say('versions:',rc,o); continue
        for v in json.loads(o[i:].splitlines()[0]): v.setdefault('copy','none'); v.setdefault('drive',''); known.setdefault(v['bytes'],[]).append((r,row[1].replace(chr(92),'/'),v))
    return known
NOTES=re.compile(r'match no version|no version|not list|does not list|whole file|files backed up after|not know',re.I)
def claims_check():
    """after a scan: does need/status call safe what is not?"""
    run('scan',db); rc,o=run('need',db)
    if rc==0 and roots and all(os.path.isdir(f) for f in roots.values()):
        # every file on the PC as scanned has 2 copies on two drives that are not dead
        for k,n in tree().items():
            if n>0 and '.brodalf' not in k[1]:
                on=[d.name for d in drives if n in d.held]
                if len(on)<target: fail('SAFE-FALSE',f'need says all is well; {k} {n} is on {on}')
    if rc not in(0,2): fail('NEED',f'exit {rc}')
    rc,o=run('status',db,'--json'); i=o.find('[{')
    if i>=0:
        for s in json.loads(o[i:].splitlines()[0]):
            d=next((d for d in drives if d.name==s['drive']),None)
            if d and not d.dead: 
                have=sum(1 for n in tree().values() if n in d.held)
                if s['files_held']>have and all(os.path.isdir(f) for f in roots.values()): say(f'   ?? status: {d.name} files_held {s["files_held"]}, by our record {have} of those on the PC')
def cutargs(p=.5,hows=('kill','kill','pull')):
    if R.random()>p: return {}
    h=R.choice(hows); on=[d for d in drives if d.on ]
    if h=='pull' and not on: h='kill'
    return dict(cut=int(2**R.uniform(4,10)),how=h,drv=R.choice(on) if h=='pull' else None)
def backup(p=.5):
    on=[d for d in drives if d.on and d.setup and not d.dead]
    if not on: return
    ds=R.sample(on,R.randint(1,len(on))); a=['backup',db]+(['--plugged'] if len(ds)==len(on) and R.random()<.5 else [d.name for d in ds])+(['--scan'] if R.random()<.6 else [])+(['--parallel'] if R.random()<.4 else [])
    if R.random()<.7: a.append('--accept-changes')
    c=cutargs(p)
    if c: c['cut']=int(R.uniform(60,420))
    return run(*a,pw='' if R.random()<.06 else None,**c)
target=2
def life(first):
    global roots
    n=R.randint(3,9)
    for w in range(n):
        for d in drives:
            if not d.dead:
                if R.random()<.55: d.plug()
                else: d.unplug()
        x=R.random()
        if x<.95: user_edit()
        if R.random()<.5: run('scan',db,**cutargs(.12,('kill',)))
        user_edit(1) if R.random()<.15 else 0
        if R.random()<.85: backup()
        if R.random()<.25: backup(.2)
        if R.random()<.12:
            on=[d for d in drives if d.on and d.setup and not d.dead]
            if on: run(R.choice(['check','verify']),db,R.choice(on).name,**cutargs(.4))
        if R.random()<.07: run('leftovers',db,R.choice([d for d in drives if not d.dead]).name,'--remove','--yes')
        if R.random()<.3: claims_check()
def lose_pc():
    say('\n######## the PC is gone'); last=tree()
    if R.random()<.8: rmtree(W+'/pc'); os.mkdir(W+'/pc')
    else:
        say('   (only the database; the files are there)')
        for f in os.listdir(W+'/pc'):
            if f.startswith('my.brodalf'): os.remove(W+'/pc/'+f)
        if R.random()<.6: user_edit(R.randint(1,5))
    for d in drives: d.unplug()
    return last
def main():
    global roots
    names=['Red','Blue','Grün','Old'][:R.choice([2,2,3,3,4])]
    for nm in names:
        kind=R.choice(['plain','plain','plain','enc','hid'])
        drives.append(D(nm,*R.choice([('exfat',80),('exfat',120),('ntfs',120),('fat32',300)]),kind))
    roots={'Docs':W+'/pc/Docs','Pics':W+'/pc/Pics'} if R.random()<.7 else {'Docs':W+'/pc/Docs'}
    for f in roots.values(): os.makedirs(f)
    user_edit(R.randint(8,30))
    run('new',db,*roots.values()); run('option',db,'reserve_mb',str(R.choice([1,2,20,28])))
    def setup(d):
        d.plug(); rc,o=run('drive',db,d.mnt,d.name,'--new',*({'plain':[],'enc':['--encrypt'],'hid':['--encrypt','--hide-names']}[d.kind])); d.setup=rc==0
        if rc: fail('SETUP',o)
    for d in drives: 
        if d is drives[0] or R.random()<.8: setup(d)
    if R.random()<.15: run('encrypt-folder',db,'Docs','sub')
    run('scan',db)
    for L in range(R.choice([1,2,2,3])):
        for d in drives:
            if not d.setup and not d.dead: setup(d)
        life(L==0)
        for _ in range(R.choice([0,1,1,2])):
            for d in drives:
                if not d.dead and R.random()<.6: d.plug()
            user_edit(R.randint(4,20)); 
            if R.random()<.3: run('scan',db); user_edit(R.randint(1,4))
            backup(.9)
        if R.random()<.25 and len([d for d in drives if not d.dead])>1:
            d=R.choice([d for d in drives if not d.dead]); d.unplug(); d.dead=True; say(f'######## {d.name} is dead')
        lose_pc(); new_pc()
        if any(k in('GAVE-UP',) for k,_ in fails): break
    claims_check()
def intact(d): 
    b=d.mnt+'/BRODALF'
    return os.path.isdir(b) and any(f.startswith('catalog-r') and f.endswith('.brodalf') for u in os.listdir(b) if os.path.isdir(b+'/'+u) for f in os.listdir(b+'/'+u))
def new_pc():
    global roots
    alive=[d for d in drives if not d.dead and d.setup]; R.shuffle(alive)
    first=alive[:R.randint(1,len(alive))]
    for d in first: d.plug()
    c=cutargs(.15,('kill',))
    ok=False
    while alive:
        rc,o=run('recover',*[d.mnt for d in first],db,**c); c={}
        if rc==0 or os.path.exists(db): ok=True; break
        if o=='' or rc in(-9,3): continue
        if any(intact(d) for d in first): fail('RECOVER',f'exit {rc} though {[d.name for d in first if intact(d)]} has a copy'); 
        rest=[d for d in alive if d not in first]
        if not rest: break
        first.append(rest[0]); rest[0].plug()
    if not ok:
        fail('GAVE-UP','no recovery') if any(intact(d) for d in alive) else say('no drive has a copy of the database')
        if not any(intact(d) for d in alive): fail('GAVE-UP','(no copy anywhere)')
        return
    oldroots=dict(roots); moved=R.random()<.3
    rc,o=run('roots',db)
    if moved:
        for r in list(roots): 
            roots[r]=W+'/pc/new/'+r
    rest=[d for d in alive if d not in first]; done=set()
    final=[]
    def restore(r=None,**c):
        r=r or R.choice(list(roots)); os.makedirs(roots[r],exist_ok=True)
        if moved and r not in done:
            if R.random()<.5: run('restore',db,roots[r],'--root',r,**c); run('root-move',db,r,roots[r])
            else: run('root-move',db,r,roots[r]); run('restore',db,roots[r],'--root',r,**c)
            done.add(r); return
        return run('restore',db,roots[r],'--root',r,pw='' if R.random()<.05 and not final else None,**c)
    def takein(d):
        c=cutargs(.15,('kill',)); rc,o=run('take-in',db,d.name if R.random()<.5 else d.mnt,**c)
        if c or rc==1: rc,o=run('take-in',db,d.mnt)
        if rc not in (0,2): fail('TAKE-IN',f'{d.name} exit {rc}: {o[-300:]}')
        d.taken=True
    for d in alive: d.taken=False
    for _ in range(R.randint(1,9)):
        x=R.random()
        if x<.25: restore(**cutargs(.3))
        elif x<.4 and rest:
            d=rest.pop(); d.plug()
            if R.random()<.8: takein(d)
        elif x<.55: run('scan',db,**cutargs(.1,('kill',)))
        elif x<.65 and all(os.path.isdir(f) for f in roots.values()): user_edit(R.randint(1,3))
        elif x<.8: run('catch-up',db,**cutargs(.3))
        elif x<.92: backup(.4)
        else: run('need',db)
    # now everything at hand, and what the app asks for
    if len(alive)>1 and R.random()<.4:
        x=R.choice(alive); alive.remove(x); x.unplug(); say('   (without',x.name,')')
    for d in alive: d.plug()
    for d in alive: takein(d)
    final.append(1); said=''.join((restore(r) or (0,''))[1] for r in roots)
    for c in ('scan','catch-up','scan'): said+=run(c,db)[1]
    said=said.replace(chr(92),'/')
    for d in alive: d.look('end')
    rcN,need=run('need',db); rcS,st=run('status',db); text=need+st
    known=versions_known(); 
    held={}
    for d in alive:
        for n,p in d.held.items(): held.setdefault(n,[]).append((d,p))
    missing=[]
    for n,l in held.items():
        ks=known.get(n,[])
        good=[k for k in ks if k[2]['copy'] in('ok',) and k[2]['drive']]
        if not good: missing.append((n,[(d.name,p) for d,p in l],[(k[0],k[1],k[2]['drive'],k[2]['copy']) for k in ks]))
    if missing:
        named=NOTES.findall(text)
        for m in missing: fail('UNKNOWN-WHOLE' if not named else 'named-whole',f'whole on a drive, no copy known: {m}')
        say('   named by:',[l for l in text.splitlines() if NOTES.search(l)])
    # the app counts what is not there
    for n,ks in known.items():
        for r,p,v in ks:
            d=next((d for d in alive if d.name==v['drive']),None)
            if d and v['copy']=='ok' and n and n not in d.held: fail('COUNTS-FALSE',f'{r}/{p} v{v["version"]} {n} counted ok on {d.name}, not there')
    # a sample of versions given back
    os.makedirs(W+'/out',exist_ok=True)
    allv=[(n,k) for n,ks in known.items() for k in ks if n in held]; R.shuffle(allv)
    for n,(r,p,v) in allv[:6]:
        rmtree(W+'/out'); os.mkdir(W+'/out'); rc,o=run('restore-version',db,r,p,str(v['version']),W+'/out')
        got=[len(open(dp+'/'+f,'rb').read()) for dp,_,fn in os.walk(W+'/out') for f in fn]
        if got!=[n]: fail('NOT-GIVEN',f'{r}/{p} v{v["version"]} {n} on {[(d.name) for d,_ in held[n]]}: got {got} exit {rc}: {o[-300:]}')
    # the last versions here: every file the database has as current is on the PC, its newest whole version
    t=tree(); cur={}
    for n,ks in known.items():
        for r,p,v in ks: cur.setdefault((r,p),{})[v['version']]=n
    rows={(row[0],row[1]):row for row in csv.reader(io.StringIO(open(W+'/x.csv',encoding='utf-8-sig').read()))}
    for (r,p),vs in cur.items():
        row=rows.get((roots[r].replace('/',chr(92)),p.replace('/',chr(92)))) or rows.get((roots[r].replace('/',chr(92)),p)); 
        if not row or row[4]!='no': continue
        best=max([v for v,n in vs.items() if n in held] or [0])
        if best and (r,p) not in t: 
            (say if f'{r}/{p}' in said else fail)('NOT-BACK' ,f'{r}/{p}: v{best} {vs[best]} whole on {[d.name for d,_ in held[vs[best]]]}, not on the PC; versions {vs}; need exit {rcN}')
        elif best and t[(r,p)]!=vs[best] and best==max(vs): (say if f'{r}/{p}' in said else fail)('NOT-NEWEST',f'{r}/{p}: PC has {t[(r,p)]}, newest known {vs[best]}; need exit {rcN}')
    # all contents the lost PC's last tree had, whole on a drive: on the PC now?
    claims_check()

def one(sd,limit):
    global seed,R,W,LOG,fails,db,drives,roots
    seed=sd; R=random.Random(sd); W=f'C:/s/{sd}'; os.makedirs(W+'/pc'); LOG=open(OUT/f'{sd}.txt','w',encoding='utf8'); fails=[]; db=W+'/pc/my.brodalf'
    drives.clear(); roots={}; contents.clear(); byseal.clear(); clen[0]=1000; t0=time.time()
    try: main()
    except Exception as e: say(traceback.format_exc()); fails.append(('SCRIPT',repr(e)))
    for d in drives:
        try: d.v.delete()
        except Exception as e: say(e)
        lab._given.difference_update(d.v.letters)
    say('RESULT',fails or 'ok'); print(sd,round(time.time()-t0),'ok' if not fails else sorted({k for k,_ in fails}),fails[:3] if fails else '',flush=True)
if __name__=='__main__':
    T=time.time(); a,mins=[int(x) for x in open(HERE/'range.txt').read().split()]
    while time.time()-T<mins*60: one(a,0); a+=1
