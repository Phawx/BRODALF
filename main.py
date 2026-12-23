import subprocess, time, os
t0 = time.time()
for a in (["r3_m4_twopcs.exe", "1", "60"], ["r2_h1_behind.exe", "1", "40"]):
    r = subprocess.run([os.path.abspath(a[0])] + a[1:], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    o = [l for l in r.stdout.decode("utf-8", "replace").splitlines() if not l.startswith(("scanning", "backing up", "moved or"))]
    print(a, "exit", r.returncode, int(time.time() - t0), "s"); print("\n".join(o[-25:]))
