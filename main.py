import subprocess,sys,os,time,shutil
from lab import *
t0=time.time()
for seed,steps in [(101,90),(102,90),(103,90),(104,90),(105,90)]:
    if time.time()-t0>1100: break
    w=f"C:/c2/m{seed}"; os.makedirs("C:/c2",exist_ok=True)
    try:
        r=subprocess.run([sys.executable,"-W","ignore",str(HERE/"model.py"),str(seed),str(steps),w]+(["plain"] if seed%2==0 else []),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=600,env=dict(os.environ,PYTHONIOENCODING="utf8"))
        print(r.stdout.decode("utf8","replace")[-9000:],flush=True)
    except subprocess.TimeoutExpired as e: print("TIMEOUT",seed,(e.stdout or b"").decode("utf8","replace")[-6000:],flush=True)
    try: shutil.copy(w+"/log.txt",OUT/f"m{seed}.txt")
    except Exception as e: print(e)
