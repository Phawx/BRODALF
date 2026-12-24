#!/usr/bin/env python3
"""lost.py <seed> [-v]: a random PC, 2-3 drives, weeks of work, the PC lost, a random way back.
Every file at the end is compared with the lost PC's last backed-up state."""
import pickle,os,sys,random,subprocess,shutil,hashlib,time,signal,json,re
from pathlib import Path
from lab import *
VOL=pickle.load(open('vol.pkl','rb'))
seed=int(sys.argv[1]); V='-v' in sys.argv; R=random.Random(seed)
W=Path('C:/w')/str(seed)
os.umask(0o022)
def sh(*a): subprocess.run(a,check=True,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
class Fail(Exception): pass
T=open(W.parent/f'{seed}.log','w',encoding='utf8') if W.parent.exists() else None
def say(*a):
    s=' '.join(map(str,a)); T.write(s+'\n'); T.flush()
    if V: print(s)
problems=[]
def problem(s): say('!!! PROBLEM',s); problems.append(s)
env=dict(os.environ,HOME=str(W/'homedir'),BRODALF_LOG=str(W/'app.log'))
KILLS=0
ALL=['']
def cli(*a,kill=0,inp=None):
    global KILLS
    CK[0]=min(0,CK[0]+R.randint(60,4000)); env['BRODALF_TEST_CLOCK']=str(int(CK[0]))
    say('$ brodalf-cli',*a)
    p=subprocess.Popen([CLI,*map(str,a)],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=env,cwd=W)
    if kill and R.random()<kill:
        try: o=p.communicate(timeout=R.uniform(0.02,0.6))[0]
        except subprocess.TimeoutExpired:
            p.kill(); o=p.communicate()[0]; KILLS+=1; say(o.decode('utf8','replace'),'[KILLED]'); return -9,o.decode('utf8','replace')
    else:
        try:o=p.communicate(timeout=100)[0]
        except subprocess.TimeoutExpired: p.kill(); problem(f'hang: {a}'); return -1,''
    o=o.decode('utf8','replace'); say(o.rstrip(),f'[exit {p.returncode}]\n')
    ALL[0]+=o
    if p.returncode<0 or p.returncode>255: problem(f'crash {p.returncode}: {a}')
    return p.returncode,o
class Drive:
    N=0
    def __init__(s,n):
        s.n=n; s.v=VOL[n]; s.d=Path(s.v.root); s.on=False
        try: s.v.plug()
        except Exception: pass
        fs={'red':'NTFS','blue':'exFAT','green':'NTFS'}[n]
        print(ps(f"Format-Volume -DriveLetter {s.v.root[0]} -FileSystem {fs} -NewFileSystemLabel {n} -Force -Confirm:$false | Out-Null"))
        s.on=True; s.unplug()
    def plug(s):
        if not s.on: s.v.plug(); s.on=True; say(f'# plug {s.n}')
    def unplug(s):
        if s.on: s.v.unplug(); s.on=False; say(f'# unplug {s.n}')
CK=[-60*86400]
def H(b): return hashlib.sha256(b).hexdigest()[:12]
def snap(roots):
    r={}
    for n,p in roots.items():
        for q in p.rglob('*'):
            if q.is_file(): r[f'{n}/{q.relative_to(p).as_posix()}']=H(q.read_bytes())
    return r
ctr=[0]
def newbytes(old=b''):
    ctr[0]+=1
    b=f'[{seed}:{ctr[0]}] '.encode()+os.urandom(R.choice([5,50,3000,40000]))
    return (old[:200]+b) if R.random()<.5 else b
def put(p,b):
    p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b); stamp(p)
def stamp(p):
    CK[0]=min(0,CK[0]+R.uniform(60,20000)); t=time.time()+CK[0]; os.utime(p,(t,t))
NM=['report','thesis','budget','letter','photo','notes','cv','plan','list','song']; EX=['.txt','.docx','.jpg','.xlsx']
def rname(): return R.choice(NM)+R.choice(['','1','2',' (1)',' final','_old'])+R.choice(EX)
DN=['a','work','2024','2025','old','trip','new']
def files(roots): return sorted(q for p in roots.values() if p.exists() for q in p.rglob('*') if q.is_file())
def dirs(roots): return sorted(q for p in roots.values() if p.exists() for q in p.rglob('*') if q.is_dir())
def work(roots,n,allhist=None):
    """n random things a person does"""
    done=[]
    for _ in range(n):
        F=files(roots); D=dirs(roots); rp=R.choice(list(roots.values()))
        w=R.choice(['edit']*5+['saveas']*3+['new']*3+['copy']*2+['swap','rename','rename','renamedir','movedir','del','del','deldir','move','move','reuse','revert','copyover','rotate'])
        try:
            if w=='new' or len(F)<4:
                p=R.choice([rp]+[d for d in D if d.is_relative_to(rp)])/rname()
                if not p.exists(): put(p,newbytes()); done.append(f'new {p}')
                continue
            f=R.choice(F); b=f.read_bytes()
            if w=='edit': put(f,newbytes(b)); done.append(f'edit {f}')
            elif w=='saveas':
                t=f.with_name(R.choice(['~','.'])+f.name+'.new'); put(t,newbytes(b)); os.replace(t,f); done.append(f'save-by-rename {f}')
            elif w=='copy':
                g=f.with_name(f.stem+' - Copy'+f.suffix) if R.random()<.5 else R.choice(D+[rp])/f.name
                if not g.exists(): shutil.copy2(f,g); done.append(f'copy {f} -> {g}')
            elif w=='copyover':
                g=R.choice(F)
                if g!=f: shutil.copy2(f,g); done.append(f'copy over {f} -> {g}')
            elif w=='swap':
                g=R.choice(F)
                if g!=f:
                    t=f.with_name('tmpswap'); os.rename(f,t); os.rename(g,f); os.rename(t,g); done.append(f'swap {f} <-> {g}')
            elif w=='rotate': # name -> name_old, new one under name
                g=f.with_name(f.stem+'_old'+f.suffix); os.replace(f,g); put(f,newbytes(b)); done.append(f'rotate {f} -> {g}')
            elif w=='rename':
                g=f.with_name(rname())
                if not g.exists(): os.rename(f,g); done.append(f'rename {f} -> {g}')
            elif w=='reuse':
                g=f.with_name(rname())
                if not g.exists(): os.rename(f,g); put(f,newbytes()); done.append(f'rename+newfile {f} -> {g}')
            elif w=='renamedir' and D:
                d=R.choice(D); g=d.with_name(R.choice(DN)+str(R.randint(1,3)))
                if not g.exists(): os.rename(d,g); done.append(f'renamedir {d} -> {g}')
            elif w=='movedir' and len(D)>1:
                d=R.choice(D); g=R.choice(list(roots.values()))/(d.name)
                if not g.exists() : os.rename(d,g); done.append(f'movedir {d} -> {g}')
            elif w=='del': f.unlink(); done.append(f'del {f}')
            elif w=='deldir' and len(D)>2: 
                d=R.choice(D); 
                if sum(1 for q in d.rglob('*') if q.is_file())<6: shutil.rmtree(d); done.append(f'deldir {d}')
            elif w=='move':
                g=R.choice(D+list(roots.values()))/f.name
                if not g.exists(): os.rename(f,g); done.append(f'move {f} -> {g}')
            elif w=='revert' and OLD:
                put(f,R.choice(OLD)); done.append(f'revert {f} to some older contents')
            if R.random()<.3: OLD.append(b)
        except FileNotFoundError: pass
    for x in done: say('  *',x.replace(str(W)+'/',''))
    return done
OLD=[]
def drive_shas(d):
    r=set()
    for q in d.d.rglob('*'):
        if 'System Volume' not in str(q) and q.is_file() and 'catalog-' not in q.name: r.add(H(q.read_bytes()))
    return r
def main():
    (W/'homedir').mkdir(parents=True); 
    pc=W/'homedir'; roots={'Docs':pc/'Docs','Pics':pc/'Pics'}
    if R.random()<.3: roots.pop('Pics')
    for p in roots.values(): p.mkdir()
    for p in roots.values():
        for i in range(R.randint(4,14)): 
            q=p/R.choice(['','a','work','work/2024','trip'])/rname()
            if not q.exists(): put(q,newbytes())
    nd=R.choice([2,2,3]); drives=[Drive(x) for x in ['red','blue','green'][:nd]]
    db='pc.brodalf'
    cli('new',db,*roots.values()); 
    for d in drives: d.plug(); cli('drive',db,d.d,d.n.capitalize())
    cli('scan',db); 
    for d in drives: cli('backup',db,d.d); d.unplug()
    last=snap(roots); lastd=drives[-1]
    snaps=[(d.n,last) for d in drives]
    for wk in range(R.randint(2,7)):
        CK[0]=min(-3*86400,CK[0]+R.randint(1,8)*86400)
        work(roots,R.randint(1,9))
        if R.random()<.35: cli('scan',db); work(roots,R.randint(1,4))
        ds=R.sample(drives,R.choice([1,1,1,2,nd]))
        for d in ds: d.plug()
        cli('scan',db)
        for d in ds: cli('backup',db,d.d,'--accept-changes'); snaps.append((d.n,snap(roots))); lastd=d
        last=snap(roots)
        for d in ds: d.unplug()
    if R.random()<.5: work(roots,R.randint(1,5)); say('# (that work was never backed up)')
    if R.random()<.2: cli('scan',db)
    # what the drives hold
    want=last
    dmg=None
    if R.random()<.2:
        lastd.plug(); cs=sorted(lastd.d.rglob('catalog-r*.brodalf'),key=lambda p:p.name.split('-')[1]); c=cs[-1]; b=bytearray(c.read_bytes()); 
        for k in range(len(b)//3,len(b)//3+300): b[k]^=0x5a
        c.write_bytes(b); dmg=lastd; say('# DAMAGED newest database copy',c); lastd.unplug()
        # newest state a readable copy knows: the backup before the last
        want=snaps[-2][1] if len(snaps)>1 else None
    allknown=set().union(*[set(s.values()) for _,s in snaps])
    # ---- loss
    gone=W/'gone'; gone.mkdir(); os.rename(pc,gone/'home'); pc.mkdir()
    import gc; gc.collect()
    for x in W.glob('pc.brodalf*'): x.unlink()
    say('########## PC LOST. last backup on',lastd.n,'; per drive:',{n:len(s) for n,s in snaps})
    db='new.brodalf'; 
    same=R.random()<.3   # same user name: the folders go where they were
    nh=pc if same else W/'newpc'
    nroots={n:nh/n for n in roots}
    K=R.choice([0,0,.35])
    userhad=set(); touched={}   # path-> sha user made on new PC
    mode=R.choice(['restore-then-move','move-then-restore','byhand','restore-then-move','restore-root'])
    say('# mode',mode,'same user' if same else 'other user','kill',K)
    order=drives[:]; R.shuffle(order)
    # recover from some
    k=R.choice([1,1,1,2,nd]); 
    plugged=order[:k]
    for d in plugged: d.plug()
    have=False
    for t in range(6):
        rc,o=cli('recover',*[d.d for d in plugged],db,kill=K if t<3 else 0)
        if (W/db).exists(): have=True;break
    if not have: problem('recover never worked'); return
    placed=set()
    def place_all(kill=0):
        for n,p in nroots.items():
            if n in placed: continue
            if mode=='byhand':
                src=None
                for d in drives:
                    if d.on:
                        for c in (d.d/'BRODALF').glob('*/'+n):
                            if c.is_dir(): src=c
                if src is None: continue
                shutil.copytree(src,p,dirs_exist_ok=True); say(f'# copied by hand {src} -> {p}')
                if not same: cli('root-move',db,n,p)
            elif mode=='restore-then-move':
                cli('restore',db,p,'--root',n,kill=kill)
                p.mkdir(parents=True,exist_ok=True)
                if not same: cli('root-move',db,n,p)
            else:
                p.mkdir(parents=True,exist_ok=True)
                if not same: cli('root-move',db,n,p)
                cli('restore',db,p,'--root',n,kill=kill)
            placed.add(n)
    def dowork():
        b=snap(nroots); work(nroots,R.randint(1,3)); a=snap(nroots)
        for q in set(a)|set(b):
            if a.get(q)!=b.get(q): userhad.update([a.get(q),b.get(q)])
        for q in set(a)|set(b):
            if a.get(q)!=b.get(q): touched[q]=a.get(q)
    # random walk
    for step in range(R.randint(3,9)):
        a=R.choice(['place','place','scan','scan','plug','plug','unplug','takein','takein','catchup','catchup','work','backup','restore'])
        on=[d for d in drives if d.on]
        if a=='place': place_all(K)
        elif a=='scan': cli('scan',db,kill=K)
        elif a=='plug': R.choice(drives).plug()
        elif a=='unplug' and on: R.choice(on).unplug()
        elif a=='takein' and on: cli('take-in',db,R.choice(on).d,kill=K)
        elif a=='catchup': cli('catch-up',db,kill=K)
        elif a=='work' and WORK and placed: dowork()
        elif a=='backup' and on: 
            if R.random()<.7: cli('backup',db,R.choice(on).d,*(['--scan'] if R.random()<.5 else []),kill=K)
            else: cli('need',db)
        elif a=='restore' and placed and on:
            for n,p in nroots.items():
                if n in placed: cli('restore',db,p,'--root',n,kill=K)
    say('########## the careful end: all drives in, every hint followed')
    for d in drives: d.plug()
    for d in drives: cli('take-in',db,d.d)
    place_all()
    cli('scan',db)
    rc,st0=cli('status',db)
    for i in range(3):
        rc,o=cli('catch-up',db)
        if rc==0: break
    before=snap(nroots)
    def compare(when):
        now=snap(nroots); bad=[]
        for p,s in want.items():
            if p in touched: continue
            if dmg and now.get(p)==last.get(p): continue
            if now.get(p)!=s:
                if s in userhad and s in now.values(): say('NOTE follows what the user did:',p); continue
                bad.append((p,'wanted',s,'has',now.get(p)))
        # what user made stays
        vals=set(now.values())
        for p,s in touched.items():
            if s and s not in vals and s not in touched_gone: bad.append((p,'users own lost',s))
        extra=[p for p in now if p not in want and p not in touched]
        return bad,extra
    touched_gone=set()
    bad,extra=compare('catch-up')
    say('after catch-up: bad',bad,'extra',extra)
    # then what the app says without a restore
    rc_need,need=cli('need',db); rc_ar,ar=cli('at-risk',db); rc_c,st=cli('status',db)
    if bad:
        said=any(k in (need+st) for k in ['left out of backups','cannot be found','not brought up to date','not here yet','catch-up'])
        say('bad before restore; app says something:',said)
        if not said and not dmg: problem(f'after catch-up {len(bad)} wrong and status/need silent: {bad[:4]}')
    for n,p in nroots.items(): cli('restore',db,p,'--root',n)
    cli('scan',db); cli('catch-up',db)
    bad,extra=compare('restore')
    say('after restore: bad',bad,'extra',extra)
    if bad: problem(f'FINAL: {len(bad)} wrong: {bad[:4]}')
    rc,st=cli('status',db)
    for p in extra:
        if p.endswith('.brodalf-older') or 'older' in p: continue
        if p not in st.replace(chr(92),'/') and ' more' not in st: problem(f'an extra old file not named: {p}')
    deleted_ok=lambda p: p not in want or p in touched
    if 'are all here' in ALL[0] and 'not there now' in ALL[0].split('are all here')[1][:1500]: say('NOTE false all-here line')
    rc,o=cli('deleted',db,'--json')
    try:
        for x in json.loads(o[o.index('['):] if '[' in o else '[]'):
            q=x.get('path') or ''; rt=x.get('root') or ''; q=q.replace(chr(92),'/')
            full=q if q.startswith(rt+'/') else f'{rt}/{q}'
            if full in want and full not in touched: problem(f'says deleted, was not: {full}')
    except Exception as e: say('deleted json?',e,o[:300])
    # back up to all, then "all safe" must be true
    for d in drives: cli('backup',db,d.d,'--accept-changes')
    rc,need=cli('need',db); now=snap(nroots); sh_=[drive_shas(d) for d in drives]
    short=[p for p,s in now.items() if sum(s in x for x in sh_)<2 and not p.endswith('.brodalf-older')]
    if rc==0 and short: problem(f'need says fine, but {len(short)} files on <2 drives: {short[:4]}')
    if rc!=0: say('NOTE need exit',rc,'after backing up to every drive')
    if rc!=0 and not dmg and not short: problem(f'need exit {rc} though all backed up: {need[-600:]}')
    bad2,extra2=compare('end')
    if bad2 and not bad: problem(f'files changed by backup? {bad2[:3]}')
    if extra and any(p.endswith('.brodalf-older') for p in extra): say('NOTE older files left',extra)
    say('RESULT','PROBLEMS' if problems else 'ok','kills',KILLS,'dmg',bool(dmg),'mode',mode,'touched',len(touched),'extra',len(extra2))
WORK=os.environ.get('WORK','1')=='1'
W.mkdir(parents=True); 
if T is None: T=open(W.parent/f'{seed}.log','w',encoding='utf8')
try: main()
except Exception as e:
    import traceback; say('SCRIPT',traceback.format_exc()); problems.append('SCRIPT '+repr(e))
finally:
    if '-k' not in sys.argv:
        assert str(W).startswith('C:'); shutil.rmtree(W,ignore_errors=True)
print(seed,'PROBLEMS' if problems else 'ok',*[p[:300] for p in problems],sep=' | ')
