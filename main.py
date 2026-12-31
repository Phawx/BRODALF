# German and Spanish: the question, the header, the drive's note
from ui import *
import ui
setup()
def lang(code): print(ps(f"New-Item -Path HKCU:\\Software\\BRODALF -Force | Out-Null; Set-ItemProperty -Path HKCU:\\Software\\BRODALF -Name Language -Value {code}"))
cli("new","C:/Users/Public/x.brodalf",SRC)
red=Drive("Red",mb=1500); cli("drive",DB,red.root,"Red"); cli("backup",DB,"--plugged","--scan"); red.unplug()
blue=Drive("Blue",mb=1500); cli("need",DB); cli("drive",DB,blue.root,"--wiped","Red","--yes"); cli("drive",DB,blue.root,"Blue") ; blue.unplug()
red.plug(); cli("need",DB); cli("restore",DB,"C:/lab-out"); red.unplug()
film=Drive("Film",mb=1500)
for code in ("de","es"):
    lang(code); app=Ui(DB,wait=6); app.main(code+"-1")
    b=[c for c in app.win.descendants(class_name="Button") if c.is_visible() and c.window_text().replace("&","").startswith(("Sagen, was","Decir qu"))]
    print("button",[x.window_text() for x in b])
    if b: b[0].click(); time.sleep(3); app.shot(code+"-question"); app.settle([(r"Nein, es ist ein anderer|No, es otro disco",("Nein, es ist ein anderer" if code=="de" else "Cancelar"))],code,5); app.main(code+"-2")
    if code=="de": film.unplug(); film=Drive("Film2",mb=1500)
    app.close()
cli("need",DB); cli("status",DB)
