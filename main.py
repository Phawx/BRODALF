import sys,time,traceback,os,shutil,hashlib
from lab import *
import lab, fuzz
print(cli("--version",quiet=True)[1][:200])
class WD:
    def __init__(s,W,label,space=None):
        s.d=Drive(label,fs={"Red":"ntfs","Blue":"exfat","Green":"ntfs","Vault":"ntfs","Tiny":"ntfs","White":"exfat","Black":"fat32"}[label],mb=(40 if label=="Tiny" else 600)); s.root=s.d.root; s.plugged=True; s.space=None; s.label=label
    def unplug(s): s.d.unplug(); s.plugged=False
    def plug(s): s.d.plug(); s.plugged=True
    def where(s): return s.root
T0=time.time()
for k in ("BRODALF_PASSPHRASE","BRODALF_NEW_PASSPHRASE"): os.environ.pop(k,None)
for seed in (201,202,203,204,205):
    if time.time()-T0>540: break
    W=rf"C:\fz{seed}"; os.makedirs(W); lab._given.clear()
    f=fuzz.F(W,lab.CLI,seed,WD,open(OUT/f"wlog{seed}.txt","w",encoding="utf-8")); f.tmax=time.time()+130
    try: f.go(130)
    except Exception: traceback.print_exc()
    for d in list(f.drv.values()):
        try: d.d.delete()
        except Exception as e: print("del",e)
