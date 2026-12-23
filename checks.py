import csv, json, os, re, shutil, time, collections
from owner import fh_
def D(d): return {k: v for k, v in d.items() if v} if isinstance(d, dict) else d
class Checks:
    def known(s, w): s.kn = getattr(s, 'kn', collections.Counter()); s.kn[w] += 1
    def flat(s, tree):
        r = {}; F = {}
        def go(n, root, pre):
            for c in n.get("children", []):
                rel = pre + c["name"]
                if c["folder"]: F[(root, rel)] = c; go(c, root, rel + "/")
                # a file and a folder of one name may both be there
                else: r[(root, rel)] = c
        for t in tree: go(t, t["root"], "")
        return r, F
    def phys(s, drv, rel):
        d = s.dv.get(drv)
        if not d or not d.plugged or not d.setup: return None
        a = s.area(d); return os.path.join(a, rel) if a else ""
    def count_bad(s, d):
        n = 0
        for f in s.rows.values():
            for v in f:
                if v.get("drive") == d.name and (d.name, v["path_on_drive"]) in s.secret: n += 1
        return n
    def check_views(s, away=None):
        J = {}
        for c in ("tree", "need", "at-risk", "sets", "status", "pending", "changed", "drives", "roots", "deleted", "restore-plan"):
            J[c] = s.cli(c, js=True, quiet=False, *(["--all"] if c in ("at-risk", "pending") else []))
        if any(v[1] is None for v in J.values()): return
        tree, need, risk, sets, status, pend, chg, drives, roots, dele, plan = [J[c][1] for c in J]
        files, folders = s.flat(tree)
        S = s.S; stopped = {n for n, v in s.rt.items() if v["stopped"]}
        live = {k: c for k, c in files.items() if "deleted" not in c["state"] and "left out" not in c["state"]}
        gone = {k: c for k, c in files.items() if k not in live}
        # 1. what is tracked against what the last scan saw
        exp = {k for k, v in S.items()}
        if set(live) != exp and not s.edited:
            s.diff("tree-files", f"only in app {sorted(set(live)-exp)[:5]}; only in truth {sorted(exp-set(live))[:5]}")
        # 2. every version of every file, against the bytes
        rows = {}
        for k in files: 
            rc, v, _ = s.cli("versions", "/".join(k), js=True, quiet=True)
            if rc or (not v and S.get(k)): s.diff("versions-fails", f"{k} {rc}"); v = []
            rows[k] = v
        s.rows = rows
        okr = {(v["drive"], v["path_on_drive"]): v for vs in rows.values() for v in vs if v.get("copy") == "ok"}
        for key in list(s.secret):
            if key not in okr: s.secret[key] = "known"
            elif s.secret[key] == "known" or (s.dv[key[0]].plain and s.phys(*key) and fh_(s.phys(*key)) == okr[key]["checksum"]): del s.secret[key]
        dj = {d["label"]: d for d in drives}; seen = collections.defaultdict(dict)
        counts = {x["drive"]: x["counts"] for x in status}
        good = lambda v: v.get("copy") == "ok"
        seenphys = set()
        for k, vs in rows.items():
            cur = [v for v in vs if v["current"]]
            if k in live and cur and S.get(k):
                ok = {S[k]}
                if k in getattr(s, "either", ()): ok.add(fh_(s.fs().get(k, "")) if k in s.fs() else None)
                if cur[0]["checksum"] not in ok: s.diff("current-version", f"{k}: app {cur[0]['checksum'][:8]} truth {[str(o)[:8] for o in ok]}")
                else: S[k] = cur[0]["checksum"]
            for v in vs:
                if "drive" not in v: continue
                d = s.dv.get(v["drive"]); key = (v["drive"], v["path_on_drive"])
                if not d: continue
                if v["connected"] != (d.plugged and d.setup) and not getattr(s, "nowiped", 0): s.diff("connected", f"{k} {v['drive']} says connected={v['connected']}, plugged={d.plugged}")
                p = s.phys(*key)
                if p is None: continue
                there = bool(p) and os.path.isfile(p)
                if d.plain and not p.endswith(".bdenc"): whole = there and fh_(p) == v["checksum"]
                else: whole = there and os.path.getsize(p) >= v["bytes"] and s.secret.get(key) is None
                if good(v) and not whole and s.secret.get(key) in (None, "known"): s.diff("claims-good-copy", f"{k} v{v['version']} on {v['drive']} {v['path_on_drive']} there={there} secret={s.secret.get(key)}")
                if not good(v) and whole and not s.secret.get(key): s.diff("denies-good-copy", f"{k} v{v['version']} on {v['drive']} copy={v['copy']} {v['path_on_drive']}")
        # 3. my own counts from the version lists
        cp = {}; cur_on = collections.defaultdict(set); old_on = collections.defaultdict(set); old_n = collections.Counter()
        for k, vs in rows.items():
            c = set()
            for v in vs:
                if "drive" not in v or not good(v): continue
                (cur_on if v["current"] else old_on)[k].add(v["drive"])
                if v["current"] and not (v["drive_lost"] or v["drive_not_counted"] or v["failed_drive_test"] or v["same_disk_as_files"]): c.add(v["drive"])
            cp[k] = c
        act = [k for k in live if k[0] not in stopped]
        listed = {(f["root"], f["path"]): f for f in risk["files"]}
        held = {t["name"] for t in roots if t.get("left_out") or t["missing"]}
        unr = {k for k, f in listed.items() if f["unread"]}
        want = {k for k in act if len(cp[k]) < s.target}
        if set(listed) - unr != want - unr: s.diff("at-risk-list", f"listed not short {sorted(set(listed)-unr-want)[:4]}, short not listed {sorted(want-set(listed))[:4]}")
        for k, f in listed.items():
            if k in cp and f["copies"] != len(cp[k]) and k not in unr: s.diff("at-risk-copies", f"{k} at-risk says {f['copies']}, versions {sorted(cp[k])}")
        n = len(listed)
        if not (need["files_at_risk"] == risk["files_at_risk"] == n and pend["total"] == len(pend["files"]) == n - len(unr)): s.diff("need/at-risk/pending", f"{need['files_at_risk']} {risk['files_at_risk']} {pend['total']} listed {n} {len(pend['files'])}")
        if not (need["files_total"] == risk["files_total"] == len(act)): s.diff("files-total", f"need {need['files_total']} at-risk {risk['files_total']} tree {len(act)}")
        for i, x in enumerate(sets):
            e = sum(1 for k in act if len(cp[k]) >= i + 1 and k not in unr); e2 = sum(1 for k in act if len(cp[k]) >= i + 1)
            if x["files_done"] not in (e, e2) or x["files_total"] != len(act): s.diff("sets", f"set {i+1}: {x['files_done']}/{x['files_total']}, by versions {e}/{len(act)}")
            if sum(y["files"] for y in x["drives"]) < x["files_done"] and x["drives"]: s.diff("sets-drives", f"set {i+1} {x['files_done']} {x['drives']}")
        if len(sets) < s.target and act: s.diff("sets-number", f"{len(sets)} sets, target {s.target}")
        for c in ("need", "at-risk", "pending"):
            j = J[c][1]; prob = n or j["roots_not_scanned"] or j["roots_held"] or j["files_not_read_yet"] or j["files_could_not_read"] or j["folders_could_not_read"] or j["roots_not_found"]
            if (J[c][0] == 2) != bool(prob): s.diff("exit-code", f"{c} exit {J[c][0]}, {D({k: v for k, v in j.items() if k != 'files'})}")
        for c in ("tree", "sets", "status", "changed", "drives", "roots", "deleted", "restore-plan"):
            if J[c][0]: s.diff("exit-code", f"{c} exit {J[c][0]}")
        lost = {d.name for d in s.dv.values() if d.lost}
        # drives
        for x in status:
            d = s.dv.get(x["drive"])
            if not d: continue
            fc = sum(1 for k in act if x["drive"] in cur_on[k]); fb = sum(1 for k in act if x["drive"] not in cur_on[k] and x["drive"] in old_on[k])
            a = (x["files_held"], x["files_behind"], x["files_not_here"]); b = (fc, fb, sum(1 for k in act if k not in unr or rows[k]) - fc - fb)
            if a != b: s.diff("status-numbers", f"{x['drive']} status {a} versions {b} counts={x['counts']} lost={x['lost']}")
            if x["connected"] != (d.plugged and d.setup): s.diff("status-connected", f"{x['drive']} {x['connected']}")
            if bool(x["lost"]) != d.lost: s.diff("status-lost", f"{x['drive']} {x['lost']!r} {d.lost}")
            if x["deleted_kept"] != sum(1 for k in gone if x["drive"] in cur_on[k]): s.diff("status-deleted", f"{x['drive']} {x['deleted_kept']}+{x['left_out_kept']} versions {sum(1 for k in gone if x['drive'] in cur_on[k])}")
            y = dj[x["drive"]]
            if bool(y["lost"]) != d.lost or y["connected"] != x["connected"] or bool(y["uncounted"]) != bool(x["uncounted"]): s.diff("drives-vs-status", f"{x['drive']} {D(y)}")
            if not x["counts"] and not d.lost and not x["uncounted"] and not x["copies_wiped"]: s.diff("not-counted-why", f"{D(x)}")
            if d.setup:
                rc, p, _ = s.cli("pending", d.name, "--all", js=True); rc2, q, _ = s.cli("preview", d.name, js=True)
                if p and q and "refused" in q and not d.lost: s.diff("refused", f"{d.name} {D(q)}")
                if p and q and "refused" not in q:
                    e = sum(1 for k in act if x["drive"] not in cur_on[k] and k not in unr and k[0] not in held)
                    if not (p["total"] + (p.get("files_wont_fit", 0) if p.get("nothing_fits") else 0) == len(p["files"]) + (p.get("files_wont_fit", 0) if p.get("nothing_fits") else 0) == q["files_to_copy"] == q["files_new"] + q["files_changed"] + q["files_again"]) or (not e <= q["files_to_copy"] <= e + len(unr) and not d.lost): s.diff("pending-drive", f"{d.name} pending {p['total']}/{len(p['files'])} preview {D(q)} versions {e}")
        # reach: tree, search
        rc, found, _ = s.cli("search", "*", js=True); fnd = {(f["root"], f["path"]): f for f in found or [] if not f["folder"]}
        if set(fnd) != set(files): s.diff("search-files", f"{sorted(set(fnd)^set(files))[:5]}")
        conn = {d.name for d in s.dv.values() if d.plugged and d.setup}
        for k, c in live.items():
            e = "available" if cur_on[k] & conn else "older version available" if old_on[k] & conn else None
            st = c["state"]
            same = k in fnd and fnd[k].get("same_contents_as")
            if st == "offline" and not cur_on[k] and old_on[k] and not same: s.known("F2 only an older version, tree/search say plain offline")
            if same and st == "offline": s.known("F1 same contents, tree says offline")
            elif st == "offline" and cur_on[k] - lost and e == "older version available": pass   # newest waits for its own drive (says so)
            elif e and st != e or (not e and "available" in st and "not" not in st): s.diff("tree-state", f"{k} tree {st!r}, versions say {e} cur {cur_on[k]} old {old_on[k]} conn {conn}")
            if k in fnd and fnd[k]["state"] != st and not same: s.diff("search-state", f"{k} tree {st!r} search {fnd[k]['state']!r}")
            if k in fnd and set(fnd[k]["drives"]) - lost != cur_on[k] - lost and not (not cur_on[k] - lost and set(fnd[k]["drives"]) <= old_on[k] and fnd[k]["drives"]): 
                if cur_on[k] or old_on[k] or fnd[k]["drives"]: s.diff("search-drives", f"{k} search {fnd[k]['drives']} versions cur {cur_on[k]} old {old_on[k]}")
        for (r, p), c in folders.items():
            u = [k for k in live if k[0] == r and k[1].startswith(p + "/")]
            a = (c["files"], c["files_available"], c["files_older_only"]); b = (len(u), sum(1 for k in u if live[k]['state'] in ('available', 'older version available')), sum(1 for k in u if live[k]['state'] == 'older version available'))
            if a != b: s.diff("tree-folder", f"{r}/{p}: {a} vs {b}")
        for t in roots:
            m = [k for k in live if k[0] == t["name"]]
            if t["files"] != len(m) or t["bytes"] != sum(files[k].get("bytes", 0) for k in m): s.diff("roots", f"{D(t)} tree {len(m)}")
            if t["backed_up"] == (t["name"] in stopped): s.diff("roots-stopped", t["name"])
            if t["missing"] != (t["name"] == away or not os.path.isdir(s.rt[t["name"]]["path"])) and t["name"] not in stopped and not s.rt[t["name"]]["held"]: s.diff("roots-missing", f"{D(t)} away={away}")
        de = {(f["root"], f["path"]): f for f in dele}
        if set(de) != set(gone): s.diff("deleted-list", f"deleted only {sorted(set(de)-set(gone))[:4]}, tree only {sorted(set(gone)-set(de))[:4]}")
        for k, f in de.items():
            if k in gone and set(f["drives"]) - lost != cur_on[k] - lost : s.diff("deleted-drives", f"{k} {f['drives']} versions {cur_on[k]}")
        # restore plan
        can = {k for k in live if any(v["restore_gives"] for v in rows[k])}
        if plan["files"] != len(can) and plan["files"] + plan["files_no_copy"] + plan["files_retired"] + plan["files_no_good_copy"] != len(live): s.diff("plan-files", f"{D(plan)} live {len(live)} restorable {len(can)}")
        if plan["files_older_version"] != sum(1 for k in can if not any(v["restore_gives"] and v["current"] for v in rows[k])): s.diff("plan-older", f"{D(plan)} versions {sum(1 for k in can if not any(v['restore_gives'] and v['current'] for v in rows[k]))}")
        # export
        x = os.path.join(s.base, "x.csv"); rc, o, er = s.cli("export", x, "--replace", quiet=True)
        if rc: s.diff("export", o + er)
        else:
            R = list(csv.DictReader(open(x, encoding="utf-8-sig", newline="")))
            if len(R) != len(files): s.diff("export-files", f"{len(R)} {len(files)}")
            bp = {v["path"]: n for n, v in s.rt.items()}
            for q in R:
                k = (bp.get(q["Folder"]), q["File"])
                if k in cur_on and set(re.sub(r" \([^)]*\)", "", y) for y in re.split(r"[;,]\s*", q["Drives with the file as it is now"]) if y) - lost != cur_on[k] - lost and k not in unr: s.diff("export-drives", f"{k} {q} versions {cur_on[k]}")
        s.text(J, act, n)
    def text(s, J, act, n):
        def m(rx, o): x = re.search(rx, o); return [int(g.replace(",", "")) for g in x.groups()] if x else None
        rc, o, e = s.cli("need"); x = m(r"^([\d,]+) of ([\d,]+) files?", o)
        if rc != J["need"][0]: s.diff("text-exit", f"need {rc} {J['need'][0]}")
        x = m(r"(?m)^([\d,]+) of ([\d,]+) files?", o)
        if n and (not x or x != [n, len(act)]) and "of" in o: s.diff("text-need", f"{o[:200]!r} vs {n}/{len(act)}")
        rc, o, e = s.cli("at-risk"); x = m(r"([\d,]+) of ([\d,]+) files? (?:is|are) short", o)
        if rc != J["at-risk"][0]: s.diff("text-exit", f"at-risk {rc}")
        if n and x != [n, len(act)]: s.diff("text-at-risk", f"{o[:200]!r} vs {n}/{len(act)}")
        rc, o, e = s.cli("status")
        for d in J["status"][1]:
            b = re.search(r"^" + re.escape(d["drive"]) + r"(?:  \[.*?)?\n.*?(?=^\S|\Z)", o, re.S | re.M)
            if not b: s.diff("text-status", f"no {d['drive']} in {o[:300]!r}"); continue
            x = [m(r + r" +([\d,]+) files?", b.group(0)) for r in (r"(?:up to date|held, but not counted):", "changed since:", "not on it:")]
            if x != [[d["files_held"]], [d["files_behind"]], [d["files_not_here"]]] and x[0]: s.diff("text-status", f"{x} {D(d)}")
        rc, o, e = s.cli("roots")
        for t in J["roots"][1]:
            if not re.search(r"^" + re.escape(t["name"]) + r" .*?\b%d files?" % t["files"], o, re.M): s.diff("text-roots", f"{o!r} {D(t)}")
        for c in ("sets", "drives", "changed", "tree", "deleted", "restore-plan", "pending"):
            rc, o, e = s.cli(c)
            if rc != J[c][0]: s.diff("text-exit", f"{c} {rc} json {J[c][0]}")
            if c == "sets":
                got = [tuple(map(int, g)) for g in re.findall(r"([\d]+) of ([\d]+) files?", o)]
                if got[:len(J[c][1])] != [(t["files_done"], t["files_total"]) for t in J[c][1]]: s.diff("text-sets", f"{got} {[(t['files_done'], t['files_total']) for t in J[c][1]]}")
            if c == "restore-plan":
                x = m(r"([\d,]+) files? to restore, ([\d,]+) with no copy", o)
                if x and x[1] not in (J[c][1]["files_no_copy"], J[c][1]["files_no_copy"] - J[c][1]["files_no_good_copy"]): s.diff("text-plan", f"{x} {D(J[c][1])}")
    # ---- restores
    def o_restore(s):
        kind = s.r.choice(("all", "all", "root", "path", "deleted", "before", "version", "two"))
        dest = os.path.join(s.base, f"out{s.step}"); os.makedirs(dest)
        conn = {d.name for d in s.dv.values() if d.plugged and d.setup and not d.lost}
        s.check_views()
        rows = s.rows; gone = {k for k in rows if k not in s.S}
        a = []; ks = [k for k in rows if k in s.S]; pre = (lambda k: k[0] + "/" + k[1]) if len(s.rt) > 1 else (lambda k: k[1]); S = s.S
        if kind == "root": n = s.r.choice(list(s.rt)); a = ["--root", n]; ks = [k for k in ks if k[0] == n]; pre = lambda k: k[1]
        if kind == "path" and ks: k0 = s.r.choice(sorted(ks)); f = k0[1].split("/")[0]; a = ["--path", k0[0] + "/" + f]; ks = [k for k in ks if k[0] == k0[0] and (k[1] == f or k[1].startswith(f + "/"))]
        if kind == "deleted": a = ["--deleted"]; ks = [k for k in rows if k in gone]
        if kind == "version":
            c = [(k, v) for k in rows for v in rows[k] if v.get("copy") == "ok" and v["connected"] and v["drive"] in conn]
            if not c: return
            k, v = s.r.choice(sorted(c, key=str)); rc, j, er = s.cli("restore-version", "/".join(k), v["version"], dest, js=True)
            got = list(s.walk(dest).values())
            if rc == 0 and [fh_(p) for p in got] != [v["checksum"]]: s.diff("restore-version", f"{k} v{v['version']} rc {rc} {got} {j}")
            if rc and not any((v2["drive"], v2["path_on_drive"]) in s.secret for v2 in rows[k] if "drive" in v2): s.diff("restore-version-fails", f"{k} v{v['version']} rc {rc} {er[-300:]} {D(j)}")
            return (kind, k, v["version"], rc)
        if kind == "before":
            if not s.snaps: return "no snapshot yet"
            T, S, _ = s.r.choice(s.snaps); a = ["--before", T]; ks = None
        rc0, plan, _ = s.cli("restore-plan", *a, "--dest", dest, js=True)
        rc, j, er = s.cli("restore", dest, *a, js=True)
        if j is None or "error" in j: s.diff("restore-error", f"{a} {rc} {j} {er[-300:]}"); return
        got = {r: fh_(p) for r, p in s.walk(dest).items()}
        # each file that came back must be one of its versions, and the newest reachable
        if kind == "before":
            e = {pre(k): v for k, v in S.items() if v}
            wrong = [(r, x) for r, x in got.items() if r in e and e[r] != x]; extra = [r for r in got if r not in e]; miss = [r for r in e if r not in got]
            told = j["files_older_version"] + j["files_not_sure"] + j["files_older_retired"] + j["files_older_damaged"] + j["files_older_unread"]; nt = j["files_offline"] + j["files_no_copy"] + j["files_retired"] + j["files_no_good_copy"] + j["files_failed"] + j["files_need_passphrase"]
            if len(wrong) > told: s.diff("before-wrong", f"{a} {len(wrong)} other contents {wrong[:3]}, told {D(j)}")
            if extra: s.diff("before-extra", f"{a} {extra[:4]} {D(j)}")
            if len(miss) > nt: s.diff("before-missing", f"{a} {miss[:4]} of {len(e)}; told {D(j)}")
            if rc == 0 and (wrong or miss): s.diff("before-exit0", f"{wrong[:2]} {miss[:2]} {D(j)}")
            shutil.rmtree(dest); return (kind, T, rc)
        older = missn = 0
        for k in ks:
            vs = rows[k]; g = got.pop(pre(k), None)
            if not vs: missn += g is None; continue
            curv = [v for v in vs if v["current"]][0]
            on = [v for v in vs if v.get("copy") == "ok" and v.get("connected") and v["drive"] in conn]
            sec = any((v["drive"], v["path_on_drive"]) in s.secret for v in vs if "drive" in v)
            if g is None:
                missn += 1
                if any(v["current"] for v in on) and not sec: s.diff("restore-missing", f"{a} {k} not restored, on {[v['drive'] for v in on]} {D(j)}")
            elif g != curv["checksum"]:
                older += 1
                if g not in [v["checksum"] for v in vs]: s.diff("restore-wrong", f"{a} {k} contents of no version of it")
                elif any(v["current"] for v in on) and not sec: s.diff("restore-older", f"{a} {k} older though newest is on {[v['drive'] for v in on]}")
        if got: s.diff("restore-extra", f"{a} {list(got)[:4]}")
        if rc == 0 and (older or missn): s.diff("restore-exit0", f"{a} older {older} missing {missn} {D(j)}")
        if rc and not older and not missn and rc != 4: s.diff("restore-exit2", f"{a} rc {rc} all fine {D(j)} {er[-200:]}")
        if older != j["files_older_version"] + j["files_older_damaged"] + j["files_older_retired"] + j["files_older_unread"] and older != j["files_older_version"]: s.diff("restore-older-count", f"{a} {older} {D(j)}")
        if j["files_restored"] + j["files_already_there"] != len(ks) - missn: s.diff("restore-count", f"{a} {D(j)} there {len(ks)-missn}")
        cn = sum(p["files"] for p in plan["drives"] if p["connected"])
        if cn != len(ks) - missn and not s.secret: s.diff("plan-vs-restore", f"{a} plan from connected {cn} {D(plan)}; restored {len(ks)-missn} {D(j)}")
        if kind == "two":     # the other drives come, and the same command carries on
            for d in list(s.dv.values()):
                if d.setup and not d.plugged: s.plug(d)
            rc2, j2, er2 = s.cli("restore", dest, *a, js=True); got = {r: fh_(p) for r, p in s.walk(dest).items()}
            for k in ks:
                c = {v["checksum"]: v for v in rows[k] if v["current"]}
                on = [v for v in rows[k] if v.get("copy") == "ok" and v["current"] and not s.dv[v["drive"]].lost]
                if on and got.get(pre(k)) not in c and not s.secret: s.diff("restore-second", f"{k} got {str(got.get(pre(k)))[:8]} first rc {rc} second rc {rc2} {D(j2)}")
        if rc and s.r.random() < 1:      # a damaged copy the restore met is known now
            pass
        for k in list(s.secret): s.secret[k] = "maybe"
        shutil.rmtree(dest); return (kind, a, rc)
