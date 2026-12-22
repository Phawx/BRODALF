import sys, subprocess, time
from lab import *
log=open(OUT/"log.txt","w",buffering=1); sys.stdout=log
for fs in ("ntfs","exfat","fat32"):
    d=Drive("R"+fs,fs=fs,mb=2000)
    r=subprocess.run([str(HERE/"fsbench.exe"),d.root[:2],fs],capture_output=True,text=True); print(r.stdout,r.stderr)
