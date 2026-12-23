from kit import *
P=W+r"\Photos"; D=W+r"\Documents"
R,B=base(120,4,rmb=3500,bmb=3500)
a=A(DB); a.maxi(); a.idle()
def tabs():
    for i in range(1,8): a.tab(i); a.shot(f"a-tab{i}")
    a.tab(1); a.sel("Documents","y0"); a.shot("a-tree")
def kind():
    # a file whose place a folder of its name took: both are listed
    f=D+r"\y0\doc 000.txt"; os.remove(f); put(f+r"\inside.txt",b"now a folder"); a.scan(); a.clear(); a.sel("Documents","y0"); a.see("b-kind"); a.allback(); a.clear()
def pull():
    for i in range(40): put(P+rf"\video\more{i}.mp4",os.urandom(1<<20)*32)
    a.scan(); a.clear(); a.tab(3); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1.5); a.press("Back up",quiet=True); time.sleep(1); print("busy",a.busy()); B.unplug(); a.shot("c-pulled"); a.idle(t=300); a.see("c-end",30); a.clear(); a.see("c-after",30)
    B.plug(); time.sleep(3); a.idle(); a.see("c-back"); a.clear(); a.allback(); a.see("c-again"); a.clear()
def test():
    a.tab(3); a.row(237,"Red"); a.cmd(0) if 0 else None
    print(cli("status",DB)[-600:] if isinstance(cli("status",DB),str) else "")
def small():
    import win32gui
    win32gui.ShowWindow(a.win.handle,1); win32gui.MoveWindow(a.win.handle,20,20,980,620,True); time.sleep(1.5)
    for i in range(1,8): a.tab(i); a.shot(f"d-small{i}")
for f in (tabs,kind,pull,small):
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill(); cli("tree",DB); cli("status",DB); cli("need",DB)
