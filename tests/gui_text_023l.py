#!/usr/bin/env python3
"""Family L of the 0.23.0 full pass (round 2): the window app's counts and
wording, checked in the source.

The window app is checked by hand under Wine as well; these checks keep the
wording from sliding back. Usage: gui_text_023l.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def has(text, what, where, name):
    if what not in text:
        bad("%s: %s does not have %r" % (name, where, what))


def lacks(text, what, where, name):
    if what in text:
        bad("%s: %s still has %r" % (name, where, what))


def body(name):
    """The text of one C function in gui/main.c."""
    m = re.search(r"\n(?:static )?[\w \*]+\b%s\([^;{]*\)\s*\{" % re.escape(name), main)
    if not m:
        bad("no function %s" % name)
        return ""
    depth, i = 0, m.end() - 1
    while i < len(main):
        if main[i] == "{":
            depth += 1
        elif main[i] == "}":
            depth -= 1
            if depth == 0:
                return main[m.start():i + 1]
        i += 1
    return ""


# U25: files the scan could not read are counted in the backup's summary and
# log, and no drive or verdict calls everything up to date while there are some.
has(main, "f->not_read = f->us.files_unreadable + f->us.files_not_yet + f->us.files_cloud;", "read_figures", "U25")
has(body("say_not_read"), "could not be read by the scan", "say_not_read", "U25")
has(main, '"not backed up: the scan could not read %p"', "core lines", "U25")
if body("run_backup_many").count("say_not_read(") != 1:
    bad("U25: a backup to several drives does not say what the scan could not read")
if body("worker").count("say_not_read(j, bs.files_unread + bs.folders_unread)") != 1:
    bad("U25: a backup to one drive does not say what the scan could not read")
has(main, "bs.newest_list_failed + bs.files_unread;", "the backup's problems", "U25")
has(body("card_state"), "g_figs->not_read > 0", "card_state", "U25")
# Since 0.26.1 such files are short of the goal in the database too, so the
# verdict asks whether they are all that is (critique 0.26.0, 1).
has(main, "int only_unread = f && f->has_risk && f->risk.files_at_risk <= f->risk.files_unread + f->risk.files_cloud + f->risk.files_behind;", "the verdict", "U25")
has(main, "} else if (only_unread && f->us.files_unreadable > 0) {", "the verdict", "U25")

# U65: a limit below what the extra place already holds is said, when it is
# set and when the place is added.
has(body("warn_limit_below_used"), "ps.used_bytes <= ps.limit_bytes", "warn_limit_below_used", "U65")
has(body("cmd_place_limit"), "warn_limit_below_used(id, g_place_label);", "cmd_place_limit", "U65")
has(body("cmd_add_place"), "warn_limit_below_used(id, g_place_label);", "cmd_add_place", "U65")

# U83: the header's button is gone while a job stops, and does nothing then
# (the bar's total is the engine's: test_flow_drives test_percent_counts_what_fits).
has(body("next_btn_live"), "g_busy && (g_stopping ||", "next_btn_live", "U83")
if main.count("ShowWindow(g_next_btn, next_btn_live() ? SW_SHOWNA : SW_HIDE);") != 2:
    bad("U83: the header's button is not shown by next_btn_live in set_busy and the header")
has(body("header_next"), "if (!next_btn_live()) return;", "header_next", "U83")

# U84: a restored file the disk did not confirm is back, not "could not be written".
has(main, '"%p is back, but the disk did not confirm that it lasts: a power cut soon could undo it; restore again to make sure"',
    "core lines", "U84")
lacks(main, '"the disk did not confirm that %p was written; restore again to check it"', "core lines", "U84")
has(main, "rs.files_not_confirmed += one.files_not_confirmed;", "the restore's summary", "U84")

# U74: Recover says the copy's version, its file's time as the file's date,
# and once open, the time the copy itself says it was saved.
has(body("ask_recover_found"), "The copy there with the highest version is version %lld; its file is dated ",
    "ask_recover_found", "U74")
has(body("ask_recover_found"), "The newest copy there is version %lld, saved %ls (%ls).", "ask_recover_found", "U74")
lacks(main, "The newest copy there was saved %ls (%ls).", "gui/main.c", "U74")
has(main, "int64_t used_saved = bd_catalog_saved_ms(nc) > 0 ? bd_catalog_saved_ms(nc) : used->file_ms;", "recover_copy", "U74")


# U81: no "0 starred files (0 bytes)", and over the goal not "4 of 2".
has(body("of_goal"), 'L"%d copies, goal %d"', "of_goal", "U81")
for fn in ("risk_file_cb", "table_largest_cb", "next_row_cb"):
    lacks(body(fn), 'T(L"%d of %d")', fn, "U81")
    has(body(fn), "of_goal(copies,", fn, "U81")
has(main, "no file is starred yet%ls", "the extra places label", "U81")
has(main, 'wcscpy(there, T(L"No starred files"));', "the extra places list", "U81")
has(main, 'if (ps.starred_files > 0) /* none: said below (U81) */', "the Next backup tab", "U81")
has(main, 'if (pst.starred_files == 0) kv_row(lv, KV_FACT, T(L"Starred files")', "the place details", "U81")

# U88: a restore that leaves files alone logs its count once, in the job's
# own summary, not the engine's line too.
has(body("job_log"), 'alone_tail[] = " left alone because something else was already there";', "job_log", "U88")
has(body("job_log"), "!strcmp(message + ml - al, alone_tail)) return;", "job_log", "U88")
has(main, 'L" %lld files left alone because another file was already there: nothing was overwritten."', "the restore's summary", "U88")

# U98: a moved-aside ID file's path with backslashes; the Local backups
# tab's main button follows the drive; Mark lost's counts with separators;
# Found it said; same-disk pairs under "Copies on"; a root's disk marked in
# Set up a drive (U190, kept).
has(main, "for (wchar_t *c = a; c && *c; c++) /* as Explorer writes it (U98) */", "the moved-aside ID file's log line", "U98")
has(body("local_btn_role"), "g_local_main == LOCAL_MAIN_CHECK ? ID_LOCAL_CHECK", "local_btn_role", "U98")
has(body("local_view_fill"), "v->main_btn = LOCAL_MAIN_SETUP;", "local_view_fill", "U98")
has(body("local_view_fill"), "v->main_btn = LOCAL_MAIN_CHECK;", "local_view_fill", "U98")
has(body("page_command"), "id = local_btn_role(id);", "page_command", "U98")
has(main, 'set_text_if(ID_LOCAL_CHECK, g_local_main == LOCAL_MAIN_CHECK ? T(L"Back up to it") : T(L"Check every copy"), &changed);',
    "the Local backups buttons", "U98")
has(main, 'T(L"A full copy goes from %ls of %ls files to %ls of %ls.\\n"), count_str(fa, c1)', "mark_lost_ui", "U98")
lacks(main, "A full copy goes from %lld of %lld files", "mark_lost_ui", "U98")
has(body("lost_impact_text"), "count_str(li.old_versions, c1)", "lost_impact_text", "U98")
has(body("mark_found_ui"), "if (d->secondary || !d->connected) MessageBoxW(g_main, line, APP_NAME, MB_ICONINFORMATION);", "mark_found_ui", "U98")
has(body("same_disk_pairs"), "o->id != d->same_disk_id", "same_disk_pairs", "U98")
has(body("show_detail"), "same_disk_pairs(r->copies_on, &dl);", "show_detail", "U98")
has(body("add_disk"), 'T(L"  -  holds your files")', "add_disk", "U98")

# U45: READ ME.txt and the recovery sheet in the window's language. Every
# piece the engine asks for (W(), bd_words, and the lists it passes to W)
# is in gui/main.c's g_drive_words, word for word, and no other.

def w45_tokens(text):
    """(kind, value, pos): kind 's' a string literal (raw body), 'p' punctuation/ident char."""
    i, n = 0, len(text)
    out = []
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            i = text.index('\n', i)
        elif text.startswith('/*', i):
            i = text.index('*/', i) + 2
        elif c == '"':
            j = i + 1
            while text[j] != '"':
                j += 2 if text[j] == '\\' else 1
            out.append(('s', text[i + 1:j], i))
            i = j + 1
        elif c == "'":
            j = i + 1
            while text[j] != "'":
                j += 2 if text[j] == '\\' else 1
            i = j + 1
        elif c.isspace():
            i += 1
        elif c.isalnum() or c == '_':
            j = i
            while j < n and (text[j].isalnum() or text[j] == '_'):
                j += 1
            out.append(('i', text[i:j], i))
            i = j
        elif c == '#':
            j = text.index('\n', i)
            out.append(('#', text[i:j].strip(), i))
            i = j
        else:
            out.append(('p', c, i))
            i += 1
    return out

def w45_unescape_b(body):
    b = bytearray()
    i = 0
    while i < len(body):
        c = body[i]
        if c != '\\':
            b += c.encode('utf-8'); i += 1; continue
        d = body[i + 1]
        simple = {'n': 10, 't': 9, 'r': 13, '\\': 92, '"': 34, "'": 39}
        if d in simple:
            b.append(simple[d]); i += 2
        elif d == 'x':
            m = re.match(r'[0-9a-fA-F]+', body[i + 2:])
            b.append(int(m.group(0), 16)); i += 2 + len(m.group(0))
        else:
            raise ValueError(body)
    return bytes(b)

def w45_groups(toks):
    """Adjacent string literals joined, in order."""
    out, cur = [], None
    for k, v, _ in toks:
        if k == 's':
            cur = (cur or b'') + w45_unescape_b(v)
        else:
            if cur is not None:
                out.append(cur.decode('utf-8')); cur = None
    if cur is not None:
        out.append(cur.decode('utf-8'))
    return out

def w45_balanced(toks, i):
    """toks[i] is '(' : the tokens up to its ')'."""
    depth = 0
    for j in range(i, len(toks)):
        if toks[j][0] == 'p' and toks[j][1] == '(':
            depth += 1
        elif toks[j][0] == 'p' and toks[j][1] == ')':
            depth -= 1
            if depth == 0:
                return toks[i + 1:j]
    raise ValueError

def w45_init_of(toks, name):
    """The tokens of the initializer of a variable name, to its ';'."""
    for i, t in enumerate(toks):
        if t[0] == 'i' and t[1] == name and i + 1 < len(toks) and toks[i + 1][1] in ('=', '['):
            j = i
            while toks[j][1] != '=':
                j += 1
            k = j
            while toks[k][1] != ';':
                k += 1
            return toks[j + 1:k]
    return []

def w45_pieces(src_dir):
    import os
    sheet = open(os.path.join(src_dir, 'src', 'sheet.c'), encoding='utf-8').read()
    newest = open(os.path.join(src_dir, 'src', 'newest.c'), encoding='utf-8').read()
    out = []
    t = w45_tokens(sheet)
    for i, tk in enumerate(t):
        if tk[0] == 'i' and tk[1] in ('W', 'bd_words') and i + 1 < len(t) and t[i + 1][1] == '(':
            if t[i - 1][1] == 'define' or (t[i - 1][0] == 'i' and t[i - 1][1] in ('char',)):
                continue
            out += w45_groups(w45_balanced(t, i + 1))
    for name in ('key_note', 'drive_cols', 'root_cols'):
        out += w45_groups(w45_init_of(t, name))
    out += w45_groups(w45_init_of(w45_tokens(newest), 'READ_ME'))
    seen, res = set(), []
    for p in out:
        if p not in seen:
            seen.add(p); res.append(p)
    return res

def w45_c_wide(s):
    o = []
    for ch in s:
        if ch == '\\': o.append('\\\\')
        elif ch == '"': o.append('\\"')
        elif ch == '\n': o.append('\\n')
        elif ord(ch) > 126: o.append('\\u%04x' % ord(ch))
        else: o.append(ch)
    return 'L"' + ''.join(o) + '"'



def w45_table():
    m = re.search(r"g_drive_words\[\] = \{(.*?)\n\};", main, re.S)
    if not m:
        return None
    t = w45_tokens(m.group(1).replace('L"', '"'))
    out, cur = [], None
    for k, v, _ in t:
        if k == 's':
            cur = (cur or '') + v
        elif cur is not None:
            out.append(cur)
            cur = None
    def wide(body):
        return re.sub(r'\\u([0-9a-fA-F]{4})', lambda x: chr(int(x.group(1), 16)), body)
    res = []
    for body in out:
        b = wide(body).replace('\\\\', '\x00').replace('\\n', '\n').replace('\\"', '"').replace('\x00', '\\')
        res.append(b)
    return res


engine_pieces = [p for p in w45_pieces(SRC) if p not in ("file", "files")]
gui_pieces = w45_table()
if gui_pieces is None:
    bad("U45: gui/main.c has no g_drive_words")
else:
    for p in engine_pieces:
        if p not in gui_pieces:
            bad("U45: g_drive_words lacks the engine's %r" % p[:70])
    for p in gui_pieces:
        if p not in engine_pieces:
            bad("U45: g_drive_words has %r, which the engine no longer asks for" % p[:70])
if len(engine_pieces) < 50:
    bad("U45: only %d pieces of READ ME.txt and the sheet go through bd_words" % len(engine_pieces))
has(main, "bd_set_words(drive_words, code);", "WinMain", "U45")
has(body("drive_words"), 'TN(n, L"file", L"files")', "drive_words", "U45")
has(read("src", "sheet.c"), "fputs(bd_words_lang(), f);", "src/sheet.c", "U45")
readme = read("README.md")
has(readme, "the list of every file (CSV), whose column names\nand words scripts read", "README.md", "U45")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
