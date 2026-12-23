from sweep import *
DB=r"C:\Users\Public\Family.brodalf"
def make():
    base=own_files()
    blue=Drive("Blue WD", mb=2500); red=Drive("Red", fs="exfat", mb=1600); tiny=Drive("Tiny", fs="fat32", mb=560); green=Drive("Green",mb=2000)
    e={"BRODALF_NEW_PASSPHRASE":"correct horse 9","BRODALF_PASSPHRASE":"correct horse 9"}
    for a in (("new",DB,base+r"\Documents",base+r"\Pictures"),("scan",DB),("drive",DB,blue.root,"Blue WD 4TB","--location","Box 3, garage shelf"),("drive",DB,red.root,"Red SanDisk 64GB"),
              ("drive",DB,tiny.root,"Tiny stick"),("drive",DB,green.root,"Green Vault","--encrypt"),("backup",DB,blue.root),("backup",DB,red.root),("backup",DB,tiny.root)): cli(*a,env=e)
    for i in (1,2,3): open(base+rf"\Documents\holiday {i*10+1}.docx","wb").write(b"new version %d"%i)
    for i in (2,12): os.remove(base+rf"\Documents\tax {i}.docx")
    open(base+r"\Documents\new letter to the bank.docx","wb").write(b"z"*5000)
    os.makedirs(r"C:\Users\Public\Dropbox",exist_ok=True)
    for a in (("scan",DB),("star",DB,"Documents","Taxes 2025"),("place",DB,r"C:\Users\Public\Dropbox","Dropbox folder on the laptop","--limit","2GB"),("backup",DB,r"C:\Users\Public\Dropbox"),
              ("encrypt-folder",DB,"Documents","Taxes 2025"),("backup",DB,green.root),("check",DB,blue.root)): cli(*a,env=e)
    red.unplug()
    return base,blue,red,tiny,green
