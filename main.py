from common import *
B=HOME; T={}; db=B/'my.brodalf'
def mine(): return {k:v for k,v in st(B).items() if 'brodalf' not in k}
def setup():
    ps("Set-Service w32time -StartupType Disabled; Stop-Service w32time"); day(-60)
    fresh(B)
    global Red,Blue
    Red=Drive('Red',mb=2500); Blue=Drive('Blue',mb=2500)
    cli('new',db,B/'Documents',B/'Pictures',quiet=1); cli('scan',db)
    for d,n in((Red,'Red'),(Blue,'Blue')): cli('drive',db,d.root,n,'--new',quiet=1); cli('backup',db,d.root,quiet=1)
    day(20)
    for i in(1,6,11): wr(B/f"Documents/{['Letters','Money','School'][i%3]}/paper {i:02}.docx",make('docx'))   # own work, backed up
    cli('scan',db,quiet=1); cli('backup',db,Red.root,Blue.root)
    T['good']=mine()
def attack():
    day(4); r=random.Random(3); n=0
    for k in T['good']:
        if r.random()<.8: p=B/k; p.write_bytes(r.randbytes(p.stat().st_size)); n+=1
    print('overwritten with noise:',n,'of',len(T['good']))
def start(db_=db):
    a=App(db_,wait=6); T['app']=a; settle(a); return a
def a_every():
    a=start(); a.win.set_focus(); a.keys('^6'); time.sleep(1.5)
    a.button('Restore everything'); defaults(a,'a-every',folder='C:\\Restored'); settle(a); a.shot('a-every-end'); bar(a)
    compare('attack not backed up, Restore everything, defaults',T['good'],st('C:/Restored')); a.close()
def home():
    c,o=cli('restore',db,'C:/R4','--before-change'); compare('cli before-change',T['good'],st('C:/R4'))
    for d in('Documents','Pictures'): shutil.rmtree(B/d); shutil.copytree(f'C:/R4/{d}',B/d)
    compare('PC put right',T['good'],mine())
    day(1); cli('scan',db); cli('backup',db,Red.root,Blue.root,quiet=1); day(30); wr(B/'Documents/Letters/new.docx',make('docx')); T['good']=mine(); cli('scan',db); cli('backup',db,Red.root,Blue.root); cli('status',db)
def b_every():
    a=start(); a.shot('b-start'); a.win.set_focus(); a.keys('^6'); time.sleep(1.5)
    a.button('Restore everything'); defaults(a,'b-every',folder='C:\\Later'); settle(a); a.shot('b-every-end'); bar(a)
    compare('a month after all was put right: Restore everything, defaults',T['good'],st('C:/Later')); a.close()
def c_pclost():
    shutil.rmtree(B); os.makedirs(B); Red.unplug()
    a=App(None,wait=5); T['app']=a; settle(a); a.shot('c-start')
    defaults(a,'c-rec',folder=str(B),pick=str(db),rules=[('Your last database cannot be found','Recover the database from a backup drive')]); settle(a); a.shot('c-rec-end'); bar(a)
    print('files after recover:',len(mine()), os.listdir(B))
def c_restore():
    a=T['app']; a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.shot('c-restoretab')
    a.button('Restore everything'); defaults(a,'c-every',folder='C:\\NewPC'); settle(a); a.shot('c-every-end'); bar(a)
    compare('PC lost later, Restore everything with defaults',T['good'],st('C:/NewPC')); a.close()
def locked():
    # a small collection: 28 of 40 renamed to .locked, taken in by a backup, put right from Restore, then?
    global S; S=Path('C:/Users/Public/Ben'); D=S/'Documents'; db2=S/'ben.brodalf'; E=['txt','docx','jpg','jpg']
    for i in range(40): wr(D/f'letter {i:02}.{E[i%4]}',make(E[i%4]))
    W=Drive('White',mb=2500); cli('new',db2,D,quiet=1); cli('scan',db2,quiet=1); cli('drive',db2,W.root,'White','--new',quiet=1); cli('backup',db2,W.root,quiet=1); good={k:v for k,v in st(S).items() if 'brodalf' not in k}
    day(20)
    for k in sorted(good)[:28]: p=S/k; b=os.urandom(9000); p.unlink(); Path(str(p)+'.locked').write_bytes(b)
    cli('scan',db2); cli('backup',db2,W.root); a=start(db2); a.shot('l-start'); bar(a); a.close()
    cli('restore',db2,'C:/L1','--before-change'); shutil.rmtree(D); shutil.copytree('C:/L1',D); print('put right:',{k:v for k,v in st(S).items() if 'brodalf' not in k}==good)
    day(1); a=start(db2); a.shot('l-after'); bar(a); a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'l-bk'); settle(a,60); a.shot('l-after-bk'); bar(a)
    a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.button('Restore everything'); defaults(a,'l-every',folder='C:\\L2'); settle(a); a.shot('l-every-end'); bar(a)
    compare('small collection put right, Restore everything with defaults',{k.split('/',1)[1]:v for k,v in good.items()},st('C:/L2')); a.close()
def german():
    S=Path('C:/Users/Public/Ben'); D=S/'Documents'; db2=S/'ben.brodalf'
    good={k:v for k,v in st(S).items() if 'brodalf' not in k}
    ps("New-Item -Force HKCU:\\Software\\BRODALF; Set-ItemProperty HKCU:\\Software\\BRODALF Language de")
    day(3)
    for k in sorted(good)[:30]: p=S/k; p.write_bytes(os.urandom(9000))
    a=start(db2); a.shot('g-start'); bar(a); a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.button('Alles wiederherstellen'); time.sleep(3); a.shot('g-ask')
    defaults(a,'g-every',folder='C:\\G2'); settle(a); a.shot('g-every-end'); bar(a)
    compare('German, everything',{k.split('/',1)[1]:v for k,v in good.items()},st('C:/G2')); a.close()
for n in('setup','attack','a_every','home','b_every','c_pclost','c_restore','locked','german'):
    step(n,globals()[n])
    if n not in('c_pclost',):
        try: T['app'].p.kill()
        except Exception: pass
