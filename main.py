import os, subprocess, sys, time
from lab import *
def b(*a):
    r = subprocess.run([str(HERE/"bench.exe"), *map(str,a)], capture_output=True, text=True); print("$ bench", *a, "\n"+r.stdout+r.stderr, flush=True)
def tree(top, folders, per):
    for d in range(folders):
        p = os.path.join(top, "d%04d" % d); os.makedirs(p)
        for i in range(per):
            with open(os.path.join(p, "file%03d.txt" % i), "wb") as f: f.write(b"file %d %d\n" % (d, i))
print(ps("Get-MpComputerStatus | select RealTimeProtectionEnabled; ver; [Environment]::OSVersion.Version; Get-CimInstance Win32_Processor | select Name,NumberOfLogicalProcessors"))
tree("C:\\t50", 500, 100); b("C:\\t50"); b("C:\\t50")
for fs in ("ntfs", "exfat", "fat32", "refs"):
    d = Drive(fs.upper(), fs=fs, mb=2500)
    top = d.root + "s"; os.makedirs(top)
    f = open(top + "\\open.log", "wb"); f.write(b"x"*1000); f.flush()
    time.sleep(3)
    f.write(b"y"*5000); f.flush()
    if fs in ("ntfs", "refs"):
        open(top+"\\a.txt","w").write("one"); os.link(top+"\\a.txt", top+"\\hard.txt"); time.sleep(1.5); open(top+"\\a.txt","a").write("more and more")
    print(fs, "true", os.stat(top+"\\open.log").st_size, os.stat(top+"\\open.log").st_mtime)
    b(top, "show"); f.close()
    if fs != "ntfs": tree(d.root+"t", 100, 100); b(d.root+"t")
    d.delete()
