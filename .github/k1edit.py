import sys
root=sys.argv[1]
p=root+'/src/catalog.c'; s=open(p).read()
a='"  UNIQUE(node_id, hash), UNIQUE(node_id, version_no));"'
assert s.count(a)==1
s=s.replace(a,'''/* A file has one row for each content it had. Whoever adds one looks for
     * it first, among the file's few, by version_no's index: an index with
     * the hashes in it was a fifth of the database, and a scan after an edit
     * wrote a page of it for nearly every file. */
    "  UNIQUE(node_id, version_no));"''')
a='"  UNIQUE(version_id, media_id), UNIQUE(media_id, path_on_media));"'
assert s.count(a)==1
s=s.replace(a,'"  UNIQUE(media_id, path_on_media));"')
for x in ('"CREATE INDEX copies_version ON copies(version_id);"','"CREATE INDEX IF NOT EXISTS copies_version ON copies(version_id);"'):
    if x in s: s=s.replace(x,x.replace('CREATE INDEX','CREATE UNIQUE INDEX').replace('(version_id)','(version_id, media_id)')); break
else: assert 0
open(p,'w').write(s)
p=root+'/src/scan.c'; s=open(p).read()
if 'put_in' not in s:
    def sub(a,b):
        global s
        assert s.count(a)==1,a; s=s.replace(a,b)
    sub('*touch_node, *update_file;','*touch_node, *put_in, *update_file;')
    sub('''        {&c.touch_node, "UPDATE nodes SET parent_id=?1, last_seen_ms=?2,''','''        /* Apart from touch_node: naming parent_id there, changed or not,
         * makes SQLite write the row's entry in every index of nodes again
         * (parent_id refers to nodes itself). */
        {&c.put_in, "UPDATE nodes SET parent_id=?1 WHERE id=?2 AND parent_id IS NOT ?1"},
        {&c.touch_node, "UPDATE nodes SET last_seen_ms=?2,''')
    sub('''        sqlite3_reset(c->touch_node);
        bind_parent(c->touch_node, 1, parent);
''','''        sqlite3_reset(c->put_in);
        bind_parent(c->put_in, 1, parent);
        sqlite3_bind_int64(c->put_in, 2, node_id);
        if (sqlite3_step(c->put_in) != SQLITE_DONE) { free(key); c->db_error = 1; return 1; }
        sqlite3_reset(c->touch_node);
''')
    open(p,'w').write(s)
