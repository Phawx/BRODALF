from lab import *
import shutil
subprocess.run(["cmake","-S","src-app","-B","bt","-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
r=subprocess.run(["cmake","--build","bt","--config","Release","--parallel","--target","brodalf-cli","crashfs_win","crashfs_win_run","test_core","r2_rS_copy","test_flow_016","test_flow_restore"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
print("\n".join(l for l in r.stdout.splitlines() if "warning" in l or "error" in l)[-4000:])
B=HERE/"bt"/"Release"
def go(name,*a,env=None,tail=25,timeout=900):
    s=time.time()
    try:
        r=subprocess.run([str(x) for x in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout,env={**os.environ,**(env or {})})
        o=r.stdout.decode("utf8","replace").splitlines(); print(f"== {name}: exit {r.returncode}, {time.time()-s:.0f} s"); print("\n".join(o[-tail:]),flush=True)
    except subprocess.TimeoutExpired as e: print(name,"timed out",(e.output or b"")[-2000:])
for fs in ("ntfs","exfat"):
    d=Drive("T"+fs,fs=fs,mb=1500); tmp=d.root+"tmp"; os.mkdir(tmp)
    for t in ("test_core","r2_rS_copy","test_flow_016","test_flow_restore"):
        if fs=="exfat" and t!="r2_rS_copy": continue
        go(fs+" "+t,B/(t+".exe"),env={"TMP":tmp,"TEMP":tmp,"BRODALF_TEST_TMP":tmp})
    d.delete()
d=Drive("PCW",fs="ntfs",mb=2048,unit=4096)
go("power cut ntfs","python",HERE/"src-app"/"tests"/"crashfs"/"power_cut_win.py","--cli",B/"brodalf-cli.exe","--pc-root","C:\\pcw","--drive-root",d.root,"--fs","ntfs","--points","4","--barriers","6","--seeds","1","--jobs","4","--exfat-top","probe",tail=40,timeout=1300)
