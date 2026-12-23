from c1lib import *
import sys
LANG=os.environ.get("M2LANG","")
S={}
def esc(a,n=4):
    for _ in range(n):
        if modal(a): a.keys("{ESC}"); time.sleep(.6)
def links(a):
    """the command links and buttons of the front dialog, by UI Automation"""
    r=[]
    for d in modal(a):
        try:
            for x in a.uia(d).descendants():
                if x.element_info.control_type=="Button" and x.window_text(): r.append(x)
        except Exception as e: print("uia",e)
    return r
def press(a,text,wait=10,must=True):
    end=time.time()+wait
    while time.time()<end:
        for x in links(a):
            if x.window_text().replace("&","").startswith(text):
                P("press link",repr(x.window_text()[:80])); 
                try: x.invoke()
                except Exception:
                    try: x.click_input()
                    except Exception as e: print(e)
                time.sleep(1); return True
        if ans(a,text,wait=.1,must=False): return True
        time.sleep(.4)
    if must: P("NO LINK",text,[x.window_text() for x in links(a)]); dump(a)
    return False
def show(a,tag):
    idle(a,quiet=2.5); snap(a,tag,True); main(a)
def big(a):
    b=[c for c in a.win.descendants(class_name="Button") if c.control_id()==125 and c.is_visible()]
    if not b: P("no big button"); return ""
    t=b[0].window_text(); P("BIG BUTTON",repr(t)); win32gui.PostMessage(b[0].handle,win32con.BM_CLICK,0,0); time.sleep(1.3); return t
def click_tree(a,name):
    from pywinauto import mouse
    t=a.win.descendants(class_name="SysTreeView32")[0]; r=t.rectangle()
    def go(n):
        if n.text().startswith(name): return n
        for c in n.children():
            x=go(c)
            if x: return x
    for root in t.roots():
        n=go(root)
        if n: n.ensure_visible(); c=n.client_rect(); mouse.click(coords=(r.left+c.left+15,r.top+(c.top+c.bottom)//2+2)); time.sleep(.7); return
def lock(root,exts=(".docx",".pdf",".jpg",".xlsx",".txt"),rename=True):
    n=0
    for p in list(Path(root).rglob("*")):
        if p.is_file() and p.suffix.lower() in exts and "READ ME" not in p.name:
            p.write_bytes(rnd.randbytes(p.stat().st_size+64)); n+=1
            if rename: p.rename(str(p)+".locked")
    P("encrypted",n,"in",root)
def fresh():
    shutil.rmtree(DOC,ignore_errors=True); shutil.rmtree(PIC,ignore_errors=True)
    for p in (U/"Documents").glob("family*"): p.unlink()
    shutil.rmtree(U/"AppData"/"Local"/"BRODALF",ignore_errors=True); ps("Remove-Item -Recurse HKCU:\\Software\\BRODALF -ErrorAction SilentlyContinue")
    files()
DB=U/"Documents"/"family.brodalf"
def setup(*names,mb=1500):
    D={}
    cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
    for n in names:
        D[n]=Drive(n,mb=mb); cli("drive",DB,D[n].root,n,"--location","shelf "+n,quiet=True); cli("backup",DB,D[n].root,quiet=True)
    return D
