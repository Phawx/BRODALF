from lab import *
import lab
import sim,time,os,traceback,shutil
t0=time.time(); end=t0+6*60
os.makedirs("C:/sim",exist_ok=True)
for x in range(501,530):
    if time.time()>end-60: break
    lab._given.clear()
    try: sim.go(x,150,CLI,"C:/sim",str(OUT/f"seed{x}.log"),[2,2,3,1][x%4],until=end)
    except Exception: traceback.print_exc()
print("done",time.time()-t0)
