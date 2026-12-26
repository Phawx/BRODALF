from story import *
sys.stderr=sys.stdout
DBP.parent.mkdir(parents=True,exist_ok=True)
for i in range(6): w(f"Documents/doc{i}.txt",f"doc {i} v1\n"*20)
w("Documents/thesis.docx",b"thesis morning"*500)
NEWD=["Set it up","Set up drive","Back up now","OK"]; CK=["Check every copy"]
A={}
def s(): return A["s"]
def onred(b): return b in Dold["Red"].values(),b in Dold["Blue"].values()
@step
def first():
    cli("new",DBP,PC/"Documents"); A["s"]=S(); s().settle()
    for n,mb,fs in (("Red",1700,"ntfs"),("Blue",1100,"exfat")):
        A[n]=Drive(n,mb=mb,fs=fs); ALL.append(A[n]); time.sleep(3); s().settle(NEWD)
    drivecheck(ALL,"first"); untilgreen(s(),"morning",CK)
def round(n):
    print("ROUND",n)
    A["Red"].unplug(); time.sleep(2)
    w("Documents/thesis.docx",(f"thesis afternoon {n}"*400).encode()); w(f"Documents/new-chapter-{n}.docx",(f"new chapter {n}"*400).encode())
    time.sleep(20)
    s().app.win.minimize(); time.sleep(2); s().app.win.restore(); time.sleep(3); A["Red"].plug(); time.sleep(5); s().settle(["Check every copy"]); s().shot(f"r{n}-edited"); s().say(f"r{n} edited"); 
    s().app.win.set_focus(); time.sleep(1); s().app.button("Back up..."); time.sleep(1); s().shot(f"r{n}-menu")
    s().app.keys("{DOWN}"); s().shot(f"r{n}-menu2"); s().app.keys("{ENTER}"); time.sleep(3); s().settle(); s().shot(f"r{n}-after"); s().say(f"r{n} after backup")
    drivecheck(ALL,"after"); pc=tree(PC)
    for k in ("Documents/thesis.docx",f"Documents/new-chapter-{n}.docx"): print("ROUND",n,k,"on Red, on Blue:",onred(pc[k]))
@step
def round1(): round(1)
@step
def round2(): untilgreen(s(),"between",CK); round(2)
@step
def disaster():
    s().app.close(); a=tree(PC)
    cli("need",DBP); cli("recover",A["Red"].root,TMP/"r.brodalf"); shutil.move(str(PC),str(PC)+"-gone"); cli("restore",TMP/"r.brodalf",TMP/"back"); b=tree(TMP/"back"); print("LOST:",[k for k,h in a.items() if h not in b.values()]); (TMP/"r.brodalf").unlink()
@step
def behind():
    """an older version put back, never backed up; the database recovered from a drive"""
    shutil.move(str(PC)+"-gone",str(PC)); A["s"]=S(); s().settle(); scan(s()); untilgreen(s(),"b0",CK)
    for d in ALL: d.unplug()
    time.sleep(3); s().settle()
    w("Documents/doc1.txt","version two, never on a drive"); s().settle(); scan(s()); two=(PC/"Documents/doc1.txt").read_bytes()
    w("Documents/doc1.txt","version three"); scan(s())
    for d in ALL: d.plug()
    time.sleep(3); s().settle(); untilgreen(s(),"b1",CK); s().app.close(); w("Documents/doc1.txt",two)
    for x in DBP.parent.glob("family*"): x.unlink()
    cli("recover",A["Red"].root,DBP); A["s"]=S(); s().settle(["Not now","Later"]); s().shot("behind"); s().say("behind"); cli("versions",DBP,"Documents","doc1.txt")
    s().app.close(); cli("versions",DBP,"Documents","doc1.txt"); cli("need",DBP); cli("sets",DBP)
    drivecheck(ALL,"behind"); print("version two on Red, on Blue:",onred(hashlib.sha256(two).hexdigest()))
runall()
