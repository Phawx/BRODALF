import os, subprocess, sys, time
from lab import *
def b(*a):
    r = subprocess.run([str(HERE/"bench.exe"), *map(str,a)], capture_output=True, text=True); print("$ bench", *a, "\n"+r.stdout+r.stderr, flush=True)
def tree(top, folders, per):
    for d in range(folders):
        p = os.path.join(top, "d%04d" % d); os.makedirs(p)
        for i in range(per):
            with open(os.path.join(p, "file%03d.txt" % i), "wb") as f: f.write(b"file %d %d\n" % (d, i))
tree("C:\\t20", 200, 100); b("C:\\t20"); b("\\\\localhost\\c$\\t20")
os.makedirs("C:\\s"); f=open("C:\\s\\open.log","wb",buffering=0); f.write(b"x"*10); time.sleep(1); f.write(b"y"*5000)
open("C:\\s\\a.txt","w").write("one"); os.link("C:\\s\\a.txt","C:\\s\\hard.txt"); open("C:\\s\\a.txt","a").write("more")
b("C:\\s","show"); b("\\\\localhost\\c$\\s","show")
for fs in ("exfat","fat32"):
    d = Drive(fs.upper(), fs=fs, mb=1500); top=d.root+"s"; os.makedirs(top)
    g=open(top+"\\open.log","wb",buffering=0); g.write(b"x"*10); time.sleep(3); g.write(b"y"*5000); b(top,"show"); g.close()
    tree(d.root+"t", 100, 100); b(d.root+"t"); d.delete()
