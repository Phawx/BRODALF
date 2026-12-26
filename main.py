import os, sys, time, shutil, hashlib, random, traceback, re, threading, subprocess
from lab import *
R=random.Random(7); sha=lambda p: hashlib.sha256(open(p,'rb').read()).hexdigest()
SZ={}; ALL={}   # hash -> name
def mk(p,n):
    os.makedirs(os.path.dirname(p),exist_ok=True); b=R.randbytes(n); open(p,'wb').write(b); h=hashlib.sha256(b).hexdigest(); ALL[h]=p; SZ[h]=n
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
    paths=list(paths); lastp=None; none=0; last=None; same=0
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
            p=paths.pop(0) if paths else lastp; lastp=p
            if not p: print('no path; cancel'); app.keys('{ESC}'); continue
            print('   path',p); w.set_focus(); eds[-1].set_edit_text(p) if len(eds)==1 else eds[-1].set_edit_text(p)
            time.sleep(.5); app.button([n for n in names if n in('Save','Open','Select Folder')][0],w); time.sleep(3); continue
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
def work(k,rename=True,big=0):
    for i in range(big): mk(f'{PIC}\\2026\\VID_{k}_{i}.mp4',30000000+i)
    fs=sorted(tree(DOC)); 
    for f in R.sample(fs,k): mk(f'{DOC}\\{f}',R.randint(2000,90000))
    for i in range(k): mk(f'{DOC}\\New {k}\\fresh {i:02d}.txt',R.randint(500,60000)); mk(f'{PIC}\\2026\\NEW_{k}_{i:03d}.jpg',R.randint(300000,2500000))
    if not rename: return
    f=R.choice(sorted(tree(DOC))); os.makedirs(f'{DOC}\\Sorted',exist_ok=True); os.rename(f'{DOC}\\{f}',f'{DOC}\\Sorted\\kept {k}.docx'); print('renamed',f)
def nfiles(root): return sum(1 for dp,_,fn in os.walk(root+'BRODALF') for x in fn if not x.endswith('.brodalf-tmp'))
def cutbackup(drive,d,n,pull=False):
    base=nfiles(d.root); p=subprocess.Popen([CLI,'backup',DB,drive,'--scan','--accept-changes'],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    while p.poll() is None and nfiles(d.root)<base+n: time.sleep(.002)
    if pull: d.unplug()
    else: p.kill()
    o,_=p.communicate(); print('CUT',drive,n,p.returncode,o.decode('utf8','replace')[-900:])
def now(): return {**{'D/'+k:v for k,v in tree(DOC).items()},**{'P/'+k:v for k,v in tree(PIC).items()}}
def judge(tag,last,drives,have=None):
    H=have or expected(drives); t=now(); want={k:v for k,v in last.items() if v in H}; bad=[k for k,v in want.items() if t.get(k)!=v]
    print(f'JUDGE {tag}: lost PC had {len(last)}, whole on {[d.label for d in drives]} {len(want)}; back as last {len(want)-len(bad)}; NOT back {[(k,"other" if k in t else "absent") for k in bad][:15]} extra {[k for k in t if k not in last][:8]}')
    return want
def lose(): shutil.rmtree(P); P.mkdir(); print('*** the PC is gone')
YES=['Back where it was','Recover it','Recover this','Recover the','Recover','Restore it to its old','Restore it to','Restore it','Restore them','Restore','Bring in what','Bring them up','Continue the restore','Scan','Not now','OK','Close']
def expected(drives):
    """each file as the lost PC had it: newest contents whole on one of these drives"""
    H={}
    for d in drives:
        for s,p in held(d.root).items(): H.setdefault(s,[]).append(d.label)
    return H
def two(kind2=(),fs1='exfat',fs2='ntfs',mb=1500):
    fresh(); people(); red=Drive('Red',fs=fs1,mb=mb); blue=Drive('Blue',fs=fs2,mb=mb); E={'BRODALF_PASSPHRASE':PASS,'BRODALF_NEW_PASSPHRASE':PASS}; os.environ.update(E if kind2 else {})
    cli('new',DB,DOC,PIC); cli('option',DB,'reserve_mb','20'); cli('drive',DB,red.root,'Red','--new'); cli('drive',DB,blue.root,'Blue','--new',*kind2); cli('scan',DB)
    return red,blue
def takein_ui(app):
    time.sleep(6); main_say(app,'plugged-in'); pilot(app,YES,'plugged'); main_say(app,'after-plug')
    for b in ('Bring in what','Look at them','Bring them up','Continue the restore'):
        if press(app,b): pilot(app,YES,'takein'); main_say(app,'after-'+b.split()[0])
def recover_ui(app):
    if app.dialogs(): print('asked at the start')
    else: app.menu('File->Recover the database from a backup drive...')
    pilot(app,YES,'recover',paths=[DB],rounds=20); main_say(app,'recovered')
    for _ in range(2):
        if any(b.window_text().startswith('Restore it') for b in btns(app.win)): press(app,'Restore it'); pilot(app,YES,'restore'); main_say(app,'restored')
def storyA():
    """old whole Red, newer Blue cut in its backup; Red first, then Blue"""
    red,blue=two(); cli('backup',DB,'Red'); old=now(); cli('backup',DB,'Blue'); red.unplug()
    work(25); last=now(); cutbackup('Blue',blue,40); H=expected([blue]); blue.unplug(); lose(); red.plug(); app=App(None)
    try:
        recover_ui(app); judge('A after Red (old)',old,[red]); blue.plug(); takein_ui(app); judge('A after Blue',last,[red,blue])
    finally: app.close()
    cli('need',DB); cli('at-risk',DB); red.delete(); blue.delete()
def storyB():
    """backup from the window to an encrypted drive with hidden names, the program ended in it; then the PC is lost"""
    red,blue=two(['--encrypt','--hide-names'],'ntfs','exfat'); cli('backup',DB,'Red'); red.unplug(); old=now(); work(20,big=5); last=now()
    app=App(DB)
    try:
        pilot(app,YES,'open'); main_say(app,'opened'); base=nfiles(blue.root)
        press(app,'Back up to'); t=time.time(); 
        while time.time()-t<40 and nfiles(blue.root)<base+30:
            if app.dialogs(): pilot(app,['Scan first','Back up','Yes','OK'],'backup',rounds=1)
            time.sleep(.01)
        app.shot('b-backing'); 
    finally: app.p.kill(); app.p.wait()
    n=nfiles(blue.root); print('B: files on Blue at the kill',n); time.sleep(2); blue.unplug(); lose(); blue.plug(); app=App(None)
    sizes={os.path.getsize(dp+'\\'+x) for dp,_,fn in os.walk(blue.root+'BRODALF') for x in fn if x.endswith('.bdenc')}
    def sl(h): return next((40+z+16*max(1,(z+65535)//65536) for z in [SZ[h]]))
    try:
        recover_ui(app); H={h:1 for h in ALL if sl(h) in sizes}; judge('B after Blue',last,[blue],H); red.plug(); takein_ui(app); H.update(expected([red])); judge('B after Red too',last,[red,blue],H)
    finally: app.close()
    cli('need',DB); cli('at-risk',DB); red.delete(); blue.delete()
def storyC():
    """the drive pulled out while the window backs up; plugged in again; what is said and done"""
    red,blue=two(); cli('backup',DB,'Red'); work(20,big=5); app=App(DB)
    try:
        pilot(app,YES,'open'); base=nfiles(blue.root); press(app,'Back up to'); t=time.time()
        while time.time()-t<40 and nfiles(blue.root)<base+30: time.sleep(.01)
        (blue if nfiles(blue.root)>base else red).unplug(); time.sleep(3); main_say(app,'pulled'); pilot(app,['OK','Close','Not now'],'pulled')
        blue.plug() if not os.path.exists(blue.root) else red.plug(); time.sleep(6); main_say(app,'plugged again'); pilot(app,YES,'again'); main_say(app,'plugged again 2')
        press(app,'Back up to'); time.sleep(5); pilot(app,['Scan first','Back up','OK'],'all'); idle(app,60); main_say(app,'backed up all')
    finally: app.close()
    cli('need',DB); last=now(); Hr,Hb=expected([red]),expected([blue]); print('C: of',len(last),'on Red',sum(v in Hr for v in last.values()),'on Blue',sum(v in Hb for v in last.values()))
    red.delete(); blue.delete()
def storyD():
    """as A, no rename, small files whole and big ones cut; the offer answered with Not now, twice"""
    red,blue=two(); cli('backup',DB,'Red'); cli('backup',DB,'Blue'); red.unplug(); work(20,rename=False,big=6); last=now()
    cutbackup('Blue',blue,30); H=expected([blue]); print('whole on Blue:',sum(v in H for v in last.values()),'of',len(last))
    blue.unplug(); lose(); red.plug(); NN=['Not now']+[y for y in YES if not y.startswith('Bring')]; app=App(None)
    try:
        recover_ui(app); judge('D after Red',last,[red]); blue.plug(); time.sleep(6); pilot(app,NN,'D-offer'); main_say(app,'D after Not now')
        for b in btns(app.win):
            if 'warning' in b.window_text(): b.click(); time.sleep(1); main_say(app,'D warnings'); break
        press(app,'Scan now'); pilot(app,NN,'D-scan'); main_say(app,'D scanned')
        judge('D with Not now',last,[red,blue]); 
    finally: app.close()
    cli('need',DB); cli('restore',DB,str(P/'elsewhere')); cli('status',DB)
    cli('backup',DB,'--plugged'); cli('need',DB)
    app=App(DB)
    try: pilot(app,YES,'D-again'); main_say(app,'D again'); takein_ui(app); judge('D at last',last,[red,blue])
    finally: app.close()
    red.delete(); blue.delete()
def warns(app,tag):
    for b in btns(app.win):
        if 'warning' in b.window_text() and 'show' in b.window_text(): b.click(); time.sleep(1); break
    main_say(app,tag)
def storyF():
    """as D, then the big button to Blue: what the window says at the end"""
    red,blue=two(); cli('backup',DB,'Red'); cli('backup',DB,'Blue'); red.unplug(); work(20,rename=False,big=6); last=now(); cutbackup('Blue',blue,30)
    blue.unplug(); lose(); red.plug(); NN=['Not now']+[y for y in YES if not y.startswith('Bring')]; app=App(None)
    try:
        recover_ui(app); blue.plug(); time.sleep(6); pilot(app,NN,'F-offer'); press(app,'Back up to'); pilot(app,NN,'F-backup'); idle(app); time.sleep(3); warns(app,'F after backup to Blue'); judge('F',last,[red,blue])
    finally: app.close()
    red.delete(); blue.delete()
def storyE():
    """encrypted drive with hidden names; files edited after the scan of the opening; the PC dies in the backup"""
    red,blue=two(['--encrypt','--hide-names'],'exfat','ntfs'); cli('backup',DB,'Blue'); red.unplug(); work(20,rename=False,big=5); app=App(DB)
    try:
        pilot(app,YES,'E-open'); late=sorted(tree(DOC))[:8]
        for f in late: mk(f'{DOC}\\{f}',R.randint(100000,190000))
        last=now(); base=nfiles(blue.root); press(app,'Back up to'); t=time.time()
        while time.time()-t<40 and nfiles(blue.root)<base+30:
            if app.dialogs(): pilot(app,['Scan first','Back up','OK'],'E-backup',rounds=1)
            time.sleep(.01)
    finally: app.p.kill(); app.p.wait()
    print('E files on Blue',nfiles(blue.root)); time.sleep(2); blue.unplug(); lose(); blue.plug(); app=App(None)
    sizes={os.path.getsize(dp+'\\'+x) for dp,_,fn in os.walk(blue.root+'BRODALF') for x in fn if x.endswith('.bdenc')}
    H={h:1 for h in ALL if 40+SZ[h]+16*max(1,(SZ[h]+65535)//65536) in sizes}
    try: 
        recover_ui(app); warns(app,'E recovered'); judge('E',last,[blue],H); print('E: edited after the scan, whole on Blue:',sum(last['D/'+f] in H for f in late),'of 8')
    finally: app.close()
    cli('need',DB); cli('check',DB,'Blue'); red.delete(); blue.delete()
def storyG():
    """a restore ended in the middle, opened again; new work; a backup cut; that PC lost too"""
    red,blue=two(fs2='exfat'); cli('backup',DB,'--plugged'); work(20,big=5); cli('backup',DB,'Red','--scan'); last=now(); blue.unplug(); red.unplug(); lose(); blue.plug(); app=App(None)
    if app.dialogs(): print('asked')
    else: app.menu('File->Recover the database from a backup drive...')
    pilot(app,[y for y in YES if not y.startswith('Restore')],'G-recover',paths=[DB]); red.plug(); time.sleep(6); pilot(app,[y for y in YES if not y.startswith('Restore')],'G-red'); warns(app,'G red in')
    press(app,'Restore it'); t=time.time()
    try:
        while time.time()-t<30 and len(now())<100:
            if app.dialogs(): pilot(app,YES,'G-restore',rounds=1)
            time.sleep(.01)
    finally: app.p.kill(); app.p.wait()
    print('G there at the kill',len(now())); app=App(DB)
    try:
        pilot(app,YES,'G-reopen'); warns(app,'G reopened')
        for _ in range(3):
            for b in ('Continue the restore','Restore it','Look at them'):
                if any(x.window_text().startswith(b) for x in btns(app.win)): press(app,b); pilot(app,YES,'G-go-on')
        warns(app,'G restored'); judge('G back',last,[red,blue])
    finally: app.close()
    cli('need',DB); work(15,big=4); last=now(); cutbackup('Blue',blue,25,pull=True); blue.plug(); print('whole on Blue',sum(v in expected([blue]) for v in last.values()),'of',len(last)); red.unplug(); blue.unplug(); lose(); red.plug(); blue.plug(); app=App(None)
    try: recover_ui(app); takein_ui(app); warns(app,'G2'); judge('G second PC',last,[red,blue])
    finally: app.close()
    cli('need',DB); red.delete(); blue.delete()
def storyH():
    """Blue plain, Red encrypted; the passphrase changed while Blue was away; PC lost; Blue first, then Red; the person knows the one in use"""
    global PASS
    OLD='old passphrase 1'; NEW=PASS; fresh(); people(); red=Drive('Red',fs='ntfs',mb=700); blue=Drive('Blue',fs='exfat',mb=700)
    os.environ.update(BRODALF_PASSPHRASE=OLD,BRODALF_NEW_PASSPHRASE=OLD)
    cli('new',DB,DOC,PIC); cli('option',DB,'reserve_mb','20'); cli('drive',DB,red.root,'Red','--new','--encrypt'); cli('drive',DB,blue.root,'Blue','--new'); cli('scan',DB); cli('backup',DB,'--plugged'); blue.unplug()
    cli('passphrase',DB,env={'BRODALF_NEW_PASSPHRASE':NEW}); os.environ['BRODALF_PASSPHRASE']=NEW; work(20); last=now(); cli('backup',DB,'Red','--scan'); 
    red.unplug(); lose(); blue.plug(); app=App(None)
    try:
        recover_ui(app); judge('H after Blue',last,[blue]); red.plug(); time.sleep(6); main_say(app,'H red in'); pilot(app,YES,'H-red',rounds=5); app.keys('{ESC}'); time.sleep(2); warns(app,'H after the new passphrase')
        press(app,'Back up to'); pilot(app,YES,'H-backup',rounds=4); app.keys('{ESC}'); warns(app,'H after backup')
        t=now(); print('H as last',sum(t.get(k)==v for k,v in last.items()),'of',len(last))
        app.win.set_focus(); PASS=OLD; press(app,'Bring in what'); pilot(app,YES,'H-old',rounds=8); warns(app,'H with the old one'); t=now(); print('H as last with the old passphrase',sum(t.get(k)==v for k,v in last.items()),'of',len(last))
    finally: PASS=NEW; app.close()
    red.delete(); blue.delete()
def storyI():
    """Blue formatted, set up again as Blue; refilled while the person works on; the PC dies in it"""
    fresh(); people(); blue=Drive('Blue',fs='exfat',mb=1500); os.environ.pop('BRODALF_PASSPHRASE',None); os.environ.pop('BRODALF_NEW_PASSPHRASE',None)
    work(5,rename=False,big=8); cli('new',DB,DOC,PIC); cli('option',DB,'reserve_mb','20'); cli('drive',DB,blue.root,'Blue','--new'); cli('scan',DB); cli('backup',DB,'Blue')
    print(ps(f"Format-Volume -DriveLetter {blue.letters[0]} -FileSystem exFAT -NewFileSystemLabel Blue -Force -Confirm:$false")); cli('drive',DB,blue.root,'--wiped','Blue','--yes')
    app=App(DB)
    try:
        pilot(app,YES,'I-open'); late=sorted(tree(DOC))[:8]
        for f in late: mk(f'{DOC}\\{f}',R.randint(20000,60000))
        last=now(); press(app,'Back up to'); t=time.time()
        while time.time()-t<40 and nfiles(blue.root)<120:
            if app.dialogs(): pilot(app,['Scan first','Back up','OK'],'I-backup',rounds=1)
            time.sleep(.01)
    finally: app.p.kill(); app.p.wait()
    time.sleep(2); H=expected([blue]); print('I: edited after the scan, whole on Blue:',[H.get(last['D/'+f]) for f in late]); blue.unplug(); lose(); blue.plug(); app=App(None)
    try: recover_ui(app); warns(app,'I recovered'); judge('I',last,[blue]); press(app,'Scan now'); pilot(app,YES,'I-scan'); warns(app,'I scanned')
    finally: app.close()
    cli('restore',DB,str(P/'other')); cli('check',DB,'Blue'); cli('need',DB); cli('status',DB); blue.delete()
def storyJ():
    """as I with an older drive Red: Blue formatted, set up again as Blue; refilled while the person works on; the PC dies in it"""
    fresh(); people(); blue=Drive('Blue',fs='exfat',mb=1500); os.environ.pop('BRODALF_PASSPHRASE',None); os.environ.pop('BRODALF_NEW_PASSPHRASE',None)
    red=Drive('Red',fs='ntfs',mb=1500); work(5,rename=False,big=8); cli('new',DB,DOC,PIC); cli('option',DB,'reserve_mb','20'); cli('drive',DB,blue.root,'Blue','--new'); cli('drive',DB,red.root,'Red','--new'); cli('scan',DB); cli('backup',DB,'--plugged'); red.unplug()
    print(ps(f"Format-Volume -DriveLetter {blue.letters[0]} -FileSystem exFAT -NewFileSystemLabel Blue -Force -Confirm:$false")); cli('drive',DB,blue.root,'--wiped','Blue','--yes')
    app=App(DB)
    try:
        pilot(app,YES,'J-open'); late=sorted(tree(DOC))[:8]
        for f in late: mk(f'{DOC}\\{f}',R.randint(20000,60000))
        last=now(); press(app,'Back up to'); t=time.time()
        while time.time()-t<40 and nfiles(blue.root)<120:
            if app.dialogs(): pilot(app,['Scan first','Back up','OK'],'J-backup',rounds=1)
            time.sleep(.01)
    finally: app.p.kill(); app.p.wait()
    time.sleep(2); H=expected([blue]); print('J: edited after the scan, whole on Blue:',[H.get(last['D/'+f]) for f in late]); blue.unplug(); lose(); blue.plug(); red.plug(); app=App(None)
    try: recover_ui(app); warns(app,'J recovered'); judge('J',last,[blue,red]); press(app,'Scan now'); pilot(app,YES,'J-scan'); warns(app,'J scanned')
    finally: app.close()
    cli('restore',DB,str(P/'other')); cli('check',DB,'Blue'); cli('need',DB); cli('status',DB); blue.delete(); red.delete()
for f in (storyJ,storyE): step(f)
