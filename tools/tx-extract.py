# Translation upkeep, step 1:  python tools/tx-extract.py src strings.txt [EGCLIP_TX_MISSING log]
# Collects the English the app shows: literals given to tx(), theme::label(), theme::tip() and a few
# tables, from every src/*.cpp. Writes them one per line, escaped as the .tsv files want them.
import os, re, sys

SRC = sys.argv[1]
OUT = sys.argv[2]
RUNTIME = sys.argv[3] if len(sys.argv) > 3 else None

def lex(text):
    toks = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            j = text.find('\n', i); i = n if j < 0 else j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2); i = n if j < 0 else j + 2
        elif c == '"' or (c in 'uLR' and text[i:i+2] in ('u"', 'L"', 'R"')) or text.startswith('u8"', i):
            if text[i] == 'R' or text.startswith('u8R"', i):
                # raw strings: skip
                j = text.find(')"', i); i = j + 2; continue
            while text[i] != '"': i += 1
            j = i + 1; buf = []
            while text[j] != '"':
                if text[j] == '\\':
                    e = text[j+1]
                    buf.append({'n': '\n', 't': '\t', '"': '"', '\\': '\\', "'": "'"}.get(e, '\\' + e)); j += 2
                else:
                    buf.append(text[j]); j += 1
            s = ''.join(buf)
            if toks and toks[-1][0] == 'S': toks[-1] = ('S', toks[-1][1] + s)
            else: toks.append(('S', s))
            i = j + 1
        elif c == "'":
            j = i + 1
            while text[j] != "'":
                j += 2 if text[j] == '\\' else 1
            i = j + 1
        elif c.isalpha() or c == '_':
            j = i
            while j < n and (text[j].isalnum() or text[j] == '_'): j += 1
            toks.append(('I', text[i:j])); i = j
        elif c.isspace():
            i += 1
        else:
            toks.append(('P', c)); i += 1
    return toks

FUNCS = {'tx', 'label', 'tip'}
WRAP = {'QStringLiteral', 'QString', 'QLatin1String', 'QStringView'}
found = {}

def add(s, where):
    if not s.strip() or not re.search(r'[A-Za-z]', s): return
    found.setdefault(s, where)

for name in sorted(os.listdir(SRC)):
    if not name.endswith('.cpp') or name in ('cli.cpp',): continue
    toks = lex(open(os.path.join(SRC, name), encoding='utf-8').read())
    for k in range(len(toks) - 3):
        t = toks[k]
        if t[0] == 'I' and t[1] in FUNCS and toks[k+1] == ('P', '('):
            m = k + 2
            if toks[m][0] == 'I' and toks[m][1] in WRAP and toks[m+1] == ('P', '('):
                m += 2
                if toks[m][0] == 'S' and toks[m+1] == ('P', ')'):
                    add(toks[m][1], name)
                continue
            if toks[m][0] == 'S' and toks[m+1] in (('P', ')'), ('P', ',')):
                add(toks[m][1], name)
        # static const char* words[] = {"…", "…"}  /  tables of names given to tx() later
        if t == ('I', 'words') and toks[k+1] == ('P', '['):
            m = k
            while toks[m] != ('P', '{'): m += 1
            m += 1
            while toks[m] != ('P', '}'):
                if toks[m][0] == 'S': add(toks[m][1], name)
                m += 1

# tables whose words are given to tx() later: {elements}, and which elements are words, when the first one fits
def first_is(kind, value=None):
    return lambda e: len(e[0]) >= 1 and e[0][0][0] == kind and (value is None or e[0][0][1] == value)
TABLES = {
    'keymap.cpp': (lambda e: len(e) == 5 and e[0][0][0] == 'S', [1, 2]),
    'mainwindow.cpp': (lambda e: len(e) == 3 and e[1][0] == ('I', 'HistoryModel'), [0, 2]),
    'textops.cpp': (lambda e: len(e) == 4 and e[0][0] == ('I', 'Change'), [1]),
    'theme.cpp': (lambda e: len(e) in (2, 3) and e[0][0][0] == 'S' and e[0][0][1].islower(), [1]),
    'sensitive.cpp': (lambda e: len(e) == 2 and e[0][0] == ('I', 'rx'), [1]),
    # other words people use for a setting, found as well
    'settingssearch.cpp': (lambda e: len(e) == 2 and len(e[0]) == 1 and e[0][0][0] == 'S' and len(e[1]) == 1 and e[1][0][0] == 'S', [1]),
}
for name, (fits, at) in TABLES.items():
    toks = lex(open(os.path.join(SRC, name), encoding='utf-8').read())
    for k, t in enumerate(toks):
        if t != ('P', '{'): continue
        elems, cur, depth, m = [], [], 0, k + 1
        while m < len(toks):
            u = toks[m]
            if u in (('P', '{'), ('P', '('), ('P', '[')): depth += 1
            if u in (('P', '}'), ('P', ')'), ('P', ']')):
                if depth == 0: break
                depth -= 1
            if u == ('P', ',') and depth == 0:
                elems.append(cur); cur = []
            else:
                cur.append(u)
            m += 1
        if cur: elems.append(cur)
        if not elems or any(not e for e in elems): continue
        if fits(elems):
            for i in at:
                if len(elems[i]) == 1 and elems[i][0][0] == 'S': add(elems[i][0][1], name + ' table')

all_literals = set()
for name in os.listdir(SRC):
    if name.endswith('.cpp'):
        for t in lex(open(os.path.join(SRC, name), encoding='utf-8').read()):
            if t[0] == 'S': all_literals.add(t[1])

extra = []
if RUNTIME and os.path.exists(RUNTIME):
    for line in open(RUNTIME, encoding='utf-8'):
        line = line.rstrip('\n')
        s = line.replace('\\n', '\n').replace('\\t', '\t').replace('\\\\', '\\')
        if s in found: continue
        if s in all_literals:
            add(s, 'runtime'); extra.append(s)

def esc(s): return s.replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t')
with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
    for s, where in sorted(found.items(), key=lambda kv: (kv[1], kv[0].lower())):
        f.write(esc(s) + '\n')
print(len(found), 'strings;', len(extra), 'from the run only:', extra[:40])
