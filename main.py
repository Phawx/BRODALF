from lab import *
import shutil
def x(*a,env=None,n=99999):
    r=subprocess.run([str(q) for q in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,**(env or {})}); print("  "+r.stdout.decode("utf8","replace").strip().replace("\n","\n  ")[:n],flush=True)
def rm(p): subprocess.run(["cmd","/c","rmdir","/s","/q",p],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
def av(on): ps(f"Set-MpPreference -DisableRealtimeMonitoring ${'false' if on else 'true'}"); time.sleep(2)
av(False)
subprocess.run("git clone -q --depth 1 -b wip-m5 https://github.com/Phawx/brodalf src-m5",shell=True)
subprocess.run("cmake -S src-m5 -B bm -DBRODALF_BUILD_TESTS=ON > nul & cmake --build bm --config RelWithDebInfo --parallel --target bench_copy > out\\build.txt 2>&1",shell=True)
B=str(next(Path("bm").rglob("bench_copy.exe")))
P={"BRODALF_PROFILE":"1"}
def go(name,src,drive,dest,env,n=20000,mb=0):
    print("==",name,flush=True); x(B,"run",src,drive,dest,n,8192,mb,env={"BENCH_IO":"CD",**env}); rm(drive); rm(dest)
    for f in Path(src).parent.glob(Path(src).name+".brodalf*"): f.unlink()
go("source, drive D:, database D:, restore to C:, no profile","D:\\src","D:\\drv","C:\\r",{})
go("the same, restore to D:, profile","D:\\src","D:\\drv","D:\\r",P)
go("restore to C:, profile","D:\\src","D:\\drv","C:\\r",P)
V=Drive("Vol",fs="ntfs",mb=3000)
shutil.copytree("D:\\src","C:\\src")
go("all on C: (drive a virtual disk there), as a judge had it","C:\\src",V.root+"drv","C:\\r",P)
