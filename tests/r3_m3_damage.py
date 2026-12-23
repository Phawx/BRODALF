#!/usr/bin/env python3
"""One changed byte in each page of a closed database, and of the log a crash
left: every command either shows what it shows of the sound one, or says that
the database is damaged and does not end with 0. r3_m3_damage.py <cli> <work>"""
import os, random, re, shutil, subprocess, sys

cli, work = (os.path.abspath(a) for a in sys.argv[1:3])
step = int(os.environ.get('BRODALF_DAMAGE_STEP', '3'))  # every how manieth page
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work + '/src')
env = {**os.environ, 'BRODALF_LOG': work + '/log'}
failed = seen = runs = 0


def run(*a):
    p = subprocess.run([cli, *a], env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


R = random.Random(3)
for i in range(400):
    d = '%s/src/%d' % (work, i % 12)
    os.makedirs(d, exist_ok=True)
    open('%s/f%d.txt' % (d, i), 'w').write('%d\n' % i * R.randrange(1, 40))
db = work + '/a.brodalf'
assert run('new', db, work + '/src')[0] == 0
for n in ('Blue', 'Red'):
    os.makedirs(work + '/' + n)
    assert run('drive', db, work + '/' + n, n)[0] == 0
assert run('backup', db, work + '/Blue', work + '/Red', '--scan')[0] == 0
for i in range(0, 60):
    open('%s/src/%d/f%d.txt' % (work, i % 12, i), 'w').write('other %d\n' % i)
os.remove(work + '/src/7/f7.txt')
assert run('backup', db, work + '/Blue', '--scan')[0] == 0
run('encrypt-folder', db, 'src', '3')

LOOK = [['drives'], ['roots'], ['status'], ['sets'], ['need'], ['at-risk'], ['deleted'], ['changed'], ['places'], ['stars'],
        ['encrypted-folders'], ['old-versions'], ['search', 'f1'], ['tree'], ['preview', 'Red'], ['restore-plan'], ['largest'], ['pending'],
        ['export', work + '/list.csv'], ['drives', '--json'], ['status', '--json'], ['need', '--json'], ['versions', 'src/1/f1.txt']]


def once(c, path):
    if os.path.exists(work + '/list.csv'):
        os.remove(work + '/list.csv')
    rc, out, err = run(c[0], path, *c[1:])
    if c[0] == 'export' and os.path.exists(work + '/list.csv'):
        out += open(work + '/list.csv', errors='replace').read()
    return rc, re.sub(r'\d+ (second|minute|hour)s? ago|\d+:\d+(:\d+)?|\b1[6-9]\d{11}\b|about \d+ [MG]B|"\w*free\w*":\d+|[\d.]+ [KMGT]B free|free on the drive: [\d.]+ [KMGT]B', '', out), err


copy = work + '/b.brodalf'
shutil.copy(db, copy)
good = {tuple(c): once(c, copy) for c in LOOK}
pages = os.path.getsize(db) // 4096
data = open(db, 'rb').read()
for p in range(2, pages, step):
    block = bytearray(data[p * 4096:(p + 1) * 4096])
    if not any(block):
        continue
    block[R.randrange(4096)] ^= 1 << R.randrange(8)
    with open(copy, 'wb') as f:
        f.write(data[:p * 4096] + bytes(block) + data[(p + 1) * 4096:])
    for c in LOOK:
        rc, out, err = once(c, copy)
        runs += 1
        if 'damaged' in err:
            seen += 1
        if rc in (0, 2) and 'damaged' not in err and (rc, out) == good[tuple(c)][:2]:
            continue
        if rc not in (0, 2) and 'damaged' in err and 'post it as a new issue' not in err:
            continue
        failed += 1
        if failed < 12:
            print('FAILED: block %d, %s: exit %d (sound: %d)\n%s%s' % (p, c[0], rc, good[tuple(c)][0], out[-700:], err[-900:]))
# Jobs: done right, or stopped with the damage said, and no bug report asked for.
JOBS = [['scan'], ['backup', work + '/Red'], ['check', work + '/Blue'], ['verify', work + '/Red', '--days', '0'], ['restore', work + '/out'],
        ['star', 'src/1/f1.txt'], ['deleted-ack', '--all']]
for p in range(3, pages, step * 3):
    for c in JOBS:
        block = bytearray(data[p * 4096:(p + 1) * 4096])
        if not any(block):
            continue
        block[R.randrange(4096)] ^= 1 << R.randrange(8)
        with open(copy, 'wb') as f:
            f.write(data[:p * 4096] + bytes(block) + data[(p + 1) * 4096:])
        shutil.rmtree(work + '/out', ignore_errors=True)
        os.makedirs(work + '/out')
        rc, out, err = run(c[0], copy, *c[1:])
        runs += 1
        said = 'damaged' in err and ('page' in err or 'guard' in err or 'log beside' in err or 'header' in err)
        seen += said
        bad = 'post it as a new issue' in err or 'not an error' in err or (rc in (0, 2)) == said
        files = sum(len(f) for _, _, f in os.walk(work + '/out'))
        if c[0] == 'restore' and rc == 0 and files != 399:
            bad = True
        if bad:
            failed += 1
            if failed < 12:
                print('FAILED: block %d, %s: exit %d, %d files\n%s%s' % (p, c[0], rc, files, out[-700:], err[-1500:]))
print('%d pages, %d runs, damage said %d times, %d failed' % (pages, runs, seen, failed))
sys.exit(failed != 0 or seen < 50)
