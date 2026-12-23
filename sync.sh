cd /home/claude/b/p2-lab; B=/home/claude/wt/p2
cp $B/src/{walk,hashfast,hashjoin}.[ch] src/; cp $B/tests/{test_walk,test_hashfast,bench_hashwalk}.c tests/; cp $B/third_party/blake3/*.{c,h,asm} b3/; cp $B/include/brodalf.h src/ 
git -C $B show wip-e1:src/platform_win32.c > src/platform_win32.c; git -C $B show wip-e1:src/platform.h > src/platform.h
python3 - <<'P'
p='src/platform_win32.c'; s=open(p).read()
a='/* A network path as 0.9.0 gave it'; assert s.count(a)==1
s=s.replace(a,'wchar_t *bd_wide_path(const char *path)\n{\n    return to_wide(path);\n}\n\n'+a); open(p,'w').write(s)
p='src/platform.h'; s=open(p).read(); a='int bd_random_bytes(void *buf, size_t n);\n'; assert a in s
s=s.replace(a,'#ifdef _WIN32\nwchar_t *bd_wide_path(const char *path);\n#endif\n'+a); open(p,'w').write(s)
# variants for measuring
s=open('src/walk.c').read()
s=s.replace('enum { DIR_BATCH = 64 * 1024 };','static int lab_batch, lab_noask, lab_full;\n#define DIR_BATCH ((size_t)lab_batch)')
s=s.replace('        if (first && d->fresh) d->listing = listing_of(d->dir, &d->volume);','        if (first && d->fresh) d->listing = lab_noask ? LISTING_TRUE : listing_of(d->dir, &d->volume);')
s=s.replace('    size_t asks = 0;\n    DWORD werr = 0;','    size_t asks = 0;\n    DWORD werr = 0;\n    if (lab_full) d->how = HOW_FULL;')
s=s.replace('    nt_look();\n','    nt_look();\n    lab_batch = (getenv("LAB_BATCH") ? atoi(getenv("LAB_BATCH")) : 64) * 1024;\n    lab_noask = getenv("LAB_NOASK") != NULL;\n    lab_full = getenv("LAB_FULL") != NULL;\n')
open('src/walk_lab.c','w').write(s)
P
