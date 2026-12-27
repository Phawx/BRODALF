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

def tab_restore(s,n,first,dest):
    """Restore tab > Restore everything; answers the questions named in first, then takes the folder and the defaults"""
    app=App(s.DB); time.sleep(5); show(app,n+'0')
    for i in range(3):
        if not tops(app): break
        app.keys('{ESC}'); time.sleep(1.5)
    app.keys('^6'); time.sleep(1); app.button('Restore everything'); time.sleep(3); show(app,n+'1')
    for i in range(9):
        ts=tops(app)
        if not ts: break
        if any('Choose the folder' in t.window_text() or 'Choose where' in t.window_text() for t in ts):
            os.makedirs(dest,exist_ok=True); app.keys('%d'); time.sleep(.5); app.keys(str(dest)+'{ENTER}'); time.sleep(1.5); press(app,'Select Folder') or press(app,'Choose this folder')
        elif first and press(app,first[0]): first=first[1:]
        elif not (press(app,'Into another folder') or press(app,'In einen anderen Ordner')): app.keys('{ENTER}')
        time.sleep(3); show(app,f'{n}2_{i}')
    time.sleep(4); show(app,n+'9'); print(app.texts()[-3500:]); return app
def skip_recover(n):
    s=S(n,fs2='ntfs',mb=600)
    for i in range(12): w(s.D/f'Videos/wedding{i}.mov',R.randbytes(50000))
    cli('backup',s.DB,'Red','Blue','--scan',quiet=True); cli('skip',s.DB,'--root','Documents','--add','/Videos/',quiet=True); cli('backup',s.DB,'Red','Blue','--scan')
    return s
def skipA():
    n='A'; s=skip_recover(n); T=tree(s.D); shutil.rmtree(lp(s.D)); os.remove(s.DB); cli('recover',s.red.root,s.blue.root,s.DB,quiet=True)
    app=App(s.DB); time.sleep(4); show(app,n+'0'); press(app,'Restore it from'); time.sleep(3); show(app,n+'1'); walk(app,n+'2',8); time.sleep(4); show(app,n+'9')
    diff(T,tree(s.D) if s.D.exists() else {},'open dialog > Restore it from my backup drives')
    try: app.button('1 warning')
    except Exception as e: print(e)
    time.sleep(1); app.keys('^1'); time.sleep(1); show(app,n+'10'); print(app.texts()[-3000:]); app.menu('Tools->Restore deleted files...'); time.sleep(2); show(app,n+'11'); app.p.kill(); app.p.wait()
    cli('deleted',s.DB); cli('status',s.DB,'Red'); cli('scan',s.DB); shutil.rmtree(lp(s.D/'Videos')); cli('scan',s.DB); cli('deleted',s.DB); cli('restore-plan',s.DB)
    app=App(s.DB); time.sleep(5); show(app,n+'12'); app.p.kill(); app.p.wait(); s.end()
def skipB():
    n='B'; s=skip_recover(n); T=tree(s.D); shutil.rmtree(lp(s.D)); os.remove(s.DB); cli('recover',s.red.root,s.blue.root,s.DB,quiet=True)
    app=tab_restore(s,n,[],s.b/'gr'); app.p.kill(); app.p.wait(); g=tree(s.b/'gr'); diff({'Documents/'.replace('/',chr(92))+k:v for k,v in T.items()},g,'Restore everything, defaults')
    app=tab_restore(s,n+'x',['Only the files that are backed up'],s.b/'gx'); app.p.kill(); app.p.wait(); g=tree(s.b/'gx'); print('WITHOUT',len(g),[f for f in g if 'wedding' in f]); s.end()
def waves():
    s=S('W',fs2='ntfs',mb=600)
    for i in range(140): w(s.D/f'Pics/p{i}.jpg',R.randbytes(9000))
    cli('backup',s.DB,'Red','Blue','--scan'); T=tree(s.D); fs=sorted(T); R.shuffle(fs)
    def enc(L):
        for f in L: p=s.D/f; n=p.stat().st_size; p.unlink(); Path(str(p)+'.locked').write_bytes(R.randbytes(n+40))
    enc(fs[:25]); time.sleep(2); cli('backup',s.DB,'Red','--scan'); time.sleep(3)
    enc(fs[25:190]); cli('backup',s.DB,'Red','--scan'); 
    rc,o=cli('backup',s.DB,'Red','--accept-changes'); import re; b=re.findall('--before "([^"]+)"',o); print('PRINTED',b)
    for i,x in enumerate(b): cli('restore',s.DB,s.b/f'r{i}','--before',x); g=tree(s.b/f'r{i}'); diff(T,g,'printed command '+x)
    app=tab_restore(s,'W',[],s.b/'gw'); app.p.kill(); app.p.wait()
    app=App(s.DB); time.sleep(3)

    app.p.kill(); app.p.wait()
    g=tree(s.b/'gw'); have=set(g.values()); print('WINDOW gave files',len(g),'originals not given back',len([f for f in T if T[f] not in have]),'locked',len([f for f in g if f.endswith('.locked')]))
    app=tab_restore(s,'V',['Restore everything as it was before'],s.b/'gv'); app.p.kill(); app.p.wait(); s.end()
def small():
    """8 files go first, under what counts, then most: the question before going back"""
    s=S('U',fs2='ntfs',mb=600)
    for i in range(140): w(s.D/f'Pics/p{i}.jpg',R.randbytes(9000))
    cli('backup',s.DB,'Red','Blue','--scan',quiet=True); T=tree(s.D); fs=sorted(T); R.shuffle(fs)
    def enc(L):
        for f in L: p=s.D/f; n=p.stat().st_size; p.unlink(); Path(str(p)+'.locked').write_bytes(R.randbytes(n+40))
    enc(fs[:8]); time.sleep(2); cli('backup',s.DB,'Red','--scan',quiet=True); time.sleep(3); enc(fs[8:150]); cli('backup',s.DB,'Red','--scan',quiet=True); cli('backup',s.DB,'Red','--accept-changes')
    app=tab_restore(s,'U',[],s.b/'gu'); app.p.kill(); app.p.wait(); g=tree(s.b/'gu'); have=set(g.values()); print('KEPT DATE: not given back',len([f for f in T if T[f] not in have]))
    app=tab_restore(s,'Ux',['Restore everything as it was before','As it was before'],s.b/'gu2'); app.p.kill(); app.p.wait(); s.end()
def german():
    import winreg
    s=skip_recover('G'); T=tree(s.D); app=App(s.DB); time.sleep(4)
    app.p.kill(); app.p.wait(); import re; key=re.search(r'REG_KEY L?"([^"]+)"',open(str(HERE/'regkey.txt')).read())[1].replace(chr(92)*2,chr(92)); print(key); winreg.SetValueEx(winreg.CreateKey(winreg.HKEY_CURRENT_USER,key),'Language',0,winreg.REG_SZ,'de')
    app=App(s.DB); time.sleep(5); show(app,'G1'); app.keys('^6'); time.sleep(1); app.button('Alles wiederherstellen'); time.sleep(3); show(app,'G2'); app.keys('{ENTER}'); time.sleep(2); show(app,'G3'); app.keys('{ENTER}'); time.sleep(5); show(app,'G4'); shutil.rmtree(lp(s.D/'Videos')); app.keys('{F5}'); time.sleep(5); show(app,'G5'); app.menu('Extras->Gelöschte Dateien wiederherstellen...'); time.sleep(2); show(app,'G6'); app.p.kill(); app.p.wait(); s.end()
for f in (german,small): step(f)
