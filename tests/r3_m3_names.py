#!/usr/bin/env python3
"""A database given another's place, and what recovery says of a drive that
lost its ID file. r3_m3_names.py <cli> <libcut.so> <work>"""
import os, re, shutil, subprocess, sys

cli, shim, work = (os.path.abspath(a) for a in sys.argv[1:4])
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work + '/src')
os.makedirs(work + '/Blue')
os.makedirs(work + '/Red')
env = {**os.environ, 'BRODALF_LOG': work + '/log', 'BRODALF_PASSPHRASE': 'one two three', 'BRODALF_NEW_PASSPHRASE': 'one two three'}
failed = 0


def run(*a, **more):
    p = subprocess.run([cli, *a], env={**env, **more}, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout + p.stderr


def check(ok, what, out=''):
    global failed
    if not ok:
        failed += 1
        print('FAILED: %s\n%s' % (what, out[-2000:]))


def ok(*a):
    rc, o = run(*a)
    check(rc == 0, '%s: exit %d' % (a[0], rc), o)
    return o


for i in range(300):
    open('%s/src/f%d.txt' % (work, i), 'w').write('%d\n' % i * 50)
for enc in (0, 1):
    db, new = '%s/a%d.brodalf' % (work, enc), '%s/new%d.brodalf' % (work, enc)
    blue, red = '%s/Blue/%d' % (work, enc), '%s/Red/%d' % (work, enc)
    os.makedirs(blue)
    os.makedirs(red)
    ok('new', db, work + '/src')
    ok('drive', db, blue, 'Blue')
    ok('drive', db, red, 'Red')
    if enc:
        ok('passphrase', db)
        ok('encrypt-database', db, 'on')
    ok('backup', db, blue, '--scan')
    old = open(db, 'rb').read()
    # Cut short: its log stays beside it.
    for i in range(300):
        open('%s/src/f%d.txt' % (work, i), 'w').write('%d %d\n' % (enc, i) * 60)
    rc, o = run('scan', db, LD_PRELOAD=shim, CUT_DB=db, CUT_AT='9', CUT_LOSS='0')
    check(rc < 0 and os.path.exists(db + '-wal'), 'no log was left', o)
    log = open(db + '-wal', 'rb').read()
    # The recovered one takes the old one's name.
    ok('recover', blue, new)
    os.remove(db)
    os.rename(new, db)
    rc, o = run('status', db)  # only looks: moves nothing
    check(rc == 0 and open(db + '-wal', 'rb').read() == log, 'looking at a recovered database under the old name: %d' % rc, o)
    rc, o = run('scan', db)
    check(rc == 0 and a_side in o if (a_side := os.path.basename(db) + '-wal-unused-1') else 0, 'a recovered database under the old name: %d' % rc, o)
    check(os.path.exists(db + '-wal-unused-1') and open(db + '-wal-unused-1', 'rb').read() == log, 'the log was not kept')
    check('300' in o, 'the scan found something else', o)
    rc, o = run('scan', db)
    check(rc == 0 and 'unused' not in o, 'told twice', o)
    ok('backup', db, blue, red, '--accept-changes')
    # An older state of the same database beside a newer one's log: the two do
    # not belong together, and the way on does not lead round in a circle.
    for i in range(300):
        open('%s/src/f%d.txt' % (work, i), 'w').write('again %d %d\n' % (enc, i) * 60)
    older = open(db, 'rb').read()
    ok('scan', db)
    ok('backup', db, blue, '--accept-changes')
    for i in range(300):
        open('%s/src/f%d.txt' % (work, i), 'w').write('and again %d %d\n' % (enc, i) * 60)
    rc, o = run('scan', db, LD_PRELOAD=shim, CUT_DB=db, CUT_AT='9', CUT_LOSS='0')
    log = open(db + '-wal', 'rb').read() if os.path.exists(db + '-wal') else None
    check(rc < 0 and log, 'no log was left the second time', o)
    open(db, 'wb').write(older)
    rc, o = run('scan', db)
    check(rc == 1 and 'move the file ending in -wal to another folder' in o and 'recover' not in o and 'new issue' not in o,
          'an older one put in its place: %d' % rc, o)
    check(open(db + '-wal', 'rb').read() == log and open(db, 'rb').read() == older, 'something was changed')
    os.rename(db + '-wal', work + '/moved')
    os.remove(work + '/moved')
    ok('scan', db)
    ok('backup', db, blue, '--accept-changes')
    # Recovered from a drive whose ID file is gone: it was looked at.
    for d, _, files in os.walk(blue):
        for f in files:
            if f == 'BRODALF.media':
                os.remove(os.path.join(d, f))
    o = ok('recover', blue, new)
    check(not re.search(r'Not looked at[^.]*"Blue"', o), 'the drive recovered from was "not looked at"', o)
    check('has lost its drive ID file' in o and '--same "Blue"' in o, 'nothing said of the ID file', o)
    os.remove(new)
print('%d failed' % failed)
sys.exit(failed != 0)
