from lab import *
import hashlib, shutil, traceback, datetime, random
from h import World, snap, diff, H
import h
class W2(World):
    def __init__(s,seed):
        s.r=random.Random(seed); s.day=0
ww=W2(7); make=ww.make
HOME=Path('C:/Users/Public/Anna'); 
def wr(p,b):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b)
def day(n):  # move the PC's clock on
    ps(f"Set-Date (Get-Date).AddDays({n})")
def step(name,f):
    try: print(f'\n######## {name}  {datetime.datetime.now()}'); return f()
    except Exception: print('STEP FAILED',name); traceback.print_exc(file=sys.stdout)
    finally: sys.stdout.flush()
def fresh(base,n1=24,n2=40):
    D,P=base/'Documents',base/'Pictures'
    for i in range(n1):
        e=['txt','docx','xlsx','pdf','csv'][i%5]; wr(D/['Letters','Money','School'][i%3]/f'paper {i:02}.{e}',make(e))
    for i in range(n2): wr(P/f'20{18+i%3}'/f'IMG_{i:04}.jpg',make('jpg'))
    return D,P
def shown(app):
    r=[]
    for w in app.app.windows():
        try:
            if w.is_visible() and w.handle!=app.win.handle and w.rectangle().width()>50 and w.class_name() not in('tooltips_class32','IME','MSCTFIME UI'): r.append(w)
        except Exception: pass
    return r
def dump(app,w,lim=60):
    try:
        u=app.uia(w); n=0
        for c in u.descendants():
            t=(c.window_text() or '').replace('\n',' / '); k=c.element_info.control_type
            if t and k not in('TitleBar','ScrollBar','Thumb','Image'):
                print(f'   {k}: {t[:420]}' + ('' if c.is_enabled() else ' (grey)')); n+=1
                if n>lim: print('   ...'); break
    except Exception as e: print('   uia:',e)
def top(app,lim=14):
    # what the window says outside its lists
    for c in app.win.descendants():
        try:
            if c.is_visible() and c.class_name() in('Static','Button','SysLink','BRODALF_BAR','Edit') and len(c.window_text())>2: print('   |',c.class_name(),repr(c.window_text()[:500]),'' if c.is_enabled() else '(grey)')
        except Exception: pass
def settle(app,t=60,quiet=2.5):
    # wait until no job runs: the texts stop changing
    last=None; same=time.time(); end=time.time()+t
    while time.time()<end:
        try: cur=[c.window_text() for c in app.win.descendants() if c.is_visible()]
        except Exception: cur=None
        if cur!=last: last=cur; same=time.time()
        if time.time()-same>quiet: return
        time.sleep(.4)
def defaults(app,name,folder=None,answers=None,maxn=10):
    """answers each window that comes with its default choice (Enter); a folder picker gets `folder`"""
    from pywinauto.keyboard import send_keys
    answers=dict(answers or {})
    for i in range(maxn):
        t=time.time()
        while time.time()-t<12 and not shown(app): time.sleep(.3)
        ds=shown(app)
        if not ds: print('  no more windows'); return
        w=ds[0]; time.sleep(.6); print(f'  -- window {i}: {w.window_text()!r} {w.class_name()}'); app.shot(f'{name}-{i}')
        picker = any(c.class_name() in('SHELLDLL_DefView','DUIViewWndClassName') for c in w.descendants())
        if not picker: dump(app,w)
        w.set_focus()
        a=answers.pop(i,None)
        if picker: send_keys('%d' if False else '',pause=.01); e=[c for c in w.descendants(class_name='Edit') if c.is_visible()][-1]; e.set_edit_text(str(folder)); print('  folder:',folder); send_keys('{ENTER}'); time.sleep(1); 
        elif a: send_keys(a,with_spaces=True)
        else: send_keys('{ENTER}')
        time.sleep(1.5); settle(app,90)
def compare(tag,want,got,show=6):
    m,b,x=diff(want,got); print(f'COMPARE {tag}: want {len(want)} got {len(got)} missing {len(m)} {m[:show]} wrong {len(b)} {b[:show]} extra {len(x)} {x[:show]}')
def st(base): return {k.replace('\\','/'):v for k,v in snap(str(base)).items()}
