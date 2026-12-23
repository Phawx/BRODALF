import os, shutil, signal, subprocess, time, random, sys, re, json
WIN = os.name == "nt"
class Owner:
    def begin(s):
        s.rt = {}          # name -> {"path","stopped"}
        s.target = 2; s.last_check = {}
        s._some = []
        for n in ("Docs", "Pics"):
            p = os.path.join(s.pc, n); os.makedirs(p); s.rt[n] = {"path": p, "stopped": False, "held": False}
            for _ in range(70 if s.big and n == "Docs" else 9): s.wr(os.path.join(s.place(p), s.r.choice(s.NAMES) if not s.big else f"f{s.r.randrange(500)}.txt"), s.content())
        s.cli("new", *[s.rt[n]["path"] for n in s.rt]); s.cli("option", "reserve_mb", "1")
        s.scan()
    def fs(s, n=None):   # the files there really are: (root, rel) -> full path
        r = {}
        for k, v in s.rt.items():
            if n and k != n: continue
            for rel, p in s.walk(v["path"]).items(): r[(k, rel)] = p
        return r
    def scan(s, *a):
        rc, j, er = s.cli("scan", *a, js=True)
        s.after_scan(j, rc, a)
        s.edited = False
        return rc, j
    def after_scan(s, j, rc, a):
        pats = s.pats(); old = s.S; new = {}
        s.gone_now = set(); lo = {x['name']: x.get('left_out') for x in s.cli('roots', js=True, quiet=True)[1] or []}
        for n, v in s.rt.items():
            mine = {k: x for k, x in old.items() if k[0] == n}
            if v["stopped"] or not os.path.isdir(v["path"]): new.update(mine); continue
            now = {}
            for k, p in s.fs(n).items():
                if s.skipped(k[1], pats[n]): continue
                if s.unread and k[1].endswith(".lck"):
                    if k in mine: now[k] = mine[k]
                    else: now[k] = None    # never read: known only as unread
                    continue
                now[k] = fh_(p)
            gone = [k for k in mine if k not in now]
            v["held"] = False
            if lo.get(n):
                v["held"] = True; now_c = set(now.values()); lost_ = [k for k in gone if mine[k] is None or mine[k] not in now_c]
                if len(lost_) < len(mine) * .5: s.diff("held-why", f"{n} held though only {len(lost_)} of {len(mine)} are gone")
                now = mine
            elif not now and len(mine) > 1 and "--gone" not in a: s.diff("not-held", f"{n} is empty, had {len(mine)}, not held")
            new.update(now)
        s.S = new
        if s.r.random() < .25:
            time.sleep(1.05); s.snaps.append((time.strftime("%Y-%m-%d %H:%M:%S"), dict(s.S), {k: 1 for k in old})); time.sleep(1.05)
    # ---- drives
    def dpath(s, d): return os.path.join(s.mnt, d.name)
    def plug(s, d):
        if d.plugged: return
        os.rename(os.path.join(s.away, d.name), s.dpath(d)) if os.path.isdir(os.path.join(s.away, d.name)) else os.makedirs(s.dpath(d))
        d.plugged = True
    def unplug(s, d):
        if not d.plugged: return
        os.rename(s.dpath(d), os.path.join(s.away, d.name)); d.plugged = False
    def plugged(s): return [d for d in s.dv.values() if d.plugged and d.setup]
    def area(s, d):
        b = os.path.join(s.dpath(d) if d.plugged else os.path.join(s.away, d.name), "BRODALF")
        L = [x for x in (os.listdir(b) if os.path.isdir(b) else []) if len(x) == 36]
        return os.path.join(b, L[0]) if L else None
    def copies_on(s, d):
        a = s.area(d); r = []
        if a:
            for dp, dn, fn in os.walk(a):
                for f in fn:
                    if re.match(r"(catalog|checksums|newest-copies)-r|BRODALF\.media|READ ME", f): continue
                    r.append(os.path.join(dp, f))
        return r
    # ---- one step
    def act(s):
        ops = [(s.o_edit, 14), (s.o_new, 10), (s.o_del, 7), (s.o_ren, 8), (s.o_rentree, 6), (s.o_case, 3), (s.o_f2d, 3), (s.o_d2f, 2), (s.o_deltree, 2), (s.o_unread, 4),
               (s.o_skip, 3), (s.o_unskip, 2), (s.o_addroot, 1.5), (s.o_stop, 2), (s.o_rootmove, 2), (s.o_empty, 1), (s.o_rootaway, 1.5),
               (s.o_plug, 12), (s.o_unplug, 9), (s.o_setup, 9), (s.o_backup, 26), (s.o_kill, 6), (s.o_killscan, 2), (s.o_wipe, 1.5), (s.o_lost, 2), (s.o_found, 4), (s.o_damage, 5), (s.o_delcopy, 3),
               (s.o_check, 8), (s.o_star, 2), (s.o_place, 1), (s.o_target, 2), (s.o_ack, 2), (s.o_forget, 1.5), (s.o_scan, 4), (s.o_restore, 6), (s.o_clone, 1), (s.o_putback, 3), (s.o_drename, 1), (s.o_touch, 2)]
        f = s.r.choices([o for o, _ in ops], [w for _, w in ops])[0]
        e = f() or ""
        s.hist.append(f"{f.__name__[2:]} {e}"); s.log.write(f"=== step {s.step}: {s.hist[-1]}\n")
        if f in (s.o_edit, s.o_new, s.o_del, s.o_ren, s.o_rentree, s.o_case, s.o_f2d, s.o_d2f, s.o_deltree, s.o_skip, s.o_unskip, s.o_unread, s.o_rootmove, s.o_rootaway, s.o_putback, s.o_addroot, s.o_touch):
            s.edited = True
            if s.r.random() < .8: s.scan(); s.hist[-1] += " +scan"
    def pick(s, k=1):
        L = [x for x in sorted(s.fs().items()) if not s.rt[x[0][0]]["stopped"]]
        return s.r.sample(L, min(k, len(L)))
    def rroot(s):
        L = [n for n in s.rt if os.path.isdir(s.rt[n]["path"])]
        return s.rt[s.r.choice(L)]["path"] if L else None
    def dirs(s):
        r = []
        for n, v in s.rt.items():
            for dp, dn, fn in os.walk(v["path"]):
                r += [os.path.join(dp, d) for d in dn]
        return sorted(r)
    def o_edit(s):
        e = []
        for k, p in s.pick(s.r.choice((1, 1, 2, 4))): s.wr(p, s.content()); e.append("/".join(k))
        return e
    def o_touch(s):
        for k, p in s.pick(2): t = time.time() - s.r.randrange(10**6); os.utime(p, (t, t))
    def o_new(s):
        e = []; t = s.rroot()
        if not t: return
        for _ in range(s.r.choice((1, 2, 5))): p = os.path.join(s.place(t), s.r.choice(s.NAMES)); s.wr(p, s.content()); e.append(os.path.relpath(p, s.pc))
        return e
    def o_putback(s):  # an earlier content comes back at an earlier or another path
        if s._some and s.rroot(): p = os.path.join(s.place(s.rroot()), s.r.choice(s.NAMES)); s.wr(p, s.r.choice(s._some)); return os.path.relpath(p, s.pc)
    def o_del(s):
        e = []
        for k, p in s.pick(s.r.choice((1, 1, 3))): os.remove(p); e.append("/".join(k))
        return e
    def o_ren(s):
        for k, p in s.pick():
            t = s.rroot(); q = os.path.join(s.place(t), s.r.choice(s.NAMES))
            if not os.path.exists(q):
                try: os.makedirs(os.path.dirname(q), exist_ok=True); os.rename(p, q); return f"{k} -> {os.path.relpath(q, s.pc)}"
                except OSError: pass
    def o_rentree(s):
        D = s.dirs()
        if D:
            p = s.r.choice(D); t = s.rroot(); q = os.path.join(s.place(t), s.r.choice(s.DIRS) + s.r.choice(("", " new")))
            if not os.path.exists(q) and not (q + os.sep).startswith(p + os.sep):
                try: os.makedirs(os.path.dirname(q), exist_ok=True); os.rename(p, q); return f"{os.path.relpath(p, s.pc)} -> {os.path.relpath(q, s.pc)}"
                except OSError: pass
    def o_case(s):
        x = [p for _, p in s.pick()] + s.dirs()[:]
        if x:
            p = s.r.choice(x); q = os.path.join(os.path.dirname(p), os.path.basename(p).swapcase())
            if WIN or not os.path.exists(q): os.rename(p, q); return f"{os.path.relpath(p, s.pc)} -> {os.path.basename(q)}"
    def o_f2d(s):
        for k, p in s.pick(): os.remove(p); s.wr(os.path.join(p, s.r.choice(s.NAMES)), s.content()); return "/".join(k)
    def o_d2f(s):
        D = s.dirs()
        if D: p = s.r.choice(D); shutil.rmtree(p); s.wr(p, s.content()); return os.path.relpath(p, s.pc)
    def o_deltree(s):
        D = s.dirs()
        if D: p = s.r.choice(D); shutil.rmtree(p); return os.path.relpath(p, s.pc)
    def o_unread(s): s.unread = not s.unread; return s.unread
    def o_scan(s): s.scan(*s.r.choice(((), (), ("--bitrot",))))
    def o_skip(s):
        p = s.r.choice(("*.wip", "Exports/", "*.log", "/sub/", "/a.txt")); a = ["--root", s.r.choice(list(s.rt))] if s.r.random() < .5 or p[0] == "/" else []
        s.cli("skip", *a, "--add", p); s.skips = getattr(s, "skips", 0) + 1; return (a, p)
    def o_unskip(s):
        n = s.r.choice(list(s.rt)); s.cli("skip", "--root", n, "--reset"); s.cli("skip", "--reset"); return n
    def o_addroot(s):
        n = f"Work{len(s.rt)}"
        if len(s.rt) < 5:
            p = os.path.join(s.pc, n); os.makedirs(p); s.wr(os.path.join(s.place(p), s.r.choice(s.NAMES)), s.content())
            s.cli("add", p); s.rt[n] = {"path": p, "stopped": False, "held": False}; return n
    def o_stop(s):
        n = s.r.choice(list(s.rt)); v = s.rt[n]
        if v["stopped"]: s.cli("root-resume", n); v["stopped"] = False; s.scan(); return "resume " + n + " +scan"
        s.cli("root-stop", n); v["stopped"] = True; return n
    def o_rootmove(s):
        n = s.r.choice(list(s.rt)); v = s.rt[n]; q = v["path"] + "x"
        if os.path.isdir(v["path"]): os.rename(v["path"], q); v["path"] = q; s.cli("root-move", n, q); return n
    def o_rootaway(s):   # the root's folder is not there for one scan, then it is again
        n = s.r.choice(list(s.rt)); v = s.rt[n]
        if os.path.isdir(v["path"]):
            os.rename(v["path"], os.path.join(s.base, "hidden")); s.scan(); s.log.write("(root away)\n"); s.check_views(away=n); os.rename(os.path.join(s.base, "hidden"), v["path"]); return n
    def o_empty(s):
        n = s.r.choice(list(s.rt)); v = s.rt[n]
        if v["stopped"] or not os.path.isdir(v["path"]): return
        for x in os.listdir(v["path"]):
            x = os.path.join(v["path"], x); shutil.rmtree(x) if os.path.isdir(x) else os.remove(x)
        s.scan(); s.log.write("(root emptied)\n"); s.check_views()
        if s.r.random() < .6: s.scan("--gone", n); s.hist.append(f"scan --gone {n}")
        return n
    def o_plug(s):
        L = [d for d in s.dv.values() if not d.plugged]
        if L: d = s.r.choice(L); s.plug(d); return d.name
    def o_unplug(s):
        L = [d for d in s.dv.values() if d.plugged and not d.place]
        if L: d = s.r.choice(L); s.unplug(d); return d.name
    def o_setup(s):
        L = [d for d in s.dv.values() if not d.setup and not d.place]
        if L:
            d = s.r.choice(L); s.plug(d)
            rc, o, er = s.cli("drive", s.dpath(d), d.name, *([] if d.plain else ["--encrypt"]), *(["--hide-names"] if d.hide else []))
            if rc: s.diff("setup-refused", f"{d.name}: {rc} {o}{er}"); return
            d.setup = True; return d.name
    def before_backup(s):
        r = {}
        for d in s.plugged():
            rc, j, _ = s.cli("preview", d.name, js=True); r[d.name] = j
        return r
    def o_backup(s):
        L = s.plugged()
        if not L: return "none plugged"
        x = s.r.random(); a = []
        if x < .5: T = [s.r.choice(L)]; a = [T[0].name]
        elif x < .7: T = L; a = ["--plugged"]
        else: T = L; a = [d.name for d in L] + (["--parallel"] if s.r.random() < .6 else [])
        T = [d for d in T if not (a == ["--plugged"] and d.lost)]
        if s.edited and s.r.random() < .5: a.append("--scan")
        if s.r.random() < .5: a.append("--accept-changes")
        pv = s.before_backup() if not s.edited else {}
        fsb = {k: fh_(p) for k, p in s.fs().items()}
        rc, j, er = s.cli("backup", *a, js=True)
        if "--scan" in a and rc not in (1, 4): s.after_scan(None, rc, a); s.edited = False
        elif rc != 5:
            for k in list(s.S):
                if k in fsb and fsb[k] != s.S[k] and not s.rt[k[0]]["stopped"]: s.either = getattr(s, "either", set()) | {k}
        s.last_backup = (a, rc, j, pv)
        if isinstance(j, list):
            for x in j:
                p = pv.get(x["drive"])
                if p and "files_copied" in x and not p["mass_change"]:
                    if x["files_copied"] + x["files_failed"] + x["files_no_room"] + x["files_already_there"] + x["files_too_big"] != p["files_to_copy"] or (x["files_no_room"] != p["files_wont_fit"]):
                        s.diff("preview-vs-backup", f"{x['drive']}: preview {({k: v for k, v in p.items() if v})} backup {({k: v for k, v in x.items() if v})}")
        return (a, rc)
    def _killrun(s, a, dv=None):
        p = subprocess.Popen([os.environ.get("CLIP", "/home/claude/build-cli/brodalf-cli-hw"), a[0], s.db] + a[1:], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=s.envv(), cwd=s.base)
        t = s.r.random() * .12; time.sleep(t)
        if dv: s.unplug(dv)      # pulled mid-job
        if not dv or s.r.random() < .5: p.kill()
        o, _ = p.communicate(timeout=60); s.log.write(f"$ {a} KILLED after {t:.3f}s: exit {p.returncode}\n{o.decode('utf-8','replace')}\n"); return p.returncode
    def o_kill(s):
        L = s.plugged()
        if not L: return
        d = s.r.choice(L); pull = s.r.random() < .5
        for k, p in s.fs().items():
            if k in s.S and s.S[k] != fh_(p): s.either = getattr(s, "either", set()) | {k}
        rc = s._killrun(["backup"] + ([d.name] if s.r.random() < .6 else [x.name for x in L]) + ["--accept-changes"], d if pull else None)
        return (d.name, "pulled" if pull else "killed", rc)
    def o_killscan(s): rc = s._killrun(["scan"]); s.scan(); return rc
    def o_wipe(s):
        L = [d for d in s.plugged() if not d.place and not d.lost]
        if not L: return
        d = s.r.choice(L); shutil.rmtree(os.path.join(s.dpath(d), "BRODALF")); d.gen += 1; s.log.write(f"(wiped {d.name})\n"); s.forget_secret(d)
        d.setup = False; s.wiped = d.name; s.check_views(); d.setup = True; s.wiped = None
        rc, o, er = s.cli("drive", s.dpath(d), d.name, "--wiped", d.name, "--yes")
        if rc: s.diff("wiped-refused", f"{d.name} {rc} {o}{er}"); d.setup = False
        d.lost = False
        return d.name
    def forget_secret(s, d):
        for k in [k for k in s.secret if k[0] == d.name]: del s.secret[k]
    def o_lost(s):
        L = [d for d in s.dv.values() if d.setup and not d.lost and not d.place]
        if len(L) > 1: d = s.r.choice(L); s.cli("drive-lost", d.name, s.r.choice(("lost", "broken")), "--yes"); d.lost = True; return d.name
    def o_found(s):
        L = [d for d in s.dv.values() if d.lost]
        if L: d = s.r.choice(L); s.cli("drive-found", d.name); d.lost = False; return d.name
    def o_damage(s):
        L = s.plugged(); L and s.r.shuffle(L)
        for d in L:
            C = [p for p in s.copies_on(d) if os.path.getsize(p) > 0]
            if C:
                p = s.r.choice(sorted(C)); st = os.stat(p); b = bytearray(open(p, "rb").read()); b[s.r.randrange(len(b))] ^= 0x55
                if WIN: os.chmod(p, 0o666)
                open(p, "wb").write(b); os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns)); s.secret[(d.name, os.path.relpath(p, s.area(d)).replace("\\", "/"))] = "damaged"; return (d.name, os.path.basename(p))
    def o_delcopy(s):
        for d in s.plugged():
            C = s.copies_on(d)
            if C: p = s.r.choice(sorted(C)); os.chmod(p, 0o666); os.remove(p); s.secret[(d.name, os.path.relpath(p, s.area(d)).replace("\\", "/"))] = "deleted"; return (d.name, os.path.basename(p))
    def o_check(s):
        L = [d for d in s.plugged() if not d.place]
        if not L: return
        d = s.r.choice(L); kind = s.r.choice(("check", "check", "verify"))
        a = [kind, d.name] + (["--unread"] if kind == "verify" and s.r.random() < .5 else [])
        rc, j, er = s.cli(*a, js=True)
        if kind == "check" and rc in (0, 2):
            known = {k for k in s.secret if k[0] == d.name}
            n = s.count_bad(d)
            for k in known: s.secret[k] = "known"
            if j and (j["missing"] + j["damaged"] > 0) != (n > 0): s.diff("check-result", f"{d.name}: {j} but I damaged/deleted {n} live copies")
        return (a, rc)
    def o_star(s):
        for k, p in s.pick(): s.cli("star", "/".join(k)); return "/".join(k)
    def o_place(s):
        if "Cloud" not in s.dv:
            from model import Dv
            d = Dv("Cloud", place=True); 
            p = s.dpath(d); os.makedirs(p); s.cli("place", p, "Cloud folder there"); d.plugged = True; d.name2 = "Cloud folder there"; s.cloud = p; s.r.random(); s.placed = d; return "place"
        return
    def o_target(s): s.target = s.r.choice((1, 2, 2, 3)); s.cli("target", s.target); return s.target
    def o_ack(s): s.cli("deleted-ack", "--all")
    def o_forget(s): s.cli("deleted-forget", "--all", "--yes"); s.snaps = []
    def o_drename(s): pass
    def o_clone(s):
        L = [d for d in s.plugged() if not d.lost]
        if L:
            d = s.r.choice(L); q = s.dpath(d) + "2"; shutil.copytree(s.dpath(d), q); s.log.write(f"(clone of {d.name} plugged in)\n")
            s.cloned = getattr(s, "cloned", set()) | {d.name}
            s.check_views(); shutil.rmtree(q); return d.name
def fh_(p):
    from model import fh
    return fh(p)
