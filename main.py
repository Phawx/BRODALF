from story import *
sys.stderr=sys.stdout
DBP.parent.mkdir(parents=True,exist_ok=True)
for i in range(6): w(f"Documents/doc{i}.txt",f"doc {i} v1\n"*20)
NEWD=["Set it up","Set up drive","Back up now","OK"]; CK=["Check every copy"]; A={}
def s(): return A["s"]
@step
def first():
    cli("new",DBP,PC/"Documents"); A["s"]=S(); s().settle()
    for n,mb,fs in (("Red",1700,"ntfs"),("Blue",1100,"exfat")):
        A[n]=Drive(n,mb=mb,fs=fs); ALL.append(A[n]); time.sleep(3); s().settle(NEWD)
    drivecheck(ALL,"first"); untilgreen(s(),"first",CK)
def fmt(n,how):
    """formatted while BRODALF is open and another window is in front; then back to BRODALF"""
    np=subprocess.Popen(["notepad.exe"]); time.sleep(3); s().shot(f"{how}-{n}-away")
    print(ps(f"Format-Volume -DriveLetter {A[n].letters[0]} -FileSystem {'NTFS' if n=='Red' else 'exFAT'} -NewFileSystemLabel '{n}' -Force -Confirm:$false")); Dold[n]={}
    time.sleep(3); np.kill(); s().app.win.minimize(); time.sleep(1); s().app.win.restore(); s().app.win.set_focus(); time.sleep(5); s().shot(f"{how}-{n}-back"); s().settle(["Set it up","Set up","Back up now"]); s().shot(f"{how}-{n}-settled")
    s().say("after format"); drivecheck(ALL,"fmt"); untilgreen(s(),f"{how}-{n}",["Set it up","Back up now"]+CK)
@step
def f1(): fmt("Red","a")
@step
def f2(): fmt("Blue","b")
runall()
