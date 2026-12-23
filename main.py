from lab import *
import shutil, traceback
def sh(*a,timeout=1200,env=None,tail=None):
    r=subprocess.run([str(x) for x in a],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout,env={**os.environ,**(env or {})})
    o=r.stdout.decode("utf8","replace").rstrip()
    print("$",*a,env or ""); print("\n".join(o.splitlines()[-tail:]) if tail else o,f"[exit {r.returncode}]\n",flush=True); return r.returncode
def build(src,b,*targets):
    subprocess.run(["cmake","-S",src,"-B",b,"-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
    c=["cmake","--build",b,"--config","RelWithDebInfo","--parallel"]+(["--target",*targets] if targets else [])
    r=subprocess.run(c,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    print("\n".join(l for l in r.stdout.splitlines() if "warning" in l or "error" in l)[-3000:],flush=True)
subprocess.run(["git","clone","-q","--depth","1","-b","wip-sWe","https://github.com/Phawx/BRODALF","src-old"])
print(ps("Set-MpPreference -DisableRealtimeMonitoring $true; Get-CimInstance Win32_Processor | Select Name,NumberOfLogicalProcessors | Format-List"))
build("src-old","b-old","bench_scan"); build("src-app","b-new","bench_scan")
OLD=str(HERE/"b-old/RelWithDebInfo/bench_scan.exe"); NEW=str(HERE/"b-new/RelWithDebInfo/bench_scan.exe")
def t(f):
    s=time.time()
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    print("---",f.__name__,round(time.time()-s,1),"s\n",flush=True)
def io():
    # what one write of 4 KB costs in a file on C:, one after the other, after 100 MB were written to another
    import ctypes.wintypes as W, random
    k=ctypes.WinDLL("kernel32"); k.CreateFileW.restype=ctypes.c_void_p
    for name,flags in (("plain",0x80),("random access",0x80|0x10000000)):
        for order in ("rising","rising again","jumping"):
            h=k.CreateFileW(os.environ["TEMP"]+"\\io-test.bin",0xC0000000,3,None,4,flags,None)
            n=25000; b=os.urandom(4096); g=W.DWORD(); a=list(range(n))
            if order=="jumping": random.shuffle(a)
            s=time.time()
            for i in a:
                k.SetFilePointerEx(ctypes.c_void_p(h),ctypes.c_longlong(i*4096),None,0); k.WriteFile(ctypes.c_void_p(h),b,4096,ctypes.byref(g),None)
            print("io",name,order,round((time.time()-s)*1e6/n,1),"us a write",flush=True); k.CloseHandle(ctypes.c_void_p(h))
        os.remove(os.environ["TEMP"]+"\\io-test.bin")
def settle():
    print(ps("Get-Volume | Where DriveLetter | ForEach { Write-VolumeCache $_.DriveLetter -ErrorAction SilentlyContinue }; Start-Sleep 5"),flush=True)
def bench():
    print(ps("Get-PSDrive -PSProvider FileSystem | Format-Table -Auto; echo $env:TEMP"))
    d=Drive("P",fs="ntfs",mb=6000); sh(NEW,d.root+"w","200000","2048","0","0"); settle()
    for i,(w,e) in enumerate((("merged",NEW),("rE",OLD),("merged",NEW),("rE",OLD),("merged",NEW))):
        print("=====",w,flush=True); sh(e,d.root+"w","200000","2048",env={"BENCH_WAIT":"4000",**({"BRODALF_PROFILE":"1"} if i==4 else {})}); settle()
def tests():
    build("src-app","b-new")
    sh("ctest","--test-dir","b-new","-C","RelWithDebInfo","-R","^(core|walk|hashfast|flow_scan|flow_rescan|flow_main|flow_cli|r1_e1.*|r1_e4.*|r2_.*|misc|memory|gaps|fixes_.*|cli_flow|test_tmp_make)$","--output-on-failure","-j","2",tail=120)
t(bench); t(tests)
