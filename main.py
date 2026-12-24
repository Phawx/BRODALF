import sys; sys.stderr=sys.stdout
from e2lib import *
PCD=Drive("Data",mb=5000); PIC=Path(PCD.root)/"Photos"; make_pc(PIC); T=Truth(); ROOTS=[DOC,PIC]
def later(days): print(ps(f"Set-Date (Get-Date).AddDays({days})")); time.sleep(3)
def a_first():
    global app,red,blue
    app=FT(None); newdb(app,PIC); red=setup_drive(app,"Red",3000); red.unplug(); blue=setup_drive(app,"Blue",3000); T.say(ROOTS,[blue]); red.plug(); T.say(ROOTS,[red]); red.unplug(); blue.unplug(); time.sleep(4); app.go("both away")
def b_noscan():
    # weeks pass with the window open; files change; nobody scans
    for p in sorted((PIC/"2025").iterdir())[:7]: p.write_bytes(R.randbytes(88888))
    mk(DOC/"Taxes"/"new return.docx",20000); app.state("edited, not scanned"); T.say(ROOTS)
    later(21); time.sleep(65); app.go("3 weeks later, not scanned"); T.say(ROOTS); app.risk("3 weeks")
    red.plug(); time.sleep(5); app.go("red after 3 weeks"); app.big(); app.go("big after 3 weeks","Scan first","Scan and","Scan"); app.state("after big"); T.say(ROOTS,[red])
    app.big(); app.go("big again","Scan first","Scan"); T.say(ROOTS,[red]); app.risk("3 weeks red")
def c_check():
    victim=[k for k in tree(red.root+"BRODALF") if k.endswith("IMG_2026_003.jpg")]; print(victim); p=red.root+"BRODALF\\"+victim[0]; b=bytearray(open(p,"rb").read()); b[1000]^=255; st=os.stat(p); f=open(p,"r+b"); f.write(b); f.close(); os.utime(p,(st.st_atime,st.st_mtime))
    v2=[k for k in tree(red.root+"BRODALF") if k.endswith("IMG_2026_004.jpg")]; os.remove(red.root+"BRODALF\\"+v2[0]); T.say(ROOTS,[red])
    print(app.sel("Red")); app.pressx("Check every copy"); app.go("checked red","Not now","Close"); app.risk("damaged"); app.tabs("damaged",("local",)); app.big(); app.go("after damaged fix","Scan"); T.say(ROOTS,[red]); app.risk("after fix")
def d_months():
    red.unplug(); later(100); time.sleep(65); app.go("100 days later"); app.close(); blue.plug(); 
    global app2
def e_reopen():
    global app
    app=FT(DB,wait=6); app.go("reopened after 100 days with blue","Not now","Later"); app.big(); app.go("blue backed up","Not now","Later"); T.say(ROOTS,[blue]); app.risk("blue 100 days"); app.tabs("blue 100",("local",))
def f_small():
    global green
    for i in range(30): mk(PIC/"Videos"/f"V{i:02}.mp4",40_000_000)
    blue.unplug(); time.sleep(3); app.press("Scan now"); app.go("videos scanned","Not now"); green=Drive("Green",fs="exfat",mb=1300); time.sleep(4); app.press("Set it up"); app.press("Set up drive"); time.sleep(1.5); app.press("Back up now"); time.sleep(3); green.unplug(); time.sleep(4); app.go("green pulled"); T.say(ROOTS); app.risk("green pulled")
    green.plug(); time.sleep(4); app.go("green again"); T.say(ROOTS,[green]); app.big(); app.go("green full","Not now"); T.say(ROOTS,[green]); app.risk("green full"); app.tabs("green full",("local","next"))
def g_rest():
    red.plug(); blue.plug(); time.sleep(5); app.go("three drives in"); app.big(); app.go("big three","Not now"); T.say(ROOTS,[red,blue,green]); app.risk("three"); app.big(); app.go("big three 2","Not now"); T.say(ROOTS,[red,blue,green]); app.risk("three 2"); app.tabs("three",("local",))
def h_lost():
    blue.unplug(); time.sleep(3); app.sel("Blue"); app.press("More"); app.state("local more menu"); app.keys("{ESC}")
    app.menu("Tools->Backup dr&ives and extra places->#0->#10") if False else None
def i_ransom():
    # everything rewritten and renamed, as ransomware does
    for r in ROOTS:
        for p in [Path(d)/f for d,_,fs in os.walk(r) for f in fs if not f.endswith(".mp4")]: p.write_bytes(R.randbytes(9999)); p.rename(str(p)+".locked")
    app.press("Scan now"); app.go("after ransom","Not now","Leave it for now"); app.big(); app.go("big after ransom","Not now","Cancel"); T.say(ROOTS,[red,green]); app.risk("ransom"); app.close()
run(a_first,b_noscan,c_check,d_months,e_reopen,f_small,g_rest,h_lost,i_ransom)
