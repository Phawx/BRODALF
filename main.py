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
def a_every():
    a=App(db,wait=6); T['app']=a; settle(a); a.win.set_focus(); a.keys('^6'); time.sleep(1.5)
    a.button('Restore everything'); defaults(a,'a-every',folder='C:\\Restored'); settle(a); a.shot('a-every-end'); bar(a)
    compare('attack not backed up, Restore everything, defaults',T['good'],st('C:/Restored')); a.close()
def cli_home():
    c,o=cli('restore',db,'C:/R4','--before-change'); compare('cli before-change',T['good'],st('C:/R4'))
    for d in('Documents','Pictures'): shutil.rmtree(B/d); shutil.copytree(f'C:/R4/{d}',B/d)
    compare('PC put right',T['good'],mine())
def b_after():
    day(1); a=App(db,wait=6); T['app']=a; settle(a); a.shot('b-start'); bar(a)
    a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'b-bk'); settle(a,90); a.shot('b-backedup'); bar(a); a.close()
    day(30); wr(B/'Documents/Letters/new.docx',make('docx')); T['good']=mine()
    a=App(db,wait=6); T['app']=a; settle(a); a.shot('b-30days'); a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'b-bk2'); settle(a,90); a.shot('b-30days-bk'); bar(a)
def b_every():
    a=T['app']; a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.shot('b-restoretab')
    a.button('Restore everything'); defaults(a,'b-every',folder='C:\\Later'); settle(a); a.shot('b-every-end'); bar(a)
    compare('a month after all was put right: Restore everything, defaults',T['good'],st('C:/Later')); a.close()
    cli('status',db); c,o=cli('restore',db,'C:/L2'); compare('cli plain then',T['good'],st('C:/L2')); cli('restore',db,'C:/L3','--changed'); compare('cli --changed then',T['good'],st('C:/L3'))
def c_pclost():
    shutil.rmtree(B); os.makedirs(B)
    a=App(None,wait=5); T['app']=a; settle(a); a.shot('c-start')
    for d in shown(a): dump(a,d); a.keys('{ESC}')
    a.win.set_focus(); a.keys('%f'); time.sleep(.5); a.keys('r'); defaults(a,'c-rec',folder=str(B)); settle(a); a.shot('c-rec-end'); bar(a)
    print('files after recover:',len(mine()), os.listdir(B))
def c_restore():
    a=T['app']; a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.shot('c-restoretab')
    a.button('Restore everything'); defaults(a,'c-every',folder=str(B)); settle(a); a.shot('c-every-end'); bar(a)
    print(os.listdir(B)); compare('PC lost, all put back with defaults',T['good'],mine()); a.close(); cli('status',db)
for n in('setup','attack','a_every','cli_home','b_after','b_every','c_pclost','c_restore'):
    step(n,globals()[n])
    if n in('a_every','b_every','c_restore'):
        try: T['app'].p.kill()
        except Exception: pass
