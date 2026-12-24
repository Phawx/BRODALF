import sys; sys.stderr=sys.stdout
from e2lib import *
PCD=Drive("Data",mb=9000); PIC=Path(PCD.root)/"Photos"; make_pc(PIC); T=Truth(); ROOTS=[DOC,PIC]
app=None
def a_first():
    global app,red,blue
    app=FT(None); newdb(app,PIC); red=setup_drive(app,"Red"); red.unplug(); time.sleep(4); app.go("red pulled"); T.say(ROOTS)
    T.on["Red"]=set(tree(DOC).values())|set(tree(PIC).values())
    blue=setup_drive(app,"Blue"); T.say(ROOTS,[blue]); app.go("blue done"); app.press("Eject",quiet=True); time.sleep(2); blue.unplug(); time.sleep(4); app.go("both away"); app.risk("both away"); app.tabs("both away")
def b_week():
    fs=sorted(PIC.joinpath("2025").iterdir())
    for p in fs[:6]: p.write_bytes(R.randbytes(120000))
    (PIC/"2024").rename(PIC/"2024 Spain")
    for p in fs[6:10]: shutil.move(str(p),str(DOC/"Letters"/p.name))
    for p in fs[10:14]: p.unlink()
    for i in range(12): mk(PIC/"2026 Summer"/f"S{i:02}.jpg",300000)
    app.press("Scan now"); app.go("week scanned"); T.say(ROOTS); app.risk("week"); app.tabs("week")
def c_red():
    red.plug(); time.sleep(4); app.go("red back"); app.big(); app.go("red backed up"); T.say(ROOTS,[red]); app.tabs("red up",("local","files")); app.risk("red up")
def d_pull():
    for i in range(45): mk(PIC/"Videos"/f"V{i:02}.mp4",60_000_000)
    app.press("Scan now"); app.go("videos scanned"); app.big(); time.sleep(1.5); app.state("mid backup"); red.unplug(); time.sleep(5); app.go("red pulled mid backup"); T.say(ROOTS); app.risk("pulled"); app.tabs("pulled",("local","files"))
    print("(truth for Red below is after plugging it in again)"); red.plug(); time.sleep(4); T.say(ROOTS,[red]); app.go("red again after pull"); app.risk("red again")
    app.big(); app.go("red finished"); T.say(ROOTS,[red]); print("tmp:",[k for k in tree(red.root) if "tmp" in k])
def e_kill():
    global app
    red.unplug(); time.sleep(3); blue.plug(); time.sleep(4); app.go("blue in"); app.big(); time.sleep(2.5); app.state("blue mid"); app.kill(); print("KILLED"); T.say(ROOTS,[blue])
    app=FT(None,wait=5); app.go("reopened after kill","Open"); T.say(ROOTS,[blue]); app.risk("after kill"); app.big(); app.go("blue finished"); T.say(ROOTS,[blue]); app.tabs("blue fin",("local","files")); app.risk("blue fin")
def f_letter():
    global app,PIC,ROOTS
    blue.unplug(); time.sleep(3); PCD.unplug(); time.sleep(4); app.go("data disk gone while open"); app.press("Scan now"); app.idle(); app.state("scan without data disk"); app.go("scan without data disk after","Not now","Later"); app.risk("data gone"); 
    app.close(); app=FT(DB,wait=6); app.go("opened without data disk","Later","Not now")
    app.close(); swap_letter(PCD,"M"); PIC=Path("M:/Photos"); ROOTS[1]=PIC; app=FT(DB,wait=6); app.go("data disk on M"); T.say(ROOTS); app.tabs("on M",("files","local"))
    for p in sorted((PIC/"2026").iterdir())[:3]: p.write_bytes(R.randbytes(99999))
    app.press("Scan now"); app.go("edit on M"); T.say(ROOTS); red.plug(); time.sleep(4); app.go("red on M"); app.big(); app.go("red on M done"); T.say(ROOTS,[red])
def g_check():
    victim=[k for k in tree(red.root+"BRODALF") if k.endswith("S03.jpg")]; print(victim)
    p=red.root+"BRODALF\\"+victim[0]; b=bytearray(open(p,"rb").read()); b[1000]^=255; st=os.stat(p); open(p,"r+b").write(b); os.utime(p,(st.st_atime,st.st_mtime))
    app.tab("local"); app.press("Check every copy","Check"); app.go("checked red with damaged copy","Check"); T.say(ROOTS,[red]); app.risk("damaged"); app.big(); app.go("after damaged fix"); T.say(ROOTS,[red]); app.close()
run(a_first,b_week,c_red,d_pull,e_kill,f_letter,g_check)
