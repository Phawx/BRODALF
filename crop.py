import sys
from PIL import Image
R="/home/claude/b/m2-lab3/"+sys.argv[1]+"/"; out=sys.argv[2]; ims=[]
import glob
for n in sys.argv[3:]:
    f=glob.glob(R+n+"-*.png")[0]; im=Image.open(f).convert("RGB")
    w,h=im.size; p=im.load()
    ims.append(im.resize((1200,675),Image.LANCZOS))
W=1200*2; H=675*((len(ims)+1)//2); o=Image.new("RGB",(W,H))
for i,im in enumerate(ims): o.paste(im,((i%2)*1200,(i//2)*675))
o.save(out)
