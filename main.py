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

def pullcheck():
    s=S('P',mb=2600,fs2='ntfs'); 
    for i in range(50): w(s.D/'Big'/f'v{i}.bin',R.randbytes(1)*1000+R.randbytes(20000000))
    cli('backup',s.DB,'Red','Blue','--scan',quiet=True); T=tree(s.D)
    def pull(d,t): time.sleep(t); d.unplug(); print('PULLED',d.label)
    for k,t0 in enumerate((.6,1.2)):
        t=threading.Thread(target=pull,args=(s.red,t0)); t.start(); cli('check',s.DB,'Red'); t.join(); cli('need',s.DB); s.red.plug(); cli('status',s.DB,'Red')
    # restore into the PC folder while both the drive and later the program go
    for f in list(T): os.remove(lp(s.D/f))
    t=threading.Thread(target=pull,args=(s.red,.7)); t.start(); s.blue.unplug(); cli('restore',s.DB,s.D); t.join(); cli('scan',s.DB); cli('need',s.DB); s.blue.plug(); p=subprocess.Popen([CLI,'catch-up',str(s.DB)]); time.sleep(.9); p.kill(); p.wait(); print('KILLED catch-up'); cli('scan',s.DB); cli('catch-up',s.DB); diff(T,tree(s.D),'after pull, kill and catch-up'); cli('need',s.DB)
    # unplugged during a backup, then PC lost, only that drive
    for i in range(50): w(s.D/'Big2'/f'z{i}.bin',R.randbytes(1)*1000+R.randbytes(20000000)) if i<20 else None
    w(s.D/'Work0/report 0.docx','v2 before the cut'); s.red.plug(); T=tree(s.D); t=threading.Thread(target=pull,args=(s.red,1.0)); t.start(); cli('backup',s.DB,'Red','--scan'); t.join(); s.red.plug(); s.blue.unplug()
    H={sha(p) for p in Path(s.red.root).rglob('*') if p.is_file() and 'catalog' not in p.name and 'System Volume' not in str(p) and not p.name.endswith('tmp')}
    shutil.rmtree(lp(s.D)); os.remove(s.DB); cli('recover',s.red.root,s.DB); cli('restore',s.DB,s.D); g=tree(s.D); print('whole on Red but not given back:',[f for f in T if T[f] in H and g.get(f)!=T[f]]); print('not on Red:',len([f for f in T if T[f] not in H])); s.end()
for f in (pullcheck,): step(f)
