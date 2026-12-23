from lab import *
subprocess.run(["cmake","-S","src-app","-B","bt","-DBRODALF_BUILD_TESTS=ON"],stdout=subprocess.DEVNULL)
r=subprocess.run(["cmake","--build","bt","--config","Release","--parallel","--target","r2_rS_copy","test_core"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
print("\n".join(l for l in r.stdout.splitlines() if "warning" in l or "error" in l)[-3000:])
for fs in ("exfat","fat32","ntfs"):
    d=Drive("T"+fs,fs=fs,mb=1500); tmp=d.root+"tmp"; os.mkdir(tmp)
    for t in ("r2_rS_copy","test_core"):
        if fs!="ntfs" and t=="test_core": continue
        r=subprocess.run([str(HERE/"bt"/"Release"/(t+".exe"))],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env={**os.environ,"TMP":tmp,"TEMP":tmp}); o=r.stdout.decode("utf8","replace").splitlines()
        print("==",fs,t,"exit",r.returncode); print("\n".join(o[-8:]),flush=True)
    d.delete()
