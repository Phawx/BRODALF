from lab import *
import random, shutil
os.environ["BRODALF_TEST_IMAGE_AS_DISK"]="1"
bad=[]
def ck(name, ok, more=""):
    print(("ok   " if ok else "FAIL ")+name, "" if ok else more, flush=True)
    if not ok: bad.append(name)
src=Path("C:/work/Docs"); src.mkdir(parents=True)
for i in range(12): (src/f"f{i}.txt").write_bytes(random.randbytes(3000))
R=Drive("Red"); B=Drive("Blue"); S=Drive("Spare","exfat")
db="C:\\work\\a.brodalf"; cli("new",db,str(src),quiet=True); cli("option",db,"reserve_mb","1MB",quiet=True); cli("scan",db,quiet=True)
cli("drive",db,R.root,"Red"); cli("drive",db,B.root,"Blue"); cli("backup",db,"Red","Blue")
c,o=cli("need",db); ck("as two disks",c==0,o)
# clone by copying
print(ps(f"robocopy {R.root} {S.root} /E /COPY:DAT /XD 'System Volume Information' | Out-Null"))
c,o=cli("need",db); ck("a7-8 one note",o.count("plugged in at two places")==1,o); a=o
c,o=cli("sets",db); ck("a7-8 same places again",o.count("plugged in at two places")==1 and f"{R.root}, where it was seen first" in a,o)
app=App(db,wait=12); app.shot("1-two-disks"); print([w.window_text() for w in app.dialogs()])
for w in app.dialogs():
    try: app.uia(w).print_control_identifiers()
    except Exception as e: print("uia",e)
app.keys("{ESC}"); time.sleep(2); app.shot("2-after"); app.close()
cli("status",db)
S.unplug(); c,o=cli("need",db); ck("a4-4 past tense","was plugged in at two places" in o and "is plugged in at two" not in o,o); S.plug()
# make it a drive of its own in the window
app=App(db,wait=12)
ds=app.dialogs(); print([w.window_text() for w in ds])
try:
    d=app.uia(ds[0]); b=[x for x in d.descendants(control_type="Button") if "drive of its own" in x.window_text()]; print(b); b[0].click_input()
except Exception as e: print("click",e)
time.sleep(12); app.shot("3-own"); [print(app.texts(w)) for w in app.dialogs()]; app.keys("{ESC}"); time.sleep(2); app.shot("4-own"); app.close()
c,o=cli("drives",db); ck("a4-4 a drive of its own","Red 2" in o,o)
c,o=cli("need",db); ck("a4-4 all count",c==0 and "two places" not in o,o); cli("status",db)
# copies gone
top=next(Path(R.root+"BRODALF").glob("*-*"))
app=App(db,wait=10); shutil.rmtree(top/"Docs"); app.shot("5-before-gone"); app.close()
app=App(db,wait=12); app.shot("6-gone"); app.close()
c,o=cli("status",db,"Red"); ck("a4-3 12 gone","12 copies missing" in o,o)
c,o=cli("backup",db,"Red"); ck("a4-3 copied again","12 copied" in o,o)
# an older image put back
B.unplug(); shutil.copy(B.vhd,"C:/lab-vhd/old.vhdx"); B.plug(); time.sleep(2)
(src/"later.txt").write_text("later"); cli("scan",db,quiet=True); cli("backup",db,"Blue"); B.unplug(); shutil.copy("C:/lab-vhd/old.vhdx",B.vhd); B.plug(); time.sleep(2)
c,o=cli("drives",db); ck("a2-8 older copy","an older copy of the drive" in o and "ID was found" not in o,o); cli("status",db,"Blue"); cli("need",db)
app=App(db,wait=12); app.shot("7-older"); app.keys("{ESC}"); time.sleep(1); app.shot("8-older"); app.menu
print(app.texts()); app.close()
# the C test
del os.environ["BRODALF_TEST_IMAGE_AS_DISK"]
F=Drive("BDFAT32","fat32",unit="4096",mb=1024); X=Drive("BDEXFAT","exfat",unit="32K",mb=1024); os.makedirs(VH/"share",exist_ok=True)
print(ps(f"New-SmbShare -Name BrodalfTest -Path {VH}\\share -FullAccess Everyone | Out-Null"))
e=dict(os.environ,CI="1",BRODALF_TEST_FAT32=F.root,BRODALF_TEST_FAT32_UNIT="4096",BRODALF_TEST_EXFAT=X.root,BRODALF_TEST_EXFAT_UNIT="32768",BRODALF_TEST_SHARE="\\\\localhost\\BrodalfTest",BRODALF_TEST_SHARE_DIR=str(VH/"share"))
r=subprocess.run([str(HERE/"tv.exe")],env=e,capture_output=True,text=True); print(r.stdout[-6000:],r.stderr[-6000:]); ck("test_windows_volumes",r.returncode==0)
print("\nFAILED:" if bad else "\nALL OK", bad)
