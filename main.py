from common import *
from PIL import Image; import io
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
    for i in(1,6,11): wr(B/f"Documents/{['Letters','Money','School'][i%3]}/paper {i:02}.docx",make('docx'))
    cli('scan',db,quiet=1); cli('backup',db,Red.root,Blue.root)
def ownjob():   # the person makes all photos smaller themself
    day(5)
    for p in (B/'Pictures').rglob('*.jpg'):
        im=Image.open(p); f=io.BytesIO(); im.save(f,'JPEG',quality=60); im.close(); p.write_bytes(f.getvalue())
    T['good']=mine()
    a=App(db,wait=6); T['app']=a; settle(a); a.shot('o-start'); bar(a)
    a.button('Review the changed'); time.sleep(2); a.shot('o-review'); 
    for d in shown(a): dump(a,d,90)
    defaults(a,'o-rev',rules=[('changed','I changed these files myself')],maxn=4); settle(a,60); a.shot('o-mine'); bar(a)
    a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'o-bk'); settle(a,90); a.shot('o-backedup'); bar(a); a.close()
def later():
    day(30); wr(B/'Documents/Letters/new.docx',make('docx')); p=B/'Documents/Money/paper 01.docx'; wr(p,make('docx')); T['good']=mine()
    a=App(db,wait=6); T['app']=a; settle(a); a.shot('o-later'); a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'o-bk2'); settle(a,90); a.shot('o-later-bk'); bar(a); a.close()
    cli('status',db)
def pclost():
    shutil.rmtree(B); os.makedirs(B); Red.unplug()
    a=App(None,wait=5); T['app']=a; settle(a)
    for d in shown(a): dump(a,d); a.keys('{ESC}')
    a.win.set_focus(); a.keys('%f'); time.sleep(.5); a.keys('r'); defaults(a,'o-rec',folder=str(B)); settle(a); a.shot('o-rec-end'); bar(a); top(a)
def restore():
    a=T['app']; a.win.set_focus(); a.keys('^6'); time.sleep(1.5); a.shot('o-restoretab')
    a.button('Restore everything'); defaults(a,'o-every',folder='C:\\Back'); settle(a); a.shot('o-every-end'); bar(a)
    compare('own big job, PC lost, Restore everything with defaults',T['good'],st('C:/Back')); a.close()
    c,o=cli('restore',db,'C:/B2'); compare('cli plain',T['good'],st('C:/B2'))
for n in('setup','ownjob','later','pclost','restore'):
    step(n,globals()[n])
    try:
        if n!='pclost': T['app'].p.kill()
    except Exception: pass
