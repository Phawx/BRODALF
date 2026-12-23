from lab import *
import shutil, traceback
def sh(*a,timeout=1200,env=None,tail=None):
    r=subprocess.run([str(x) for x in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout,env={**os.environ,**(env or {})})
    o=r.stdout.decode("utf8","replace").rstrip()
    print("$",*a,env or ""); print("\n".join(o.splitlines()[-tail:]) if tail else o,f"[exit {r.returncode}]\n",flush=True); return r.returncode
def build(src,b,*targets):
    subprocess.run(["cmake","-S",src,"-B",b,"-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
    c=["cmake","--build",b,"--config","Release","--parallel"]+(["--target",*targets] if targets else [])
    r=subprocess.run(c,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    print("\n".join(l for l in r.stdout.splitlines() if "warning" in l or "error" in l)[-3000:],flush=True)
subprocess.run(["git","clone","-q","--depth","1","-b","wip-sW0","https://github.com/Phawx/BRODALF","src-old"])
print(ps("Set-MpPreference -DisableRealtimeMonitoring $true; Get-CimInstance Win32_Processor | Select Name,NumberOfLogicalProcessors | Format-List"))
build("src-old","b-old","bench_scan"); build("src-app","b-new")
OLD=str(HERE/"b-old/Release/bench_scan.exe"); NEW=str(HERE/"b-new/Release/bench_scan.exe")
def t(f):
    s=time.time()
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    print("---",f.__name__,round(time.time()-s,1),"s\n",flush=True)
def bench():
    d=Drive("P",fs="ntfs",mb=6000)
    for i,(w,e) in enumerate((("new",NEW),("old",OLD),("new",NEW),("old",OLD))):
        print("=====",w,flush=True); sh(e,d.root+"w","200000","2048",env={"BRODALF_PROFILE":"1"} if i==2 else None)
def tests():
    sh("ctest","--test-dir","b-new","-C","Release","-R","^(core|walk|hashfast|flow_scan|flow_rescan|flow_main|flow_cli|r1_e1.*|r1_e4.*|r2_.*|misc|memory|gaps|fixes_.*|cli_flow|test_tmp_make)$","--output-on-failure","-j","2",tail=120)
t(bench); t(tests)
