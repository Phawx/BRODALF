from com import *
R=random.Random(4)
class S:
    def __init__(s,n,mb=1500,fs2='exfat'):
        s.b=Path('C:/lab')/n; s.D=s.b/'Documents'; s.DB=s.b/'my.brodalf'
        for i in range(60): w(s.D/f'Work{i%6}/report {i}.docx',R.randbytes(R.randint(100,60000)))
        s.red=Drive('Red'+n,mb=mb); s.blue=Drive('Blue'+n,fs=fs2,mb=mb)
        cli('new',s.DB,s.D,quiet=True); cli('drive',s.DB,s.red.root,'Red',quiet=True); cli('drive',s.DB,s.blue.root,'Blue',quiet=True); cli('backup',s.DB,'Red','Blue','--scan')
    def end(s):
        for d in (s.red,s.blue):
            try: d.delete()
            except Exception as e: print(e)
def tops(app):
    from pywinauto import Application
    a=Application(backend='win32').connect(process=app.p.pid)
    return [x for x in a.windows() if x.is_visible() and x.handle!=app.win.handle]
def show(app,n):
    app.shot(n)
    for x in tops(app):
        print('DIALOG',repr(x.window_text()),x.class_name())
        try: print('\n'.join('   '+repr(c.window_text())[:1500] for c in x.descendants() if c.is_visible() and c.window_text().strip()))
        except Exception as e: print(e)
        if x.class_name()=='#32770':
            try:
                u=app.uia(x); print('   UIA', [ (e.element_info.control_type,e.window_text()[:900]) for e in u.descendants() if e.window_text().strip()][:30])
            except Exception as e: print('uia',e)
def press(app,txt):
    for x in reversed(tops(app)):
        try:
            for e in app.uia(x).descendants():
                if e.element_info.control_type in('Button','Hyperlink') and e.window_text().replace('&','').startswith(txt): e.click_input(); time.sleep(1); return True
        except Exception as ex: print('press',ex)
    print('NO BUTTON',txt); return False
def skip():
    s=S('A')
    for i in range(12): w(s.D/f'Videos/wedding{i}.mov',R.randbytes(50000))
    cli('backup',s.DB,'Red','Blue','--scan'); cli('skip',s.DB,'--root','Documents','--add','/Videos/',quiet=True); cli('backup',s.DB,'Red','Blue','--scan')
    T=tree(s.D); shutil.rmtree(lp(s.D)); os.remove(s.DB); cli('recover',s.red.root,s.blue.root,s.DB); cli('restore-plan',s.DB); cli('restore',s.DB,s.b/'cli-restored'); diff(T,tree(s.b/'cli-restored'),'skip, command line')
    app=App(s.DB); time.sleep(4); show(app,'skip1')
    app.keys('{ESC}'); time.sleep(1); show(app,'skip1b')
    app.keys('^6'); time.sleep(1); app.button('Restore everything'); time.sleep(2); show(app,'skip2')
    return s,app,T
def skip_all():
    s,app,T=skip()
    # go through: accept default buttons, typing a folder where a picker comes
    os.makedirs(s.b/'gui-restored',exist_ok=True)
    for i in range(6):
        ts=tops(app)
        if not ts: break
        t=ts[-1]; names=[c.window_text() for c in t.descendants()]
        if any('Folder' in (c or '') and ':' in c for c in names) or 'Select Folder' in names:
            app.keys('%d') ; app.keys(str(s.b/'gui-restored')+'{ENTER}'); time.sleep(1); 
            press(app,'Select Folder') or app.keys('{ENTER}')
        else: app.keys('{ENTER}')
        time.sleep(2.5); show(app,f'skip3_{i}')
    time.sleep(3); show(app,'skip9'); print(app.texts()[-3500:]); diff(T,tree(s.b/'gui-restored'),'skip, window'); print('orig place',len(tree(s.D)) if s.D.exists() else 'none'); app.close(); s.end()
def yank():
    s=S('B',mb=2600,fs2='ntfs')
    for i in range(60): w(s.b/'Big'/f'v{i}.bin',R.randbytes(1)*1000+R.randbytes(24000000))
    cli('add',s.DB,s.b/'Big'); cli('backup',s.DB,'Red','Blue','--scan'); tb=tree(s.b/'Big')
    def pull(d,t): time.sleep(t); d.unplug(); print('PULLED',d.label)
    s.blue.unplug()
    for k,(t0) in enumerate((.8,1.6)):
        t=threading.Thread(target=pull,args=(s.red,t0)); t.start(); o=f'C:/lab/yk{k}'; cli('restore',s.DB,o,'--root','Big'); t.join(); diff(tb,tree(o),'source pulled')
        s.blue.plug(); cli('restore',s.DB,o,'--root','Big'); diff(tb,tree(o),'gone on with Blue'); s.blue.unplug(); s.red.plug(); shutil.rmtree(o)
    for k in range(2):
        dst=Drive('Dest%d'%k,mb=2000); t=threading.Thread(target=pull,args=(dst,1.0+k)); t.start(); cli('restore',s.DB,dst.root+'r','--root','Big'); t.join(); dst.plug(); diff(tb,tree(dst.root+'r'),'dest pulled'); cli('restore',s.DB,dst.root+'r','--root','Big'); diff(tb,tree(dst.root+'r'),'dest gone on with'); print([x for x in tree(dst.root) if 'tmp' in x]); dst.delete()
    # full place
    tiny=Drive('Tiny',mb=400); cli('restore',s.DB,tiny.root+'r','--root','Big'); diff(tb,tree(tiny.root+'r'),'full place'); cli('restore',s.DB,tiny.root+'r','--root','Big'); tiny.delete()
    # kill in the middle of restore into original with newer work
    for f in list(tb)[:40]: os.remove(s.b/'Big'/f)
    w(s.b/'Big'/'newer.bin','newer'); w(s.b/'Big'/list(tb)[45],'NEWER WORK'); b4=tree(s.b/'Big')
    p=subprocess.Popen([CLI,'restore',str(s.DB),str(s.b/'Big'),'--root','Big']); time.sleep(1.2); p.kill(); p.wait(); a=tree(s.b/'Big'); diff(b4,a,'after kill, original'); print('tmp',[x for x in a if 'tmp' in x])
    cli('scan',s.DB); cli('need',s.DB); cli('restore',s.DB,s.b/'Big','--root','Big'); a=tree(s.b/'Big'); diff({**tb,**b4},a,'restore finished'); s.end()
def names():
    s=S('C',fs2='ntfs',mb=600)
    os.remove(s.D/'Work0/report 0.docx'); cli('scan',s.DB,quiet=True); w(s.D/'Work0/REPORT 0.docx','case twin, other contents')
    for n in ('aux.txt','trailing dot.','trailing space ','con'): w(str(s.D)+'\\odd\\'+n,'odd '+n)
    w(s.D/'ads.txt','main'); open(str(s.D/'ads.txt')+':stream','w').write('x')
    ps(f'cmd /c mklink /J "{s.D}\\junc" C:\\Windows\\Temp')
    cli('backup',s.DB,'Red','Blue','--scan'); T={k:v for k,v in tree(s.D).items() if not k.startswith('junc')}
    cli('restore',s.DB,s.b/'o'); diff(T,tree(s.b/'o'),'odd names'); cli('restore',s.DB,s.b/'o','--deleted'); cli('restore',s.DB,s.D,'--deleted'); diff(T,{k:v for k,v in tree(s.D).items() if not k.startswith('junc')},'odd PC')
    # locked copy on the drive
    q=next(Path(s.red.root).rglob('report 1.docx')); f=open(q,'r+b'); import msvcrt; msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,10); s.blue.unplug(); cli('restore',s.DB,s.b/'o4'); f.close(); diff(T,tree(s.b/'o4'),'locked copy'); s.blue.plug()
    # equal file locked at the destination
    f=open(s.D/'Work1/report 7.docx','r+b'); msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,10); cli('restore',s.DB,s.D); f.close()
    s.end()
def ransom_gui():
    s=S('D',fs2='ntfs',mb=600)
    for i in range(140): w(s.D/f'Pics/p{i}.jpg',R.randbytes(9000))
    cli('backup',s.DB,'Red','Blue','--scan',quiet=True); T=tree(s.D)
    def enc(root,ext,frac=1):
        for f in list(tree(root)):
            if 'catalog' in f or 'BRODALF.media' in f or R.random()>frac: continue
            p=lp(Path(root)/f); b=open(p,'rb').read(); 
            if len(b)>300_000: continue
            os.remove(p); open(p+ext,'wb').write(R.randbytes(len(b)+40))
    enc(s.D,'.locked',.05); cli('backup',s.DB,'Red','--scan')
    enc(s.D,'.locked',.95); enc(s.red.root,'.locked')
    app=App(s.DB); time.sleep(6); show(app,'ran1')
    for i in range(3):
        if not tops(app): break
        app.keys('{ESC}'); time.sleep(1.5); show(app,f'ran2_{i}')
    app.button('2 warn') if '2 warnings: show' in app.texts() else None
    app.keys('^6'); time.sleep(1); show(app,'ran3')
    try: app.button('Restore the changed files'); time.sleep(2); show(app,'ran4')
    except Exception as e: print(e)
    app.p.kill(); app.p.wait(); cli('status',s.DB); cli('restore',s.DB,s.b/'ch','--changed'); g=tree(s.b/'ch'); diff(T,g,'--changed after ransomware on PC and Red (Blue whole)'); s.end()
for f in (skip_all,yank,names,ransom_gui): step(f)
