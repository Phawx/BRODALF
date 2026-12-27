from story import *
PW={"BRODALF_NEW_PASSPHRASE":"correct horse","BRODALF_PASSPHRASE":"correct horse"}
def run(kind,fs1,fs2,seed):
    os.environ.pop("BRODALF_PASSPHRASE",None); os.environ.pop("BRODALF_NEW_PASSPHRASE",None)
    rnd=random.Random(seed); top=W/kind; pc=top/"pc"; make(pc,1500,30,25,rnd); db=top/"my.brodalf"
    enc=[] if kind.startswith("plain") else ["--encrypt"]+(["--hide-names"] if "hid" in kind else [])
    if enc: os.environ.update(PW)
    red=Drive("Red",fs=fs1,mb=8000); blue=Drive("Blue",fs=fs2,mb=8000)
    cli("new",db,pc/"docs",pc/"pics",quiet=True); cli("scan",db,quiet=True)
    if enc: cli("passphrase",db,quiet=True)
    cli("drive",db,red.root,"Red",*enc,quiet=True)
    p=bg("backup",db,red.root); when(p,red.root,rnd.randrange(3,200)); red.unplug(); done(p)
    cli("need",db); cli("status",db); red.plug(); cli("status",db)
    edit(pc,rnd,60,"a",25)
    p=bg("backup",db,red.root,"--scan"); when(p,red.root,rnd.randrange(20,200)); kill(p); done(p)
    if not enc: print("tmp on Red:",[k for k in tree(red.root) if k.endswith("tmp")][:5])
    cli("leftovers",db,red.root,"--remove","--yes")
    cli("status",db); r=cli("backup",db,red.root,"--scan"); cli("check",db,red.root); cli("need",db)
    if not enc: held("after red",pc,red.root)
    cli("drive",db,blue.root,"Blue",*enc,quiet=True); cli("backup",db,blue.root); cli("need",db)
    if not enc: held("after blue",pc,blue.root)
    # two cuts in a row, with work in between, some of it while the backup runs
    edit(pc,rnd,120,"b",25)
    p=bg("backup",db,red.root,"--scan"); when(p,red.root,rnd.randrange(10,120)); edit(pc,rnd,60,"c",25); time.sleep(.2); red.unplug(); done(p); red.plug()
    edit(pc,rnd,60,"d",25)
    p=bg("backup",db,red.root,"--scan"); when(p,red.root,rnd.randrange(10,120)); edit(pc,rnd,30,"e",25); kill(p); done(p)
    want=tree(pc); inred=set(shas(red.root))
    shutil.move(str(pc),str(top/"oldpc")); shutil.move(str(db),str(top/"old.brodalf"))
    order=[blue,red] if rnd.random()<.6 else [red,blue]; order[1].unplug(); n=top/"new.brodalf"
    print("ORDER",[d.label for d in order]); cli("recover",order[0].root,n); cli("restore",n,top/"r1"); compare(kind+" r1 (one drive)",want,tree(top/"r1"))
    order[1].plug(); cli("need",n); cli("take-in",n,order[1].root); cli("take-in",n,order[0].root); cli("restore",n,top/"r2"); got=tree(top/"r2"); compare(kind+" r2",want,got)
    if not enc: print("OF THOSE, WHOLE ON RED:",[k for k in want if got.get(k)!=want[k] and want[k] in inred][:20])
    # live on at the new PC: in place
    cli("root-move",n,"docs",top/"r2/docs"); cli("root-move",n,"pics",top/"r2/pics"); cli("scan",n); cli("catch-up",n); now=tree(top/"r2"); compare("catch-up kept all",got,now)
    cli("backup",n,"--plugged","--scan"); cli("need",n); cli("check",n,red.root); cli("check",n,blue.root)
    if not enc: held("red",top/"r2",red.root); held("blue",top/"r2",blue.root)
    red.delete(); blue.delete(); shutil.rmtree(top,ignore_errors=True)
import sys as S
for i,(k,a,b) in enumerate([("plain1","exfat","ntfs"),("hid1","ntfs","exfat"),("plain2","ntfs","fat32"),("enc1","fat32","ntfs"),("plain3","exfat","exfat")]): step(k,run,k,a,b,i+50)
