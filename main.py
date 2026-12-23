import os,shutil,random,time
from lab import *
r=random.Random(1); W=r"C:\s4"; os.makedirs(W); data=Drive("Daten","ntfs",400); R=data.root+"Dokumente"; os.makedirs(R); db=W+r"\f.brodalf"
A=Drive("Klein","ntfs",120); B=Drive("Gross","ntfs",1200)
def w(n,s):
    with open(R+"\\"+n,"wb") as f: f.write(r.randbytes(s))
for i in range(12): w(f"brief {i}.docx",5000+i)
w("Hochzeit.mp4",130_000_000)
cli("new",db,R); cli("option",db,"reserve_mb","20"); cli("scan",db); cli("drive",db,A.root,"Klein"); cli("drive",db,B.root,"Gross"); cli("backup",db,B.root); cli("backup",db,A.root); cli("need",db)
want=set(os.listdir(R)); B.unplug()
print("### the data disk D: died and was replaced (its folder is gone); drive Gross is at another place")
shutil.rmtree(R); os.makedirs(R)
cli("restore-plan",db); cli("restore",db,R,"--root","Dokumente"); print(sorted(os.listdir(R)))
print("### next day: a scan"); cli("scan",db); cli("need",db); cli("at-risk",db); cli("status",db)
print("### drive Gross is fetched, the same restore again, as printed"); B.plug(); cli("restore",db,R,"--root","Dokumente"); cli("restore-plan",db); cli("restore",db,r"C:\neu"); cli("need",db)
print("MISSING on the PC:",want-set(os.listdir(R)),"in the full restore:",want-set(os.listdir(r"C:\neu")))
app=App(db,wait=6); app.shot("window"); app.close()
