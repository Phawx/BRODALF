from common import *
B=HOME; T={}; db=B/'my.brodalf'
def mine(b=None): return {k:v for k,v in st(b or B).items() if 'brodalf' not in k}
def setup():
    ps("Set-Service w32time -StartupType Disabled; Stop-Service w32time"); day(-60)
    fresh(B,45,60)
    global Red,Blue
    Red=Drive('Red',mb=2500); Blue=Drive('Blue',mb=2500)
    cli('new',db,B/'Documents',B/'Pictures',quiet=1); cli('scan',db,quiet=1)
    for d,n in((Red,'Red'),(Blue,'Blue')): cli('drive',db,d.root,n,'--new',quiet=1); cli('backup',db,d.root,quiet=1)
    day(20); T['good']=mine()
def attack():
    r=random.Random(8); n=0; T['hit']=[]
    for k in T['good']:
        if r.random()<.5: p=B/k; p.write_bytes(r.randbytes(p.stat().st_size)); n+=1; T['hit'].append(k)
    print('overwritten with noise:',n,'of',len(T['good']))
def start(db_=db):
    a=App(db_,wait=6); T['app']=a; settle(a); return a
def tab6(a): a.win.set_focus(); a.keys('^6'); time.sleep(1.5)
def only_changed():
    a=start(); tab6(a); a.shot('o-tab')
    a.button('Restore the changed files'); defaults(a,'o-only',folder='C:\\Only'); settle(a); a.shot('o-only-end'); bar(a)
    compare('only the changed files',{k:T['good'][k] for k in T['hit']},st('C:/Only')); a.close()
def undone_in_window():
    # everything into a new folder, put back by hand, then the window itself scans
    a=start(); tab6(a); a.button('Restore everything'); defaults(a,'u-every',folder='C:\\All'); settle(a); a.shot('u-every-end'); bar(a)
    compare('Restore everything',T['good'],st('C:/All'))
    for d in('Documents','Pictures'): shutil.rmtree(B/d); shutil.copytree(f'C:/All/{d}',B/d)
    a.menu('Tools->Scan for changes'); settle(a,60); a.shot('u-scan-end'); bar(a); top(a)
    a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'u-bk',maxn=4); settle(a,60); a.shot('u-bk-end'); bar(a); a.close()
    day(9); p=B/'Documents/Letters/paper 03.pdf'; p.write_bytes(make('pdf')); T['good']=mine()
    a=start(); a.menu('Tools->Back up to every plugged-in drive'); defaults(a,'u-bk2',maxn=4); settle(a,60); a.shot('u-later'); bar(a)
    tab6(a); a.button('Restore everything'); defaults(a,'u-later-every',folder='C:\\All2'); settle(a); a.shot('u-later-every-end'); bar(a)
    compare('later: Restore everything',T['good'],st('C:/All2')); a.close()
def forget():
    day(5); gone=[k for k in T['good'] if '/Money/' in k][:5]
    for k in gone: (B/k).unlink()
    cli('scan',db)
    a=start(); a.menu('Tools->Restore deleted files...'); time.sleep(2); w=shown(a)[0]; a.shot('f-list'); dump(a,w)
    lv=[c for c in w.descendants(class_name='SysListView32')][0]; lv.set_focus(); a.keys('^a'); a.shot('f-sel')
    b=[c for c in w.descendants(class_name='Button') if c.window_text().replace('&','').startswith('Forget')][0]; b.click(); time.sleep(2); a.shot('f-question')
    for x in shown(a): dump(a,x)
    a.keys('{ESC}'); a.keys('{ESC}'); a.close()
    cli('deleted-forget',db,'--all','--yes'); cli('backup',db,Red.root,Blue.root,quiet=1); T['now']=mine(); day(9)
    # an attack that one drive took, so that the window offers a date
    r=random.Random(3); ks=[k for k in T['now']]
    for w_ in range(3):
        for k in ks[w_*12:w_*12+12]: (B/k).write_bytes(r.randbytes(5000))
        cli('scan',db,quiet=1); cli('backup',db,Red.root,quiet=1); day(1)
    a=start(); tab6(a); a.button('Restore everything'); defaults(a,'f-date',folder='C:\\Date',rules=[('Restore everything as it was before','Restore everything as it was before')]); settle(a); a.shot('f-date-end'); bar(a); a.close()
def folder():
    # one folder of the Files tab, with an alarm that waits
    global S; S=Path('C:/Users/Public/Cleo'); D=S/'Papers'; db2=S/'cleo.brodalf'; T['db2']=db2
    for i in range(80): wr(D/['One','Two'][i%2]/f'p {i:02}.txt',make('txt'))
    W=Drive('White',mb=2500); cli('new',db2,D,quiet=1); cli('scan',db2,quiet=1); cli('drive',db2,W.root,'White','--new',quiet=1); cli('backup',db2,W.root,quiet=1); day(3)
    good=mine(S)
    for k in sorted(good)[:44]: p=S/k; b=os.urandom(5000); p.unlink(); Path(str(p)+'.zz1').write_bytes(b)
    cli('scan',db2)
    a=start(db2); a.win.set_focus(); a.keys('^2'); time.sleep(1); a.shot('d-files')
    t=[c for c in a.win.descendants(class_name='SysTreeView32') if c.is_visible()][0]; t.set_focus()
    a.keys('{HOME}'); a.keys('{RIGHT}'); a.keys('{RIGHT}'); a.keys('{DOWN}'); time.sleep(1); a.shot('d-picked'); tab6(a)
    a.button('Restore selected') ; defaults(a,'d-sel',folder='C:\\Sel'); settle(a); a.shot('d-sel-end'); bar(a)
    got=st('C:/Sel'); print('SEL',len(got),sorted(got)[:4]); print('all right:',set(got.values())<=set(good.values()))
    tab6(a); a.button('Restore everything'); defaults(a,'d-all',folder='C:\\Every'); settle(a); a.shot('d-all-end'); compare('renamed, everything',{k.split('/',1)[1]:v for k,v in good.items()},st('C:/Every')); a.close()
for n in('setup','attack','only_changed','undone_in_window','forget','folder'):
    step(n,globals()[n])
    try: T['app'].p.kill()
    except Exception: pass
