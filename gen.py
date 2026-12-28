"""Made-up but well-formed files of many kinds."""
import io, os, random, sqlite3, struct, zlib, zipfile, tempfile, subprocess
W="the of and to in is that for it as was with be by on not he his but at are this have from or had an they which one you were all her she there would their we him been has when who will no more if out so what up said about than into them can only other time new some could these two may first then do any like my now over such our man me even most made after also did many off before must well back through years where much your way down should because long".split()
def text(r,n=2000):
    return (" ".join(r.choice(W)+("." if r.random()<.1 else "")+("\n" if r.random()<.08 else "") for _ in range(n//5))).encode()
def jpg(r,w=160,h=120,q=85):
    from PIL import Image
    im=Image.frombytes("RGB",(w//8,h//8),r.randbytes(w//8*(h//8)*3)).resize((w,h)); b=io.BytesIO()
    im.save(b,"JPEG",quality=q,comment=("c%d"%r.randrange(1<<30)).encode()); return b.getvalue()
def png(r):
    from PIL import Image
    im=Image.frombytes("RGB",(20,15),r.randbytes(900)).resize((160,120)); b=io.BytesIO(); im.save(b,"PNG"); return b.getvalue()
def zipd(r,names,comp=zipfile.ZIP_DEFLATED):
    b=io.BytesIO()
    with zipfile.ZipFile(b,"w",comp) as z:
        for n,d in names: z.writestr(zipfile.ZipInfo(n,(2026,1,1,0,0,0)),d,comp)
    return b.getvalue()
def docx(r): 
    L=[("[Content_Types].xml",b"<Types/>"),("word/document.xml",b"<w>"+text(r,9000)+b"</w>")]
    if r.random()<.4: L.append(("word/media/image1.jpeg",jpg(r,400,300)))
    return zipd(r,L)
def xlsx(r): return zipd(r,[("[Content_Types].xml",b"<Types/>"),("xl/worksheets/sheet1.xml",",".join(str(r.random()) for _ in range(800)).encode())])
def pdf(r):
    s=zlib.compress(text(r,20000)); o=b"%PDF-1.5\n"
    o+=b"1 0 obj <</Type/Catalog/Pages 2 0 R>> endobj\n"
    for i in range(3): o+=b"%d 0 obj <</Length %d/Filter/FlateDecode>>\nstream\n"%(i+3,len(s))+s+b"\nendstream\nendobj\n"
    return o+b"trailer <</Root 1 0 R>>\nstartxref\n9\n%%EOF\n"
def csv(r): return "\n".join("%d;%s;%.2f"%(i,r.choice(W),r.random()*1000) for i in range(200)).encode()
def mp3(r,n=60): # 128 kbit 44.1 frames, 417 bytes
    f=b"\xff\xfb\x90\x00"; return b"ID3\x03\0\0\0\0\0\x0a"+b"\0"*10+b"".join(f+r.randbytes(413) for _ in range(n))
def box(t,d): return struct.pack(">I",8+len(d))+t+d
def mp4(r,n=300000,moov_first=False):
    ft=box(b"ftyp",b"isom\0\0\2\0isomiso2avc1mp41"); md=box(b"mdat",r.randbytes(n)); mv=box(b"moov",box(b"mvhd",b"\0"*100)+box(b"trak",box(b"tkhd",b"\0"*84)))
    return ft+(mv+md if moov_first else md+mv)
def heic(r,n=60000):
    return box(b"ftyp",b"heic\0\0\0\0mif1heic")+box(b"meta",b"\0"*4+box(b"hdlr",b"\0"*8+b"pict"+b"\0"*13))+box(b"mdat",r.randbytes(n))
def vault(r,n=4000): return r.randbytes(n)
def kdbx(r): return b"\x03\xD9\xA2\x9A\x67\xfb\x4b\xb5\x01\0\4\0"+r.randbytes(5000)
def sql(r):
    p=tempfile.mktemp(dir="/tmp"); c=sqlite3.connect(p); c.execute("create table t(a,b)")
    c.executemany("insert into t values(?,?)",[(i,text(r,200).decode()) for i in range(60)]); c.commit(); c.close()
    d=open(p,"rb").read(); os.unlink(p); return d
def raw(r): return b"SCAN"+struct.pack("<II",7,r.randrange(1<<30))+bytes(r.choice(b"\0\1\2\3\4\x80\x90") for _ in range(6000))
KIND={"txt":text,"jpg":jpg,"png":png,"docx":docx,"xlsx":xlsx,"pdf":pdf,"csv":csv,"mp3":mp3,"mp4":mp4,"heic":heic,"kdbx":kdbx,"db":sql,"dat":raw,"tc":vault}
def make(kind,r): return KIND[kind](r)
