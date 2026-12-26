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

def forget_dup():
    s=S('G',fs2='ntfs',mb=600); w(s.D/'Inbox/scan0001.pdf','the only scan of the contract'); cli('backup',s.DB,'Red','Blue','--scan',quiet=True)
    os.makedirs(s.D/'Contracts'); shutil.copy2(s.D/'Inbox/scan0001.pdf',s.D/'Contracts/house.pdf'); cli('scan',s.DB); os.remove(s.D/'Inbox/scan0001.pdf'); cli('scan',s.DB); cli('restore-plan',s.DB,'--path','Documents/Contracts/house.pdf','--dest',s.b/'x')
    cli('deleted-forget',s.DB,'--all','--yes'); os.remove(s.D/'Contracts/house.pdf'); cli('restore',s.DB,s.D); print('back?',(s.D/'Contracts/house.pdf').exists(),[str(q) for q in Path(s.red.root).rglob('scan0001.pdf')]); s.end()
def forget_alarm():
    s=S('H',fs2='ntfs',mb=600)
    T=tree(s.D)
    for f in list(T)[:50]:
        p=s.D/f; b=p.read_bytes(); p.unlink(); Path(str(p)+'.locked').write_bytes(R.randbytes(len(b)))
    for f in list(T)[50:]: 
        p=s.D/f; p.write_bytes(p.read_bytes()+b'x') if f.endswith('9.docx') else None
    cli('scan',s.DB)
    app=App(s.DB); time.sleep(6); show(app,'H0')
    for i in range(4):
        if not tops(app): break
        app.keys('{ESC}'); time.sleep(1.5); show(app,f'H1_{i}')
    app.menu('Tools->Restore deleted files...'); time.sleep(2); show(app,'H2'); 
    app.keys('^a'); time.sleep(.5)
    try:
        d=[x for x in tops(app) if x.window_text()=='Deleted files'][0]
        for c in d.descendants(class_name='SysListView32'): c.set_focus(); app.keys('^a')
        print(press(app,'Forget selected')); time.sleep(1); show(app,'H3')
        app.keys('{TAB}'); app.keys('{SPACE}'); time.sleep(.5); app.shot('H3b'); app.keys('{TAB}'); app.shot('H3c'); app.keys('{ENTER}'); time.sleep(2); show(app,'H4'); app.keys('{ESC}'); time.sleep(2); app.keys('^1'); time.sleep(2); app.shot('H5'); print(app.texts()[-2500:])
    except Exception: print(traceback.format_exc())
    app.p.kill(); app.p.wait(); rc,o=cli('changed',s.DB)
    if 'gone' in o: print('WINDOW DID NOT FORGET; command line'); cli('deleted-forget',s.DB,'--all','--yes'); cli('changed',s.DB)
    cli('need',s.DB); cli('restore',s.DB,s.b/'o','--changed'); cli('backup',s.DB,'Red'); cli('restore',s.DB,s.b/'o2'); g=set(tree(s.b/'o2').values())|set(tree(s.b/'o').values() if (s.b/'o').exists() else []); print('good files nothing gave back:',len([1 for h in T.values() if h not in g])); s.end()
def skip_gone():
    s=S('I',fs2='ntfs',mb=600)
    for i in range(12): w(s.D/f'Videos/wedding{i}.mov',R.randbytes(50000))
    cli('backup',s.DB,'Red','--scan',quiet=True); cli('skip',s.DB,'--root','Documents','--add','/Videos/',quiet=True); cli('scan',s.DB); shutil.rmtree(lp(s.D/'Videos')); cli('scan',s.DB); cli('deleted',s.DB); cli('at-risk',s.DB)
    app=App(s.DB); time.sleep(5); show(app,'I0'); app.menu('Tools->Restore deleted files...'); time.sleep(2); show(app,'I1'); app.p.kill(); app.p.wait(); s.end()
for f in (forget_alarm,): step(f)
