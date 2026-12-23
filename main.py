import subprocess, os
from lab import Drive, OUT
for where in ("C:\\", None, "C:\\"):
    if where is None:
        d = Drive("Fold", mb=1200); where = d.root
    os.makedirs(where + "fold", exist_ok=True)
    print("==", where, flush=True)
    r = subprocess.run(["fold.exe", where + "fold"], capture_output=True, text=True); print(r.stdout, r.stderr, flush=True)
