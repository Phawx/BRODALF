#!/usr/bin/env python3
"""A command that only looks finds bad copies on a drive, and the database it
would keep that in has a damaged page: once damage is met nothing is written
into it, and the command does not end as if all were well.
r3_i_kept_damaged.py <cli> <work>"""
import os, random, shutil, subprocess, sys

cli, work = (os.path.abspath(a) for a in sys.argv[1:3])
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work + '/src')
os.makedirs(work + '/Blue')
env = {**os.environ, 'BRODALF_LOG': work + '/log'}


def run(*a):
    p = subprocess.run([cli, *a], env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout + p.stderr


R = random.Random(8)
for i in range(60):
    open('%s/src/f%d.txt' % (work, i), 'w').write('file %d\n' % i * R.randrange(200, 400))
db, copy = work + '/a.brodalf', work + '/b.brodalf'
assert run('new', db, work + '/src')[0] == 0
assert run('drive', db, work + '/Blue', 'Blue')[0] == 0
assert run('backup', db, 'Blue', '--scan')[0] == 0
# Two copies written over: few enough that the drive is not taken for hit.
n = 0
for d, _, files in os.walk(work + '/Blue'):
    for f in sorted(files):
        if f in ('f3.txt', 'f4.txt'):
            p, t = os.path.join(d, f), os.stat(os.path.join(d, f))
            data = bytearray(open(p, 'rb').read())
            data[9] ^= 1
            open(p, 'r+b').write(data)
            os.utime(p, ns=(t.st_atime_ns, t.st_mtime_ns))
            n += 1
assert n == 2, n
data = open(db, 'rb').read()
failed = met = kept = 0
for page in range(2, len(data) // 4096):
    block = bytearray(data[page * 4096:(page + 1) * 4096])
    if not any(block):
        continue
    block[R.randrange(4096)] ^= 1 << R.randrange(8)
    before = data[:page * 4096] + bytes(block) + data[(page + 1) * 4096:]
    open(copy, 'wb').write(before)
    rc, out = run('need', copy)
    after = open(copy, 'rb').read()
    kept += after != before
    if copy + ' is damaged' in out:
        met += 1
        # Met only as what was found was put into it: that says so.
        if rc in (0, 2) or (after != before and 'could not be kept' not in out):
            failed += 1
            print('FAILED: page %d: exit %d, %s\n%s' % (page, rc, 'changed' if after != before else 'as it was', out[-900:]))
print('damage met %d times, something kept %d times, %d failed' % (met, kept, failed))
sys.exit(failed != 0 or not met or not kept)
