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
    app=App(s.DB); time.sleep(5); show(app,'W0'); app.keys('^6'); time.sleep(1); app.button('Restore everything'); time.sleep(2); show(app,'W1')
    for i in range(5):
        ts=tops(app)
        if not ts: break
        if 'Choose the folder' in ts[0].window_text() or any('Choose the folder' in t.window_text() for t in ts): os.makedirs(s.b/'gw',exist_ok=True); app.keys('%d'); app.keys(str(s.b/'gw')+'{ENTER}'); time.sleep(1); press(app,'Choose this folder') 
        elif not (press(app,'As they were') or press(app,'Restore them as they were') or press(app,'Into another folder')): app.keys('{ENTER}')
        time.sleep(2.5); show(app,f'W2_{i}')
    time.sleep(3); show(app,'W9'); print(app.texts()[-2500:]); app.p.kill(); app.p.wait()
    if (s.b/'gw').exists():
        g=tree(s.b/'gw'); have=set(g.values()); print('WINDOW gave files',len(g),'originals not given back',len([f for f in T if T[f] not in have]),'locked',len([f for f in g if f.endswith('.locked')]))
    s.end()
for f in (waves,): step(f)
