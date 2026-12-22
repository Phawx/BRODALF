from lab import *
import traceback, threading, ctypes, time, shutil
from ctypes import wintypes
W=Path("C:/w"); W.mkdir(exist_ok=True)
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=wintypes.HANDLE
def hold(p,s):
    h=k.CreateFileW(str(p),0x80000000,7,None,3,0x80,None)
    if h in (None,-1,2**64-1): return 0
    time.sleep(s); k.CloseHandle(wintypes.HANDLE(h)); return 1
def step(f,*a):
    print("\n=====",f.__name__,*a); t=time.time()
    try: f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)
    print("-----",round(time.time()-t,1),"s",flush=True)
def make(name,n):
    s=W/name; s.mkdir()
    for i in range(n): (s/f"f{i}.txt").write_text(f"{name} {i}\n"*5)
    db=W/(name+".brodalf"); cli("new",db,s); return s,db
def sync_client():
    "a sync client / indexer: whenever the database file changed, reads it for 0.6 s, sharing everything"
    s,db=make("sync",1500); d=Drive("Red",mb=1200); cli("scan",db); cli("drive",db,d.root,"Red")
    stop=[0]; reads=[0]
    def w():
        last=0
        while not stop[0]:
            try: m=os.stat(db).st_mtime_ns
            except OSError: time.sleep(.02); continue
            if m!=last: last=m; reads[0]+=hold(db,.6)
            time.sleep(.05)
    t=threading.Thread(target=w); t.start()
    res=[]
    for i in range(8):
        for j in range(20): (s/f"new{i}-{j}.txt").write_text(f"n{i}{j}")
        r,o=cli("backup",db,"Red","--scan"); res.append(r)
    stop[0]=1; t.join(); print("SYNC CLIENT: backup --scan exit codes",res,"reads",reads[0]); cli("status",db)
def other_command():
    "a second command that only looks (status) started again and again while backups run"
    s,db=make("second",1500); d=Drive("Blue",mb=1200); cli("scan",db); cli("drive",db,d.root,"Blue")
    stop=[0]; n=[0]
    def w():
        while not stop[0]: cli("status",db,quiet=True); n[0]+=1
    T=[threading.Thread(target=w) for _ in range(2)]; [t.start() for t in T]
    res=[]
    for i in range(40):
        (s/f"new{i}.txt").write_text(f"n{i}")
        while True:
            r,o=cli("backup",db,"Blue","--scan",quiet=True)
            if r!=4: break
        res.append(r)
        if r not in (0,): print(o[-700:])
    stop[0]=1; [t.join() for t in T]; print("SECOND COMMAND: backup exit codes",res,"status runs",n[0])
def window():
    s,db=make("win",50); cli("scan",db)
    (s/"later.txt").write_text("x")
    t=threading.Thread(target=hold,args=(db,25)); t.start(); time.sleep(.3)
    app=App(db,wait=9); app.shot("window-while-another-program-reads-db"); print([w.window_text() for w in app.dialogs()])
    for w in app.dialogs():
        try: print(app.texts(w))
        except Exception as e: print(e)
    t.join(); app.shot("after"); app.close()
for f in (sync_client,other_command,window): step(f)
