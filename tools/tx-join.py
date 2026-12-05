# Translation upkeep, step 2:  python tools/tx-join.py strings.txt draft.txt translations/<id>.tsv <id>
# A numbered draft (N|words, one per English string in strings.txt) made into translations/<id>.tsv, checked:
# every number once, nothing empty, every %1..%9 and \n kept.
import re, sys

strings, draft, out, lang_id = sys.argv[1:5]
english = open(strings, encoding='utf-8').read().split('\n')
if english and english[-1] == '': english.pop()
name, got, problems = None, {}, []
for raw in open(draft, encoding='utf-8').read().split('\n'):
    if not raw.strip(): continue
    if raw.startswith('#name|'):
        name = raw[6:].strip(); continue
    m = re.match(r'^(\d+)\|(.*)$', raw)
    if not m:
        problems.append('not numbered: ' + raw[:60]); continue
    n, text = int(m.group(1)), m.group(2)
    if n in got: problems.append('%d twice' % n)
    got[n] = text
for i, en in enumerate(english, 1):
    t = got.get(i)
    if t is None:
        problems.append('%d missing: %s' % (i, en[:50])); continue
    if not t.strip(): problems.append('%d empty' % i)
    for k in range(1, 10):
        mark = '%%%d' % k
        if (mark in en) != (mark in t) or en.count(mark) > t.count(mark):
            problems.append('%d %s: %s  ->  %s' % (i, mark, en[:50], t[:50]))
    if en.count('\\n') and t.count('\\n') < en.count('\\n'): problems.append('%d lost a line break' % i)
    for brace in re.findall(r'\{(?:name|date|time|clipboard)\}', en):
        if brace not in t: problems.append('%d lost %s' % (i, brace))
extra = sorted(set(got) - set(range(1, len(english) + 1)))
if extra: problems.append('numbers beyond the list: %s' % extra[:10])
if not name: problems.append('no #name line')
if problems:
    print(lang_id, len(problems), 'problems:')
    for p in problems[:60]: print('  ', p)
    sys.exit(1)
with open(out, 'w', encoding='utf-8', newline='\n') as f:
    f.write('#name\t%s\n' % name)
    f.write('# Keepsake in %s: a draft, to be checked by someone whose language it is. English, a tab, then the words in\n' % name)
    f.write('# this language; \\n is a new line. Keep %1, %2… and {name}, {date}, {time}, {clipboard} as they are.\n')
    for i, en in enumerate(english, 1):
        f.write('%s\t%s\n' % (en, got[i]))
print(lang_id, 'OK:', len(english), 'lines ->', out)
