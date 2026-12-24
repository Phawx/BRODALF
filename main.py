import sys; sys.stdout.reconfigure(encoding='utf8',errors='replace')
from lab import *
import traceback,hashlib,shutil,random
from pywinauto import Desktop, mouse
N=[0]
def step(name):
    def deco(f):
        print(f"\n######## {name}",flush=True)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        return f
    return deco
def put(p,t,days=0):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t,encoding='utf8')
    x=time.time()-days*86400; os.utime(p,(x,x))
def snap(roots): return {f"{n}/{q.relative_to(p).as_posix()}":q.read_text('utf8','replace') for n,p in roots.items() for q in Path(p).rglob('*') if q.is_file()}
def diff(want,have):
    for k in sorted(set(want)|set(have)):
        if want.get(k)!=have.get(k): print('   DIFF',k,'| wanted',repr((want.get(k) or '-')[:40]),'| has',repr((have.get(k) or '-')[:40]))
    print('   same:',sum(want.get(k)==have.get(k) for k in want),'of',len(want))
class S:
    """a story: the window with a screenshot and all text after each press"""
    def __init__(s,tag): s.tag=tag; s.n=0
    def start(s,db=None):
        s.a=App(db,wait=5); s.look('start')
    def tops(s): return [w for w in s.a.app.windows() if w.is_visible()]
    def look(s,name,quiet=False):
        s.n+=1; s.a.shot(f"{s.tag}{s.n:02d}-{name}")
        if quiet: return
        for w in s.tops():
            if w.handle!=s.a.win.handle or len(s.tops())==1:
                try:
                    u=s.a.uia(w); t=[]
                    for c in u.descendants():
                        x=c.window_text()
                        ct=c.element_info.control_type
                        if x and ct in('Text','Button','Hyperlink','CheckBox','RadioButton','Edit','ListItem') and len(t)<90: t.append(f"   {ct}: {x!r}")
                    print(f"  [{s.tag}{s.n:02d}] window {w.window_text()!r}"); print('\n'.join(t),flush=True)
                except Exception as e: print('look',e)
    def press(s,text,name=None,wait=3,timeout=12,quiet=False):
        """press a button, link or command link whose text holds `text`, in the frontmost window first"""
        end=time.time()+timeout
        while time.time()<end:
            ws=s.tops(); ws.sort(key=lambda w:w.handle==s.a.win.handle)
            for w in ws:
                try:
                    for c in s.a.uia(w).descendants():
                        ct=c.element_info.control_type
                        if ct in('Button','Hyperlink','RadioButton','MenuItem') and text.lower() in c.window_text().lower() and c.is_enabled():
                            print(f"  >> press {c.window_text()[:110]!r}",flush=True)
                            try: c.invoke()
                            except Exception:
                                try: c.click_input()
                                except Exception as e: print('click',e); continue
                            time.sleep(wait); s.look(name or text.replace(' ','_')[:20],quiet); return True
                except Exception as e: pass
            time.sleep(1)
        print(f"  !! nothing to press with {text!r}"); s.look('nothing'); return False
    def path(s,p,name='path',wait=4):
        """fill a file or folder dialog and accept"""
        time.sleep(1); s.a.keys(str(p).replace('(', '{(}').replace(')','{)}')); s.look(name+'-typed',True); s.a.keys('{ENTER}'); time.sleep(wait); s.look(name)
    def folder(s,p,name='folder',wait=4):
        d=[w for w in s.tops() if w.handle!=s.a.win.handle]
        for w in d:
            for c in w.descendants(class_name='Edit'):
                if c.is_visible() and c.control_id()==1152: c.set_edit_text(str(p)); s.look(name+'-typed',True); break
        for w in d:
            for c in w.descendants(class_name='Button'):
                if c.is_visible() and c.window_text().replace('&','')in('Select Folder','OK'): c.click(); time.sleep(wait); s.look(name); return
        print('  !! no folder dialog'); s.look('nofolder')
    def esc(s): s.a.keys('{ESC}'); time.sleep(1); s.look('esc')
def world(tag,home):
    """five weeks on the old PC: Red last seen in week 1, Green in week 3, Blue last"""
    d={'Red':Drive(tag+'red',mb=1500),'Blue':Drive(tag+'blue','exfat',mb=1500),'Green':Drive(tag+'green',mb=1500)}
    D,P=Path(home)/'Documents',Path(home)/'Pictures'; roots={'Documents':D,'Pictures':P}
    for i in range(1,8): put(D/f'letters/letter {i}.txt',f'letter {i} first',50)
    put(D/'thesis.docx','thesis draft 1',50); put(D/'budget.xlsx','budget v1',50); put(D/'taxes/2025.txt','tax 2025',50); put(D/'taxes/2026.txt','tax 2026 draft',50)
    for i in range(1,7): put(P/f'summer/beach {i}.jpg',f'beach {i}',60)
    put(P/'cover.jpg','cover one',50); put(P/'back.jpg','back one',50)
    db=f'C:/old/{tag}.brodalf'; os.makedirs('C:/old',exist_ok=True)
    cli('new',db,D,P); 
    for n,x in d.items(): cli('drive',db,x.root,n,quiet=True)
    cli('scan',db); 
    for x in d.values(): cli('backup',db,x.root,quiet=True)
    d['Red'].unplug(); time.sleep(1.2)
    t=D/'thesis.tmp'; put(t,'thesis draft 2',30); os.replace(t,D/'thesis.docx')
    put(D/'budget.xlsx','budget v2 in March',30); put(D/'cv.docx','cv new',30); (D/'letters/letter 7.txt').unlink()
    os.rename(P/'summer',P/'Portugal 2026'); shutil.copy2(D/'taxes/2026.txt',D/'taxes/2026 copy.txt')
    cli('backup',db,d['Green'].root,'--scan'); d['Green'].unplug(); time.sleep(1.2)
    t=D/'thesis.tmp'; put(t,'thesis final',5); os.replace(t,D/'thesis.docx')
    put(D/'taxes/2026.txt','tax 2026 sent',5); os.makedirs(D/'done'); os.rename(D/'letters/letter 1.txt',D/'done/letter 1.txt')
    os.rename(P/'cover.jpg',P/'x'); os.rename(P/'back.jpg',P/'cover.jpg'); os.rename(P/'x',P/'back.jpg')
    put(P/'Portugal 2026/beach 9.jpg','beach 9',5); shutil.copy2(P/'Portugal 2026/beach 1.jpg',P/'cover small.jpg')
    cli('backup',db,d['Blue'].root,'--scan'); d['Blue'].unplug()
    want=snap(roots)
    shutil.rmtree(home); 
    for q in Path('C:/old').glob(tag+'.*'): q.unlink()
    lad=Path(os.environ['LOCALAPPDATA'])/'BRODALF'; shutil.rmtree(lad,ignore_errors=True)
    return d,roots,want
def finish(s,st=True):
    try: s.a.close()
    except Exception as e: print(e)
    if s.a.alive(): s.a.p.kill()
@step('A: old drive first, in the window; same folders; newer drives later')
def _():
    d,roots,want=world('A','C:/Users/Public/annA'); g=globals(); g['wA']=(d,roots,want)
    os.makedirs('C:/new',exist_ok=True); s=S('A'); g['sA']=s
    d['Red'].plug(); s.start()
    s.a.keys('%f'); s.a.keys('r'); time.sleep(5); s.look('recover')
    s.path('C:\\new\\A.brodalf','save',wait=6)
    for k in range(3):
        if len(s.tops())>1 and not any('Restore it from' in c.window_text() for w in s.tops() if w.handle!=s.a.win.handle for c in s.a.uia(w).descendants()): s.press('OK','ok',timeout=4)
    for r in range(2):
        if not s.press('Restore it from my backup drives','rootq'): break
        time.sleep(1); s.look('afterrestoreq')
        s.press('was','back-where-it-was',timeout=5); time.sleep(3); s.look('restoring')
        s.press('Restore','do-restore',timeout=6); time.sleep(4); s.look('restored')
    print('--- on the PC now, against the last state'); diff(want,snap(roots))
@step('A2: Blue (newest) plugged in')
def _():
    d,roots,want=wA; s=sA
    d['Blue'].plug(); time.sleep(7); s.look('blue-in'); s.look('blue-main')
    s.press('Bring in what this drive knows','takein',wait=6); s.look('after-takein')
    s.press('OK','ok2',timeout=4)
    s.press('Bring them up to date','catchup',wait=4); s.press('Bring them up to date','catchup2',wait=6,timeout=8); s.look('after-catchup')
    for c in ('OK','Close'): s.press(c,'done',timeout=4)
    print('--- on the PC now'); diff(want,snap(roots))
    s.press('Scan now','scan',wait=6); s.look('scanned'); 
    s.a.keys('^1'); time.sleep(1); s.look('files')
    d['Green'].plug(); time.sleep(7); s.look('green-in')
    s.a.keys('{ESC}'); time.sleep(1)
    s.a.win.descendants(class_name='Button') and s.press('Back up','backup',wait=3); s.a.keys('{DOWN}{ENTER}'); time.sleep(8); s.look('backing')
    print('--- at the end'); diff(want,snap(roots))
    finish(s); cli('need','C:/new/A.brodalf'); cli('status','C:/new/A.brodalf'); cli('deleted','C:/new/A.brodalf')
    for x in d.values(): x.delete()
@step('B: files copied back by hand in Explorer into another folder, then the database; newest database copy damaged')
def _():
    d,roots,want=world('B','C:/Users/Public/annB'); s=S('B')
    for x in ('Green','Blue'): d[x].plug()
    cs=sorted(Path(d['Blue'].root).rglob('catalog-r*.brodalf')); b=bytearray(cs[-1].read_bytes()); m=len(b)//2; b[m:m+200]=b'\x55'*200; cs[-1].write_bytes(b); print('damaged',cs[-1])
    nh={n:Path('C:/Users/Public/annB2')/n for n in roots}
    src=next(Path(d['Green'].root).glob('BRODALF/*/Documents')).parent
    for n in roots: shutil.copytree(src/n,nh[n])
    print('--- copied by hand from Green'); diff(want,snap(nh))
    s.start(); s.a.keys('%f'); s.a.keys('r'); time.sleep(6); s.look('recover')
    s.path('C:\\new\\B.brodalf','save',wait=7)
    for k in range(3):
        if len(s.tops())>1 and not any('choose where' in c.window_text() for w in s.tops() if w.handle!=s.a.win.handle for c in s.a.uia(w).descendants()): s.press('OK','ok',timeout=4)
    for n in ('Documents','Pictures'):
        txt=' '.join(c.window_text() for w in s.tops() if w.handle!=s.a.win.handle for c in s.a.uia(w).descendants()); which='Pictures' if 'annB\\Pictures' in txt or 'annB/Pictures' in txt else 'Documents'
        if s.press('It is somewhere else','elsewhere',wait=3): s.folder(str(nh[which]),which,wait=6)
        s.look('after-'+which)
    print('--- on the PC now'); diff(want,snap(nh))
    s.press('Bring them up to date','catchup',wait=4); s.press('Bring them up to date','catchup2',wait=7,timeout=8); s.look('after-catchup')
    for c in ('OK','Close'): s.press(c,'done',timeout=4)
    print('--- on the PC after bringing up to date'); diff(want,snap(nh))
    s.look('warnings'); print(s.a.texts()[:6000])
    finish(s); cli('scan','C:/new/B.brodalf'); cli('need','C:/new/B.brodalf'); cli('status','C:/new/B.brodalf')
    lst=sorted(Path(d['Blue'].root).rglob('newest-copies-r*.txt')); print(lst[-1].read_text('utf8') if lst else 'no list')
    for x in d.values(): x.delete()

@step('C: older drive first; then the newest drive, whose newest database copy is damaged')
def _():
    d,roots,want=world('C','C:/Users/Public/annC'); s=S('C')
    d['Blue'].plug(); cs=sorted(Path(d['Blue'].root).rglob('catalog-r*.brodalf')); b=bytearray(cs[-1].read_bytes()); m=len(b)//2; b[m:m+200]=b'\x55'*200; cs[-1].write_bytes(b); print('damaged',cs[-1],'of',[c.name for c in cs]); d['Blue'].unplug()
    d['Red'].plug(); cli('recover',d['Red'].root,'C:/new/C.brodalf')
    for n,p in roots.items(): cli('restore','C:/new/C.brodalf',p,'--root',n)
    s.start('C:/new/C.brodalf'); time.sleep(3); s.look('open')
    d['Blue'].plug(); time.sleep(7); s.look('blue-in')
    s.press('Bring in what this drive knows','takein',wait=7); s.look('after')
    s.press('OK','ok',timeout=4); s.press('Close','close',timeout=2) if len(s.tops())>1 else None
    s.press('Bring in what this drive knows','takein-again',wait=7,timeout=6); s.look('after2')
    s.a.keys('{ESC}'); time.sleep(1); s.look('end')
    print('--- on the PC'); diff(want,snap(roots)); finish(s); cli('need','C:/new/C.brodalf'); cli('take-in','C:/new/C.brodalf',d['Blue'].root)
    for x in d.values(): x.delete()
