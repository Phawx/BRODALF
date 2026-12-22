from lab import *
import random, traceback, hashlib, re, shutil
P={'BRODALF_PASSPHRASE':'win pass phrase 1'}
def step(f):
    print('\n######',f.__name__,time.strftime('%X'))
    try: f()
    except Exception: traceback.print_exc()
W=Path('C:/w'); W.mkdir(exist_ok=True); DB='C:/w/my.brodalf'; random.seed(3)
def tree(d): return {str(p.relative_to(d)):hashlib.sha256(p.read_bytes()).hexdigest() for p in Path(d).rglob('*') if p.is_file()}
def killed(args,t):
    p=subprocess.Popen([CLI,*args],env={**os.environ,**P},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(t); f=p.poll(); p.kill(); o=p.communicate()[0].decode('utf8','replace'); print('--- killed',args[0],t,'ended before:',f,o[-200:])
def setup():
    global A,Bx
    for i in range(300):
        p=W/'docs'/f's{i%5}'; p.mkdir(parents=True,exist_ok=True); (p/f'text{i}.txt').write_text('compressible words %d\n'%i*9000)
    A=Drive('Amber',fs='ntfs',mb=1500); Bx=Drive('Birch',fs='fat32',mb=1500)
    cli('new',DB,'C:/w/docs',quiet=True); cli('passphrase',DB,env={'BRODALF_NEW_PASSPHRASE':'win pass phrase 1'},quiet=True); cli('drive',DB,A.root,'Amber',env=P,quiet=True)
    for t in (.03,.08,.15,.25): killed(['drive',DB,Bx.root,'Birch','--encrypt'],t); cli('status',DB,'Birch',env=P); print(os.listdir(Bx.root))
    cli('drive',DB,Bx.root,'Birch','--encrypt',env=P); cli('backup',DB,'--plugged','--scan',env=P)
step(setup)
def comp():
    for t in (.2,.5): killed(['compress',DB,'Amber','on'],t); cli('compress',DB,'Amber',env=P); cli('check',DB,'Amber',env=P)
    cli('compress',DB,'Amber','on',env=P); killed(['compress',DB,'Amber','off'],.3); cli('status',DB,'Amber',env=P); cli('check',DB,'Amber',env=P)

def fatkill():
    for i in range(6):
        (W/'docs'/f'big{i}.bin').write_bytes(random.randbytes(40_000_000)); killed(['backup',DB,'Birch','--scan'],.4+.15*i); rc,o=cli('check',DB,'Birch',env=P,quiet=True); print(rc,o[-250:])
    cli('backup',DB,'--plugged',env=P); cli('check',DB,'Birch',env=P); cli('restore',DB,'C:/w/out','--drive','Birch',env=P); print('equal',tree('C:/w/out')==tree('C:/w/docs')); shutil.rmtree('C:/w/out')

def fz():
    b0=Path(DB).read_bytes(); n=0
    for i in range(120):
        b=bytearray(b0); m=i%4
        if m==0: b=b[:random.randrange(len(b))]
        elif m==1: b[random.randrange(16,len(b))]^=1<<random.randrange(8)
        elif m==2: j=random.randrange(len(b)); b[j:j+512]=bytes(len(b[j:j+512]))
        else: b[random.randrange(9)]^=1<<random.randrange(8)
        Path('C:/w/f.brodalf').write_bytes(b); rc,o=cli('status','C:/w/f.brodalf',env=P,quiet=True); n+=1
        if rc not in (0,1) or rc==0 and m!=3: print('ODD',i,m,rc,o[:300])
    print('fuzzed',n)

def guikill():
    (W/'docs'/'g.bin').write_bytes(os.urandom(300_000_000))
    app=App(DB); time.sleep(4); app.shot('k0'); 
    try: app.menu('Tools->Back up to every plugged-in drive')
    except Exception as e: print(e)
    time.sleep(1.5); app.keys('win pass phrase 1{ENTER}'); time.sleep(1.2); app.shot('k1'); [print(app.texts(d)) for d in app.dialogs()]; app.p.kill(); time.sleep(1)
    print([str(p.relative_to(A.root)) for p in Path(A.root).rglob('*tmp')],[str(p.relative_to(Bx.root)) for p in Path(Bx.root).rglob('*tmp')], os.listdir('C:/w'))
    a2=App(DB); time.sleep(4); a2.shot('k2'); [print(a2.texts(d)) for d in a2.dialogs()]; print(a2.texts()[-1500:]); a2.p.kill(); time.sleep(.5)
    cli('status',DB,env=P); cli('backup',DB,'--plugged',env=P); cli('check',DB,'Amber',env=P); cli('check',DB,'Birch',env=P)
    print([str(p) for p in Path(os.environ['TEMP']).glob('*rodalf*')])
step(guikill)
def oldpassgui():
    Bx.unplug(); cli('passphrase',DB,env={**P,'BRODALF_NEW_PASSPHRASE':'brand new pass 2'}); app=App(DB); time.sleep(3); app.keys('^3'); time.sleep(1)
    lv=[c for c in app.win.descendants(class_name='SysListView32') if c.is_visible()]
    try: app.menu('Tools->Backup drives and extra places->Birch->Where it stands, name, where it is kept, hardware details...')
    except Exception as e: print(e)
    time.sleep(2); app.shot('birch-details'); [print(app.texts(d)) for d in app.dialogs()]; app.p.kill(); Bx.plug()
    cli('recover',Bx.root,'C:/w/n.brodalf',env={'BRODALF_PASSPHRASE':'brand new pass 2'})

