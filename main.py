from lab import *
import mmap
J = str(HERE / "j.exe")
def mm(p):
    with open(p, "r+b") as f:
        m = mmap.mmap(f.fileno(), 0); m[100:120] = os.urandom(20); m.flush(); m.close()
def go(root):
    d = Path(root) / "jt"; d.mkdir(exist_ok=True); p = d / "x.dat"; p.write_bytes(os.urandom(100000)); time.sleep(3); mm(p); time.sleep(1)
    r = subprocess.run([J, str(p)], capture_output=True, text=True); print("#####", root); print(r.stdout, r.stderr)
go("C:/"); d = Drive("Journal"); print(ps(f"fsutil usn createjournal m=33554432 a=4194304 {d.root[:2]}")); go(d.root)
try:
    e = Drive("Refs", fs="refs", mb=3000); print(ps(f"fsutil usn createjournal m=33554432 a=4194304 {e.root[:2]}")); go(e.root)
except Exception as x: print("refs", x)
print(ps("Get-Volume | ft -auto; whoami /priv | select -first 40"))
