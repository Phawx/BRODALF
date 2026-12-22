from lab import *
import random, json
os.environ["BRODALF_TEST_IMAGE_AS_DISK"]="1"
bad=[]
def ck(name, ok, more=""):
    print(("ok   " if ok else "FAIL ")+name, "" if ok else more, flush=True)
    if not ok: bad.append(name)
src=Path("C:/work/Docs"); src.mkdir(parents=True)
for i in range(12): (src/f"f{i}.txt").write_bytes(random.randbytes(3000))
T=Drive("Tst",mb=200); S=Drive("Spare","exfat")
db="C:\\work\\a.brodalf"; cli("new",db,str(src),quiet=True); cli("option",db,"reserve_mb","1MB",quiet=True); cli("scan",db,quiet=True)
cli("drive",db,T.root,"T",quiet=True); cli("drive",db,S.root,"Red",quiet=True)
c,o=cli("drive-test",db,"T","write","--yes"); ck("write",c==0,o)
c,o=cli("drive-test",db,"T","read"); ck("not unplugged said",c==0 and "was not unplugged since" in o,o)
cli("drive-test",db,"T","write","--yes"); c,o=cli("--json","drive-test",db,"T","read"); print(o)
cli("drive-test",db,"T","write","--yes"); T.unplug(); T.plug(); time.sleep(2)
c,o=cli("drive-test",db,"T","read"); ck("unplugged: nothing said",c==0 and "not unplugged" not in o and "cannot tell" not in o,o)
# two disks: the note stands once
cli("backup",db,"Red",quiet=True); B=Drive("Blue"); ps(f"robocopy {S.root} {B.root} /E /COPY:DAT /XD 'System Volume Information' | Out-Null")
c,o=cli("need",db); ck("one note",o.count("plugged in at two places")==1,o)
print("\nFAILED:" if bad else "\nALL OK", bad)
