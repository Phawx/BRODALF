from common import *
B=HOME; T={}
def setup():
    ps("Set-Service w32time -StartupType Disabled; Stop-Service w32time"); day(-40)
    fresh(B); global db; db=B/'my.brodalf'
    global Red,Blue,Green
    Red=Drive('Red',mb=2500); Blue=Drive('Blue',mb=2500); Green=Drive('Green',mb=2500)
    cli('new',db,B/'Documents',B/'Pictures',quiet=1); cli('scan',db)
    for d,n in((Red,'Red'),(Blue,'Blue'),(Green,'Green')): cli('drive',db,d.root,n,'--new',quiet=1); cli('backup',db,d.root,quiet=1)
    Green.unplug()
    for w in range(4):
        day(6)
        wr(B/f'Documents/Letters/new {w}.docx',make('docx')); wr(B/f'Pictures/2024/trip {w}.jpg',make('jpg'))
        wr(B/'Documents/Money/paper 01.docx',make('docx')); 
        if w==1: os.remove(B/'Pictures/2018/IMG_0003.jpg')
        if w==2: os.rename(B/'Pictures/2019',B/'Pictures/Italy')
        cli('scan',db,quiet=1); cli('backup',db,(Red,Blue)[w%2].root,quiet=1)
    T['good']={k:v for k,v in st(B).items() if 'brodalf' not in k}; cli('status',db)
def attack():
    day(3); n=0
    r=random.Random(3)
    for k in list(T['good']):
        if r.random()<.8:
            p=B/k; p.write_bytes(r.randbytes(p.stat().st_size)); n+=1
    print('overwritten with noise:',n,'of',len(T['good'])); T['bad']={k:v for k,v in st(B).items() if 'brodalf' not in k}
def look():
    a=App(db,wait=5); T['app']=a; settle(a); a.shot('a-start'); top(a); dump(a,a.win,80)
    for d in shown(a): print('dialog at start',d.window_text()); dump(a,d)
def bigbtn():
    a=T['app']; print(a.menus()); 
def restore_tab():
    a=T['app']; a.menu('View->Restore') if 0 else None
    a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.shot('a-restoretab'); top(a)
    a.button('Restore everything'); defaults(a,'a-every',folder='C:\\Restored'); settle(a); a.shot('a-every-end'); top(a)
    g=st('C:/Restored'); compare('attack in place, Restore everything, defaults',T['good'],g)
def restore_changed():
    a=T['app']; a.button('Restore the changed'); defaults(a,'a-chg',folder='C:\\Restored2'); settle(a); a.shot('a-chg-end'); top(a)
    g=st('C:/Restored2'); compare('Restore the changed',{k:v for k,v in T['good'].items() if T['bad'][k]!=v},g)
def printed():
    c,o=cli('restore',db,'C:/R3'); compare('cli plain',T['good'],st('C:/R3'))
    cli('restore',db,'C:/R4','--before-change'); compare('cli before-change',T['good'],st('C:/R4'))
    cli('scan',db); cli('backup',db,Red.root); cli('need',db)
def pclost():
    T['app'].close(); shutil.rmtree(B); os.makedirs(B)
    a=App(None,wait=4); T['app']=a; a.shot('p-start'); top(a); dump(a,a.win,40)
    for d in shown(a): dump(a,d)
    a.menu('File->Recover the database from a backup drive...'); defaults(a,'p-rec',folder=str(B)); settle(a); a.shot('p-rec-end'); top(a); dump(a,a.win,80)
for n,f in list(globals().items()):
    if n in('setup','attack','look','bigbtn','restore_tab','restore_changed','printed','pclost'): step(n,f)
try: T['app'].p.kill()
except Exception: pass
