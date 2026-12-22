from lab import *
import os
os.makedirs(r"C:\t\src", exist_ok=True)
for i in range(20): open(rf"C:\t\src\f{i}.txt","w").write("x"*i*100)
d=Drive("Red"); e=Drive("Stick",fs="exfat",mb=1200)
cli("--help")
cli("new", r"C:\t\my.brodalf", r"C:\t\src")
cli("create", r"C:\t\my.brodalf", r"C:\t\src")
a=App(r"C:\t\my.brodalf"); a.shot("1"); print(a.texts()); print(a.menus())
print([a.texts(x) for x in a.dialogs()])
d.unplug(); d.plug(); a.shot("2"); print([a.texts(x) for x in a.dialogs()]); a.close()
