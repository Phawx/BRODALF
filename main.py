from com import *
B=Path('C:/lab'); D=B/'Documents'; DB=B/'my.brodalf'; R=random.Random(4)
def mk():
    for i in range(120): w(D/f'Work{i%6}/report {i}.docx',R.randbytes(R.randint(100,60000)))
    for i in range(10): w(D/f'Photos/IMG_{i:04}.jpg',R.randbytes(1500000))
    w(D/'Übersicht/Größe – naïve 日本 😀.txt','unicode'); w(D/('deep/'+'/'.join(['a long folder name number %02d'%i for i in range(12)]))/'file at the end.txt','deep')
    w(D/'ro.txt','read only'); os.chmod(D/'ro.txt',0o444); w(D/'hid.txt','hidden'); ps(f'attrib +h +s {D}\\hid.txt'); w(D/'empty.txt','')
mk(); T0=tree(D)
red=Drive('Red',mb=600); blue=Drive('Blue',fs='exfat',mb=600); 
def base():
    cli('new',DB,D); cli('drive',DB,red.root,'Red'); cli('drive',DB,blue.root,'Blue'); cli('backup',DB,'Red','Blue','--scan')
def newer():
    global T1
    time.sleep(2)
    w(D/'Work0/report 0.docx','new work'); os.remove(D/'Work1/report 1.docx'); os.rename(D/'Work2/report 2.docx',D/'Work2/REPORT 2.docx'); os.rename(D/'Work2/report 8.docx',D/'Work3/moved 8.docx')
    os.chmod(D/'ro.txt',0o666); w(D/'ro.txt','changed ro'); os.chmod(D/'ro.txt',0o444)
    w(D/'Work0/report 6.docx','')
    T1=tree(D)
    f=open(D/'Work0/report 12.docx','r+b'); 
    import msvcrt; msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,10)
    cli('restore',DB,D); 
    f.close()
    diff(T1,tree(D),'PC after restore into original folder: nothing of T1 may differ')
    cli('restore',DB,D,'--keep-both'); diff(T1,tree(D),'after keep-both')
def full():
    s=Drive('Tiny',mb=30); rc,o=cli('restore',DB,s.root+'back'); diff(T0,tree(s.root+'back'),'tiny')
    ps(f'Get-Partition -DriveLetter {s.letters[0]} | Get-Disk')
    s2=Drive('RO',mb=100); diskpart([f'select volume {s2.letters[0]}','attributes volume set readonly']); cli('restore',DB,s2.root+'x')
    big=Drive('Fat',fs='fat32',mb=300); cli('restore',DB,big.root+'x'); diff(T0,tree(big.root+'x'),'fat32')
    s.unplug(); s2.unplug(); big.unplug()
def yank():
    # big set so that pulling happens midway
    for i in range(40): w(B/'Big'/f'v{i}.bin',R.randbytes(8000000))
    cli('add',DB,B/'Big'); cli('backup',DB,'Red','--scan',quiet=False)
    tb=tree(B/'Big')
    def pull(d,s): time.sleep(s); d.unplug(); print('PULLED',d.label)
    t=threading.Thread(target=pull,args=(red,.5)); t.start()
    cli('restore',DB,'C:/lab/yk','--root','Big'); t.join(); g=tree('C:/lab/yk'); diff(tb,g,'source pulled')
    red.plug(); cli('restore',DB,'C:/lab/yk','--root','Big'); diff(tb,tree('C:/lab/yk'),'gone on with')
    dst=Drive('Dest',mb=600)
    t=threading.Thread(target=pull,args=(dst,.5)); t.start(); cli('restore',DB,dst.root+'r','--root','Big'); t.join()
    dst.plug(); diff(tb,tree(dst.root+'r'),'dest pulled'); cli('restore',DB,dst.root+'r','--root','Big'); diff(tb,tree(dst.root+'r'),'dest gone on with'); dst.unplug()
def gui():
    global app
    app=App(DB); time.sleep(5); app.shot('g1'); print(app.menus()); print(app.texts())
    for i in range(1,7):
        app.keys(f'^{i}'); time.sleep(1); app.shot(f'tab{i}')
    print(app.texts())
    app.close()
for f in (base,newer,full,yank,gui): step(f)
