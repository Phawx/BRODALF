from lab import *
import random, traceback, hashlib, re, shutil, signal
P={'BRODALF_PASSPHRASE':'win pass phrase 1'}; KX=re.compile(r'[2-9A-HJ-NP-Z]{5}(-[2-9A-HJ-NP-Z]{5}){5}')
def step(f):
    print('\n######',f.__name__,time.strftime('%X'))
    try: f()
    except Exception: traceback.print_exc()
W=Path('C:/w'); W.mkdir(exist_ok=True); DB='C:/w/my.brodalf'; random.seed(9)
def tree(d): return {str(p.relative_to(d)):hashlib.sha256(p.read_bytes()).hexdigest() for p in Path(d).rglob('*') if p.is_file()}
def rcli(*a,env=None,exe=None):
    r=subprocess.run([exe or CLI,*map(str,a)],env={**os.environ,**(env or {})},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); o=KX.sub('[recovery key redacted]',r.stdout.decode('utf8','replace')); print('$',*a); print(o); print('[exit',r.returncode,']\n'); return r.returncode,r.stdout.decode('utf8','replace')
def setup():
    global A,Bx
    for i in range(40):
        p=W/'docs'/f'sub{i%4}'; p.mkdir(parents=True,exist_ok=True); (p/f'LEAKNAME{i} ä.txt').write_text('LEAKTEXT %d\n'%i*300)
    (W/'pics').mkdir(exist_ok=True)
    for i in range(30): (W/'pics'/f'p{i}.bin').write_bytes(random.randbytes(6_000_000))
    A=Drive('Amber',fs='ntfs',mb=1500); Bx=Drive('Birch',fs='exfat',mb=1500)
    cli('new',DB,'C:/w/docs','C:/w/pics',quiet=True); cli('passphrase',DB,env={'BRODALF_NEW_PASSPHRASE':'win pass phrase 1'},quiet=True)
    cli('encrypt-database',DB,'on',env=P,quiet=True)
    cli('drive',DB,A.root,'Amber','--encrypt','--hide-names',env=P,quiet=True); cli('drive',DB,Bx.root,'Birch','--encrypt',env=P,quiet=True)
step(setup)
def brk():
    for args,ts in ((['backup',DB,'Amber','Birch','--scan'],[.5,1.2,2.5]),(['check',DB,'Amber'],[.3,.6]),(['restore',DB,'C:/w/out'],[.4,.8])):
        if args[0]!='backup': cli('backup',DB,'Amber','Birch','--scan',env=P,quiet=True)
        for t in ts:
            p=subprocess.Popen([CLI,*args],env={**os.environ,**P},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
            time.sleep(t); p.send_signal(signal.CTRL_BREAK_EVENT); o=p.communicate(timeout=60)[0].decode('utf8','replace'); print('---',args[0],'break at',t,'rc',p.returncode,'\n',o[-900:]); rc,o=cli('status',DB,'Amber',env=P,quiet=True); print(o[:420])
    rcli('restore',DB,'C:/w/out',env=P); src={**{'docs\\'+k:v for k,v in tree('C:/w/docs').items()},**{'pics\\'+k:v for k,v in tree('C:/w/pics').items()}}; print('equal',src==tree('C:/w/out')); shutil.rmtree('C:/w/out')
step(brk)
def pulls():
    for t in (.5,1.5):
        (W/'pics'/f'n{t}.bin').write_bytes(random.randbytes(150_000_000))
        p=subprocess.Popen([CLI,'backup',DB,'Amber','--scan'],env={**os.environ,**P},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(t); A.unplug(); print('pulled',t,p.communicate()[0].decode('utf8','replace')[-900:],p.returncode); A.plug(); rcli('status',DB,'Amber',env=P)
    rcli('backup',DB,'Amber','Birch',env=P); rcli('check',DB,'Amber',env=P)
step(pulls)
def oldpass():
    Bx.unplug(); rcli('passphrase',DB,env={**P,'BRODALF_NEW_PASSPHRASE':'brand new pass 2'}); P['BRODALF_PASSPHRASE']='brand new pass 2'
    rcli('status',DB,'Birch',env=P); rcli('drives',DB,env=P)
    app=App(DB); app.keys('brand new pass 2{ENTER}'); time.sleep(5); app.shot('g-main'); app.keys('^3'); time.sleep(1); app.shot('g-local'); app.keys('^5'); time.sleep(1); app.shot('g-enc'); print(app.texts()); print(app.menus())
    app.close(); print(app.alive()); Bx.plug()
step(oldpass)
def fatdb():
    S=Drive('Stick',fs='fat32',mb=600); D=S.root+'d.brodalf'; shutil.copy(DB,D)
    bad=0
    for i in range(14):
        cur=P['BRODALF_PASSPHRASE']; p=subprocess.Popen([CLI,'scan',D],env={**os.environ,**P},stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL); (W/'docs'/f'k{i}.txt').write_text(str(i)); time.sleep(.12+.03*i); p.kill(); p.wait(); rc,o=cli('status',D,env=P,quiet=True); 
        if rc: print('BAD',i,rc,o)
    print(os.listdir(S.root)); S.unplug(); cli('status',D,env=P); app=App(D); app.shot('g-db-gone'); [print(app.texts(d)) for d in app.dialogs()]; app.p.kill(); S.delete()
step(fatdb)
def lostpc():
    global K
    rc,o=rcli('recovery-key',DB,'--sheet','C:/w/sheet.html',env=P); K=KX.search(o).group(0)
    print(re.sub('<[^>]+>',' ',KX.sub('[recovery key redacted]',open('C:/w/sheet.html',encoding='utf8').read()))[-1500:]); os.unlink('C:/w/sheet.html')
    src={**{'docs\\'+k:v for k,v in tree('C:/w/docs').items()},**{'pics\\'+k:v for k,v in tree('C:/w/pics').items()}}
    os.rename('C:/w','C:/gone'); os.rename(os.environ['LOCALAPPDATA']+'\\BRODALF','C:/gone/appdata'); W.mkdir()
    ex=str(next(Path(A.root+'BRODALF').glob('brodalf-cli-*.exe'))); print(ex,os.listdir(A.root+'BRODALF'))
    rcli('recover',A.root,Bx.root,'C:/w/back.brodalf',env={'BRODALF_PASSPHRASE':'completely wrong'},exe=ex)
    rcli('recover',A.root,Bx.root,'C:/w/back.brodalf','--recovery-key',env={'BRODALF_RECOVERY_KEY':K.lower()},exe=ex)
    rcli('restore','C:/w/back.brodalf','C:/w/out','--recovery-key',env={'BRODALF_RECOVERY_KEY':K},exe=ex)
    got=tree('C:/w/out'); print('all back',all(got.get(k)==v for k,v in src.items() if '\\k' not in k), len(src),len(got),[k for k in src if got.get(k)!=src[k]][:20])
    for d in (os.environ['TEMP'],os.environ['LOCALAPPDATA']+'\\BRODALF','C:/w',A.root,Bx.root):
        for p in Path(d).rglob('*'):
            try:
                if p.is_file() and any(k in p.read_bytes() for k in (K.encode(),K.encode('utf-16le'),K.lower().encode())): print('KEY IN',p)
            except OSError: pass
step(lostpc)
def gui():
    g=str(next(p for p in Path(A.root+'BRODALF').glob('brodalf-*.exe') if 'cli' not in p.name)); import lab; lab.EXE=g
    app=App(None); app.shot('r1'); 
    try: app.menu('File->Recover the database from a backup drive...')
    except Exception as e: print(e); print(app.menus())
    time.sleep(3); app.shot('r2'); [print(app.texts(d)) for d in app.dialogs()]
    app.keys('{ENTER}'); time.sleep(3); app.shot('r3'); [print(app.texts(d)) for d in app.dialogs()]
    app.keys('completely wrong{ENTER}'); time.sleep(3); app.shot('r4'); [print(app.texts(d)) for d in app.dialogs()]
    app.keys('{BACKSPACE 30}brand new pass 2{ENTER}'); time.sleep(4); app.shot('r5'); [print(app.texts(d)) for d in app.dialogs()]
    app.p.kill()
step(gui)
