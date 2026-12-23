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

def letter():
    E=Drive('WORK',mb=900); docs,db=mk('let',E.root+'Docs')
    cli('backup',db,'letA','letB','--scan')
    old=E.letters[0]; print(ps(f'Set-Partition -DriveLetter {old} -NewDriveLetter M')); time.sleep(3)
    print('--- only the letter changed: bytes_hashed must be 0'); cli('scan',db,'--json')
    v=Path('M:/Docs/vault.hc'); keep_edit(v); now=sha(v); print('vault now',now)
    print(ps('Set-Partition -DriveLetter M -NewDriveLetter N')); time.sleep(3)
    print('--- used, and another letter: only the vault is read')
    print('same contents there',sha('N:/Docs/vault.hc')==now)
    cli('backup',db,'letA','letB','--scan'); cli('scan',db,'--json'); cli('backup',db,'letA','letB','--scan'); cli('at-risk',db)
    cli('restore',db,r'C:\t\rest5'); r=sha(r'C:\t\rest5\vault.hc'); print('vault now',now,'restored',r,'OK' if r==now else 'WRONG')
for f in (letter,moved,behind,exfat): step(f.__name__,f)
