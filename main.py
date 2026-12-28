"""The quick tests as .github/workflows/c-core.yml runs them on windows-latest."""
import os, re, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
os.chdir(os.path.join(HERE, "src-app"))
OUT = os.path.join(HERE, "out")
def run(name, *a, env=None, show=None):
    t = time.time()
    r = subprocess.run(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    text = r.stdout.decode("utf-8", "replace")
    open(os.path.join(OUT, name + ".log"), "w", encoding="utf-8").write(text)
    print("== %s: exit %d, %d s" % (name, r.returncode, time.time() - t))
    for l in text.splitlines():
        if show and re.search(show, l): print("  ", l[:300])
    return r.returncode
sha = subprocess.run(["git", "rev-parse", "HEAD"], stdout=subprocess.PIPE).stdout.decode().strip()
print("commit", sha)
first = subprocess.run([sys.executable, os.path.join(HERE, "real.py")], cwd=HERE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
print(first.stdout.decode("utf-8", "replace"))
genv = os.path.join(HERE, "genv.txt"); open(genv, "w").close()
run("volumes", "pwsh", "-NoProfile", "-File", os.path.join(HERE, "volumes.ps1"), env=dict(os.environ, GITHUB_ENV=genv), show="NTFS|FAT|error|Exception")
env = dict(os.environ, PYTHONIOENCODING="")
env.pop("PYTHONIOENCODING"); env.pop("PYTHONUNBUFFERED", None)
for l in open(genv, encoding="utf-8-sig"):
    if "=" in l:
        k, v = l.strip().split("=", 1); env[k] = v; print("  ", k, v)
run("configure", "cmake", "-S", ".", "-B", "build", "-DCMAKE_BUILD_TYPE=Release", "-DBRODALF_BUILD_ID=" + sha, show="compiler|Error")
if run("build", "cmake", "--build", "build", "--config", "Release", "--parallel", show=r"error|warning C"): sys.exit(1)
C = ["ctest", "--test-dir", "build", "-C", "Release"]
S = r"\*\*\*|FAIL|check failed|tests passed|Total Test|^\s+\d+ - |Not Run"
print("(tests start)", flush=True)
bad = first.returncode | run("quick", *C, "--output-on-failure", "-E", "^(flow_tests|flow_shadow|windows_volumes)$", env=env, show=S)
bad |= run("disks", *C, "-V", "-R", "^(flow_tests|windows_volumes)$", env=env, show=S)
bad |= run("shadow", *C, "-V", "-R", "^flow_shadow$", env=env, show=S)
sys.exit(bad)
