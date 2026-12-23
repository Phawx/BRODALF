from lab import *
import os, shutil, hashlib, time, traceback
from pathlib import Path
sha=lambda p: hashlib.sha256(open(p,'rb').read()).hexdigest()[:16]
def keep_edit(p):
    st=os.stat(p)
    with open(p,'r+b') as f: f.write(os.urandom(st.st_size))
    os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
def step(n,f):
    print('\n########',n)
    try: f()
    except Exception: traceback.print_exc()
base=Path(r'C:\t'); base.mkdir(exist_ok=True)
A=Drive('AAA'); B=Drive('BBB')
def mk(n,docs):
    docs=Path(docs); docs.mkdir(parents=True); (docs/'vault.hc').write_bytes(os.urandom(2000000))
    for i in range(6): (docs/f'n{i}.txt').write_text(f'note {i}')
    os.utime(docs/'vault.hc',(1.76e9,1.76e9))
    db=str(base/f'{n}.brodalf'); cli('new',db,str(docs)); cli('drive',db,A.root,n+'A'); cli('drive',db,B.root,n+'B'); cli('option',db,'reserve_mb','20')
    return docs,db
def moved():
    docs,db=mk('moved',r'C:\t\OldPC\Docs'); cli('backup',db,'movedA','movedB','--scan')
    keep_edit(docs/'vault.hc'); print('vault now',sha(docs/'vault.hc'))
    os.rename(r'C:\t\OldPC',r'C:\t\NewPC'); cli('root-move',db,'Docs',r'C:\t\NewPC\Docs')
    cli('backup',db,'movedA','movedB','--scan'); cli('at-risk',db); cli('restore',db,r'C:\t\rest1'); print('restored',sha(r'C:\t\rest1\vault.hc'))
def control():
    docs,db=mk('ctl',r'C:\t\Ctl\Docs'); cli('backup',db,'ctlA','ctlB','--scan')
    keep_edit(docs/'vault.hc'); print('vault now',sha(docs/'vault.hc'))
    cli('backup',db,'ctlA','ctlB','--scan'); cli('restore',db,r'C:\t\rest2'); print('restored',sha(r'C:\t\rest2\vault.hc'))
def behind():
    docs,db=mk('beh',r'C:\t\Beh\Docs'); cli('backup',db,'behA','behB','--scan'); shutil.copytree(docs,r'C:\t\image')
    print('image',sha(docs/'vault.hc')); keep_edit(docs/'vault.hc'); (docs/'n1.txt').write_text('longer note here'); print('newest',sha(docs/'vault.hc'))
    cli('backup',db,'behA','behB','--scan'); shutil.rmtree(docs); shutil.copytree(r'C:\t\image',docs); os.remove(db)
    cli('recover',A.root,db); cli('scan',db); cli('catch-up',db); cli('at-risk',db); print('vault here',sha(docs/'vault.hc'))
def exfat():
    E=Drive('STICK',fs='exfat',mb=600); docs,db=mk('stk',E.root+'Docs'); cli('backup',db,'stkA','stkB','--scan'); time.sleep(6); cli('scan',db)
    keep_edit(docs/'vault.hc'); print('vault now',sha(docs/'vault.hc')); time.sleep(3)
    cli('backup',db,'stkA','stkB','--scan'); cli('at-risk',db); cli('restore',db,r'C:\t\rest3'); print('restored',sha(r'C:\t\rest3\vault.hc'))
import random, threading
R=random.Random(5)
def tree(t): return {str(p.relative_to(t)).lower():sha(p) for p in Path(t).rglob('*') if p.is_file()}
def pull():
    docs=Path(r'C:\t\Pull\Docs'); docs.mkdir(parents=True); C1=Drive('CCC',fs='exfat',mb=700); D1=Drive('DDD',mb=700)
    db=str(base/'pull.brodalf'); cli('new',db,str(docs)); cli('drive',db,C1.root,'pC'); cli('drive',db,D1.root,'pD'); cli('option',db,'reserve_mb','20',quiet=True)
    n=0
    for r in range(14):
        for i in range(60):
            (docs/f'd{n%7}').mkdir(exist_ok=True); (docs/f'd{n%7}'/f'f{n%300}.bin').write_bytes(os.urandom(R.choice([10,3000,60000,900000]))); n+=1
        what=R.choice(['kill','kill','pullC','pullD']); d=R.uniform(.05,1.2)
        p=subprocess.Popen([CLI,'backup',db,'pC','pD','--scan','--accept-changes']+(['--parallel'] if r%2 else []),stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        time.sleep(d)
        if what=='kill': p.kill()
        elif what=='pullC': C1.unplug()
        else: D1.unplug()
        out=p.communicate(timeout=120)[0].decode('utf8','replace'); print('--- round',r,what,round(d,2),'exit',p.returncode); print(out[-500:])
        if what=='pullC': C1.plug()
        if what=='pullD': D1.plug()
        for dn in ('pC','pD'):
            rc,o=cli('check',db,dn,quiet=True); print(dn,rc,o.strip()[-400:])
    cli('backup',db,'pC','pD','--scan','--accept-changes'); cli('check',db,'pC'); cli('check',db,'pD'); cli('at-risk',db)
    want=tree(docs)
    D1.unplug(); cli('restore',db,r'C:\t\rC'); D1.plug(); C1.unplug(); cli('restore',db,r'C:\t\rD')
    print('restore from C equal',tree(r'C:\t\rC')==want,'from D equal',tree(r'C:\t\rD')==want,len(want))
for f in (behind,pull): step(f.__name__,f)
