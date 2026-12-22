from lab import *
import random, traceback, hashlib, re, shutil, threading
P={'BRODALF_PASSPHRASE':'win pass phrase 1'}
def step(f):
    print('\n######',f.__name__); 
    try: f()
    except Exception: traceback.print_exc()
W=Path('C:/w'); W.mkdir(exist_ok=True); DB='C:/w/my.brodalf'
random.seed(7)
def tree(d): return {str(p.relative_to(d)):hashlib.sha256(p.read_bytes()).hexdigest() for p in Path(d).rglob('*') if p.is_file()}
def grepvol(path,marks,cap=1<<31):
    r={}
    with open(path,'rb') as f:
        prev=b''; off=0
        while off<cap:
            b=f.read(1<<22)
            if not b: break
            for m in marks:
                c=(prev+b).count(m); 
                if c: r[m]=r.get(m,0)+c
            prev=b[-64:]; off+=len(b)
    return r
MARKS=[b'LEAKTEXT',b'LEAKNAME','LEAKNAME'.encode('utf-16le'),'win pass'.encode('utf-16le'),b'win pass','SECRETPLACE'.encode('utf-16le'),b'SECRETPLACE']
def temps():
    r=[]
    for d in (os.environ['TEMP'],os.environ['LOCALAPPDATA']+'\\BRODALF','C:/w'):
        for p in Path(d).rglob('*'):
            s=str(p)
            if p.is_file() and ('rodalf' in s or d=='C:/w') and '\\docs\\' not in s and '\\pics\\' not in s and '\\out' not in s:
                try: b=p.read_bytes()
                except Exception as e: r.append((s,str(e))); continue
                hit=[m for m in MARKS if m in b]; r.append((s,len(b),hit))
    return r
def setup():
    global A,Bx
    for i in range(40):
        p=W/'docs'/f'sub{i%4}'; p.mkdir(parents=True,exist_ok=True); (p/f'LEAKNAME{i}.txt').write_text('LEAKTEXT %d\n'%i*300)
    (W/'pics').mkdir(exist_ok=True)
    for i in range(30): (W/'pics'/f'p{i}.bin').write_bytes(random.randbytes(8_000_000))
    A=Drive('Amber',fs='exfat',mb=1500); Bx=Drive('Birch',fs='ntfs',mb=1500)
    cli('new',DB,'C:/w/docs','C:/w/pics'); cli('passphrase',DB,env={'BRODALF_NEW_PASSPHRASE':'win pass phrase 1'})
    cli('encrypt-database',DB,'on',env=P)
    cli('drive',DB,A.root,'Amber','--encrypt','--hide-names','--location','box SECRETPLACE',env=P); cli('drive',DB,Bx.root,'Birch',env=P)
    cli('scan',DB,env=P); cli('encrypt-folder',DB,'docs',env=P)
step(setup)
def kill_loop(args,times,after):
    for t in times:
        p=subprocess.Popen([CLI,*map(str,args)],env={**os.environ,**P},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        time.sleep(t); fin=p.poll(); p.kill(); o=p.stdout.read().decode('utf8','replace'); p.wait()
        print(f'-- killed after {t}s (already ended: {fin})', o[-200:]); print('temps',[x for x in temps() if x[2] and not x[0].endswith('.log')]); after(t)
def kb():
    def aft(t):
        rc,o=cli('status',DB,env=P,quiet=True); print('status',rc,o[:900])
        for d in('Amber','Birch'):
            rc,o=cli('check',DB,d,env=P,quiet=True); print('check',d,rc,o[-300:])
    kill_loop(['backup',DB,'Amber','Birch','--scan'],[.3,.8,1.3,2,.6],aft)
    cli('leftovers',DB,'Amber',env=P); cli('backup',DB,'--plugged',env=P); cli('leftovers',DB,'Amber',env=P)
    cli('check',DB,'Amber',env=P);cli('check',DB,'Birch',env=P)
step(kb)
def kr():
    def aft(t):
        rc,o=cli('status',DB,env=P,quiet=True); print('status',rc,o[:700])
        print('restored so far wrong:',[k for k,v in (tree('C:/w/out') if os.path.isdir('C:/w/out') else {}).items() if v!=src.get(k) ])
    src={**{'docs\\'+k:v for k,v in tree('C:/w/docs').items()},**{'pics\\'+k:v for k,v in tree('C:/w/pics').items()}}
    kill_loop(['restore',DB,'C:/w/out'],[.3,.6,1],aft)
    cli('restore',DB,'C:/w/out',env=P); print('equal',tree('C:/w/out')==src); shutil.rmtree('C:/w/out')
step(kr)
def kk():
    cur=['win pass phrase 1']
    for t in [.05,.15,.25,.35,.45,.55]:
        nw='new pass %s xx'%t
        p=subprocess.Popen([CLI,'passphrase',DB],env={**os.environ,'BRODALF_PASSPHRASE':cur[0],'BRODALF_NEW_PASSPHRASE':nw},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        time.sleep(t); p.kill(); p.wait(); o=p.stdout.read()
        r=[(q,cli('status',DB,env={'BRODALF_PASSPHRASE':q},quiet=True)[0]) for q in (cur[0],nw)]; print(t,r,o[-200:])
        if r[1][1]==0: cur[0]=nw
    P['BRODALF_PASSPHRASE']=cur[0]
    cli('passphrase',DB,env={**P,'BRODALF_NEW_PASSPHRASE':'win pass phrase 1'}); P['BRODALF_PASSPHRASE']='win pass phrase 1'
step(kk)
def leak():
    print('temps',temps()); A.unplug(); print('Amber raw',grepvol(A.vhd,MARKS)); Bx.unplug(); print('Birch raw',grepvol(Bx.vhd,MARKS)); A.plug(); Bx.plug()
    print(ps('Get-ChildItem -Recurse '+A.root+' | select -First 8 FullName | ft -Wrap'))
step(leak)
def dbusb():
    D=Drive('Stick',fs='exfat',mb=600); u=D.root+'t.brodalf'
    cli('new',u,'C:/w/docs','C:/w/pics'); cli('drive',u,Bx.root,'Birch2')
    p=subprocess.Popen([CLI,'backup',u,'Birch2','--scan'],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(.7); print('ended?',p.poll()); D.unplug(); print(p.communicate(timeout=100)[0].decode('utf8','replace')); print('rc',p.returncode)
    cli('status',u); D.plug(); print(os.listdir(D.root)); cli('status',u); cli('backup',u,'Birch2','--scan'); cli('check',u,'Birch2')
    # full disk
    free=shutil.disk_usage(D.root).free; open(D.root+'fill','wb').truncate(free-300000) if free>300000 else 0
    print('free',shutil.disk_usage(D.root).free)
    (W/'docs'/'more.txt').write_text('x'); cli('scan',u); cli('backup',u,'Birch2','--scan')
    f=shutil.disk_usage(D.root).free; open(D.root+'fill2','wb').truncate(f); print('free',shutil.disk_usage(D.root).free)
    cli('status',u); cli('restore',u,'C:/w/o2'); shutil.rmtree('C:/w/o2',ignore_errors=True)
    print(ps(f"Get-Disk | ? FriendlyName -like '*Virtual*' | Get-Partition | ? DriveLetter -eq '{D.letters[0]}' | Get-Disk | Set-Disk -IsReadOnly $true")); cli('status',u); cli('restore',u,'C:/w/o2'); cli('scan',u)
    print(os.listdir(D.root))
step(dbusb)
def two():
    print(ps("New-SmbShare -Name wsh -Path C:\\w -FullAccess Everyone | out-string")); U='\\\\localhost\\wsh\\my.brodalf'
    app=None
    p=subprocess.Popen([CLI,'check',DB,'Amber'],env={**os.environ,**P},stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(.6)
    cli('status',DB,env=P); cli('scan',U,env=P); cli('status','C:/W/MY.BRODALF',env=P); print(p.communicate()[0].decode()[-300:],p.returncode)
    cli('status',U,env=P); shutil.copy(DB,'C:/w/plain.brodalf')
    ps("subst Q: C:\\w")
    app=App('C:/w/plain.brodalf'); app.shot('gui-locked-pass'); print(app.texts()[:1500]); [print(app.texts(d)) for d in app.dialogs()]
    cli('status','C:/w/plain.brodalf',env=P); cli('status','Q:/plain.brodalf',env=P); cli('status','\\\\localhost\\wsh\\plain.brodalf',env=P)
    app.keys('win pass phrase 1{ENTER}'); time.sleep(4); app.shot('gui-open')
    cli('scan','Q:/plain.brodalf',env=P); cli('scan','\\\\localhost\\wsh\\plain.brodalf',env=P)
    app2=App('C:/w/plain.brodalf'); app2.shot('gui-second'); [print(app2.texts(d)) for d in app2.dialogs()]; app2.p.kill()
    app.p.kill(); time.sleep(1); print('after gui kill',temps()); cli('status','C:/w/plain.brodalf',env=P)
    b=bytearray(Path('C:/w/plain.brodalf').read_bytes()); b[len(b)//2]^=4; Path('C:/w/dam.brodalf').write_bytes(b); cli('status','C:/w/dam.brodalf',env=P)
    a3=App('C:/w/dam.brodalf'); a3.shot('gui-damaged1'); a3.keys('win pass phrase 1{ENTER}'); time.sleep(3); a3.shot('gui-damaged2'); [print(a3.texts(d)) for d in a3.dialogs()]; a3.p.kill()
step(two)
def sheet():
    rc,o=cli('recovery-key',DB,'--sheet','C:/w/sheet.html',env=P,quiet=True); K=re.search(r'[2-9A-HJ-NP-Z]{5}(-[2-9A-HJ-NP-Z]{5}){5}',o).group(0); print(rc,o.replace(K,'[recovery key redacted]'))
    ks=[K.encode(),K.encode('utf-16le'),K.replace('-','').encode()]
    for d in (os.environ['TEMP'],os.environ['LOCALAPPDATA']+'\\BRODALF','C:/w',A.root,Bx.root):
        for p in Path(d).rglob('*'):
            try:
                if p.is_file() and any(k in p.read_bytes() for k in ks): print('KEY IN',p)
            except OSError: pass
    os.unlink('C:/w/sheet.html'); shutil.move(DB,'C:/w/lost.brodalf')
    cli('recover',A.root,Bx.root,'C:/w/r.brodalf',env={'BRODALF_PASSPHRASE':'wrong wrong'})
    rc,o=cli('recover',A.root,Bx.root,'C:/w/r.brodalf','--recovery-key',env={'BRODALF_RECOVERY_KEY':K.lower().replace('-',' ')},quiet=True); print(rc,o.replace(K,'[recovery key redacted]'))
    cli('restore','C:/w/r.brodalf','C:/w/out3',env={'BRODALF_RECOVERY_KEY':K},); 
    cli('restore','C:/w/r.brodalf','C:/w/out3','--recovery-key',env={'BRODALF_RECOVERY_KEY':K}); print(tree('C:/w/out3/docs')==tree('C:/w/docs'))
step(sheet)
print(open(os.environ['LOCALAPPDATA']+'\\BRODALF\\brodalf.log',encoding='utf8',errors='replace').read()[-5000:])
print(os.listdir(os.environ['LOCALAPPDATA']+'\\BRODALF'))
