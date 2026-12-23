import os, subprocess
t = "C:\\tt"; os.mkdir(t)
r = subprocess.run([r".\test_flow_scan.exe"], env=dict(os.environ, TMP=t, TEMP=t, TMPDIR=t), capture_output=True, text=True, errors="replace")
print(r.returncode, r.stdout[-1500:], r.stderr[-1500:])
for d, _, fs in os.walk(t):
    for f in fs:
        if "odd" in f: print(ascii(os.path.join(d, f)))
r = subprocess.run(["cmake", "-E", "remove_directory", t], capture_output=True, text=True); print("remove", r.returncode, r.stderr)
