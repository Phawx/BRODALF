import os, time, hashlib, shutil, traceback, random
from lab import *
W = Path("C:/Me"); S = W/"Documents"; P = W/"Pictures"; db = W/"my.brodalf"
def put(p, data, t=None):
    p = Path(p); p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(data if isinstance(data, bytes) else data.encode())
    if t: os.utime(p, (t, t))
def tree(d):
    r = {}
    for b, _, fs in os.walk(d):
        for f in fs:
            p = os.path.join(b, f); r[os.path.relpath(p, d)] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return r
def files():
    random.seed(5)
    for i in range(12): put(S/"Letters"/f"letter {i:02}.txt", f"letter {i}\n" * (i + 3))
    for i in range(6): put(S/"Taxes"/"2026"/f"tax {i}.pdf", random.randbytes(40000 + i))
    for i in range(8): put(P/"Holiday"/f"IMG_{i:03}.jpg", random.randbytes(300000 + i))
    put(S/"novel.docx", "chapter one")
class UI(App):
    n = 0
    def log(self):
        for c in self.win.descendants():
            if c.control_id() == 102: return c.window_text().replace("\r", "")
        return ""
    def dtexts(self, w):
        """(kind, text, control) of a dialog"""
        r = []
        if w.class_name() == "#32770":
            for c in w.descendants():
                try:
                    if c.is_visible() and c.window_text(): r.append((c.class_name(), c.window_text(), c))
                except Exception: pass
        if not [x for x in r if x[0] == "Button"] or any("DirectUI" in c.class_name() for c in w.descendants()):
            try:
                for c in self.uia(w).descendants():
                    t = c.window_text()
                    if t: r.append(("uia-" + c.element_info.control_type, t, c))
            except Exception as e: r.append(("err", str(e), None))
        return r
    def see(self, name, main=False):
        UI.n += 1; self.shot(f"{UI.n:02}-{name}")
        for w in self.dialogs():
            print(f"  DIALOG [{w.class_name()}] {w.window_text()!r}")
            seen = set()
            for k, t, c in self.dtexts(w):
                if t not in seen: seen.add(t); print("     ", k, repr(t[:700]))
        if main:
            for c in self.win.descendants():
                try:
                    if c.is_visible() and c.window_text() and c.control_id() != 102 and c.class_name() in ("Static", "Button") or c.class_name().startswith("Brodalf"): print("   ", c.control_id(), c.class_name(), c.is_enabled(), repr(c.window_text()[:400]))
                except Exception: pass
    _l = ""
    def newlog(self):
        t = self.log(); s = t[len(self._l):] if t.startswith(self._l) else t; self._l = t
        print("  LOG+", s.strip()[-3000:])
    def pick(self, *texts, quiet=False):
        for w in self.dialogs():
            ts = self.dtexts(w)
            for want in texts:
                for k, t, c in ts:
                    if ("utton" in k or "Radio" in k or "Hyperlink" in k or "MenuItem" in k) and t.replace("&", "").startswith(want):
                        try:
                            if k.startswith("uia"):
                                try: c.invoke()
                                except Exception: c.click_input()
                            else: c.click()
                        except Exception as e: print("click", e); continue
                        print(f"  -> {t!r}"); time.sleep(1.2); return True
        if not quiet: print("  -> none of", texts)
        return False
    def idle(self, secs=40):
        """wait for a job's end: the log stands still for 3 s"""
        a, n = None, 0
        for _ in range(secs * 2):
            time.sleep(.5); b = (self.log(), len(self.dialogs()))
            n = n + 1 if a == b else 0; a = b
            if n > 6: return
    def drive(self, name, prefs, rounds=8):
        for i in range(rounds):
            self.idle()
            if not self.dialogs(): break
            self.see(f"{name}-{i}")
            if not self.pick(*prefs): break
        self.idle(); self.newlog()
    def esc(self):
        for _ in range(4):
            if not self.dialogs(): return
            self.keys("{ESC}"); time.sleep(.6)
def step(f):
    print(f"\n=== {f.__name__}"); t = time.time()
    try: f()
    except Exception: traceback.print_exc(limit=4, file=sys.stdout)
    print(f"=== {time.time()-t:.0f} s"); sys.stdout.flush()
def settext(c, t):
    try: c.set_edit_text(t)
    except Exception: c.set_text(t)
def flow(a, name, prefs, label=None, folder=None, rounds=9):
    """answer windows one after another until none is left"""
    for i in range(rounds):
        a.idle(60)
        ds = a.dialogs()
        if not ds: break
        a.see(f"{name}-{i}")
        t = " ".join(w.window_text() for w in ds)
        done = False
        for w in ds:
            if label and "Name this drive" in w.window_text():
                for c in w.descendants(class_name="Edit"):
                    if c.is_visible(): settext(c, label); break
                done = a.pick("Set up drive"); label = None; break
            eds = [c for c in w.descendants() if c.control_id() == 1152 and c.class_name() == "Edit"]
            if eds and folder:
                settext(eds[0], str(folder)); time.sleep(.5)
                for c in w.descendants(class_name="Button"):
                    if c.control_id() == 1: c.click(); done = True; print("  -> folder", folder); time.sleep(1.5); break
                break
        if not done and not a.pick(*prefs): break
    a.idle(60); a.newlog()
def big(a):
    """the big button, whatever it says"""
    for c in a.win.descendants(class_name="Button"):
        if c.control_id() == 125 and c.is_visible(): print("  BIG", repr(c.window_text())); c.click(); time.sleep(1); return c.window_text()
    print("  no big button"); return ""
def clicktab(a, n): a.keys("^%d" % n); time.sleep(1)
def vol(d, label):
    """format it again, as Windows does"""
    print(ps(f"Format-Volume -DriveLetter {d.letters[0]} -FileSystem exFAT -NewFileSystemLabel '{label}' -Force -Confirm:$false | Out-String")[-200:])
def held(d, *want):
    t = {}
    for r in d.roots: t.update(tree(r))
    return set(t.values())
def truth(*ds):
    """files of the PC and on how many of these drives (plugged in) they are"""
    pc = {**{"D/"+k: v for k, v in tree(S).items()}, **{"P/"+k: v for k, v in tree(P).items()}}
    hs = [held(d) for d in ds]; n = {}
    for v in pc.values(): c = sum(v in h for h in hs); n[c] = n.get(c, 0) + 1
    print("  TRUTH files by number of these drives that hold them:", n)
def attach(d, letter="Z"):
    """plug the drive in, at the same letter each time, as one USB port gives it"""
    diskpart([f'select vdisk file="{d.vhd}"', "attach vdisk"])
    for _ in range(20):
        r = ps(f"$p = Get-DiskImage -ImagePath '{d.vhd}' | Get-Disk | Get-Partition | Where-Object Size -gt 50MB; $p.DriveLetter")
        if r.strip().startswith(letter): break
        ps(f"Get-DiskImage -ImagePath '{d.vhd}' | Get-Disk | Get-Partition | Where-Object Size -gt 50MB | Set-Partition -NewDriveLetter {letter}"); time.sleep(.5)
    print("  at", r.strip()); d._wait(True)
