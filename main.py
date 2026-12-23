import shutil
from pathlib import Path
from lab import *
W = Path("C:/story"); D = W / "Docs"; D.mkdir(parents=True)
for i in range(6): (D / f"n{i}.txt").write_text(f"note {i}")
A = W / "a.brodalf"; red = Drive("Red"); cl = Drive("Clone")
cli("new", A, D); cli("drive", A, red.root, "Red"); cli("scan", A); cli("backup", A, "Red")
shutil.copytree(red.root + "BRODALF", cl.root + "BRODALF")
(D / "later.txt").write_text("later"); cli("backup", A, "Red", "--scan")
cli("drives", A); cli("drive", A, cl.root, "Red 2", "--new"); cli("check", A, "Red 2"); cli("check", A, "Red"); cli("drives", A); cli("backup", A, "Red 2")
app = App(str(A), wait=9); app.shot("clone"); print([app.texts(w) for w in app.dialogs()]); app.close()
