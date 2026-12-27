from lab import *
import traceback, shutil
W=Path("C:/Work"); D=W/"Documents"; DB="C:/Work/my.brodalf"
def dl(a,tag):
    for w in a.dialogs():
        try:
            print("DIALOG",tag); print(a.texts(w)[:1500])
            if w.class_name()=="#32770":
                try: print([x.window_text() for x in a.uia(w).descendants() if x.window_text()][:20])
                except Exception as e: print(e)
        except Exception as e: print(e)
def run(kind):
    print("#########",kind)
    for x in W.glob("*.brodalf*"): x.unlink()
    shutil.rmtree(D,ignore_errors=True); D.mkdir(parents=True)
    for i in range(50): (D/f"letter {i}.txt").write_text(f"letter {i}")
    red=Drive("Red"+kind[:3],fs="ntfs",mb=1500); blue=Drive("Blue"+kind[:3],fs="exfat",mb=1500)
    cli("new",DB,D,quiet=True); cli("drive",DB,red.root,"Red","--yes",quiet=True); cli("drive",DB,blue.root,"Blue","--yes",quiet=True); cli("backup",DB,"Red","Blue","--scan",quiet=True); cli("drives",DB)
    red.unplug(); cli("need",DB); red.plug()
    l=red.letters[0]
    if kind=="format": diskpart([f'select vdisk file="{red.vhd}"',f"select volume {l}",'format fs=ntfs quick label="NEW" override'])
    else: diskpart([f'select vdisk file="{red.vhd}"',"clean","convert gpt","create partition primary",'format fs=ntfs quick label="NEW"',f"assign letter={l}"])
    time.sleep(2); print("on the drive:",os.listdir(red.root)); cli("need",DB); cli("status",DB,"Red")
    a=App(DB,wait=9); a.shot(kind+"-1"); dl(a,kind+"-1"); a.keys("{ESC}"); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(6); a.shot(kind+"-2"); dl(a,kind+"-2"); a.keys("{ESC}"); a.close()
    cli("need",DB); cli("status",DB,"Red"); red.delete(); blue.delete()
for k in("format","repartition"):
    try: run(k)
    except Exception: traceback.print_exc()
