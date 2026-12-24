from lab import *
import traceback, hashlib, os, shutil, random
N=[0]
def sha(p): return hashlib.sha256(open(p,'rb').read()).hexdigest()
def tree(r):
    o={}
    for d,_,fs in os.walk(r):
        for f in fs:
            p=os.path.join(d,f)
            try: o[os.path.relpath(p,r)]=sha(p)
            except Exception as e: o[os.path.relpath(p,r)]='ERR '+str(e)
    return o
def show(tag):
    N[0]+=1; a.shot(f"{N[0]:02d}-{tag}")
    for w in a.dialogs():
        print("DLG",a.texts(w))
        if w.class_name()=='#32770' and not [c for c in w.descendants() if c.class_name()=='Button' and c.is_visible()]:
            try: print("UIA",[(c.element_info.control_type,c.window_text()) for c in a.uia(w).descendants()][:60])
            except Exception as e: print('uia',e)
def step(tag,fn,wait=1.5):
    print("=====",tag,time.strftime('%H:%M:%S'))
    try: fn()
    except Exception: traceback.print_exc(file=sys.stdout)
    time.sleep(wait); show(tag)
P=r"C:\Users\Public\home"
R=random.Random(5)
os.makedirs(P+r"\Documents\Letters"); os.makedirs(P+r"\Pictures\2025 Summer")
for i in range(60):
    open(P+rf"\Documents\Letters\letter {i}.txt","w").write(f"letter {i} v1 "*R.randint(1,900))
for i in range(40):
    open(P+rf"\Pictures\2025 Summer\IMG_{i}.jpg","wb").write(R.randbytes(R.randint(1000,900000)))
def dlgbtn(t):
    from pywinauto import Desktop
    for w in a.dialogs():
        for c in a.uia(w).descendants(control_type="Button"):
            if c.window_text().replace("&","").startswith(t):
                try: c.invoke()
                except Exception: c.click_input()
                return
        for ct in ("Hyperlink","RadioButton","CheckBox"):
            for c in a.uia(w).descendants(control_type=ct):
                if c.window_text().replace("&","").startswith(t): c.click_input(); return
    raise RuntimeError("no dialog button "+t)
a=App(); step("start",lambda:None)
step("new",lambda:a.button("New database"))
step("addfolder",lambda:dlgbtn("Add"))
step("typefolder",lambda:a.keys(P.replace(" ","{SPACE}")+r"\Documents{ENTER}"))
print(a.texts())
d=Drive("RedDisk",mb=1500)
step("plugged",lambda:None,6)
step("esc",lambda:a.keys("{ESC}"))
step("esc2",lambda:a.keys("{ESC}"))
db=r"C:\Users\Public\my.brodalf"
cli("new",db,P+r"\Documents",P+r"\Pictures")
a.close()
a=App(db,wait=6); step("open",lambda:None); print(a.texts()); print(a.menus())
step("setitup",lambda:dlgbtn("Set it up"),3)
step("name",lambda:a.keys("Red{ENTER}"),4)
step("after",lambda:dlgbtn("Back up now"),8)
step("after2",lambda:None,5)
print(a.texts()); print(a.menus())
t=tree(d.root); print(len(t)); 
print("PC files on drive:",{k for k in tree(P).values()}-set(t.values()))
step("backupmenu",lambda:a.button("Back up"),2)
a.keys("{ESC}")
step("restoretab",lambda:a.keys("^6"),2); print(a.texts())
step("restore everything",lambda:a.button("Restore everything"),3)
step("esc3",lambda:a.keys("{ESC}"))
cli("status",db); a.close()
