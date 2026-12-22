from kit import *
files(120,0)
os.makedirs(W+r"\out")
R=Drive("Red",mb=1500); B=Drive("Blue",mb=1500)
cli("new",DB,W+r"\Documents",W+r"\Photos",quiet=True); cli("scan",DB,quiet=True)
cli("drive",DB,R.root,"Red","--location","Box 1",quiet=True); cli("drive",DB,B.root,"Blue","--location","Box 2",quiet=True)
cli("backup",DB,"--plugged",quiet=True)
D=W+r"\Documents"; orig={**{"Documents\\"+k:v for k,v in tree(D).items()},**{"Photos\\"+k:v for k,v in tree(W+r"\Photos").items()}}
T0=tree(D)
a=A(DB); a.maxi(); a.idle()
def folder_():
    a.sel(r"\Documents".strip("\\"),"y1"); a.menu("Tools->Restore what is selected..."); a.flow("a-folder","@"+W+r"\out\one"); a.clear()
    cmp(D+r"\y1",W+r"\out\one"); print(list(tree(W+r"\out\one"))[:3])
def mk(): os.makedirs(W+r"\out\one"); os.makedirs(W+r"\out\all"); os.makedirs(W+r"\out\del"); os.makedirs(W+r"\out\file"); os.makedirs(W+r"\out\chg")
def edit():
    for i in range(3): put(rf"{D}\y0\doc {i*4:03}.txt",b"changed"*50)
    for i in range(3): os.remove(rf"{D}\y1\doc {i*4+1:03}.txt")
    shutil.rmtree(D+r"\y3")
    a.menu("Tools->Scan the backup roots for changes now"); a.idle(); a.see("b-scan",10); a.clear()
def one_older():
    a.sel("Documents","y0"); a.row(129,"doc 000"); a.see("c-filesel"); 
    a.row(104,"","select"); 
    c=a.rows(104)
    for i in range(c.item_count()): print("   det",[c.get_item(i,j).text() for j in range(c.column_count())])
    a.menu("Tools->Restore what is selected..."); a.flow("c-one","@"+W+r"\out\file"); a.clear(); print({k:v==T0.get("y0\\"+os.path.basename(k)) for k,v in tree(W+r"\out\file").items()})
def deleted():
    a.menu("Tools->Restore deleted files..."); a.see("d-del"); a.press("Put"); a.idle(); a.see("d-del2"); a.clear(); print("back?",{k:os.path.exists(D+"\\"+k) for k in T0 if k.startswith("y3") or k in(r"y1\doc 001.txt",r"y1\doc 005.txt")} )
def everything():
    a.tab(6); a.button("Restore everything"); a.flow("e-all","@"+W+r"\out\all"); a.clear(); cmp(orig,W+r"\out\all","orig","all")
def again():
    a.tab(6); a.button("Restore everything"); a.flow("f-again","@"+W+r"\out\all"); a.clear()
def ransom():
    for b,_,fs in os.walk(D):
        for f in fs: 
            p=os.path.join(b,f); d=open(p,"rb").read(); open(p,"wb").write(bytes(x^0x5a for x in d)); os.rename(p,p+".locked")
    put(D+r"\READ_ME_TO_DECRYPT.txt",b"pay")
    a.menu("Tools->Scan the backup roots for changes now"); a.idle(); a.see("g-ransomscan",12); a.clear()
    a.menu("Tools->Back up to every plugged-in drive"); a.idle(20); a.see("g-guard",12); a.press("Show the changed"); a.see("g-list"); a.press("Restore all of these"); a.flow("g-rest","@"+W+r"\out\chg"); a.clear()
    cmp(T0,W+r"\out\chg","T0","chg")
    for r in(R,B): print(r.label, sum(1 for b,_,f in os.walk(r.root+"BRODALF") for x in f if ".locked" in x),"locked on drive")
def after():
    a.see("h-after",12); a.tab(6); a.see("h-resttab"); print(a.alltext(271)); cli("status",DB); cli("changed",DB)
for f in(mk,folder_,edit,one_older,deleted,everything,again,ransom,after): step(f); a.clear()
a.kill()
