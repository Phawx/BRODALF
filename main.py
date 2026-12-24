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
    def auto(s,prios,rounds=10,idle=2):
        """answer whatever dialog is up, by the first of prios it has; stop when none is up for a while"""
        quiet=0
        for _ in range(rounds):
            ds=[w for w in s.tops() if w.handle!=s.a.win.handle]
            if not ds:
                quiet+=1
                if quiet>idle: return
                time.sleep(2); continue
            quiet=0; hit=None
            for w in ds:
                bs=[]
                try: bs=[c for c in s.a.uia(w).descendants() if c.element_info.control_type in('Button','RadioButton') and c.is_enabled()]
                except Exception as e: print('auto',e)
                for p in prios:
                    hit=next((c for c in bs if c.window_text().replace('&','').lower().startswith(p.lower())),None)
                    if hit: break
                if hit: break
            if not hit: print('  auto: nothing fits'); s.look('auto-stuck'); return
            print('  >> auto press',repr(hit.window_text()[:120]),flush=True)
            try: hit.invoke()
            except Exception:
                try: hit.click_input()
                except Exception as e: print('click',e)
            time.sleep(4); s.look('auto')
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


def spoil(c):
    b=bytearray(c.read_bytes()); m=len(b)//2; b[m:m+200]=b'\x55'*200; c.write_bytes(b); print('damaged',c)
@step('D: Blue encrypted; recovered and restored from Red, brought in what Blue knows; the window opened the next day')
def _():
    os.environ['BRODALF_PASSPHRASE']=os.environ['BRODALF_NEW_PASSPHRASE']='correct horse'
    R,B=Drive('Dred',mb=1500),Drive('Dblue',mb=1500); home=Path('C:/Users/Public/annD'); D=home/'Documents'; roots={'Documents':D}
    for i in range(1,5): put(D/f'letter {i}.txt',f'letter {i}',50)
    put(D/'thesis.docx','thesis draft 1',50)
    os.makedirs('C:/old',exist_ok=True); cli('new','C:/old/D.brodalf',D); cli('drive','C:/old/D.brodalf',R.root,'Red'); cli('drive','C:/old/D.brodalf',B.root,'Blue','--encrypt'); cli('scan','C:/old/D.brodalf')
    for x in (R,B): cli('backup','C:/old/D.brodalf',x.root,quiet=True)
    R.unplug(); time.sleep(1.2); put(D/'thesis.docx','thesis final',5); put(D/'cv.docx','cv',5); cli('backup','C:/old/D.brodalf',B.root,'--scan'); B.unplug(); want=snap(roots)
    os.makedirs('C:/new',exist_ok=True); shutil.rmtree(home); [q.unlink() for q in Path('C:/old').glob('D.*')]
    R.plug(); cli('recover',R.root,'C:/new/D.brodalf'); print(sorted(q.name for q in Path('C:/new').iterdir())); cli('restore','C:/new/D.brodalf',D,'--root','Documents'); cli('scan','C:/new/D.brodalf')
    B.plug(); cli('take-in','C:/new/D.brodalf',B.root)
    del os.environ['BRODALF_PASSPHRASE'],os.environ['BRODALF_NEW_PASSPHRASE']
    cli('catch-up','C:/new/D.brodalf')
    s=S('D'); s.start('C:/new/D.brodalf'); time.sleep(4); s.look('open')
    if len(s.tops())<2: s.press('Look at them','look',wait=3) or s.press('Bring them up to date','headline',wait=3)
    s.auto(['Bring them up to date'],1); s.look('asked'); s.a.keys('{ESC}'); time.sleep(3); s.look('cancelled')
    if len(s.tops())<2: s.press('Look at them','look2',wait=3) or s.press('Bring them up to date','headline2',wait=3)
    s.auto(['Bring them up to date'],1); s.look('asked2'); s.a.keys('correct horse'); s.look('typed',True); s.a.keys('{ENTER}'); time.sleep(5); s.look('after')
    s.auto(['OK','Close'],3); s.look('end')
    print('--- on the PC'); diff(want,snap(roots)); finish(s)
    for x in (R,B): x.delete()

@step('C: recovered from Red, then Blue in the window, its newest database copy damaged')
def _():
    d,roots,want=world('C','C:/Users/Public/annC'); R,G,B=d['Red'],d['Green'],d['Blue']
    B.plug()
    cs=sorted(Path(B.root).rglob('catalog-r*.brodalf')); print([c.name for c in cs]); B.unplug()
    # Green: week 3 is its newest; one more backup there first would need the old PC, so Green's newest is damaged: its older one is sound
    G.plug(); cs=sorted(Path(G.root).rglob('catalog-r*.brodalf')); spoil(cs[-1]); G.unplug()
    R.plug(); os.makedirs('C:/new',exist_ok=True); cli('recover',R.root,'C:/new/C.brodalf')
    for n,x in roots.items(): cli('restore','C:/new/C.brodalf',x,'--root',n)
    cli('scan','C:/new/C.brodalf')
    s=S('C'); s.start('C:/new/C.brodalf'); time.sleep(3)
    G.plug(); time.sleep(8); s.look('green-in')
    s.auto(['Bring in what this drive knows'],1); time.sleep(4); s.look('took-in'); s.auto(['OK','Close','Not now'],4); s.look('green-after')
    B.plug(); time.sleep(8); s.look('blue-in')
    s.auto(['Bring in what this drive knows','Bring them up to date','OK','Close'],8); time.sleep(3); s.look('end')
    print('--- on the PC'); diff(want,snap(roots)); finish(s); cli('status','C:/new/C.brodalf')
    for x in d.values(): x.delete()

@step('E: two weeks on Blue, the last database copy damaged; Red first; the window')
def _():
    R,B=Drive('Ered',mb=1500),Drive('Eblue','exfat',mb=1500); home=Path('C:/Users/Public/annE'); D=home/'Documents'; roots={'Documents':D}; db='C:/old/E.brodalf'
    for i in range(1,5): put(D/f'letter {i}.txt',f'letter {i}',50)
    put(D/'thesis.docx','thesis draft 1',50)
    cli('new',db,D); cli('drive',db,R.root,'Red'); cli('drive',db,B.root,'Blue'); cli('scan',db)
    for x in (R,B): cli('backup',db,x.root,quiet=True)
    R.unplug(); time.sleep(2.2); put(D/'thesis.docx','thesis final',5); cli('backup',db,B.root,'--scan',quiet=True); time.sleep(2.2)
    put(D/'cv.docx','cv',5); cli('backup',db,B.root,'--scan',quiet=True); want=snap(roots)
    spoil(sorted(Path(B.root).rglob('catalog-r*.brodalf'))[-1]); B.unplug()
    shutil.rmtree(home); [q.unlink() for q in Path('C:/old').glob('E.*')]
    R.plug(); cli('recover',R.root,'C:/new/E.brodalf'); cli('restore','C:/new/E.brodalf',D,'--root','Documents'); cli('scan','C:/new/E.brodalf')
    s=S('E'); s.start('C:/new/E.brodalf'); time.sleep(3)
    B.plug(); time.sleep(8); s.look('blue-in')
    s.auto(['Bring in what this drive knows'],1); time.sleep(4); s.look('took-in')
    s.auto(['Bring them up to date','OK','Close'],5); time.sleep(3); s.look('end')
    print('--- on the PC: only cv.docx is out of reach'); diff(want,snap(roots))
    s.press('Show the log','log',wait=2); finish(s); cli('status','C:/new/E.brodalf'); cli('take-in','C:/new/E.brodalf',B.root)
    # the window recovers from Blue: the damaged copy passed over, with its note
    shutil.rmtree(home); shutil.rmtree(Path(os.environ['LOCALAPPDATA'])/'BRODALF',ignore_errors=True); R.unplug()
    s=S('F'); s.start(); s.a.keys('%f'); s.a.keys('r'); time.sleep(6); s.look('recover'); s.press('Recover it','recover-it',wait=4)
    s.path('C:\\new\\F.brodalf','save',wait=7); s.auto(['OK','Close'],2); s.look('end'); finish(s)
    print(sorted(q.name for q in Path('C:/new').iterdir())); cli('status','C:/new/F.brodalf')
    for x in (R,B): x.delete()
