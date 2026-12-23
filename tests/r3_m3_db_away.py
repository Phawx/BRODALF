#!/usr/bin/env python3
"""The disk with the database goes away in the middle of any job and comes
back (tests/r3_m3_away.c): the command says so and blames nothing else, goes
on by itself, and what it did is right. r3_m3_db_away.py <cli> <libaway.so> <work>"""
import json, os, random, re, shutil, subprocess, sys

cli, away, work = (os.path.abspath(a) for a in sys.argv[1:4])
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work)
failed = 0


def check(ok, what, out=''):
    global failed
    if not ok:
        failed += 1
        print('FAILED:', what, '\n' + out[-3000:])


ENV = {**os.environ, 'BRODALF_LOG': work + '/log', 'BRODALF_PASSPHRASE': 'one two three', 'BRODALF_NEW_PASSPHRASE': 'one two three'}
for k in ('AWAY_DIR', 'AWAY_AT', 'AWAY_MS'):
    ENV.pop(k, None)


def run(*a, at=None, ms=700, reads=False, wait=None, **more):
    e = {**ENV, **more}
    say = work + '/went'
    if os.path.exists(say):
        os.remove(say)
    if at:
        e.update(LD_PRELOAD=away, AWAY_DIR=work + '/disk', AWAY_AT=at, AWAY_MS=str(ms), AWAY_SAY=say)
        if reads:
            e['AWAY_READS'] = '1'
    if wait:
        e['BRODALF_TEST_DB_AWAY_MS'] = str(wait)
    p = subprocess.run([cli, *a], env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    went = len(open(say).readlines()) if os.path.exists(say) else 0
    return p.returncode, p.stdout + p.stderr, went


def tree(top):
    r = {}
    for d, _, files in os.walk(top):
        for f in files:
            with open(os.path.join(d, f), 'rb') as h:
                r[os.path.relpath(os.path.join(d, f), top)] = h.read()
    return r


R = random.Random(7)
# What must never be said of a database that only was away.
WRONG = re.compile(r'"" |"\?"|post it as a new issue|error report|is damaged|recover it|stopped answering|went away; |could not record')

for enc in (0, 1):
    w = '%s/%d' % (work, enc)
    disk = work + '/disk'
    shutil.rmtree(disk, ignore_errors=True)
    os.makedirs(w + '/src')
    os.makedirs(disk)
    for i in range(1500):
        p = '%s/src/%d' % (w, i % 30)
        os.makedirs(p, exist_ok=True)
        open('%s/f%d.txt' % (p, i), 'w').write('%d %d\n' % (i, enc) * R.randrange(1, 60))
    db, drives = disk + '/a.brodalf', []
    check(run('new', db, w + '/src')[0] == 0, 'new')
    if enc:
        for a in (('passphrase', db), ('encrypt-database', db, 'on')):
            rc, o, _ = run(*a)
            check(rc == 0, a[0], o)
    for n in ('Ann', 'Ben'):
        os.makedirs(w + '/' + n)
        rc, o, _ = run('drive', db, w + '/' + n, n)
        check(rc == 0, 'drive', o)
        drives.append(w + '/' + n)
    steps = 0

    def job(what, *a, ok=(0,), reads=False, tries=(3, 20, 45)):
        """Run with its database going at one place after another."""
        global steps
        for at in tries:
            rc, o, went = run(*a, at=str(at), reads=reads)
            if not went:
                break
            steps += went
            name = '%s, away at %d, encrypted %d' % (what, at, enc)
            check(not WRONG.search(o), name + ': blames something else', o)
            if rc == 4 and 'cannot open database' in o:
                continue # it went as the database was being opened: nothing was begun
            check(rc in ok, '%s: exit %d' % (name, rc), o)
            check('was cut short, by' not in o, name + ': the job that went on is told as cut short by a power cut', o)
            check('goes on' in o and 'went away' in o or 'is not there' in o, name + ': not said', o)
    steps = 0
    job('scan', 'scan', db, tries=(2, 5))
    job('backup', 'backup', db, drives[0])
    for i in range(400):
        open('%s/src/%d/n%d.txt' % (w, i % 30, i), 'w').write('new %d %d' % (i, enc))
    job('backup --scan', 'backup', db, drives[0], drives[1], '--scan', tries=(5, 30))
    for i in range(400):
        open('%s/src/%d/m%d.txt' % (w, i % 30, i), 'w').write('newer %d %d' % (i, enc))
    job('two at once', 'backup', db, drives[0], drives[1], '--scan', '--parallel', tries=(4, 18))
    job('check', 'check', db, drives[0], tries=(3, 4, 5))
    job('read-back', 'verify', db, drives[1], '--days', '0', tries=(3, 4, 5))
    job('restore', 'restore', db, w + '/back', tries=(3, 4, 5))
    check(steps >= 12, 'it went only %d times' % steps)
    # Twice in one command, and the answer for programs.
    for i in range(300):
        open('%s/src/%d/o%d.txt' % (w, i % 30, i), 'w').write('last %d %d' % (i, enc))
    rc, o, went = run('backup', db, '--plugged', '--scan', '--json', at='6,9')
    check(rc == 0 and went == 2, 'twice, --json: exit %d, went %d' % (rc, went), o)
    try:
        json.loads(o[o.index('{'):] if not o.startswith('{') else o.split('\nwaiting')[0].split('\nbrodalf')[0])
    except ValueError:
        j = re.search(r'^\{.*?^\}', o, re.S | re.M)
        try:
            json.loads(j.group(0) if j else '')
        except ValueError:
            check(False, '--json is no JSON', o)
    # It does not come back: said with what to do, exit 4, nothing lost.
    open(w + '/src/0/late.txt', 'w').write('late')
    rc, o, went = run('backup', db, drives[0], '--scan', at='4', ms=-1, wait=1500)
    check(rc == 4 and went, 'never back: exit %d' % rc, o)
    check(not WRONG.search(o) and 'once the disk is plugged in' in o, 'never back: words', o)
    rc, o, _ = run('backup', db, *drives, '--scan')
    check(rc == 0, 'after it', o)
    # A command that only looks: never a short list with exit 0.
    for at in (1, 2, 4, 8, 12, 20, 40):
        for c in ('drives', 'roots', 'status', 'need', 'search'):
            rc, o, went = run(c, db, *(['f1'] if c == 'search' else []), at=str(at), reads=True)
            check(not went or rc == 4 or o == run(c, db, *(['f1'] if c == 'search' else []))[1],
                  '%s, away at reading %d: exit %d' % (c, at, rc), o)
            check(not went or not WRONG.search(o), c + ': blames something else', o)
    # All is there, and right.
    for n, d in enumerate(drives):
        rc, o, _ = run('check', db, d)
        check(rc == 0, 'the last check', o)
        shutil.rmtree(w + '/again', ignore_errors=True)
        os.makedirs(w + '/again')
        rc, o, _ = run('restore', db, w + '/again', '--drive', d)
        check(rc == 0, 'the last restore', o)
        got = tree(w + '/again')
        want = tree(w + '/src')
        check(sorted(got.values()) == sorted(want.values()), 'restored: %d files, not %d' % (len(got), len(want)))
print('%d failed' % failed)
sys.exit(failed != 0)
