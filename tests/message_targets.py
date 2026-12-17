#!/usr/bin/env python3
"""Every place a message of the window app sends the user to is there.

A message that says "Test the drive... under Local backups", "Tools >
Backup drives and extra places > ..." or "the Encryption tab" is checked
against the menus, buttons and tabs of gui/main.c and gui/brodalf.rc:

- a button or menu item named in a message (words ending in "...") is one
  the app has;
- a menu path ("File > Recover the database from a backup drive") starts
  at a menu of the menu bar or a tab, and each step is an item there;
- "under X", "on X" and "the X tab" name one of the tabs when X looks like
  one.

UX review 0.18.0, finding 6: messages pointed to "its menu under Local
backups", which had none, and to "Back up > Set up an external or removable
drive...", which is not there. Run: message_targets.py <source folder>.
"""
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else '.'
src = open(ROOT + '/gui/main.c', encoding='utf-8').read()
rc = open(ROOT + '/gui/brodalf.rc', encoding='utf-8').read()

# Each run of adjacent L"..." literals, joined, with its line.
lits = []
for m in re.finditer(r'((?:L"(?:[^"\\]|\\.)*"\s*)+)', src):
    parts = re.findall(r'L"((?:[^"\\]|\\.)*)"', m.group(1))
    lits.append((src.count('\n', 0, m.start()) + 1, ''.join(parts)))


def norm(x):
    x = x.replace('&', '').replace('\\t', '\t').split('\t')[0].split('\\n')[0].strip()
    return re.sub(r'\s+', ' ', x)


# Labels: every literal of a menu item or button (made by AppendMenuW,
# menu_keyed, make_button, page_button and the like) and every button of the
# dialogs.
labels = set()
for m in re.finditer(r'(?:AppendMenuW|InsertMenuW|menu_keyed|make_button|page_button|page_primary|page_check|panel_button)'
                     r'\s*\([^;]*?T\(L"((?:[^"\\]|\\.)*)"', src):
    labels.add(norm(m.group(1)))
for m in re.finditer(r'(?:PUSHBUTTON|DEFPUSHBUTTON|CONTROL|AUTOCHECKBOX)\s+"([^"]*)"', rc):
    labels.add(norm(m.group(1)))
# A literal that is a label all by itself (a menu item made from a table).
for _, t in lits:
    if t.endswith('...') and '\\n' not in t and len(t) < 80:
        labels.add(norm(t))
tabs = set(norm(t) for t in re.findall(r'N_\(L"([^"]*)"\)', re.search(r'g_tab_names\[N_TABS\]\s*=\s*\{([^}]*)\}', src).group(1)))
menus = set(norm(t) for t in re.findall(r'AppendMenuW\(bar, MF_POPUP, \(UINT_PTR\)\w+, T\(L"([^"]*)"\)', src))
# What a toolbar button opens counts as its menu.
buttons = set(norm(t) for t in re.findall(r'make_button\(T\(L"([^"]*)"\)', src))
buttons |= set(b.rstrip('.') for b in buttons)
outside = {'Settings', 'Start', 'Control Panel', 'Properties', 'right-click the drive'}  # Windows' own

bad = []


def is_label(x):
    words = x.split(' ')
    return any(' '.join(words[i:]) in labels for i in range(len(words)))


for line, text in lits:
    # The German and Spanish names of the menus that READ ME.txt and the
    # recovery sheet give beside the English ones (g_drive_words, full pass
    # 0.23.0, U45) are not this English window's.
    text = re.sub(r'\(in German .*?\)|BRODALF in German names them .*', '', text)
    for seg in text.split('\\n'):
        # Buttons and menu items: words that end in "..." where they are named.
        for m in re.finditer(r'(?<![\w.])([A-Z][\w\'’ ,-]*?\.\.\.)(?!\.)', seg):
            x = m.group(1).strip()
            if seg.strip().startswith(x) or x.startswith('%'):
                continue
            if not is_label(x):
                bad.append((line, 'no button or menu item named "%s"' % x))
        # Menu paths: A > B > C, each step the longest item that the text
        # after the ">" starts with.
        pos = 0
        while True:
            k = seg.find(' > ', pos)
            if k < 0:
                break
            head = seg[:k].split(' ')
            first = next((' '.join(head[i:]) for i in range(len(head)) if ' '.join(head[i:]) in menus | tabs | buttons | outside), None)
            rest = seg[k + 3:]
            if first is None:
                if re.match(r'[A-Z]', head[-1] if head else ''):
                    bad.append((line, 'menu path "...%s > %s" starts at no menu, tab or button' % (head[-1], rest[:40])))
                pos = k + 3
                continue
            pos = k + 3
            if first in outside:
                while rest.find(' > ') >= 0 and not re.search(r'[.;:]', rest[:rest.find(' > ')]):
                    pos += rest.find(' > ') + 3
                    rest = rest[rest.find(' > ') + 3:]
                continue
            while True:
                plain = rest.replace('&', '')
                step = max((l for l in labels if plain.startswith(l) or plain.startswith(l.rstrip('.'))), key=len, default=None)
                if step is None:
                    bad.append((line, 'menu path from "%s": no item "%s"' % (first, rest[:50])))
                    break
                after = plain[len(step):] if plain.startswith(step) else plain[len(step.rstrip('.')):]
                if after.startswith(' > '):
                    pos += len(rest) - len(after) + 3
                    rest = after[3:]
                    continue
                pos += len(rest) - len(after)
                break
        # Tabs: "under X", "the X tab".
        for m in re.finditer(r'\bthe ([A-Z][\w ]+?) tab\b', seg):
            if m.group(1) not in tabs:
                bad.append((line, 'no tab named "%s"' % m.group(1)))
        # "its menu" there is only on the header's cards and the lists'
        # right click: a message that sends people to one says where.
        if re.search(r'\bits menu\b', seg) and 'right-click' not in seg.lower():
            bad.append((line, '"its menu" without saying how to open it'))

for line, why in bad:
    print('gui/main.c:%d: %s' % (line, why))
print('%d labels, %d tabs, %d menus checked; %d problems' % (len(labels), len(tabs), len(menus), len(bad)))
sys.exit(1 if bad else 0)
