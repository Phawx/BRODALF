import runpy, shutil, traceback, faulthandler, time
from pathlib import Path
for n in ("g5","g4"):
    print("#########",n,flush=True)
    shutil.rmtree("C:/Work",ignore_errors=True)
    try: runpy.run_path(str(Path(__file__).resolve().parent/(n+".py")),run_name="__main__")
    except BaseException: traceback.print_exc()
