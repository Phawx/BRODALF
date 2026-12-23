from lab import *
import subprocess, os, sys, shutil, time
def run(*a, t=1500, env=None):
    e=dict(os.environ); e.update(env or {})
    print("$", *a, flush=True)
    r=subprocess.run([str(x) for x in a], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=t, env=e)
    print(r.stdout.decode("utf-8","replace")[-7000:]); print("[exit", r.returncode, "]", flush=True); return r.returncode
print(subprocess.run("wmic cpu get name", shell=True, capture_output=True, text=True).stdout)
subprocess.run(["cmake","-S",str(HERE/"src-app"),"-B",str(HERE/"bt"),"-DBRODALF_BUILD_TESTS=ON"], stdout=subprocess.DEVNULL)
r=subprocess.run(["cmake","--build",str(HERE/"bt"),"--config","Release","--parallel","--target","test_pagefile"], capture_output=True, text=True)
print("\n".join(l for l in r.stdout.splitlines() if ("error" in l.lower() or "warning" in l.lower()) and ("pagefile" in l or "dbheader" in l or "fastseal" in l or "error" in l.lower()))[:6000]); print("build", r.returncode)
T=str(next((HERE/"bt").rglob("test_pagefile.exe")))
run(T)
run(T, "bench", os.environ.get("TEMP", "C:\\"), 100)
for fs in ("ntfs","exfat","fat32"):
    d=Drive("PF"+fs, fs=fs, mb=2500)
    os.makedirs(d.root+"t", exist_ok=True)
    print("====", fs, flush=True)
    for part in ("use","readonly","two"):
        run(T, "-n", part, env={"TEMP": d.root+"t", "TMP": d.root+"t"})
    run(T, "bench", d.root+"t", 100 if fs!="ntfs" else 60)
    d.delete()
# a share of this PC
os.makedirs(r"C:\shr", exist_ok=True)
subprocess.run('net share shr=C:\\shr /grant:Everyone,FULL', shell=True)
for part in ("use","readonly","two"):
    run(T, "-n", part, env={"TEMP": r"\\localhost\shr", "TMP": r"\\localhost\shr"})
run(T, "bench", r"\\localhost\shr", 30)
