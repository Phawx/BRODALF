from util import *
S="C:\\work\\Photos"; DB="C:\\work\\my.brodalf"
def mnt():
    for i in range(5): w(f"{S}\\p{i}.jpg",f"photo {i}")
    m=Drive("Archive",mb=900)
    for i in range(30): w(m.root+f"y{i}\\old{i}.jpg",f"old photo {i}")
    l=m.letters[0]; os.makedirs(S+"\\Archive"); diskpart([f"select volume {l}",f"assign mount={S}\\Archive"]); diskpart([f"select volume {l}",f"remove letter={l}"]); print(os.listdir(S+"\\Archive")[:5])
    cli("new",DB,S); r=cli("scan",DB); a=Drive("One",mb=900); b=Drive("Two",mb=900); cli("drive",DB,a.root,"One"); cli("drive",DB,b.root,"Two"); cli("backup",DB,a.root); cli("backup",DB,b.root); cli("check",DB,a.root); cli("check",DB,b.root); cli("need",DB); cli("status",DB)
    print("files in the mounted folder:",len(tree(S+"\\Archive"))); 
    print("not held:",len(held(a.root,S)))
    for t in (S+"\\Archive",S+"\\Archive\\"): cli("add",DB,t); cli("drive",DB,t,"X"+str(len(t)))
    app=App(DB,7); app.shot("mount-green"); app.button("Hide the log") if 0 else None; print(app.texts()[-2500:]); app.close()
step("data disk mounted in a folder of the root",mnt)

def vhd():
    # the backup "drive" is a virtual disk file on C:, beside the files
    d="C:\\work\\v.brodalf"; cli("new",d,S); cli("scan",d); a=Drive("VaultA",mb=900); b=Drive("VaultB",mb=900); print(a.vhd,b.vhd)
    cli("drive",d,a.root,"Vault A"); cli("drive",d,b.root,"Vault B"); cli("backup",d,a.root,b.root); cli("need",d); cli("drives",d)
step("virtual disk files on C:",vhd)
