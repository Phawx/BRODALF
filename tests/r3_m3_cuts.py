#!/usr/bin/env python3
"""The power goes at any point of a long story of scans, backups in many
groups, checks and changes, and of what was written to the database and not
flushed any block may be lost (r3_m3_cut.c). After each cut the database
opens, is sound, and every copy it counts is on the drive, whole; and the
story goes on. r3_m3_cuts.py <cli-cut> <libcut.so> <work> [rounds] [seed]"""
import json, os, random, re, shutil, subprocess, sys

cli, shim, work = (os.path.abspath(a) for a in sys.argv[1:4])
rounds = int(sys.argv[4]) if len(sys.argv) > 4 else 60
seed = int(sys.argv[5]) if len(sys.argv) > 5 else 1
R = random.Random(seed)
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work)
BROKEN = re.compile(r'is damaged|not whole|bug report|new issue')
failed = cuts = lost = 0
base = {**os.environ, 'BRODALF_PASSPHRASE': 'one two three', 'BRODALF_NEW_PASSPHRASE': 'one two three', 'BRODALF_CUT_GROUP': '40'}


def run(*a, **env):
    p = subprocess.run([cli, *a], env={**base, **env}, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    return p.returncode, p.stdout + p.stderr


def say(what, out=''):
    global failed
    failed += 1
    print('FAILED (seed %d): %s\n%s' % (seed, what, out[-1500:]))


for enc in (0, 1):
    w = '%s/%d' % (work, enc)
    db, src, drives = w + '/a.brodalf', w + '/src', [w + '/Ann', w + '/Ben']
    base['BRODALF_LOG'] = w + '/log'
    for d in [src, *drives]:
        os.makedirs(d)

    def mutate(n):
        for _ in range(n):
            i = R.randrange(900)
            p = '%s/%d/f%d.txt' % (src, i % 20, i)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            if os.path.exists(p) and R.random() < .2:
                (os.remove if R.random() < .5 else lambda q: os.rename(q, q + '.moved%d' % R.randrange(9)))(p)
            else:
                open(p, 'w').write('%d %f\n' % (i, R.random()) * R.randrange(1, 40))
    mutate(500)
    for a in [('new', db, src), ('drive', db, drives[0], 'Ann'), ('drive', db, drives[1], 'Ben')] + (
            [('passphrase', db), ('encrypt-database', db, 'on')] if enc else []):
        rc, o = run(*a)
        if rc:
            say('%s: %d' % (a[0], rc), o)
    for r in range(rounds):
        mutate(R.choice([3, 60, 300]))
        cmd = R.choice([['scan', db], ['backup', db, drives[0], '--scan', '--accept-changes'],
                        ['backup', db, *drives, '--scan', '--accept-changes'], ['backup', db, '--plugged', '--scan', '--parallel', '--accept-changes'],
                        ['check', db, drives[0]], ['target', db, str(R.randrange(1, 4))],
                        ['star', db, 'src/%d/f%d.txt' % (3, 3)], ['backup', db, drives[1], '--accept-changes']] +
                       ([['encrypt-database', db, R.choice(['on', 'off'])]] if enc else []))
        at, loss = R.choice([R.randrange(1, 12), R.randrange(1, 60), R.randrange(1, 250)]), R.choice([0, 10, 30, 30, 60, 100])
        told = w + '/told'
        rc, o = run(*cmd, LD_PRELOAD=shim, CUT_DB=db, CUT_AT=str(at), CUT_LOSS=str(loss), CUT_SEED=str(R.randrange(9999)), CUT_SAY=told)
        t = open(told).read() if os.path.exists(told) else ''
        cut = rc < 0 and t.startswith('cut')
        cuts += cut
        lost += int(re.search(r'(\d+) of', t).group(1)) if cut else 0
        if os.path.exists(db + '-wal.kept'):
            os.remove(db + '-wal.kept')
        what = 'encrypted %d, round %d, %s, %s, loss %d' % (enc, r, ' '.join(cmd[:1] + cmd[2:]), t.strip(), loss)
        if not cut and rc not in (0, 1, 2):
            say(what + ': exit %d' % rc, o)
        if BROKEN.search(o):
            say(what + ': damaged', o)
        rc, o = run('status', db)
        if rc not in (0, 2) or BROKEN.search(o):
            say(what + ': status %d' % rc, o)
            break
        if cut and r % 3 == 0:
            for d in drives:
                rc, o = run('check', db, d)
                if rc not in (0, 2) or re.search(r'[1-9]\d* (missing|damaged)', o):
                    say(what + ': check %d' % rc, o)
    rc, o = run('backup', db, *drives, '--scan', '--accept-changes')
    if rc not in (0, 2):
        say('the last backup: %d' % rc, o)
    os.makedirs(w + '/out')
    rc, o = run('restore', db, w + '/out')
    got = sorted(open(os.path.join(d, f), 'rb').read() for d, _, fs in os.walk(w + '/out') for f in fs)
    want = sorted(open(os.path.join(d, f), 'rb').read() for d, _, fs in os.walk(src) for f in fs)
    if rc or got != want:
        say('the last restore: %d, %d files, not %d' % (rc, len(got), len(want)), o)
print('%d rounds, %d cuts, %d blocks lost, %d failed' % (2 * rounds, cuts, lost, failed))
sys.exit(failed != 0 or cuts < rounds // 2)
