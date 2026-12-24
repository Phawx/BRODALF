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
    R.plug(); cli('recover',R.root,'C:/new/D.brodalf'); cli('restore','C:/new/D.brodalf',D,'--root','Documents'); cli('scan','C:/new/D.brodalf')
    B.plug(); cli('take-in','C:/new/D.brodalf',B.root); cli('catch-up','C:/new/D.brodalf'); cli('catch-up','C:/new/D.brodalf')
    del os.environ['BRODALF_PASSPHRASE'],os.environ['BRODALF_NEW_PASSPHRASE']
    s=S('D'); s.start('C:/new/D.brodalf'); time.sleep(4); s.look('open')
    if len(s.tops())<2: s.press('Look at them','look',wait=3) or s.press('Bring them up to date','headline',wait=3)
    s.auto(['Bring them up to date','OK','Close'],2); time.sleep(3); s.look('after')
    s.auto(['Bring them up to date','OK','Close'],3); s.look('end')
    print('--- on the PC'); diff(want,snap(roots)); finish(s)
    for x in (R,B): x.delete()
