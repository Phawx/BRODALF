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

def folder(app,p):
    os.makedirs(p,exist_ok=True); time.sleep(1); app.keys('%d'); time.sleep(.5); app.keys(str(p)+'{ENTER}'); time.sleep(1.2); press(app,'Select Folder'); time.sleep(3)
def walk(app,n,k=6):
    for i in range(k):
        ts=tops(app)
        if not ts: break
        app.keys('{ENTER}'); time.sleep(2.5); show(app,f'{n}_{i}')
def skipA(n='A'):
    s=S(n)
    for i in range(12): w(s.D/f'Videos/wedding{i}.mov',R.randbytes(50000))
    cli('backup',s.DB,'Red','Blue','--scan',quiet=True); cli('skip',s.DB,'--root','Documents','--add','/Videos/',quiet=True); cli('backup',s.DB,'Red','Blue','--scan',quiet=True)
    T=tree(s.D); shutil.rmtree(lp(s.D)); os.remove(s.DB); cli('recover',s.red.root,s.blue.root,s.DB,quiet=True)
    app=App(s.DB); time.sleep(4); show(app,n+'0'); press(app,'Restore it from'); time.sleep(3); show(app,n+'1'); walk(app,n+'2'); time.sleep(4); show(app,n+'9')
    diff(T,tree(s.D) if s.D.exists() else {},'open dialog > Restore it from my backup drives')
    try: app.button('1 warning')
    except Exception as e: print(e)
    time.sleep(1); app.keys('^1'); time.sleep(1); show(app,n+'10'); print(app.texts()[-3000:]); app.menu('Tools->Restore deleted files...'); time.sleep(2); show(app,n+'11'); app.p.kill(); app.p.wait()
    cli('deleted',s.DB); cli('status',s.DB,'Red'); s.end()
def skipB(): skipA('B')
def dmg():
    s=S('E',fs2='ntfs',mb=600); w(s.D/'Work0/report 0.docx','newest version two'); cli('backup',s.DB,'Red','--scan'); T=tree(s.D)
    for q in Path(s.red.root).rglob('report 0.v2.docx'): q.write_bytes(b'newest versiox two')
    q=next(Path(s.red.root).rglob('report 1.docx')); q.unlink(); s.blue.unplug()
    app=App(s.DB); time.sleep(5); show(app,'E0'); app.keys('^6'); app.button('Restore everything'); time.sleep(2); show(app,'E1'); press(app,'Into another folder') ; folder(app,s.b/'gr'); show(app,'E2'); walk(app,'E3'); time.sleep(3); show(app,'E9'); print(app.texts()[-3000:]); app.close(); diff(T,tree(s.b/'gr'),'window restore, newest damaged, one copy gone, Blue away'); s.end()
def oldb():
    s=S('F',fs2='ntfs',mb=600); shutil.copy2(s.DB,s.b/'old.brodalf'); w(s.D/'Work0/report 0.docx','newest version two'); w(s.D/'added.docx','added'); cli('backup',s.DB,'Red','--scan'); T=tree(s.D)
    os.remove(s.DB); shutil.copy2(s.b/'old.brodalf',s.DB); shutil.rmtree(lp(s.D))
    app=App(s.DB); time.sleep(5); show(app,'F0'); 
    for i in range(3):
        if tops(app): app.keys('{ENTER}'); time.sleep(3); show(app,f'F1_{i}')
    app.keys('^6'); time.sleep(1); show(app,'F5'); app.close(); diff(T,tree(s.D) if s.D.exists() else {},'older database put back, PC folder gone, window with default answers'); s.end()
def ransom_gui():
    s=S('D',fs2='ntfs',mb=600)
    for i in range(140): w(s.D/f'Pics/p{i}.jpg',R.randbytes(9000))
    cli('backup',s.DB,'Red','Blue','--scan',quiet=True); T=tree(s.D)
    def enc(root,ext,frac=1):
        for f in list(tree(root)):
            if 'catalog' in f or 'System Volume' in f or 'exe' in f or 'BRODALF.media' in f or R.random()>frac: continue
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
for f in (skipA,skipB,dmg,oldb,ransom_gui): step(f)
