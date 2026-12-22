#!/usr/bin/env python3
"""How long every command of brodalf-cli takes on a database of many small
files. Not a test: it passes and fails nothing, it prints a table.

  bench_cmds.py <brodalf-cli> <work folder> [--files 20000] [--files 200000]
                [--json out.json] [--drive FOLDER --drive FOLDER --drive FOLDER]
                [--repeat 3] [--quick 8] [--limit 900] [--only WORD]...
                [--label TEXT] [--compare before.json]

For each count of files it makes a folder of that many files of about 45
bytes (100 to a folder), a database and two drives with backups, changes 1%
of the files, deletes 0.5%, moves 0.5% and adds 0.1%, and times each command
as a program of its own, from start to exit. A command that takes under
--quick seconds and can be run again runs --repeat times and the shortest
counts; a command that takes longer than --limit seconds is stopped and
reads ">900". --only times just the commands whose name holds WORD (the
steps the others need still run). --compare adds a column with an earlier
result and how many times faster it is now.

The work folder is a new folder; it is emptied at the start and left at the
end. --drive says which folders to use as the drives (three: Red, Blue, and
Green for "a new drive"); without them they are folders in the work folder.
Given brodalf-cli-hw (tests/hw_hook.c), each is a disk of its own, so its
copies count as on real drives. Runs on Linux, macOS and Windows.
"""
import argparse
import json
import os
import platform
import shutil
import subprocess
import sys
import time

ap = argparse.ArgumentParser(description="time every command of brodalf-cli", epilog=__doc__,
                             formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("cli")
ap.add_argument("work")
ap.add_argument("--files", type=int, action="append")
ap.add_argument("--json")
ap.add_argument("--drive", action="append", default=[])
ap.add_argument("--repeat", type=int, default=3)
ap.add_argument("--quick", type=float, default=8.0)
ap.add_argument("--limit", type=float, default=900.0)
ap.add_argument("--only", action="append", default=[])
ap.add_argument("--label", default="")
ap.add_argument("--compare")
A = ap.parse_args()
CLI = os.path.abspath(A.cli)
WORK = os.path.abspath(A.work)
MARK = os.path.join(WORK, "bench_cmds.txt")
if A.drive and len(A.drive) != 3:
    sys.exit("give --drive three times, or not at all")


def load():
    try:
        return round(os.getloadavg()[0], 1)
    except (AttributeError, OSError):
        return None


def write(path, text):
    with open(path, "w", newline="") as f:
        f.write(text)


def path_of(i):
    return "d%03d/s%02d/file%06d.txt" % (i // 10000, (i // 100) % 100, i)


def empty(folder):
    """An empty folder, made or cleared: only one this script made."""
    if os.path.isdir(folder) and os.listdir(folder):
        if not os.path.exists(os.path.join(folder, "bench_cmds.txt")):
            sys.exit("%s is not empty and not a work folder of this script" % folder)
        shutil.rmtree(folder)
    os.makedirs(folder, exist_ok=True)
    write(os.path.join(folder, "bench_cmds.txt"), "made by tests/bench_cmds.py\n")


class Bench:
    def __init__(self, n, result):
        self.n, self.rows, self.notes, self.result = n, {}, [], result
        result["files"][str(n)] = {"commands": self.rows, "notes": self.notes}
        base = os.path.join(WORK, str(n))
        os.makedirs(base)
        self.base, self.root, self.db = base, os.path.join(base, "Files"), os.path.join(base, "b.brodalf")
        os.makedirs(self.root)
        self.drives = []
        for i, name in enumerate(("Red", "Blue", "Green")):
            d = os.path.join(A.drive[i], "bench%d" % n) if A.drive else os.path.join(base, name)
            os.makedirs(d, exist_ok=True)
            self.drives.append(d)
        state = os.path.join(base, "state")
        os.makedirs(state)
        self.env = dict(os.environ)
        for k in [k for k in self.env if k.startswith("BRODALF_")]:
            del self.env[k]
        self.env.update(BRODALF_LOG=os.path.join(state, "brodalf.log"), BRODALF_STATE=state, XDG_STATE_HOME=state)
        disks = [(self.root, "files")] + [(d, "drive%d" % i) for i, d in enumerate(self.drives)]
        self.env["BRODALF_TEST_HW"] = ";".join("%s=Disk %s|S-%s|2000000000000|V-%s|%s" % (p, t, t, t, t) for p, t in disks)

    def keep(self):
        """The results so far, so a run that is cut short leaves them."""
        self.result["files"][str(self.n)]["load_at_end"] = load()
        if A.json:
            with open(A.json, "w") as f:
                json.dump(self.result, f, indent=1)
                f.write("\n")

    def run(self, *args, env=None, limit=None):
        """(seconds, exit code, output); seconds None when it was stopped."""
        e = dict(self.env, **(env or {}))
        t = time.perf_counter()
        try:
            p = subprocess.run([CLI] + [str(a) for a in args], env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, timeout=limit)
        except subprocess.TimeoutExpired:
            return None, None, ""
        return time.perf_counter() - t, p.returncode, p.stdout.decode("utf-8", "replace")

    def time(self, name, *args, ok=(0,), once=False, env=None, need=False):
        """One row. args: a list, or a function of the round (0, 1, ...) for
        a command that has to change to have something to do. need: other
        steps need what it does, so it runs also when --only leaves it out."""
        wanted = not A.only or any(w in name for w in A.only)
        if not wanted and not need:
            return ""
        best, out, runs, lo = None, "", 0, load()
        for i in range(1 if once or not wanted else A.repeat):
            a = args[0](i) if callable(args[0]) else args
            s, rc, out = self.run(*a, env=env, limit=A.limit)
            runs += 1
            if s is None:
                break
            if rc not in ok:
                self.notes.append("%s: exit %s: %s" % (name, rc, out.strip()[-300:]))
                print("  !! %s: exit %s: %s" % (name, rc, out.strip()[-300:]), flush=True)
            best = s if best is None else min(best, s)
            if s > A.quick:
                break
        if wanted:
            self.rows[name] = {"seconds": None if best is None else round(best, 4), "runs": runs, "load": lo,
                               "output_bytes": len(out), "command": " ".join([str(x) for x in a if x != self.db][:6])}
            print("  %-34s %9s" % (name, ">%d" % A.limit if best is None else "%.3f" % best), flush=True)
            self.keep()
        return out

    def all(self):
        n, db, root, t = self.n, self.db, self.root, self.time
        red, blue, green = self.drives
        print("%d files, load %s" % (n, load()), flush=True)
        for i in range(n):
            p = os.path.join(root, path_of(i))
            if i % 100 == 0:
                os.makedirs(os.path.dirname(p), exist_ok=True)
            write(p, ("content %d\n" % i) * 3)
        small, big = os.path.join(self.base, "Small"), os.path.join(self.base, "Out")
        os.makedirs(small)
        write(os.path.join(small, "one.txt"), "one")

        # Jobs, in the order a person meets them.
        t("new", "new", db, root, once=True, need=True)
        self.run("option", db, "low_priority", "0")
        self.run("option", db, "reserve_mb", "16")
        t("scan: first", "scan", db, once=True, need=True)
        t("scan: nothing changed, no drive", "scan", db)
        t("drive: set up", "drive", db, red, "Red", once=True, need=True)
        self.run("drive", db, blue, "Blue")
        t("preview: new drive", "preview", db, "Red")
        t("backup: new drive", "backup", db, "Red", once=True, need=True)
        t("backup: second new drive", "backup", db, "Blue", once=True, need=True)
        t("backup: nothing to do", "backup", db, "Red")
        t("scan: nothing changed", "scan", db)
        self.change()
        t("scan: 1% changed", "scan", db, once=True, need=True)
        t("preview: 1% changed", "preview", db, "Red")
        t("backup: 1% changed", "backup", db, "Red", once=True, need=True)
        # From here on Blue lacks the changes, so the lists have rows.

        one, gone, big_dir = path_of(n // 100), path_of(5), "d000/s01"
        self.run("star", db, "Files", big_dir)
        lists = [
            ("roots", "roots", db), ("drives", "drives", db), ("status", "status", db), ("status Red", "status", db, "Red"),
            ("sets", "sets", db), ("need", "need", db), ("at-risk", "at-risk", db), ("at-risk --all", "at-risk", db, "--all"),
            ("pending", "pending", db), ("pending Blue --all", "pending", db, "Blue", "--all"),
            ("preview: nothing to do", "preview", db, "Red"), ("changed", "changed", db), ("changed Blue", "changed", db, "Blue"),
            ("deleted", "deleted", db), ("largest", "largest", db), ("old-versions", "old-versions", db),
            ("search: one name", "search", db, "file%06d" % (n // 2)), ("search: every file", "search", db, "file"),
            ("versions", "versions", db, "Files", one), ("tree", "tree", db), ("tree --json", "tree", db, "--json"),
            ("restore-plan", "restore-plan", db), ("restore-plan --path", "restore-plan", db, "--path", "Files/" + big_dir),
            ("restore-plan --deleted", "restore-plan", db, "--deleted"),
            ("restore-plan --before", "restore-plan", db, "--before", "2100-01-01"),
            ("skip", "skip", db), ("stars", "stars", db), ("places", "places", db),
            ("encrypted-folders", "encrypted-folders", db), ("target", "target", db), ("option", "option", db),
            ("leftovers", "leftovers", db, "Red")]
        for name, *cmd in lists:
            t(name, *cmd, ok=(0, 1, 2))
        t("export", "export", db, os.path.join(self.base, "list.csv"), "--replace", "--yes")
        t("sheet", lambda i: ("sheet", db, os.path.join(self.base, "sheet%d.html" % i)))

        # Small commands that save the database.
        t("save: drive-rename", lambda i: ("drive-rename", db, *(("Red", "Red2") if i % 2 == 0 else ("Red2", "Red"))))
        self.run("drive-rename", db, "Red2", "Red")
        t("save: drive-location", lambda i: ("drive-location", db, "Red", "shelf %d" % i))
        t("save: star", lambda i: ("star", db, "Files", path_of(200 + i)))
        t("save: unstar", lambda i: ("unstar", db, "Files", path_of(200 + i)))
        t("save: target", lambda i: ("target", db, 3 if i % 2 == 0 else 2))
        self.run("target", db, 2)
        t("save: option", lambda i: ("option", db, "check_days", 100 + i))
        t("save: skip --add", lambda i: ("skip", db, "--add", "*.none%d" % i))
        t("save: wait", lambda i: ("wait", db, "Files", "on" if i % 2 == 0 else "off"))
        self.run("wait", db, "Files", "off")
        t("save: encrypt-folder", lambda i: ("encrypt-folder", db, "Files", "d000/s%02d" % (10 + i)), ok=(0, 1, 2, 5))
        t("save: deleted-ack", "deleted-ack", db, "Files", gone, once=True)
        t("save: deleted-ack --all", "deleted-ack", db, "--all", once=True)
        t("save: add", "add", db, small, once=True)
        t("save: root-stop", "root-stop", db, "Small", once=True)
        t("save: root-resume", "root-resume", db, "Small", once=True)
        t("save: drive-lost", "drive-lost", db, "Blue", "lost", "--yes", once=True)
        t("save: drive-found", "drive-found", db, "Blue", once=True)

        # Long jobs that read and write the files again.
        t("check", "check", db, "Red", once=True)
        t("verify: nothing due", "verify", db, "Red")
        t("restore", "restore", db, big, once=True)
        t("restore: nothing to do", "restore", db, big, ok=(0, 1, 2))
        t("restore-version", lambda i: ("restore-version", db, "Files", one, "1", os.path.join(self.base, "One%d" % i)))
        t("recover", lambda i: ("recover", red, os.path.join(self.base, "recovered%d.brodalf" % i)))
        t("scan --bitrot", "scan", db, "--bitrot", once=True)
        t("save: deleted-forget --all", "deleted-forget", db, "--all", "--yes", once=True)
        moved = os.path.join(self.base, "Files2")
        os.rename(root, moved)
        self.env["BRODALF_TEST_HW"] += ";%s=Disk files|S-files|2000000000000|V-files|files" % moved
        t("root-move", "root-move", db, "Files", moved, once=True)
        t("scan: after root-move", "scan", db, once=True)
        t("passphrase", "passphrase", db, once=True, need=True, env={"BRODALF_NEW_PASSPHRASE": "bench words only"})
        pw = {"BRODALF_PASSPHRASE": "bench words only"}
        t("encrypt-database on", "encrypt-database", db, "on", once=True, env=pw)
        t("status: encrypted database", "status", db, env=pw)
        t("save: encrypted database", lambda i: ("drive-location", db, "Red", "box %d" % i), env=pw)
        t("drive --encrypt: set up", "drive", db, green, "Green", "--encrypt", once=True, need=True, env=pw)
        t("backup: new encrypted drive", "backup", db, "Green", once=True, env=pw)
        size = os.path.getsize(db)
        self.notes.insert(0, "database file at the end: %d bytes" % size)

    def change(self):
        """1% changed, 0.5% deleted, 0.5% moved, 0.1% new; the clock moves
        on first, so a change shows in the times too."""
        time.sleep(1.1)
        n, root = self.n, self.root
        os.makedirs(os.path.join(root, "moved"))
        for i in range(0, n, 100):
            write(os.path.join(root, path_of(i)), "changed %d\n" % i)
        for i in range(5, n, 200):
            os.remove(os.path.join(root, path_of(i)))
        for i in range(7, n, 200):
            os.rename(os.path.join(root, path_of(i)), os.path.join(root, "moved", "file%06d.txt" % i))
        for i in range(0, n, 1000):
            write(os.path.join(root, os.path.dirname(path_of(i)), "new%06d.txt" % i), "new %d\n" % i)


def main():
    counts = A.files or [20000]
    empty(WORK)
    version = subprocess.run([CLI, "--version"], stdout=subprocess.PIPE).stdout.decode().strip()
    result = {"program": version, "label": A.label, "system": platform.platform(), "processors": os.cpu_count(),
              "when": time.strftime("%Y-%m-%d %H:%M"), "load_at_start": load(),
              "seconds": "wall clock, the shortest of the runs", "files": {}}
    for n in counts:
        b = Bench(n, result)
        b.all()
        b.keep()
    before = {}
    if A.compare:
        with open(A.compare) as f:
            before = json.load(f)["files"]
    names = []
    for n in counts:
        names += [c for c in result["files"][str(n)]["commands"] if c not in names]
    print("\n%s on %s\n" % (version, platform.platform()))
    head = "%-34s" % "seconds"
    for n in counts:
        head += " %12s" % ("%d files" % n) + (" %9s %7s" % ("before", "faster") if A.compare else "")
    print(head)
    for c in names:
        line = "%-34s" % c
        for n in counts:
            r = result["files"][str(n)]["commands"].get(c)
            s = r["seconds"] if r else None
            line += " %12s" % ("" if not r else ">%d" % A.limit if s is None else "%.3f" % s)
            if A.compare:
                o = before.get(str(n), {}).get("commands", {}).get(c, {}).get("seconds")
                line += " %9s %7s" % ("%.3f" % o if o else "", "%.1fx" % (o / s) if o and s else "")
        print(line)
    print("\nload now %s; files under %s" % (load(), WORK))


main()
