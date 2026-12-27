"""Random months of use, with a record of its own. fuzz.py SEED STEPS [weights...]"""
import os,sys,random,hashlib,json,shutil,subprocess,time,re
import lab
seed=int(os.environ['SEED']); N=int(os.environ['STEPS']); keep=True
CLI=lab.CLI
R=random.Random(seed)
W=f'C:/f{seed}'
shutil.rmtree(W,ignore_errors=True)
os.makedirs(W)
for d in ('PC/Home','PC/Work','mnt','away','out','db'): os.makedirs(f'{W}/{d}')
DB=f'{W}/db/x.brodalf'
DR={'Red':'A','Blue':'B','Green':'C'}
DV={'Red':lab.Drive('Red','ntfs',1300),'Blue':lab.Drive('Blue','exfat',1300),'Green':lab.Drive('Green','fat32',900)}
UP={n:True for n in DR}; LASTT={}
small=False
hw=[f'{W}/PC=PCdisk|PC1|500000000000|v0|sda',f'{W}/db=PCdisk|PC1|500000000000|v0|sda']
for i,(n,l) in enumerate(DR.items()): hw.append(f'{W}/mnt/{l}=WD{i}|WD-WXS99887{i}|1000000000000|{l}1B2C3D4|sd{"bcd"[i]}|gpt{i}-1234-aa')
clock=0
def env(): return dict(os.environ,BRODALF_AUDIT='1',BRODALF_LOG=W+'/log')
T=open(lab.OUT/f'transcript{seed}.txt','w',encoding='utf8')
def say(*a): print(*a,file=T,flush=True)
def cli(*a,inp=None,kill=None):
    look=a[0] not in('tree','need','skip','new')
    if look: b4=[tree(f'{W}/PC')]+[dict(dtree(n)) for n in DR]
    r=cli0(*a,inp=inp,kill=kill)
    if look:
        af=[tree(f'{W}/PC')]+[dict(dtree(n)) for n in DR]
        if a[0]!='catch-up' and b4[0]!=af[0]: bad('the PC changed by',a[0],[x for x in set(b4[0].items())^set(af[0].items())][:4])
        on=set().union(*[set(x.values()) for x in af])
        if a[0]=='catch-up':
            for p,h in b4[0].items():
                if af[0].get(p)!=h and h not in on: bad('catch-up lost PC contents',p,h[:8])
                elif af[0].get(p)!=h: say('   catch-up changed',p)
        for x,y in zip(b4[1:],af[1:]):
            y=set(y.values()); gone=[p for p,h in x.items() if h not in y and '.brodalf' not in p]
            if gone: bad('contents gone from a drive by',a[0],gone[:4])
    return r
def cli0(*a,inp=None,kill=None):
    p=subprocess.Popen([CLI,*a],stdin=subprocess.PIPE if inp else subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env())
    if kill is not None:
        try: o,e=p.communicate(timeout=kill)
        except subprocess.TimeoutExpired:
            p.kill(); o,e=p.communicate()
            say('   (stopped partway)')
    else:
        o,e=p.communicate(inp.encode() if inp else None,timeout=100)
    o=o.decode('utf8','replace'); e=e.decode('utf8','replace')
    if '--json' not in a: say('$',*[x.replace(W+'/','') for x in a]); say(o+e+f'[exit {p.returncode}]')
    if p.returncode<0 and kill is None: bad('CRASH',a,p.returncode,e[-500:])
    if 'audit' in e.lower() and 'differ' in e.lower(): bad('AUDIT',a,e[-800:])
    return p.returncode,o,e
nbad=0
def bad(*a):
    global nbad; nbad+=1
    s='!!! '+' '.join(map(str,a)); say(s); print(f'[seed {seed} step {step}]',s[:900],flush=True)
cache={}
def sha(p):
    st=os.stat(p); k=p
    cache[k]=hashlib.sha256(open(p,'rb').read()).hexdigest()
    return cache[k]
def tree(d):
    r={}
    for b,ds,fs in os.walk(d):
        for f in fs:
            p=os.path.join(b,f)
            try: r[os.path.relpath(p,d).replace('\\','/')]=sha(p)
            except PermissionError: pass
    return r
def ddir(n): return DV[n].root.replace('\\','/').rstrip('/')
def plugged(n): return UP[n]
def dtree(n):
    if UP[n]: LASTT[n]={p:h for p,h in tree(ddir(n)+'/').items() if not p.startswith(('System Volume','$RECYCLE'))}
    return LASTT.get(n,{})
def content():
    # one human-looking file
    k=R.random()
    if k<.7: return (' '.join(R.choice(words) for _ in range(R.randint(3,200)))+f' {R.random()}').encode()
    if k<.75: return b''
    if k<.95: return b'\xff\xd8\xff\xe0'+R.randbytes(R.randint(100,20000))
    return R.randbytes(R.randint(10,60000))
words='the cat sat on a mat and wrote home about winter light tax invoice garden music family boat road'.split()
names=['A','Notes','PHOTO','zoë','Zoe\u0308','a','b','c','notes','tax','photo','letter','song','plan','draft','thesis','budget','old','Exports','Private','Trip','2024','2025','x y','Zoë']
exts=['.txt','.jpg','.docx','.pdf','','.bak']
ROOTS={'Home':f'{W}/PC/Home','Work':f'{W}/PC/Work'}
def allfiles():
    r=[]
    for d in ROOTS.values():
        for b,ds,fs in os.walk(d): r+= [os.path.join(b,f) for f in fs]
    return sorted(r)
def alldirs(tops=True):
    r=[]
    for d in ROOTS.values():
        for b,ds,fs in os.walk(d):
            if b!=d or tops: r.append(b)
    return sorted(r)
def newname(d,isdir=False):
    return os.path.join(d,R.choice(names)+('' if isdir else R.choice(exts)))
def write(p,b,keep=False):
    os.makedirs(os.path.dirname(p),exist_ok=True)
    if os.path.isdir(p): return
    st=os.stat(p) if keep and os.path.exists(p) else None
    open(p,'wb').write(b)
    if st: os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
rel=lambda p:p.replace('\\','/').replace(W+'/','')
def pcop():
    fs=allfiles(); ds=alldirs(); dn=alldirs(False)
    k=R.choice(['case','case','new','new','new','edit','edit','edit','edit','keepdate','ren','ren','mv','mv','cp','del','rendir','mvdir','deldir','cpdir','swap','kind','saveanew','newdir','revert','chain'])
    if k=='new' or not fs:
        p=newname(R.choice(ds))
        if not os.path.exists(p): write(p,content()); say('  new',rel(p))
        return
    f=R.choice(fs)
    if k=='case':
        x=R.choice(fs+dn); b=os.path.basename(x); t=os.path.join(os.path.dirname(x),b.swapcase()); os.rename(x,t); say('  case',rel(x),'->',rel(t)); return
    if k=='edit': write(f,(open(f,'rb').read()+content())[-40000:]); say('  edit',rel(f))
    elif k=='keepdate':
        b=bytearray(open(f,'rb').read())
        if b: b[len(b)//2]^=1+R.randrange(200); write(f,bytes(b),True); say('  keepdate',rel(f))
    elif k in('ren','mv','cp'):
        t=newname(os.path.dirname(f) if k=='ren' else R.choice(ds)) if R.random()<.6 else os.path.join(R.choice(ds),os.path.basename(f))
        if os.path.exists(t): return
        (shutil.copy2 if k=='cp' else os.rename)(f,t); say(' ',k,rel(f),'->',rel(t))
    elif k=='del': os.remove(f); say('  del',rel(f))
    elif k in('rendir','mvdir','cpdir') and dn:
        d=R.choice(dn); t=newname(os.path.dirname(d) if k=='rendir' else R.choice(ds),True)
        if os.path.exists(t) or (t+'/').startswith(d+'/'): return
        if k=='cpdir': shutil.copytree(d,t)
        else: os.rename(d,t)
        say(' ',k,rel(d),'->',rel(t))
    elif k=='deldir' and dn and R.random()<.4:
        d=R.choice(dn); shutil.rmtree(d); say('  deldir',rel(d))
    elif k=='swap':
        g=R.choice(fs)
        if g!=f: os.rename(f,f+'.t'); os.rename(g,f); os.rename(f+'.t',g); say('  swap',rel(f),rel(g))
    elif k=='kind':
        b=open(f,'rb').read(); os.remove(f); os.mkdir(f); write(f+'/'+os.path.basename(f),b); say('  file into folder of its name',rel(f))
    elif k=='saveanew':
        b=open(f,'rb').read()+b' more'; os.rename(f,f+'~x'); write(f,b); os.remove(f+'~x'); say('  saved anew',rel(f))
    elif k=='newdir':
        d=newname(R.choice(ds),True)
        if not os.path.exists(d):
            os.mkdir(d)
            for _ in range(R.randint(0,5)): 
                p=newname(d)
                if not os.path.exists(p): write(p,content())
            say('  newdir',rel(d))
    elif k=='revert' and oldc:
        write(f,R.choice(oldc)); say('  old contents back in',rel(f))
    elif k=='chain':
        g=R.choice(fs)
        if g!=f:
            n=f+'.v2'
            if not os.path.exists(n): os.rename(f,n); shutil.copy2(g,f); say('  chain',rel(f),'->',rel(n),'and copy of',rel(g),'there')
    if R.random()<.3 and os.path.exists(f) and os.path.isfile(f): oldc.append(open(f,'rb').read())
oldc=[]
alt={}
snap={}; snaps=[]   # contents as the last scan saw them
def snapshot():
    r={}
    for n,d in ROOTS.items():
        for p,s in tree(d).items(): r[f'{n}/{p}']=s
    return r
rules={'Home':[],'Work':[]}; allrule=[]
tampered={n:False for n in DR}  # hand changes on the drive since app last looked through it
def treejson():
    rc,o,e=cli('tree',DB,'--json')
    if rc not in(0,2): bad('tree failed',rc,e[-400:]); return None
    r={}
    def go(pre,ch):
        for c in ch:
            if c['folder']: go(pre+c['name']+'/',c['children'])
            else: r[pre+c['name']]=c
    for t in json.loads(o): go(t['root']+'/',t['children'])
    return r
def drivehas():
    r={}
    for n in DR:
        for p,s in dtree(n).items(): r.setdefault(s,set()).add(n)
    return r
lost=set()
def excluded(path):
    root,p=path.split('/',1)
    parts=p.split('/')
    for l in rules[root]+allrule:
        l0=l
        isd=l.endswith('/'); l=l.strip('/') 
        if l0.startswith('/') or '/' in l:
            p=p.lower(); l=l.lower()
            if (p+'/').startswith(l+'/') and (not isd or p!=l): return l0
        else:
            if l.lower() in [q.lower() for q in (parts[:-1] if isd else parts)]: return l0
    return None
def readrules():
    for n in ROOTS:
        rc,o,e=cli('skip',DB,'--root',n,'--json')
        try: j=json.loads(o)
        except Exception: continue
        rules[n]=skipof(j)
def skipof(j):
    txt=j if isinstance(j,str) else j.get('patterns') or j.get('skip') or j.get('lines') or ''
    if isinstance(txt,str): txt=txt.split('\n')
    return [l.strip().strip('"') for l in txt if l.strip() and not l.startswith('#')]
def check(where,strict=False):
    if half: return
    if where in('backup','stopped backup','last backup'):
        now=snapshot()
        for p in list(snap):
            if p in now and now[p]!=snap[p]: alt[p]=now[p]
    t=treejson()
    if t is None: return
    has=drivehas()
    left=0
    for p,s in snap.items():
        x=t.get(p)
        ex=excluded(p)
        if x is None:
            if not ex and p.split('/')[0] not in stopped: bad(where,'not in the tree, no rule:',p)
            continue
        st=x['state']
        ok=[n for n in set(has.get(s,()))|set(has.get(alt.get(p),())) if n not in lost]
        if ex: continue
        if st in('left out','deleted'):
            bad(where,'there and not excluded but',st,p); continue
        if st in('available','offline','same') and not ok:
            if any(tampered.values()) and not strict: say('   (tampered) ',st,p); 
            else: bad(where,'called',st,'but no drive holds its contents:',p,'on',has.get(s),json.dumps(x))
        if st=='no copy' and len(has.get(s,()))and p in lastgood and not any(tampered.values()): left+=1
    # need's word
    rc,o,e=cli('need',DB,'--json')
    if rc==0:
        for p,s in snap.items():
            if excluded(p): continue
            ok=[n for n in set(has.get(s,()))|set(has.get(alt.get(p),())) if n not in lost]
            if s==EMPTY: continue
            if len(ok)<2 and not any(tampered.values()) : bad(where,'need says 0 but',p,'is on',ok)
EMPTY=hashlib.sha256(b'').hexdigest()
lastgood=set(); stopped=set(); step=0
half=False; behind=set()
def scan(kill=None):
    global snap,half
    rc,o,e=cli('scan',DB,kill=kill)
    half=not(kill is None or rc==0) or 'it is not scanned' in o+e
    for m in re.findall(r'  (\S.*?): (?:an older version is here|not here)',o+e): behind.add(m)
    if kill is None or rc==0:
        now=snapshot()
        readrules()
        if 'different folder' in o+e or 'held' in o+e or '--gone' in o+e:
            say('   held? answering gone')
            for r in ROOTS: 
                rc,o,e=cli('scan',DB,'--gone',r)
            readrules()
        if rc in (0,2): 
            snap=now; alt.clear(); snaps.append((time.time()+clock,dict(now)))
        elif rc==5: snap=now
        else: bad('scan exit',rc,(o+e)[-600:])
        return True
    return False
def main():
    global clock,step
    # month 0
    for _ in range(25): pcop()
    for d in ROOTS.values(): write(d+'/keep/me.txt',b'root file '+d.encode())
    for d in ROOTS.values():
        for i in range(12): write(d+f'/keep/base{i}.txt',b'base %d '%i+d.encode())
        cli('new',DB,*ROOTS.values()); cli('option',DB,'reserve_mb','0' if small else '512')
    scan()
    for n,l in DR.items(): cli('drive',DB,ddir(n)+'/',n)
    for step in range(1,N+1):
        clock+=R.randint(600,200000)
        k=R.choice(['pc']*8+['sb']*6+['scan']*3+['backup']*3+['plug']*6+['drv']*3+['check','stop','stopscan','skip','skip','unskip','lose','restore','restore','catch','catch'])
        say(f'--- step {step} {k}')
        if R.random()<.08:
            n=R.choice(list(ROOTS)); shutil.rmtree(f'{W}/shelf{n}',ignore_errors=True); shutil.copytree(ROOTS[n],f'{W}/shelf{n}'); shelf[n]=f'{W}/shelf{n}'
        if k=='pc':
            for _ in range(R.randint(1,6)): pcop()
        elif k=='plug':
            n=R.choice(list(DR)); l=DR[n]
            if plugged(n): dtree(n); DV[n].unplug(); UP[n]=False; say('  unplug',n)
            else: DV[n].plug(); UP[n]=True; say('  plug',n)
        elif k=='scan': scan(); check('scan')
        elif k in('sb','backup'):
            up=[n for n in DR if plugged(n)]
            if not up: continue
            sel=R.sample(up,R.randint(1,len(up)))
            if k=='sb': scan()
            args=['backup',DB,*[ddir(n)+'/' for n in sel]]
            if R.random()<.3 and len(sel)>1: args.append('--parallel')
            rc,o,e=cli(*args)
            if rc==5 or 'accept-changes' in o+e: rc,o,e=cli(*args,'--accept-changes')
            if rc in(0,2):
                for n in sel: tampered[n]='deep' if tampered[n]=='deep' else False
            if rc==0 and k=='sb' and not half:
                has=drivehas(); now=snapshot()
                for p,s in snap.items():
                    if excluded(p) or p.split('/')[0] in stopped: continue
                    miss=[n for n in sel if n not in has.get(s,()) and n not in lost and not tampered[n]]
                    if miss: bad('backup exit 0 but',p,'not on',miss)
                lastgood.clear(); lastgood.update(snap)
            if rc not in(0,2,5) and 'marked lost' not in e and 'last seen there' not in e and 'wiped' not in o+e and 'To make it one' not in e: bad('backup exit',rc,(o+e)[-600:])
            check('backup')
        elif k=='drv' :
            up=[n for n in DR if plugged(n)]
            if not up: continue
            n=R.choice(up); d=ddir(n); b=f'{d}/BRODALF'
            fs=[p for p in dtree(n) if '.brodalf' not in p and 'BRODALF.media' not in p and 'BRODALF/' in p and '.txt' not in os.path.basename(p)[:0]]
            j=R.choice(['delfile','delsub','renfile','mvall','mvback','own','flip','swap2'])
            say('  by hand on',n,j)
            if j=='delfile' and fs:
                p=R.choice(fs); os.remove(f'{d}/{p}'); say('   ',p); tampered[n]=tampered[n] or True
            elif j=='delsub':
                sub=[os.path.join(x,y) for x,ys,_ in os.walk(b) for y in ys if x!=b and not y.startswith('.')]
                if sub: p=R.choice(sub); shutil.rmtree(p); say('   ',p); tampered[n]=tampered[n] or True
            elif j=='renfile' and fs:
                p=R.choice(fs); os.rename(f'{d}/{p}',f'{d}/{p}.old'); tampered[n]=tampered[n] or True; say('   ',p)
            elif j=='swap2' and len(fs)>1:
                p,q=R.sample(fs,2); os.rename(f'{d}/{p}',f'{d}/tt'); os.rename(f'{d}/{q}',f'{d}/{p}'); os.rename(f'{d}/tt',f'{d}/{q}'); tampered[n]='deep'; say('   ',p,q)
            elif j=='mvall' and os.path.isdir(b):
                os.makedirs(f'{d}/Backups',exist_ok=True)
                if not os.path.exists(f'{d}/Backups/BRODALF'): os.rename(b,f'{d}/Backups/BRODALF'); tampered[n]=tampered[n] or True
            elif j=='mvback' and os.path.isdir(f'{d}/Backups/BRODALF') and not os.path.exists(b): os.rename(f'{d}/Backups/BRODALF',b)
            elif j=='own': write(f'{d}/My stuff/{R.choice(names)}.txt',content())
            elif j=='flip' and fs:
                p=f'{d}/{R.choice(fs)}'; x=bytearray(open(p,'rb').read())
                if x: x[len(x)//2]^=5; write(p,bytes(x),True); tampered[n]='deep'; say('   ',p)
        elif k=='check':
            for n in DR:
                if plugged(n) and R.random()<.6:
                    rc,o,e=cli('check',DB,ddir(n)+'/')
                    if rc in(0,2): tampered[n]=False
            check('check')
        elif k=='stop':
            up=[n for n in DR if plugged(n)]
            if up:
                n=R.choice(up); cli('backup',DB,ddir(n)+'/','--accept-changes',kill=R.choice([.03,.05,.08,.12])); check('stopped backup')
        elif k=='stopscan': 
            partial=True
            if scan(kill=R.choice([.03,.05,.08])): check('scan')
        elif k=='skip':
            n=R.choice(list(ROOTS)); d=[x for x in alldirs(False) if x.replace('\\','/').startswith(ROOTS[n]+'/')]
            f=[x for x in allfiles() if x.replace('\\','/').startswith(ROOTS[n]+'/')]
            if not f: continue
            q=R.random()
            if q<.4 and d: pat='/'+os.path.relpath(R.choice(d),ROOTS[n]).replace('\\','/')+'/'
            elif q<.7: pat='/'+os.path.relpath(R.choice(f),ROOTS[n]).replace('\\','/')
            elif q<.85 and d: pat=os.path.basename(R.choice(d))+'/'
            else: pat=os.path.basename(R.choice(f))
            if 'keep' in pat: continue
            cli('skip',DB,'--root',n,'--add',pat); 
            if R.random()<.8: scan(); check('skip')
        elif k=='unskip':
            n=R.choice(list(ROOTS)); readrules()
            if rules[n]:
                l=R.choice(rules[n]); left=[x for x in rules[n] if x!=l]
                open(f'{W}/s.txt','w',encoding='utf8').write('\n'.join(left)+'\n'); say('  take off',l)
                cli('skip',DB,'--root',n,'--set',f'{W}/s.txt'); scan(); check('unskip')
        elif k=='lose' and R.random()<.4:
            n=R.choice(list(DR))
            if n in lost: cli('drive-found',DB,n); lost.discard(n); tampered[n]=tampered[n] or True
            else:
                rc,o,e=cli('drive-lost',DB,n,'lost','--yes')
                if rc==0: lost.add(n)
            check('lost/found')
        elif k=='restore' : restore(True)
        elif k=='catch': moveroot()
    # the end
    step=N+1
    for n,l in DR.items():
        if not plugged(n): DV[n].plug(); UP[n]=True
        if n in lost: cli('drive-found',DB,n); lost.discard(n)
        if os.path.isdir(f'{ddir(n)}/Backups/BRODALF') and not os.path.exists(f'{ddir(n)}/BRODALF'): os.rename(f'{ddir(n)}/Backups/BRODALF',f'{ddir(n)}/BRODALF')
    scan()
    for n,l in DR.items(): cli('check',DB,ddir(n)+'/'); tampered[n]=False
    check('end',True); restore(False)
    # what happens after one more backup
    rc,o,e=cli('backup',DB,'--plugged','--accept-changes'); check('last backup',True)
    if not small: restore(False,True)
nmove=0
def moveroot():
    # a root goes on in another folder: a copy of it (new or some time old), some of it worked on
    global nmove
    n=R.choice(list(ROOTS)); old=ROOTS[n]; nmove+=1; new=f'{W}/PC/{n}-{nmove}'
    if n in shelf and R.random()<.6: shutil.copytree(shelf[n],new); say('  an older copy of',n,'taken into use')
    elif R.random()<.5: os.rename(old,new); say('  moved root',n); os.makedirs(old) if R.random()<.3 else None
    else: shutil.copytree(old,new); say('  copied root',n)
    ROOTS[n]=new
    if R.random()<.6:
        for _ in range(R.randint(1,4)): pcop()
    cli('root-move',DB,n,new); 
    if R.random()<.8: scan(); check('root-move')
    if R.random()<.8:
        a=R.choice([[],['--both'],['--keep']]); rc,o,e=cli('catch-up',DB,*a); say('   (catch-up',a,rc,')'); scan(); check('catch-up')
shelf={}
def restore(quick,full=False):
    out=f'{W}/out/r{step}{"f" if full else ""}'; shutil.rmtree(out,ignore_errors=True)
    before=None
    if quick and snaps and R.random()<.5: before=R.choice(snaps)
    a=['restore',DB,out]
    want=snap
    if before: 
        a+=['--before',time.strftime('%Y-%m-%d %H:%M:%S',time.localtime(before[0]+1))]; want=before[1]
    rc,o,e=cli(*a)
    got=tree(out) if os.path.isdir(out) else {}
    has=drivehas()
    for p,s in want.items():
        if excluded(p): continue
        g=got.get(p)
        if p in behind or g==s or (not before and g is not None and g==alt.get(p)): continue
        up=[n for n in has.get(s,()) if plugged(n)]
        if g is not None and g!=s and rc==0: bad('restore exit 0, wrong contents',p,'before' if before else '')
        if up and g is None: 
            msg='restore: a drive holds it, not given back'
            if rc==0 or full: bad(msg,p,up,'exit',rc,'before' if before else '')
            else: say('   note:',msg,p,up,'exit',rc)
        elif up and g!=s and not before: say('   note: restored older though held',p,up); 
        if up and g!=s and full: bad('restore gave other contents though a drive holds',p,up)
        if g is None and rc==0: bad('restore exit 0, not restored',p,'before' if before else '')
    shutil.rmtree(out,ignore_errors=True)
try: main()
except Exception as ex:
    import traceback; traceback.print_exc(); nbad+=1
print(f'seed {seed}: {nbad} bad',flush=True)
for d in DV.values(): d.delete()
