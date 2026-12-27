import subprocess, os
from lab import *
os.makedirs(r"C:\td", exist_ok=True)
exe = os.path.abspath("test_disks.exe")
r = subprocess.run([exe], cwd=r"C:\td", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
print(r.returncode, r.stdout.decode("utf-8", "replace")[-1500:])
