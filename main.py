import lab,subprocess,sys,os,time
t=time.time()
for seed in range(1,40):
    if time.time()-t>900: break
    subprocess.run([sys.executable,"-X","utf8","fz.py"],env=dict(os.environ,SEED=str(seed),STEPS="60"),cwd=lab.HERE,timeout=900)
