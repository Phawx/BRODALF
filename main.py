from lab import *
def run(*a):
    r=subprocess.run([str(HERE/"probe.exe"),*a],capture_output=True); print(r.stdout.decode("utf-8","replace"),r.stderr.decode("utf-8","replace"))
D=[Drive("N","ntfs"),Drive("E","exfat"),Drive("F","fat32")]
run(*[d.root for d in D]); run(*[d.root for d in D])
for d in D:
    print(subprocess.run(["fsutil","dirty","set",d.letters[0]+":"],capture_output=True,text=True).stdout); 
run(*[d.root for d in D])
for d in D: d.unplug(); d.plug()
run(*[d.root for d in D])
for d in D:
    print(ps(f"chkdsk {d.letters[0]}: /f /x")[-300:])
run(*[d.root for d in D])
