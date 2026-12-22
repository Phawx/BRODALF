from lab import *
import subprocess, sys, shutil
print(shutil.disk_usage("C:/"), flush=True)
if os.path.exists("D:/"): print("D", shutil.disk_usage("D:/"), flush=True)
ds = [Drive(n, mb=12000) for n in ("Red", "Blue", "Green")]
a = [sys.executable, "-u", str(HERE / "bench_cmds.py"), CLI, "C:/bench", "--label", "real Windows (GitHub runner), drives on virtual disks",
     "--json", str(OUT / "bench.json"), "--limit", "300", "--files", "100000"]
for d in ds: a += ["--drive", d.root]
p = subprocess.Popen(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for l in p.stdout: sys.stdout.write(l.decode("utf-8", "replace")); sys.stdout.flush()
print("exit", p.wait())
