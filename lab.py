"""Helpers for a throwaway Windows machine (runs as administrator).

CLI = path of brodalf-cli.exe, EXE = path of brodalf.exe, OUT = folder kept.
  cli("status", db, inp="y\n")      -> (exit code, output); also printed
  d = Drive("Red", fs="ntfs"|"exfat"|"fat32"|"refs", mb=1200)   a real volume on
      a virtual disk of its own; d.root is "X:\\"; d.unplug(); d.plug(); d.delete()
      Drive("Red", mb=3000, parts=2) makes two partitions; d.roots lists both.
  app = App(db_or_None)             starts the window app
      app.win                       the pywinauto (win32) main window
      app.shot("name")              screenshot of the whole screen to out/name.png
      app.dialogs()                 its other top-level windows
      app.texts(w)                  every control of a window: id, class, text
      app.menus()                   the menu bar as text
      app.menu("Tools->Settings...")   picks from the menu bar
      app.button("Back up", w=None) presses the button whose text starts so
      app.keys("%{F4}")             types to the front window (pywinauto syntax)
      app.uia(w=None)               the window through UI Automation (task dialogs)
      app.close()
"""
import ctypes, os, subprocess, sys, time
from pathlib import Path
os.environ.setdefault("BRODALF_TEST_IMAGE_AS_DISK", "1")  # virtual disks stand in for real ones
HERE = Path(__file__).resolve().parent
OUT = HERE / "out"; OUT.mkdir(exist_ok=True)
CLI = str(next((HERE / "app").rglob("brodalf-cli.exe")))
EXE = str(next(p for p in (HERE / "app").rglob("brodalf.exe")))
VH = Path("C:/lab-vhd"); VH.mkdir(exist_ok=True)

def cli(*a, inp=None, timeout=600, env=None, quiet=False):
    e = dict(os.environ); e.update(env or {})
    r = subprocess.run([CLI, *map(str, a)], input=(inp.encode() if inp is not None else None),
                       stdin=(subprocess.DEVNULL if inp is None else None),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout, env=e)
    out = r.stdout.decode("utf-8", "replace")
    if not quiet: print("$ brodalf-cli", *a); print(out.rstrip()); print(f"[exit {r.returncode}]\n")
    return r.returncode, out

def ps(cmd, check=False):
    r = subprocess.run(["powershell", "-NoProfile", "-Command", cmd], capture_output=True, text=True)
    if check and r.returncode: raise RuntimeError(r.stdout + r.stderr)
    return r.stdout + r.stderr

def diskpart(lines):
    f = VH / "dp.txt"; f.write_text("\n".join(lines) + "\n", encoding="ascii")
    r = subprocess.run(["diskpart", "/s", str(f)], capture_output=True, text=True)
    if r.returncode: raise RuntimeError("diskpart: " + r.stdout)
    return r.stdout

_given = set()
def _letters(n):
    used = {c for i, c in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZ") if ctypes.windll.kernel32.GetLogicalDrives() >> i & 1} | _given
    r = [c for c in "ZYXWVUTSRQPONMLKJIHG" if c not in used][:n]; _given.update(r); return r

class Drive:
    def __init__(self, label, fs="ntfs", mb=1200, parts=1, unit=None):
        self.label, self.vhd = label, VH / f"{label.replace(' ', '_')}-{int(time.time()*1000)}.vhdx"
        self.letters = _letters(parts)
        L = [f'create vdisk file="{self.vhd}" maximum={mb} type=expandable', f'select vdisk file="{self.vhd}"', "attach vdisk"]
        size = (mb - 20) // parts
        for i, l in enumerate(self.letters):
            L += [f"create partition primary" + (f" size={size}" if parts > 1 else "")]
            if fs != "refs":
                L += [f'format fs={fs} quick label="{(label + (str(i+1) if parts > 1 else ""))[:11]}"' + (f" unit={unit}" if unit else "")]
            L += [f"assign letter={l}"]
        diskpart(L)
        if fs == "refs": print(ps(f"Format-Volume -DriveLetter {self.letters[0]} -FileSystem ReFS -NewFileSystemLabel '{label}' -Force -Confirm:$false"))
        self._wait(True)
    @property
    def roots(self): return [l + ":\\" for l in self.letters]
    @property
    def root(self): return self.roots[0]
    def _wait(self, there):
        for _ in range(120):
            if all(os.path.exists(r) == there for r in self.roots): return
            time.sleep(.25)
        raise RuntimeError(f"{self.label}: still {'not ' if there else ''}there")
    def unplug(self): diskpart([f'select vdisk file="{self.vhd}"', "detach vdisk"]); self._wait(False)
    def plug(self): diskpart([f'select vdisk file="{self.vhd}"', "attach vdisk"]); self._wait(True)
    def delete(self):
        try: self.unplug()
        except Exception: pass
        self.vhd.unlink(missing_ok=True)

class App:
    def __init__(self, db=None, wait=3):
        from pywinauto import Application
        self.p = subprocess.Popen([EXE] + ([str(db)] if db else []))
        time.sleep(wait)
        self.app = Application(backend="win32").connect(process=self.p.pid, timeout=30)
        ws = [w for w in self.app.windows() if w.is_visible()]
        self.win = max(ws, key=lambda w: w.rectangle().width() * w.rectangle().height())
        print("windows:", [(w.window_text(), w.class_name()) for w in ws])
    def shot(self, name):
        from PIL import ImageGrab
        ImageGrab.grab(all_screens=True).save(OUT / f"{name}.png"); print("shot", name)
    def dialogs(self): return [w for w in self.app.windows() if w.is_visible() and w.handle != self.win.handle]
    def texts(self, w=None):
        w = w or self.win; r = []
        for c in w.descendants():
            if c.is_visible(): r.append(f"  id={c.control_id()} {c.class_name()} enabled={c.is_enabled()} {c.window_text()!r}")
        return "\n".join([f"[{w.class_name()}] {w.window_text()!r}"] + r)
    def menus(self):
        r = []
        def go(m, ind):
            for it in m.items():
                r.append("  " * ind + it.text() + ("" if it.is_enabled() else "   (grey)"))
                s = it.sub_menu()
                if s: go(s, ind + 1)
        go(self.win.menu(), 0); return "\n".join(r)
    def menu(self, path): self.win.menu_select(path); time.sleep(.7)
    def button(self, text, w=None):
        w = w or self.win
        for c in w.descendants(class_name="Button"):
            if c.is_visible() and c.window_text().replace("&", "").startswith(text): c.click(); time.sleep(.7); return True
        raise RuntimeError(f"no button {text!r} in {w.window_text()!r}")
    def keys(self, k):
        from pywinauto.keyboard import send_keys
        send_keys(k, with_spaces=True); time.sleep(.4)
    def uia(self, w=None):
        from pywinauto import Application
        a = Application(backend="uia").connect(process=self.p.pid)
        return a.window(handle=(w or self.win).handle)
    def alive(self): return self.p.poll() is None
    def close(self):
        try: self.win.post_message(0x10)
        except Exception: pass
        try: self.p.wait(15)
        except Exception: print("did not close by itself"); self.p.kill()
