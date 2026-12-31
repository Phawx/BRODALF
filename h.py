import os,sys,subprocess,hashlib,random,shutil,io,zipfile,json,re,time
CLI=os.environ.get('CLIBIN','/home/claude/build-cli/brodalf-cli-hw')
def H(b): return hashlib.sha256(b).hexdigest()
W=("the of and to in a house garden letter invoice school year summer family doctor bank account number trip car train recipe sugar flour water "
   "meeting notes plan budget total paid open question answer mother father child birthday insurance contract").split()
class World:
    def __init__(s,base,seed=1,space=None):
        s.b=base; s.r=random.Random(seed); s.day=0.0; s.space=space or {}
        if os.path.exists(base): shutil.rmtree(base)
        for d in ('pc','disks','drawer','out'): os.makedirs(f'{base}/{d}')
        s.db=f'{base}/pc/my.brodalf'; s.log=open(f'{base}/log.txt','w'); s.n=0; s.hist=[]
        s.t0=time.time()-400*86400
    def env(s):
        e=dict(os.environ); e['BRODALF_TEST_DISKS']=f'{s.b}/disks'
        e['BRODALF_TEST_CLOCK']=str(int(s.now()-time.time()))
        if s.space: e['BRODALF_TEST_SPACE']=';'.join(f'{s.b}/disks/{k}={v}' for k,v in s.space.items())
        e['BRODALF_TEST_MOUNTS']=f'{s.b}/disks'; e['HOME']=f'{s.b}/pc'; return e
    def now(s): return s.t0+s.day*86400
    def cli(s,*a,inp=None,show=False,raw=False):
        t=time.time()
        r=subprocess.run([CLI,*map(str,a)],env=s.env(),stdin=subprocess.DEVNULL if inp is None else None,input=inp,stdout=subprocess.PIPE,stderr=subprocess.STDOUT if not raw else subprocess.PIPE,timeout=300)if inp is None else subprocess.run([CLI,*map(str,a)],env=s.env(),input=inp.encode(),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=300)
        o=r.stdout.decode('utf8','replace'); s.log.write(f'\n[day {s.day:.1f}] $ {" ".join(map(str,a))}\n{o}[exit {r.returncode}] {time.time()-t:.1f}s\n'); s.log.flush()
        if show: print('$',' '.join(map(str,a))); print(o,f'[exit {r.returncode}]')
        return r.returncode,o
    # drives
    def disk(s,n): return f'{s.b}/disks/{n}'
    def newdrive(s,n): os.makedirs(s.disk(n))
    def unplug(s,n): os.rename(s.disk(n),f'{s.b}/drawer/{n}')
    def plug(s,n): os.rename(f'{s.b}/drawer/{n}',s.disk(n))
    # contents
    def text(s,k=60): return (' '.join(s.r.choice(W) for _ in range(k*8))+'\n').encode()
    def noise(s,n): return s.r.randbytes(n)
    def make(s,ext):
        n=s.r.randint(3000,30000)
        if ext=='txt': return s.text(s.r.randint(20,200))
        if ext=='csv': return b''.join(b'%d;%s;%d\n'%(i,s.r.choice(W).encode(),s.r.randint(1,9999)) for i in range(s.r.randint(50,500)))
        if ext in('docx','xlsx','zip'):
            f=io.BytesIO(); z=zipfile.ZipFile(f,'w',zipfile.ZIP_DEFLATED)
            names={'docx':['[Content_Types].xml','word/document.xml'],'xlsx':['[Content_Types].xml','xl/workbook.xml'],'zip':['a.txt','b.txt']}[ext]
            for i,x in enumerate(names): z.writestr(x,(b'<?xml version="1.0"?>' if ext!='zip' else b'')+s.text(150))
            z.close(); return f.getvalue()
        if ext=='jpg':
            try:
                from PIL import Image
                w,h=s.r.randint(60,120),s.r.randint(60,120)
                im=Image.frombytes('RGB',(8,8),s.r.randbytes(192)).resize((w*4,h*4)); f=io.BytesIO(); im.save(f,'JPEG',quality=88); return f.getvalue()
            except ImportError:
                b=s.noise(n).replace(b'\xff',b'\x01'); return b'\xff\xd8\xff\xe0\x00\x10JFIF\x00\x01\x01\0\0\x01\0\x01\0\0\xff\xda\x00\x0c\x03\x01\0\x02\x11\x03\x11\0?\0'+b+b'\xff\xd9'
        if ext=='pdf':
            import zlib; d=zlib.compress(s.text(200)); return b'%%PDF-1.4\n1 0 obj\n<</Length %d/Filter/FlateDecode>>\nstream\n'%len(d)+d+b'\nendstream\nendobj\ntrailer\n<<>>\n%%EOF\n'
        return s.noise(n)
    def write(s,p,b,day=None):
        os.makedirs(os.path.dirname(p),exist_ok=True)
        with open(p,'wb') as f: f.write(b)
        t=s.t0+(s.day if day is None else day)*86400+s.r.random()*3; os.utime(p,(t,t))
def snap(d):
    r={}
    for a,_,fs in os.walk(d):
        for f in fs:
            p=os.path.join(a,f)
            with open(p,'rb') as h: r[os.path.relpath(p,d)]=H(h.read())
    return r
def diff(want,got,names=True):
    miss=sorted(k for k in want if k not in got); bad=sorted(k for k in want if k in got and got[k]!=want[k]); extra=sorted(k for k in got if k not in want)
    return miss,bad,extra
