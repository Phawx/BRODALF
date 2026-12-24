import sys; sys.stdout.reconfigure(encoding='utf8',errors='replace')
from lab import *
import pickle,shutil
V={'red':Drive('red',mb=1500),'blue':Drive('blue','exfat',mb=1500),'green':Drive('green',mb=1500)}
pickle.dump(V,open('vol.pkl','wb')); os.makedirs('C:/w',exist_ok=True)
for v in V.values(): v.unplug()
t0=time.time(); s=int(os.environ.get('S0','6000'))
while time.time()-t0<11*60:
    s+=1
    try: r=subprocess.run([sys.executable,'lost.py',str(s)],capture_output=True,text=True,encoding='utf8',errors='replace',timeout=400); print(r.stdout[-900:],r.stderr[-900:],int(time.time()-t0),flush=True)
    except Exception as e: print(s,'RUN',e); break
    shutil.copy(f'C:/w/{s}.log',OUT/f'{s}.txt')
