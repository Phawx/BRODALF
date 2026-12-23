from lab import *
import subprocess, os
def run(*a, t=1500, env=None):
    e=dict(os.environ); e.update(env or {})
    print("$", *a, flush=True)
    r=subprocess.run([str(x) for x in a], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=t, env=e)
    print(r.stdout.decode("utf-8","replace")[-7000:]); print("[exit", r.returncode, "]", flush=True); return r.returncode
subprocess.run(["cmake","-S",str(HERE/"src-app"),"-B",str(HERE/"bt"),"-DBRODALF_BUILD_TESTS=ON"], stdout=subprocess.DEVNULL)
r=subprocess.run(["cmake","--build",str(HERE/"bt"),"--config","Release","--parallel","--target","test_pagefile"], capture_output=True, text=True)
print("\n".join(l for l in r.stdout.splitlines() if "warning" in l.lower() or "error" in l.lower())[:6000]); print("build", r.returncode)
T=str(next((HERE/"bt").rglob("test_pagefile.exe")))
run(T, "-n", "two")
run(T, "-n", "damage")
run(T, "bench", os.environ.get("TEMP", "C:\\"), 100)
run(T, "bench", os.environ.get("TEMP", "C:\\"), 270)
long = "C:\\" + "\\".join(["a_long_folder_name_of_forty_letters_or_so"]*7)
os.makedirs("\\\\?\\" + long, exist_ok=True)
run(T, "-n", "readonly")
run(T, "-n", "use", env={"BRODALF_PAGEFILE_DIR": long})
run(T, "-n", "cuts", env={"BRODALF_PAGEFILE_STEP": "1", "BRODALF_PAGEFILE_SEED": "9"})
for fs in ("exfat","fat32"):
    d=Drive("PF"+fs, fs=fs, mb=1500); os.makedirs(d.root+"t", exist_ok=True)
    run(T, "-n", "two", env={"TEMP": d.root+"t", "TMP": d.root+"t"})
    d.delete()
