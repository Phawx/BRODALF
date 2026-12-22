import sys, subprocess, time, os
from lab import *
log=open(OUT/"log.txt","w",buffering=1); sys.stdout=log
M="C:\\work\\Many"
for d in range(30):
    os.makedirs(f"{M}\\d{d:03}")
    for i in range(100):
        with open(f"{M}\\d{d:03}\\f{i:03}.txt","w") as f: f.write("x"*500)
for fs in ("exfat","fat32"):
    d=Drive("R"+fs,fs=fs,mb=2000)
    r=subprocess.run([str(HERE/"fsbench.exe"),d.root[:2],fs],capture_output=True,text=True); print(r.stdout,r.stderr)
    for k in range(2):
        t=time.time(); subprocess.run(["robocopy",M,d.root+f"plain{k}","/e","/njh","/njs","/nfl","/ndl"],capture_output=True); a=time.time()-t
        t=time.time(); print(ps(f"Write-VolumeCache {d.letters[0]}")); print(f"### {fs} robocopy 3000 files {a:.1f}s + flush {time.time()-t:.1f}s")
