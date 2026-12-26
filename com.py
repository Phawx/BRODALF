from lab import *
import hashlib,random,shutil,threading,traceback,datetime
def sha(p):
    h=hashlib.sha256()
    with open(lp(p),'rb') as f:
        for b in iter(lambda:f.read(1<<20),b''): h.update(b)
    return h.hexdigest()
def lp(p): p=str(p); return p if p.startswith('\\\\?\\') else '\\\\?\\'+os.path.abspath(p)
def tree(root):
    r={}; b=lp(root)
    for d,_,fs in os.walk(b):
        for f in fs:
            q=os.path.join(d,f)
            try: r[os.path.relpath(q,b)]=sha(q)
            except Exception as e: r[os.path.relpath(q,b)]='ERR '+str(e)
    return r
def w(p,c):
    p=lp(p); os.makedirs(os.path.dirname(p),exist_ok=True)
    with open(p,'wb') as f: f.write(c if isinstance(c,bytes) else c.encode())
def step(f):
    print(f'\n================ {f.__name__} {time.strftime("%H:%M:%S")}',flush=True)
    try: f()
    except Exception: print('STEP FAILED',traceback.format_exc())
    sys.stdout.flush()
def diff(exp,got,what):
    mis=[f for f in exp if f not in got]; dif=[f for f in exp if f in got and got[f]!=exp[f]]; ext=[f for f in got if f not in exp]
    print(f'COMPARE {what}: want {len(exp)} got {len(got)} missing {len(mis)} {mis[:8]} different {len(dif)} {dif[:8]} extra {len(ext)} {ext[:8]}')
