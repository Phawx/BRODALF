import os, sys, time, shutil, hashlib, random, traceback, re, threading, subprocess
from lab import *
R=random.Random(7); sha=lambda p: hashlib.sha256(open(p,'rb').read()).hexdigest()
ALL={}   # hash -> name
def mk(p,n):
    os.makedirs(os.path.dirname(p),exist_ok=True); b=R.randbytes(n); open(p,'wb').write(b); ALL[hashlib.sha256(b).hexdigest()]=p; 
def tree(f): return {os.path.relpath(dp+'\\'+x,f):sha(dp+'\\'+x) for dp,_,fn in os.walk(f) for x in fn}
def held(root):
    h={}
    for dp,_,fn in os.walk(root+'BRODALF'):
        for x in fn:
            s=sha(dp+'\\'+x)
            if s in ALL and not x.endswith('.brodalf-tmp'): h[s]=os.path.relpath(dp+'\\'+x,root)
    return h
PASS='horse battery 1'
def step(f):
    print('\n=====',f.__name__,flush=True)
    try: return f()
    except Exception: print('STEP FAILED',f.__name__); traceback.print_exc(file=sys.stdout)
def dlg_text(app,w):
    t=[]
    try:
        for c in app.uia(w).descendants():
            s=c.window_text()
            if s and c.friendly_class_name() not in('ScrollBar','TitleBar'): t.append(f'{c.friendly_class_name()}:{s!r}'[:700])
    except Exception as e: t.append('uia '+repr(e))
    return t
def btns(w):
    r=[]
    for c in w.descendants():
        try:
            if c.class_name()=='Button' and c.is_visible() and c.is_enabled(): r.append(c)
        except Exception: pass
    return r
CNT=[0]
def status_text(app):
    r=[]
    for c in app.win.descendants():
        try:
            if c.is_visible() and c.window_text().strip() and c.class_name() not in('SysListView32','SysTreeView32'): r.append(c.window_text().strip()[:600])
        except Exception: pass
    return r
def main_say(app,tag):
    CNT[0]+=1; app.shot(f'{CNT[0]:02d}-{tag}'); print('--- main:',tag); 
    for s in dict.fromkeys(status_text(app)): print('   |',s.replace('\r\n','\n   |   '))
def idle(app,secs=60):
    t=time.time()
    while time.time()-t<secs:
        s=[c for c in btns(app.win) if c.window_text().replace('&','').startswith('Stop')]
        if not s: return True
        if app.dialogs(): return False
        time.sleep(.5)
    return False
def pilot(app,prefs,tag,rounds=14,paths=(),quiet=3):
    """answers dialogs: first of prefs whose text a button starts with; file dialogs get paths in turn"""
    paths=list(paths); none=0; last=None; same=0
    for i in range(rounds*4):
        time.sleep(1); ds=app.dialogs()
        if not ds:
            none+=1
            if none>=quiet and idle(app,90) and not app.dialogs(): return
            continue
        none=0; w=ds[0]; bs=btns(w); names=[b.window_text().replace('&','') for b in bs]
        key=(w.window_text(),tuple(names)); 
        if key==last: same+=1
        else: same=0; CNT[0]+=1; app.shot(f'{CNT[0]:02d}-{tag}'); print(f'--- dialog {CNT[0]:02d}-{tag}: {w.window_text()!r} buttons {names}'); print('   ','\n    '.join(dlg_text(app,w)))
        last=key
        if same>4: print('stuck; Esc'); app.keys('{ESC}'); same=0; continue
        eds=[c for c in w.descendants() if c.class_name()=='Edit' and c.is_visible()]
        if w.class_name()=='#32770' and any(n in('Save','Open','Select Folder') for n in names) and eds:
            p=paths.pop(0) if paths else None
            if not p: print('no path; cancel'); app.keys('{ESC}'); continue
            print('   path',p); w.set_focus(); eds[-1].set_edit_text(p) if len(eds)==1 else eds[-1].set_edit_text(p)
            time.sleep(.3); app.button([n for n in names if n in('Save','Open','Select Folder')][0],w); time.sleep(1); continue
        if eds and any('assphrase' in x for x in dlg_text(app,w)):
            for e in eds: e.set_edit_text(PASS)
            time.sleep(.2); app.keys('{ENTER}'); continue
        for p in prefs:
            m=[b for b,n in zip(bs,names) if n.startswith(p)]
            if m:
                print('   press',p); 
                try: m[0].click()
                except Exception as e: print(e)
                break
        else: print('   no wanted button; Esc'); app.keys('{ESC}')
def press(app,text):
    for b in btns(app.win):
        if b.window_text().replace('&','').startswith(text): print('press main',text); b.click(); time.sleep(1); return True
    print('NO main button',text,[b.window_text() for b in btns(app.win)]); return False
def compare(tag,want,folder):
    t=tree(folder) if os.path.isdir(folder) else {}
    miss=[k for k in want if t.get(k)!=want[k]]; print(f'COMPARE {tag}: {len(want)} wanted, {len(t)} there, {len(miss)} not as wanted',miss[:12]); return miss
P=Path('C:/Users/Public/work'); DOC=P/'Documents'; PIC=P/'Pictures'; DB=str(P/'family.brodalf')
def fresh():
    shutil.rmtree(P,ignore_errors=True); P.mkdir(parents=True)
    for f in Path(os.environ['LOCALAPPDATA']).glob('BRODALF*'): shutil.rmtree(f,ignore_errors=True)
def people(n=120):
    for i in range(n):
        mk(f'{DOC}\\{["Letters","Tax","Work\\\\2025"][i%3]}\\doc {i:03d}.docx',R.randint(2000,90000)); mk(f'{PIC}\\{2020+i%5}\\IMG_{i:04d}.jpg',R.randint(100000,900000))
def work(k):
    fs=sorted(tree(DOC)); 
    for f in R.sample(fs,k): mk(f'{DOC}\\{f}',R.randint(2000,90000))
    for i in range(k): mk(f'{DOC}\\New {k}\\fresh {i:02d}.txt',R.randint(500,60000)); mk(f'{PIC}\\2026\\NEW_{k}_{i:03d}.jpg',R.randint(300000,2500000))
    f=R.choice(sorted(tree(DOC))); os.makedirs(f'{DOC}\\Sorted',exist_ok=True); os.rename(f'{DOC}\\{f}',f'{DOC}\\Sorted\\kept {k}.docx'); print('renamed',f)
def cutbackup(drive,ms,pull=None):
    p=subprocess.Popen([CLI,'backup',DB,drive,'--scan','--accept-changes'],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(ms/1000)
    if pull: pull.unplug()
    else: p.kill()
    o,_=p.communicate(); print('CUT',drive,ms,p.returncode,o.decode('utf8','replace')[-900:])
def lose(): shutil.rmtree(P); P.mkdir(); print('*** the PC is gone')
YES=['Recover it','Recover this','Recover the','Recover','Restore it to its old','Restore it to','Restore it','Restore them','Restore','Bring in what','Bring them up','Continue the restore','Scan','Not now','OK','Close']
def expected(drives):
    """each file as the lost PC had it: newest contents whole on one of these drives"""
    H={}
    for d in drives:
        for s,p in held(d.root).items(): H.setdefault(s,[]).append(d.label)
    return H
def storyA():
    fresh(); people(); red=Drive('Red',fs='exfat',mb=700); blue=Drive('Blue',fs='ntfs',mb=700)
    cli('new',DB,DOC,PIC); cli('option',DB,'reserve_mb','20'); cli('drive',DB,red.root,'Red','--new'); cli('drive',DB,blue.root,'Blue','--new'); cli('scan',DB)
    cli('backup',DB,'Red'); old={**{'D\\'+k:v for k,v in tree(DOC).items()},**{'P\\'+k:v for k,v in tree(PIC).items()}}; cli('backup',DB,'Blue'); red.unplug()
    work(25); last={**{'D\\'+k:v for k,v in tree(DOC).items()},**{'P\\'+k:v for k,v in tree(PIC).items()}}
    cutbackup('Blue',900); H=expected([blue]); print('on Blue whole:',sum(v in H for v in last.values()),'of',len(last)); lastwant={k:v for k,v in last.items() if v in H}
    blue.unplug(); lose(); red.plug()
    app=App(None); main_say(app,'start')
    try:
        app.menu('File->Recover the database from a backup drive...'); pilot(app,YES,'recover',paths=[DB]); main_say(app,'recovered')
        press(app,'Restore it...'); pilot(app,YES,'restore',paths=[str(DOC),str(PIC)]); main_say(app,'restored1')
        press(app,'Restore it...'); pilot(app,YES,'restore',paths=[str(PIC),str(PIC)]); main_say(app,'restored2')
        now=lambda:{**{'D\\'+k:v for k,v in tree(DOC).items()},**{'P\\'+k:v for k,v in tree(PIC).items()}} if DOC.is_dir() else {}
        t=now(); print('after Red: as old',sum(t.get(k)==v for k,v in old.items()),'of',len(old),'there',len(t))
        blue.plug(); time.sleep(6); main_say(app,'blue-in'); pilot(app,YES,'blue'); main_say(app,'blue-in2')
        for b in ('Bring in what','Look at them','Bring them up'):
            if press(app,b): pilot(app,YES,'takein'); main_say(app,'after-'+b.split()[0])
        t=now(); bad=[k for k,v in lastwant.items() if t.get(k)!=v]; print('after Blue: as last & whole',len(lastwant)-len(bad),'of',len(lastwant),'missing',bad[:10],'extra',[k for k in t if k not in last][:10])
        main_say(app,'end')
    finally: app.close()
    cli('need',DB); cli('status',DB)
    red.delete(); blue.delete()
for f in (storyA,): step(f)
