#!/usr/bin/env python3
"""Translations of the BRODALF window app.

The window app is written in English. Every piece of text the person reads
is marked in gui/main.c with T(L"..."), TN(n, L"one", L"many") for a
sentence with a count, or N_(L"...") in a table; the dialogs' text is in
gui/brodalf.rc. Translations are ordinary gettext files, gui/lang/<code>.po,
which any .po editor (Poedit, for one) opens.

    python3 tools/lang.py pot           writes gui/lang/brodalf.pot from the source
    python3 tools/lang.py update        adds the new English to every .po, marks gone English obsolete
    python3 tools/lang.py check         checks every .po and the format calls in gui/main.c,
                                        that every message the engine (src/*.c) writes has a
                                        pattern in core_line()'s lists in gui/main.c, and that
                                        no two items of a menu or dialog share an & letter, in
                                        any language, that one thing has one name
                                        (ONE_WORD) and that Spanish quotes the names of
                                        buttons and tabs as German does
    python3 tools/lang.py check --strict    also fails when a .po lacks a translation
    python3 tools/lang.py engine        lists the engine's messages with no pattern

A translation must keep the %-codes of the English exactly (the same ones,
in the same order), and the spaces and line breaks at its start and end.
The app never shows a translation that does not: it shows the English.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAIN = os.path.join(ROOT, 'gui', 'main.c')
RC = os.path.join(ROOT, 'gui', 'brodalf.rc')
LANG = os.path.join(ROOT, 'gui', 'lang')

CODE = re.compile(r'%(?:%|[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*)?)?(?:hh|h|ll|l|L|I64|I32|I|z|j|t|w)?[a-zA-Z])')


def codes(s):
    return CODE.findall(s)


# ---- reading C ------------------------------------------------------------

def c_unescape(body):
    out, i = [], 0
    while i < len(body):
        c = body[i]
        if c != '\\':
            out.append(c)
            i += 1
            continue
        n = body[i + 1]
        simple = {'n': '\n', 't': '\t', 'r': '\r', '\\': '\\', '"': '"', "'": "'", 'a': '\a', 'b': '\b', 'f': '\f', 'v': '\v', '?': '?'}
        if n in simple:
            out.append(simple[n])
            i += 2
        elif n == 'x':
            m = re.match(r'[0-9a-fA-F]+', body[i + 2:])
            out.append(chr(int(m.group(0), 16)))
            i += 2 + len(m.group(0))
        elif n == 'u':
            out.append(chr(int(body[i + 2:i + 6], 16)))
            i += 6
        elif n in '01234567':
            m = re.match(r'[0-7]{1,3}', body[i + 1:])
            out.append(chr(int(m.group(0), 8)))
            i += 1 + len(m.group(0))
        else:
            out.append(n)
            i += 2
    return ''.join(out)


class Source:
    """gui/main.c with its comments, character constants and strings known,
    so calls can be split into their arguments."""

    def __init__(self, path):
        self.path = path
        self.text = open(path, encoding='utf-8').read()
        self.lines = [0]
        for m in re.finditer('\n', self.text):
            self.lines.append(m.end())

    def line(self, pos):
        lo, hi = 0, len(self.lines)
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if self.lines[mid] <= pos:
                lo = mid
            else:
                hi = mid
        return lo + 1

    def skip(self, i):
        """Past spaces and comments."""
        t = self.text
        while i < len(t):
            if t[i] in ' \t\r\n':
                i += 1
            elif t.startswith('/*', i):
                i = t.index('*/', i) + 2
            elif t.startswith('//', i):
                i = t.index('\n', i)
            else:
                break
        return i

    def literal_end(self, i):
        """i at the opening quote; the position after the closing one."""
        t = self.text
        i += 1
        while t[i] != '"':
            i += 2 if t[i] == '\\' else 1
        return i + 1

    def args(self, open_paren):
        """The arguments of the call whose ( is at open_paren, as (start, end) pairs."""
        t = self.text
        depth, i, start, out = 0, open_paren + 1, open_paren + 1, []
        while i < len(t):
            c = t[i]
            if t.startswith('/*', i):
                i = t.index('*/', i) + 2
                continue
            if t.startswith('//', i):
                i = t.index('\n', i)
                continue
            if c == '"':
                i = self.literal_end(i)
                continue
            if c == "'":
                i += 1
                while t[i] != "'":
                    i += 2 if t[i] == '\\' else 1
                i += 1
                continue
            if c in '([{':
                depth += 1
            elif c in ')]}':
                if depth == 0:
                    out.append((start, i))
                    return out, i
                depth -= 1
            elif c == ',' and depth == 0:
                out.append((start, i))
                start = i + 1
            i += 1
        raise ValueError('unclosed call at line %d' % self.line(open_paren))

    def literal_group(self, start, end):
        """The text of an argument that is only wide literals one after another, else None."""
        t = self.text
        i, parts = self.skip(start), []
        while i < end:
            if not t.startswith('L"', i):
                return None
            j = self.literal_end(i + 1)
            parts.append(c_unescape(t[i + 2:j - 1]))
            i = self.skip(j)
        return ''.join(parts) if parts else None

    def calls(self, names):
        """(name, position of the name, position of its open paren) for every call to one of names."""
        pat = re.compile(r'\b(' + '|'.join(map(re.escape, names)) + r')\s*\(')
        t = self.text
        i = 0
        while True:
            m = pat.search(t, i)
            if not m:
                return
            # Skip what is inside comments and strings.
            prefix = t[self.lines[self.line(m.start()) - 1]:m.start()]
            if '//' in prefix or prefix.count('"') % 2 or self.in_block_comment(m.start()):
                i = m.end()
                continue
            yield m.group(1), m.start(), m.end() - 1
            i = m.end()

    def in_block_comment(self, pos):
        a = self.text.rfind('/*', 0, pos)
        return a >= 0 and self.text.rfind('*/', 0, pos) < a


# ---- what is to be translated ---------------------------------------------

class Entry:
    def __init__(self, msgid, plural=None):
        self.msgid, self.plural, self.refs = msgid, plural, []


def collect():
    entries, order = {}, []

    def add(msgid, plural, ref):
        if not msgid:
            return
        e = entries.get(msgid)
        if e is None:
            e = entries[msgid] = Entry(msgid, plural)
            order.append(e)
        elif plural and not e.plural:
            e.plural = plural
        e.refs.append(ref)

    src = Source(MAIN)
    problems = []
    for name, at, paren in src.calls(['T', 'TN', 'N_']):
        before = src.text[max(0, at - 40):at].rstrip()
        if before.endswith('*') or before.endswith('define'):
            continue  # its definition, not a use
        args, _ = src.args(paren)
        ref = 'gui/main.c:%d' % src.line(at)
        if name == 'TN':
            if len(args) != 3:
                continue
            one, many = src.literal_group(*args[1]), src.literal_group(*args[2])
            if one is None or many is None:
                problems.append('%s: TN needs two pieces of text written out' % ref)
                continue
            if codes(one) != codes(many):
                problems.append('%s: the two forms have different %%-codes: %r and %r' % (ref, one, many))
            add(one, many, ref)
        else:
            if len(args) != 1:
                continue
            text = src.literal_group(*args[0])
            if text is not None:
                add(text, None, ref)

    rc = open(RC, encoding='utf-8').read().split('\n')
    for n, line in enumerate(rc, 1):
        m = re.match(r'\s*(CAPTION|LTEXT|RTEXT|CTEXT|PUSHBUTTON|DEFPUSHBUTTON|AUTOCHECKBOX|CHECKBOX|GROUPBOX|AUTORADIOBUTTON|RADIOBUTTON|CONTROL)\s+"((?:[^"]|"")*)"', line)
        if m:
            add(m.group(2).replace('""', '"'), None, 'gui/brodalf.rc:%d' % n)
    return order, problems, src


# ---- .po files ----------------------------------------------------------------

def po_quote(s):
    s = s.replace('\\', '\\\\').replace('"', '\\"').replace('\t', '\\t').replace('\r', '\\r')
    pieces = s.split('\n')
    lines = [p + '\\n' for p in pieces[:-1]] + ([pieces[-1]] if pieces[-1] else [])
    if len(lines) <= 1 and len(s) < 70:
        return '"%s"' % (lines[0] if lines else '')
    return '""\n' + '\n'.join('"%s"' % l for l in lines)


def po_unquote(parts):
    s = ''.join(parts)
    out, i = [], 0
    while i < len(s):
        if s[i] == '\\' and i + 1 < len(s):
            out.append({'n': '\n', 't': '\t', 'r': '\r'}.get(s[i + 1], s[i + 1]))
            i += 2
        else:
            out.append(s[i])
            i += 1
    return ''.join(out)


class PoEntry:
    def __init__(self):
        self.comments, self.msgid, self.plural, self.msgstr = [], None, None, {}
        self.fuzzy = self.obsolete = False


def read_po(path):
    entries, cur, field = [], PoEntry(), None
    raw = {}

    def finish():
        nonlocal cur, raw
        if cur.msgid is not None:
            cur.msgid = po_unquote(raw.get('msgid', []))
            cur.plural = po_unquote(raw['msgid_plural']) if 'msgid_plural' in raw else None
            for k, v in raw.items():
                if k.startswith('msgstr'):
                    idx = int(k[7:-1]) if '[' in k else 0
                    cur.msgstr[idx] = po_unquote(v)
            entries.append(cur)
        cur, raw = PoEntry(), {}

    for line in open(path, encoding='utf-8').read().split('\n'):
        s = line.strip()
        obsolete = s.startswith('#~')
        if obsolete:
            s = s[2:].strip()
        if not s:
            continue
        if s.startswith('#') and not obsolete:
            if cur.msgid is not None and any(k.startswith('msgstr') for k in raw):
                finish()
            cur.comments.append(line)
            if s.startswith('#,') and 'fuzzy' in s:
                cur.fuzzy = True
            continue
        m = re.match(r'(msgctxt|msgid_plural|msgid|msgstr(?:\[\d+\])?)\s+(".*")$', s)
        if m:
            if m.group(1) in ('msgid', 'msgctxt') and any(k.startswith('msgstr') for k in raw):
                finish()
            field = m.group(1)
            if field == 'msgid' and cur.msgid is None:
                cur.msgid = ''
            cur.obsolete = obsolete
            raw.setdefault(field, []).append(m.group(2)[1:-1])
        elif s.startswith('"') and field:
            raw[field].append(s[1:-1])
    finish()
    return entries


def write_po(path, header, entries, obsolete=()):
    out = [header.rstrip('\n'), '']
    for e in entries:
        out.extend(e.comments)
        if e.fuzzy and not any('fuzzy' in c for c in e.comments):
            out.append('#, fuzzy')
        if '%' in e.msgid and not any('c-format' in c for c in e.comments):
            out.append('#, c-format')
        out.append('msgid ' + po_quote(e.msgid))
        if e.plural is not None:
            out.append('msgid_plural ' + po_quote(e.plural))
            for k in sorted(e.msgstr) or [0, 1]:
                out.append('msgstr[%d] ' % k + po_quote(e.msgstr.get(k, '')))
        else:
            out.append('msgstr ' + po_quote(e.msgstr.get(0, '')))
        out.append('')
    for e in obsolete:
        out.append('#~ msgid ' + po_quote(e.msgid).replace('\n', '\n#~ '))
        if e.plural is not None:
            out.append('#~ msgid_plural ' + po_quote(e.plural).replace('\n', '\n#~ '))
            for k in sorted(e.msgstr):
                out.append(('#~ msgstr[%d] ' % k) + po_quote(e.msgstr[k]).replace('\n', '\n#~ '))
        else:
            out.append('#~ msgstr ' + po_quote(e.msgstr.get(0, '')).replace('\n', '\n#~ '))
        out.append('')
    open(path, 'w', encoding='utf-8', newline='\n').write('\n'.join(out))


POT_HEADER = r'''# The text of the BRODALF window app, to translate.
# Made by tools/lang.py from gui/main.c and gui/brodalf.rc; do not edit.
msgid ""
msgstr ""
"Project-Id-Version: BRODALF\n"
"MIME-Version: 1.0\n"
"Content-Type: text/plain; charset=UTF-8\n"
"Content-Transfer-Encoding: 8bit\n"
"Plural-Forms: nplurals=2; plural=(n != 1);\n"
'''


def pot_entries(order):
    out = []
    for e in order:
        p = PoEntry()
        p.msgid, p.plural = e.msgid, e.plural
        p.comments = ['#: ' + ' '.join(e.refs[:4]) + (' ...' if len(e.refs) > 4 else '')]
        out.append(p)
    return out


def po_files():
    if not os.path.isdir(LANG):
        return []
    return sorted(os.path.join(LANG, f) for f in os.listdir(LANG) if f.endswith('.po'))


def po_header(path):
    text = open(path, encoding='utf-8').read()
    m = re.match(r'((?:#[^\n]*\n)*msgid ""\nmsgstr ""\n(?:"[^\n]*"\n)*)', text)
    return m.group(1) if m else POT_HEADER


# ---- checking the format calls ----------------------------------------------

FORMAT_CALLS = {'swprintf': 2, 'raw_swprintf': 2, 'wadd': 1, 'say': 1, 'vswprintf': None}


def check_calls(src):
    """Every swprintf, wadd and say whose format is written out (or is T or TN
    of text written out) is given as many values as its format has codes."""
    problems, checked = [], 0
    for name, at, paren in src.calls(['swprintf', 'raw_swprintf', 'wadd', 'say']):
        args, _ = src.args(paren)
        k = FORMAT_CALLS[name]
        if len(args) <= k:
            continue
        a, b = args[k]
        fmt_src = src.text[a:b].strip()
        forms = []
        text = src.literal_group(a, b)
        if text is not None:
            forms = [text]
        else:
            m = re.match(r'(T|TN)\s*\(', fmt_src)
            if m and src.text[a:b].rstrip().endswith(')'):
                inner, _ = src.args(src.text.index('(', a))
                if m.group(1) == 'T' and len(inner) == 1:
                    t = src.literal_group(*inner[0])
                    forms = [t] if t is not None else []
                elif m.group(1) == 'TN' and len(inner) == 3:
                    forms = [src.literal_group(*inner[1]), src.literal_group(*inner[2])]
                    forms = [f for f in forms if f is not None]
        if not forms:
            continue
        values = len(args) - k - 1
        for f in forms:
            want = sum(1 + c.count('*') for c in codes(f) if c != '%%')  # a * width or precision takes a value too
            if want != values:
                problems.append('gui/main.c:%d: %s has %d %%-code(s) but %d value(s): %r'
                                % (src.line(at), name, want, values, f[:60]))
        checked += 1
    return problems, checked


# ---- the engine's messages -------------------------------------------------
#
# The engine (src/*.c) words its messages in English. The window app shows
# them through core_line() in gui/main.c, which puts each in the language
# shown when it matches one of the patterns in g_core_lines (a whole line)
# or g_core_errs (what went wrong, the %e of a line). check finds every
# message format the engine has and fails when no pattern is that format:
# a new engine message needs its pattern (and its translations) too.

SRC = os.path.join(ROOT, 'src')
HEADERS = [os.path.join(ROOT, 'include', 'brodalf.h'), os.path.join(SRC, 'internal.h')]

# The calls that word a message, and which argument is the format.
ENGINE_CALLS = {'bd_fail': 2, 'bd_logf': 2, 'bd_fail_io': 3, 'bd_fail_drive_gone': 2}
# Callbacks handed what went wrong (bd_walk's err_cb: a folder that cannot be
# read), and the line their caller makes of it (scan.c, scan_error). These
# were missed, so "cannot open folder" stayed English (critique 0.26.0, 100).
ENGINE_ERR_CALLS = {'err_cb': (2, 'cannot read %s: ')}
# A value that is what went wrong, in an engine message's own words: the
# line's pattern takes it with a %e, so it is said in the language shown too.
# In a check such a value stands as words the window knows (ERR_WORDS).
ERR_VALUE = re.compile(r'^(?:bd_catalog_error\(.*\)|bd_io_words\(.*\)|(?:\w+(?:->|\.))?(?:err|error)|message)$', re.S)
ERR_WORDS = 'the disk is full'
# snprintf into these words a whole message: the database's open error and
# a drive's hardware note and health word (shown in Drive details).
ENGINE_LINE_BUFFERS = ('g_open_error', 'g_temp_note', 'hw->note', 'hw->health')
# snprintf into these words what went wrong, which another message takes
# as its %s (a pattern's %e).
ENGINE_PIECE_BUFFERS = ('s->err', 'it->err', 'err', 'msg', 'buf', 'why')
# Functions whose returned words are what went wrong.
ENGINE_PIECE_FUNCS = ('dest_error_text', 'bd_io_words')
# Functions whose returned words are a whole line the window shows (the
# reason a drive cannot be compressed, src/compress.c).
ENGINE_LINE_FUNCS = ('cannot_why',)
# Functions whose returned words a message takes in as part of itself.
ENGINE_WORD_FUNCS = ('bd_save_failed_words', 'bd_root_out_text')

# Files whose words the window app never shows: it runs only on Windows.
ENGINE_SKIP_FILES = ('platform_posix.c',)

# Formats with no pattern on purpose, each with why.
ENGINE_IGNORE = {
    # Words put together in two steps (a "1" or the drive's name in quotes
    # made beforehand): core_line's CL_LONG_PATHS and CL_LONG_PATHS_ON
    # patterns are the lines these make.
    '1 copy on %s has a full path there of more than 259 characters: File Explorer and some other programs may not open '
    'or copy it by hand, but BRODALF restores it as usual': 'made in two steps; CL_LONG_PATHS covers it',
    '%lld copies on %s have a full path there of more than 259 characters: File Explorer and some other programs may not '
    'open or copy them by hand, but BRODALF restores them as usual': 'made in two steps; CL_LONG_PATHS covers it',
    # The start of a list the engine goes on writing (platform_win32.c);
    # g_core_lines has the whole line.
    'these names in this folder are not valid Unicode, so they cannot be read:': 'the start of a longer line',
    # Only on Linux, where there is no window app.
    'SMART health is read on Windows': 'Linux only',
    'shadow copies are a Windows feature': 'Linux only',
    "Compressing a drive uses Windows' own file compression, so it works only on Windows.": 'Linux only',
    '%s is in use by another BRODALF command or window. Wait for it to finish, or stop it, and try again.': 'Linux only',
    '%s is in use by BRODALF on another computer. If BRODALF is not running there, delete %s and try again.': 'Linux only',
    # Calls the window app never makes: the command line's, or ones it
    # checks before it calls.
    'back up to 1 to %d drives at once': 'the window asks for no more drives than that',
    "give room for each drive's results": 'a caller that gives no room for the results',
    'the same drive is listed twice': 'the window lists each drive once',
    'there is no option called %s': 'the window sets only options there are',
    '%s must be between %d and %d': 'the window sets options within their bounds',
    'no link target given': 'the window always gives one',
    'no file given': 'the window always gives one',
    'cloud accounts are not supported in this version of BRODALF': 'the window offers nothing on a cloud account',
}

# What SQLite says when the database itself fails in ways a person can do
# something about (sqlite3_errmsg); others are BRODALF's bugs, said as they are.
SQLITE_WORDS = ('database or disk is full', 'disk I/O error', 'database is locked', 'database disk image is malformed',
                'file is not a database', 'unable to open database file', 'attempt to write a readonly database',
                'out of memory', 'no database')

PRINTF = re.compile(r'%(?:%|[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*)?)?(?:hh|h|ll|l|L|z|j|t|I64)?[diouxXcsfgeEp])')


def engine_macros():
    out = {'PRId64': 'lld', 'PRIu64': 'llu', 'PRIx64': 'llx', 'PRIi64': 'lli'}
    for h in HEADERS:
        t = open(h, encoding='utf-8').read()
        for m in re.finditer(r'#define\s+(BD_[A-Z0-9_]+)[ \t]*(?:\\\n\s*)?((?:"(?:[^"\\\n]|\\.)*"\s*(?:\\\n\s*)?)+)', t):
            out[m.group(1)] = ''.join(c_unescape(x) for x in re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2)))
    return out


class CSource(Source):
    """A C file of the engine: narrow strings, joined to macros that are strings."""

    def stmt_end(self, i):
        """The ; that ends the statement i is in."""
        return self.top(i, len(self.text), ';', True)[0]

    def __init__(self, path, macros):
        Source.__init__(self, path)
        self.macros = macros

    def narrow_group(self, start, end):
        t, i, parts = self.text, self.skip(start), []
        while i < end:
            if t.startswith('"', i):
                j = self.literal_end(i)
                parts.append(c_unescape(t[i + 1:j - 1]))
                i = self.skip(j)
                continue
            m = re.match(r'[A-Za-z_][A-Za-z0-9_]*', t[i:end])
            if m and m.group(0) in self.macros:
                parts.append(self.macros[m.group(0)])
                i = self.skip(i + m.end())
                continue
            return None
        return ''.join(parts) if parts else None

    def top(self, start, end, chars, first=False):
        """Where chars stand at the top level of start..end (not in brackets
        or strings); with first, only where the first does."""
        t, i, depth, out = self.text, start, 0, []
        while i < end:
            c = t[i]
            if t.startswith('/*', i):
                i = t.index('*/', i) + 2
                continue
            if t.startswith('//', i):
                i = t.index('\n', i)
                continue
            if c == '"':
                i = self.literal_end(i)
                continue
            if c == "'":
                i += 1
                while t[i] != "'":
                    i += 2 if t[i] == '\\' else 1
                i += 1
                continue
            if c in '([{':
                depth += 1
            elif c in ')]}':
                depth -= 1
            elif depth == 0 and c in chars:
                out.append(i)
                if first:
                    break
            i += 1
        return out

    def choices(self, start, end, sides=()):
        """The texts an argument can be, each with the sides of the ?: that
        give it: words written out, both sides of a ?:, and None for a side
        that is not written out."""
        t = self.text
        a, b = self.skip(start), end
        while b > a and t[b - 1] in ' \t\r\n':
            b -= 1
        q = self.top(a, b, '?')
        if q:
            depth, k = 0, None
            for i in self.top(q[0] + 1, b, '?:'):
                if t[i] == '?':
                    depth += 1
                elif depth:
                    depth -= 1
                else:
                    k = i
                    break
            if k is not None:
                cond = re.sub(r'\s+', ' ', t[a:q[0]].strip().strip('()'))
                return self.choices(q[0] + 1, k, sides + ((cond, 1),)) + self.choices(k + 1, b, sides + ((cond, 0),))
        if t[a] == '(' and self.args(a)[1] == b - 1:
            return self.choices(a + 1, b - 1, sides)
        return [(self.narrow_group(a, b), sides)]


def expand(fmt, values):
    """The formats a format and its values (as choices) make: a %s whose
    value is words written out takes those words in. Two ?: on the same
    condition take the same side."""
    out, parts, k = [('', {})], PRINTF.split(fmt), 0
    convs = PRINTF.findall(fmt)
    spans = [m.span() for m in PRINTF.finditer(fmt)]

    def fits(sides, more):
        return all(sides.get(c, b) == b for c, b in more)

    for i, piece in enumerate(parts):
        out = [(o + piece, s) for o, s in out]
        if i == len(convs):
            break
        c = convs[i]
        if c == '%%':
            out = [(o + '%%', s) for o, s in out]
            continue
        n = 1 + c.count('*')
        v = values[k + n - 1] if k + n - 1 < len(values) else [(None, ())]
        k += n
        if not (c.endswith('s') and '*' not in c):
            out = [(o + c, s) for o, s in out]
            continue
        # Nothing in place of a name in running text (" %s " or "\"%s\"")
        # is no name at all, not words left out.
        before = fmt[:spans[i][0]]
        after = fmt[spans[i][1]:spans[i][1] + 1]
        named = (before == '' or before[-1] == ' ' or re.search(r'(^|\s)"$', before) is not None) and \
            after in ('', ' ', '"', '.', ',', ';', ':')
        # A %s that only joins the next one on (": " or nothing, then what
        # went wrong) is nothing when the next one is, and the other way round.
        joins = i + 1 < len(convs) and spans[i + 1][0] == spans[i][1] and \
            any(x == '' for x, _ in v) and all(x is not None and len(x) <= 3 for x, _ in v)
        grown = []
        for o, s in out:
            joined = s.get(('join', i))
            choices = v if joined is None else [x for x in v if x[0] != ''] if joined else [('', ())]
            for text, more in choices:
                if fits(s, more):
                    words = c if text is None or (named and text == '' and joined is None) else text.replace('%', '%%')
                    side = dict(s, **dict(more))
                    if joins:
                        side[('join', i + 1)] = text != ''
                    grown.append((o + words, side))
        out = grown
    return [o for o, s in out]


def function_at(t, pos):
    """The name, parameters and body (start, end) of the C function around pos, or None."""
    best = None
    for m in re.finditer(r'\n(?:static\s+)?[A-Za-z_][\w \t\*]*?\b(\w+)\s*\(([^;{}]*)\)\s*\{', t[:pos]):
        best = m
    if not best:
        return None
    depth, i = 0, best.end() - 1
    while i < len(t):
        if t[i] == '{':
            depth += 1
        elif t[i] == '}':
            depth -= 1
            if not depth:
                break
        i += 1
    if i < pos:
        return None
    params = [re.findall(r'\w+', x)[-1] if re.findall(r'\w+', x) else '' for x in best.group(2).split(',')]
    return best.group(1), params, best.end(), i


def function_body(t, fn):
    m = re.search(r'\n[^\n;]*\b%s\s*\([^;{]*\)\s*\{' % re.escape(fn), t)
    if not m:
        return None
    f = function_at(t, m.end())
    return (f[2], f[3]) if f else None


def engine_formats():
    """{format: [where]} for every message format of the engine, for every
    piece (what went wrong), and for every failure of the database itself
    (bd_fail_db: what it was doing, and SQLite's words)."""
    macros = engine_macros()
    lines, pieces, db = {}, {}, {}
    files = {}
    for name in sorted(os.listdir(SRC)):
        if name.endswith('.c') and name not in ENGINE_SKIP_FILES:
            files[name] = CSource(os.path.join(SRC, name), macros)

    def add(d, fmt, ref):
        if fmt and re.search('[A-Za-z]', PRINTF.sub('', fmt)):
            d.setdefault(fmt, []).append(ref)

    def returns(src, start, end):
        """What return gives back in start..end, as choices."""
        out = []
        for r in re.finditer(r'\breturn\b', src.text[start:end]):
            a = start + r.end()
            out += src.choices(a, src.stmt_end(a))
        return out

    # The words that functions give back, which a message takes in as they are.
    words = {}
    for fn in ENGINE_WORD_FUNCS:
        for src in files.values():
            body = function_body(src.text, fn)
            if body:
                words[fn] = [c for c in returns(src, *body) if c[0]]

    def values(src, start, end, at, depth=0):
        """What an argument can be, as choices: words written out, words a
        function in ENGINE_WORD_FUNCS gives back, and for a name, what it is
        set to before in the function, or what the function's callers in the
        file give it."""
        t = src.text
        got = src.choices(start, end)
        if any(c[0] is not None for c in got) or depth > 1:
            return got
        e = t[src.skip(start):end].strip()
        m = re.match(r'(\w+)\s*\(', e)
        if m and m.group(1) in words:
            return words[m.group(1)]
        if ERR_VALUE.match(e):
            return [(ERR_WORDS, ())]
        if not re.fullmatch(r'[A-Za-z_]\w*', e):
            return got
        f = function_at(t, at)
        if not f:
            return got
        fname, params, body_start, _ = f
        sets = [m for m in re.finditer(r'\b%s\s*=(?!=)\s*' % re.escape(e), t[body_start:at])
                if not src.in_block_comment(body_start + m.start())
                and '//' not in t[t.rfind('\n', 0, body_start + m.start()):body_start + m.start()]
                and t[t.rfind('\n', 0, body_start + m.start()):body_start + m.start()].count('"') % 2 == 0]
        if sets:
            a = body_start + sets[-1].end()
            return values(src, a, src.stmt_end(a), a, depth + 1)
        if e in params:
            k = params.index(e)
            out = []
            for call, c_at, paren in src.calls([fname]):
                if c_at == body_start or function_at(t, c_at) is None:
                    continue
                cargs, _ = src.args(paren)
                if k < len(cargs):
                    out += values(src, cargs[k][0], cargs[k][1], c_at, depth + 1)
            return out or got
        return got

    for name, src in files.items():
        t = src.text
        for call, at, paren in src.calls(list(ENGINE_CALLS) + list(ENGINE_ERR_CALLS) + ['bd_fail_db', 'snprintf']):
            args, _ = src.args(paren)
            ref = 'src/%s:%d' % (name, src.line(at))
            if call == 'bd_fail_db':
                for what, _ in values(src, args[1][0], args[1][1], at):
                    add(db, (what.replace('%', '%%') if what is not None else '%s') + ': %s', ref)
                continue
            if call in ENGINE_ERR_CALLS:
                k, start = ENGINE_ERR_CALLS[call]
                for text, _ in values(src, args[k][0], args[k][1], at) if len(args) > k else []:
                    add(lines, start + text.replace('%', '%%') if text else None, ref)
                continue
            if call == 'snprintf':
                target = t[args[0][0]:args[0][1]].strip()
                if target in ENGINE_LINE_BUFFERS:
                    d = lines
                elif target in ENGINE_PIECE_BUFFERS:
                    d = pieces
                else:
                    continue
                k = 2
            else:
                d, k = lines, ENGINE_CALLS[call]
            if len(args) <= k:
                continue
            vals = [values(src, a, b, at) for a, b in args[k + 1:]]
            for fmt, sides in src.choices(*args[k]):
                if fmt is None:
                    continue
                if call == 'bd_fail_io':
                    fmt += ': ' + ERR_WORDS
                for f in expand(fmt, [[c for c in v if all(dict(sides).get(x, y) == y for x, y in c[1])] for v in vals]):
                    add(d, f, ref)
        # Words set as a note, and words a function gives back as what went wrong.
        for m in re.finditer(r'\bcat->open_note\s*=\s*', t):
            add(lines, src.narrow_group(m.end(), src.stmt_end(m.end())), 'src/%s:%d' % (name, src.line(m.start())))
        for fn in ENGINE_PIECE_FUNCS:
            body = function_body(t, fn)
            if body:
                for text, _ in returns(src, *body):
                    add(pieces, text, 'src/%s:%d' % (name, src.line(body[0])))
        for fn in ENGINE_LINE_FUNCS:
            body = function_body(t, fn)
            if body:
                for text, _ in returns(src, *body):
                    add(lines, text, 'src/%s:%d' % (name, src.line(body[0])))
    return lines, pieces, db


def core_patterns():
    """The patterns of g_core_lines and g_core_errs in gui/main.c."""
    macros = engine_macros()
    src = CSource(MAIN, macros)
    out = {}
    for table in ('g_core_lines', 'g_core_errs'):
        m = re.search(r'\b%s\[\]\s*=\s*\{' % table, src.text)
        if not m:
            raise ValueError('gui/main.c has no %s' % table)
        items, _ = src.args(m.end() - 1)
        pats = []
        for a, b in items:
            a = src.skip(a)
            if a >= b or src.text[a] != '{':
                continue
            inner, _ = src.args(a)
            pat = src.narrow_group(*inner[0])
            if pat is None:
                raise ValueError('gui/main.c:%d: a pattern that is not written out' % src.line(a))
            pats.append((pat, src.line(a)))
        out[table] = pats
    return out


def core_match(pat, msg, caps=()):
    """gui/main.c's core_match: the pieces, or None."""
    if not pat:
        return list(caps) if not msg else None
    if pat[0] == '%' and len(pat) > 1 and pat[1] in 'psne':
        for n in range(1, len(msg) + 1):
            if pat[1] == 'n' and not msg[n - 1].isdigit():
                break
            got = core_match(pat[2:], msg[n:], caps + (msg[:n],))
            if got is not None:
                return got
        return None
    if not msg or pat[0] != msg[0]:
        return None
    return core_match(pat[1:], msg[1:], caps)


def sample(fmt, words):
    """A line as the engine would write it from fmt, each value a marker."""
    out, i = [], 0
    for piece, c in zip(PRINTF.split(fmt), PRINTF.findall(fmt) + [None]):
        out.append(piece)
        if c is None:
            break
        if c == '%%':
            out.append('%')
        elif c[-1] == 's' and words:
            out.append('Qz%d' % i)
        else:
            out.append('7%d' % i)
        i += 1
    return ''.join(out)


def takes(line, pats, errs):
    """The pattern the window takes for a line, if it takes it as it is
    meant: the first that matches, with no words of the line in what it
    takes as a path, a name or a number, and what it takes as what went
    wrong (%e) itself a piece it knows. False when the first that matches
    takes it wrong, None when none matches."""
    for pat, at in pats:
        caps = core_match(pat, line)
        if caps is None:
            continue
        for kind, c in zip(re.findall(r'%([psne])', pat), caps):
            if not re.search(r'[A-Za-z]', re.sub(r'Qz\d+', '', c)):
                continue
            if kind == 'e' and errs and takes(c, errs, errs):
                continue
            return False
        return pat, at
    return None


def covered(fmt, tables, errs):
    """The pattern for lines of fmt (with each value a name, or else each a
    number) from the first of tables that has one that matches."""
    for words in (True, False):
        line = sample(fmt, words)
        for pats in tables:
            got = takes(line, pats, errs)
            if got is not None:
                break
        if got:
            return got
    return None


def check_engine():
    lines, pieces, db = engine_formats()
    pats = core_patterns()
    problems = []
    # A failure of the database itself is what the engine was doing and
    # SQLite's own words: the window says the second in the language shown
    # and keeps the first as it is.
    for fmt, refs in sorted(db.items(), key=lambda kv: kv[1][0]):
        for said in SQLITE_WORDS:
            line = fmt[:-2].replace('%%', '%') + said
            if not any(core_match(p, line) is not None for p, _ in pats['g_core_lines']):
                problems.append('%s: no pattern in g_core_lines (gui/main.c) for %r' % (refs[0], line))
    lp, ep = pats['g_core_lines'], pats['g_core_errs']
    for fmt, refs in sorted(lines.items(), key=lambda kv: kv[1][0]):
        # core_line takes a line that no line pattern fits as what went wrong.
        if fmt not in ENGINE_IGNORE and not covered(fmt, [lp, ep], ep):
            problems.append('%s: no pattern in g_core_lines (gui/main.c) for the engine message %r' % (refs[0], fmt))
    for fmt, refs in sorted(pieces.items(), key=lambda kv: kv[1][0]):
        if fmt not in ENGINE_IGNORE and not covered(fmt, [ep], ep) and not covered(fmt, [lp, ep], ep):
            problems.append('%s: no pattern in g_core_errs (gui/main.c) for what went wrong, %r' % (refs[0], fmt))
    for fmt in ENGINE_IGNORE:
        if fmt not in lines and fmt not in pieces:
            problems.append('tools/lang.py: ENGINE_IGNORE names %r, which the engine no longer writes' % fmt)
    return problems, len(lines) + len(pieces) + len(db)


# ---- & letters ---------------------------------------------------------------
#
# The letter after & in a menu item is the key that picks it while the menu
# is open (Alt and the letter in a dialog). Two items of one menu with the
# same letter make that key pick neither at once, so check finds every menu
# of gui/main.c and every dialog of gui/brodalf.rc and fails where two of its
# items share a letter, in English or in a language a .po gives.

MENU_CALLS = {'AppendMenuW': 0, 'InsertMenuW': 0, 'ModifyMenuW': 0, 'menu_keyed': 0}


def key_letter(text):
    """The letter & marks in text (&& is an &), or None."""
    i = 0
    while True:
        i = text.find('&', i)
        if i < 0 or i + 1 >= len(text):
            return None
        if text[i + 1] == '&':
            i += 2
            continue
        return text[i + 1].lower()


def menu_items(src):
    """{(function, menu): [[text, ...] for each item]}: each item with the
    texts it can have (both sides of a ?:)."""
    t = src.text
    menus = {}
    for call, at, paren in src.calls(list(MENU_CALLS)):
        before = t[max(0, at - 40):at].rstrip()
        if before.endswith('void') or before.endswith('*'):
            continue  # its definition
        args, _ = src.args(paren)
        f = function_at(t, at)
        fname = f[0] if f else ''
        menu = re.sub(r'\s+', '', t[args[0][0]:args[0][1]])
        texts, arrays = [], []
        for a, b in args[1:]:
            for m in re.finditer(r'\b(?:T|N_)\s*\(', t[a:b]):
                inner, _ = src.args(a + m.end() - 1)
                lit = src.literal_group(*inner[0]) if len(inner) == 1 else None
                if lit is not None:
                    texts.append(lit)
                else:
                    name = re.match(r'\s*(\w+)\s*\[', t[inner[0][0]:inner[0][1]])
                    if name:
                        arrays.append(name.group(1))
            if not texts:
                lit = src.literal_group(a, b)
                if lit is not None:
                    texts.append(lit)
        items = menus.setdefault((fname, menu), [])
        if texts:
            items.append(texts)
        for name in arrays:
            m = re.search(r'\b%s\s*\[[^\]]*\]\s*=\s*\{' % re.escape(name), t[f[2]:f[3]] if f else t)
            if m:
                start = (f[2] if f else 0) + m.end() - 1
                for a, b in src.args(start)[0]:
                    inner = re.match(r'\s*N_\s*\(', t[a:b])
                    lit = src.literal_group(a + inner.end(), b - 1) if inner else src.literal_group(a, b)
                    if lit is not None:
                        items.append([lit])
    return menus


def dialog_items():
    """{dialog: [[text] for each control]} from gui/brodalf.rc."""
    out, name = {}, None
    for line in open(RC, encoding='utf-8').read().split('\n'):
        m = re.match(r'(\w+)\s+DIALOGEX\b', line)
        if m:
            name = m.group(1)
            out[name] = []
            continue
        if name and re.match(r'\s*END\b', line):
            name = None
            continue
        m = re.match(r'\s*(?:CAPTION|LTEXT|RTEXT|CTEXT|PUSHBUTTON|DEFPUSHBUTTON|AUTOCHECKBOX|CHECKBOX|GROUPBOX|AUTORADIOBUTTON|RADIOBUTTON|CONTROL)\s+"((?:[^"]|"")*)"', line)
        if name and m and not line.strip().startswith('CAPTION'):
            out[name].append([m.group(1).replace('""', '"')])
    return out


def check_keys():
    src = Source(MAIN)
    groups = {('gui/main.c', '%s: menu %s' % k): v for k, v in menu_items(src).items()}
    groups.update({('gui/brodalf.rc', 'dialog %s' % k): v for k, v in dialog_items().items()})
    # The main window's buttons share Alt with the menu bar's titles.
    bar = groups.get(('gui/main.c', 'create_menu_bar: menu bar'), [])
    buttons = [[m.group(1)] for m in re.finditer(r'\bmake_button\s*\(\s*T\s*\(\s*L"((?:[^"\\]|\\.)*)"', src.text)]
    if buttons:
        groups[('gui/main.c', 'the main window\'s buttons and the menu bar')] = buttons + bar
    langs = [('English', {})]
    for path in po_files():
        tr = {e.msgid: e.msgstr.get(0, '') for e in read_po(path) if e.msgid and not e.obsolete and not e.fuzzy}
        langs.append((os.path.relpath(path, ROOT), tr))
    problems = []
    for (where, what), items in sorted(groups.items()):
        for lang, tr in langs:
            seen = {}
            for texts in items:
                shown = [tr.get(x) or x for x in texts]
                for letter in sorted({key_letter(x) for x in shown} - {None}):
                    if letter in seen:
                        problems.append('%s, %s: "%s" and "%s" both have &%s in %s'
                                        % (where, what, seen[letter], shown[0], letter.upper(), lang))
                    else:
                        seen[letter] = shown[0]
    return problems, len(groups)


# ---- commands --------------------------------------------------------------

def cmd_pot():
    order, problems, _ = collect()
    for p in problems:
        print(p)
    os.makedirs(LANG, exist_ok=True)
    write_po(os.path.join(LANG, 'brodalf.pot'), POT_HEADER, pot_entries(order))
    print('gui/lang/brodalf.pot: %d pieces of text' % len(order))
    return 1 if problems else 0


def cmd_update():
    order, problems, _ = collect()
    cmd_pot()
    for path in po_files():
        old = {e.msgid: e for e in read_po(path) if e.msgid and not e.obsolete}
        keep = []
        for p in pot_entries(order):
            o = old.pop(p.msgid, None)
            if o:
                p.msgstr, p.fuzzy = o.msgstr, o.fuzzy
                p.comments = [c for c in o.comments if c.startswith('# ') or c.startswith('#.')] + p.comments
            keep.append(p)
        write_po(path, po_header(path), keep, [e for e in old.values() if any(e.msgstr.values())])
        print('%s: %d gone, kept as obsolete' % (os.path.relpath(path, ROOT), len(old)))
    return 0


def edges(s):
    return (re.match(r'\s*', s).group(0), re.search(r'\s*$', s).group(0))


def cmd_check(strict):
    order, problems, src = collect()
    want = {e.msgid: e for e in order}
    call_problems, checked = check_calls(src)
    problems += call_problems
    print('format calls: %d checked' % checked)
    engine_problems, formats = check_engine()
    problems += engine_problems
    print('engine messages: %d formats, %d with no pattern' % (formats, len(engine_problems)))
    menu_problems, menus = check_keys()
    problems += menu_problems
    print('menu and dialog & letters: %d menus and dialogs checked' % menus)
    for path in po_files():
        name = os.path.relpath(path, ROOT)
        entries = read_po(path)
        header = next((e for e in entries if e.msgid == ''), None)
        rule = header.msgstr.get(0, '') if header else ''
        if 'Plural-Forms' not in rule:
            problems.append('%s: no Plural-Forms in the header' % name)
        elif not re.search(r'plural=\(?\s*n\s*(!=\s*1|>\s*1)\s*\)?\s*;', rule):
            problems.append('%s: BRODALF knows only plural=(n != 1) and plural=(n > 1)' % name)
        done, missing, stale = 0, 0, 0
        seen = set()
        for e in entries:
            if not e.msgid or e.obsolete:
                continue
            seen.add(e.msgid)
            w = want.get(e.msgid)
            if w is None:
                stale += 1
                continue
            forms = [e.msgstr.get(0, '')] + ([e.msgstr.get(1, '')] if w.plural else [])
            if e.fuzzy or not all(forms):
                missing += 1
                continue
            english = [w.msgid] + ([w.plural] if w.plural else [])
            for f, en in zip(forms, english):
                if codes(f) != codes(en):
                    problems.append('%s: %%-codes differ for %r: %r' % (name, en[:60], f[:60]))
                if edges(f) != edges(en):
                    problems.append('%s: spaces or line breaks at the start or end differ for %r' % (name, en[:60]))
            done += 1
        missing += sum(1 for m in want if m not in seen)
        print('%s: %d translated, %d missing, %d no longer used' % (name, done, missing, stale))
        if strict and missing:
            problems.append('%s: %d pieces of text are not translated' % (name, missing))
    problems += check_words(po_files())
    for p in problems:
        print(p)
    return 1 if problems else 0


# ---- one word for one thing ---------------------------------------------------
#
# Words a translation once used beside the one settled on, so that one thing
# had two names on screen (critique 0.26.0, 107): each with the one to use.
ONE_WORD = {
    'de': ((r'\bPlatten?\b', 'Datenträger'), (r'Schnappsch', 'Momentaufnahme'), (r'\bRevision', 'Version'),
           (r'\bfehlerhaft', 'beschädigt'), (r'\bgute[nr]? Kopien?\b', 'intakte Kopie'), (r'\b[Aa]ngehalten', 'abgebrochen')),
    'es': ((r'\bausentes?\b', 'falta, faltantes'), (r'\b[Ee]scane', 'analizar, análisis'), (r'\bsin asignar\b', 'sin indicar'),
           (r'\brevisión\b', 'versión')),
}


def check_words(names):
    """Words not to use (ONE_WORD); and in Spanish a button, tab or menu that
    the German text names in quotes stands in quotes too, as people look for
    the words between them (critique 0.26.0, 98)."""
    problems, text = [], {}
    for path in names:
        code = os.path.basename(path)[:-3]
        text[code] = dict((e.msgid, e) for e in read_po(path) if e.msgid and not e.obsolete)
        for e in text[code].values():
            for v in e.msgstr.values():
                for word, use in ONE_WORD.get(code, ()):
                    m = re.search(word, v)
                    if m:
                        problems.append('gui/lang/%s.po: %r, where the window says %s: %r' % (code, m.group(0), use, v[:80]))
    if 'de' not in text or 'es' not in text:
        return problems

    def label(s):
        return re.sub(r'(\.\.\.|…)$', '', s.replace('&', '').split('\t')[0]).strip()

    called = {}
    for msgid, e in text['de'].items():
        if msgid in text['es']:
            called.setdefault(label(e.msgstr.get(0, '')), set()).add(label(text['es'][msgid].msgstr.get(0, '')))
    for msgid, e in text['de'].items():
        es = text['es'].get(msgid)
        for k in e.msgstr if es else ():
            for name in re.findall('„([^“%]*)“', e.msgstr[k]):
                want = called.get(label(name))
                if want and not any('"%s' % w in es.msgstr.get(k, '') for w in want):
                    problems.append('gui/lang/es.po: %r is not in quotes in %r' % (sorted(want)[0], es.msgstr.get(k, '')[:80]))
    return problems


def main(argv):
    if len(argv) >= 2 and argv[1] == 'pot':
        return cmd_pot()
    if len(argv) >= 2 and argv[1] == 'update':
        return cmd_update()
    if len(argv) >= 2 and argv[1] == 'check':
        return cmd_check('--strict' in argv[2:])
    if len(argv) >= 2 and argv[1] == 'engine':
        problems, formats = check_engine()
        for p in problems:
            print(p)
        print('%d engine message formats, %d with no pattern' % (formats, len(problems)))
        return 1 if problems else 0
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv))
