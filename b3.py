# small pure-python BLAKE3 (hash mode only)
import struct
IV=[0x6A09E667,0xBB67AE85,0x3C6EF372,0xA54FF53A,0x510E527F,0x9B05688C,0x1F83D9AB,0x5BE0CD19]
P=[2,6,3,10,7,0,4,13,1,11,12,5,9,14,15,8]
M=0xffffffff
def comp(cv,b,c,l,f):
    m=list(struct.unpack('<16I',b))
    v=cv+IV[:4]+[c&M,c>>32,l,f]
    for r in range(7):
        for a,bb,cc,d,i in ((0,4,8,12,0),(1,5,9,13,2),(2,6,10,14,4),(3,7,11,15,6),(0,5,10,15,8),(1,6,11,12,10),(2,7,8,13,12),(3,4,9,14,14)):
            for x,p,q in ((m[i],16,12),(m[i+1],8,7)):
                v[a]=(v[a]+v[bb]+x)&M; t=v[d]^v[a]; v[d]=((t>>p)|(t<<(32-p)))&M
                v[cc]=(v[cc]+v[d])&M; t=v[bb]^v[cc]; v[bb]=((t>>q)|(t<<(32-q)))&M
        m=[m[i] for i in P]
    return [v[i]^v[i+8] for i in range(8)]+[v[i+8]^cv[i] for i in range(8)]
def hexd(data):
    def chunk(i,root):
        d=data[i*1024:(i+1)*1024]; cv=IV; bl=[d[j:j+64] for j in range(0,len(d),64)] or [b'']
        for k,b in enumerate(bl):
            f=(1 if k==0 else 0)|(2 if k==len(bl)-1 else 0)|(8 if root and k==len(bl)-1 else 0)
            o=comp(cv,b.ljust(64,b'\0'),i,len(b),f); cv=o[:8]
        return cv
    n=max(1,(len(data)+1023)//1024)
    def tree(a,cnt,root):
        if cnt==1: return chunk(a,root)
        l=1
        while l*2<cnt: l*=2
        return comp(IV,struct.pack('<16I',*(tree(a,l,0)+tree(a+l,cnt-l,0))),0,64,4|(8 if root else 0))[:8]
    return struct.pack('<8I',*tree(0,n,1)).hex()
