#!/usr/bin/env python3
"""The progress page: tools/site/progress.tsv, one row per feature, checked and drawn. The columns are explained in that file.

Check the rows: python3 tools/site/progress.py          one line per fault, exit 1; gen.py runs the same check
Test the check: python3 tools/site/progress.py --test   gives it bad rows and expects each of them to be refused
"""
import datetime, html, os, re, subprocess, sys
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
DATA = 'tools/site/progress.tsv'
REPO = 'https://github.com/ryan-specter/y2linux-vpod/blob/main/'
COLUMNS = ['area', 'feature', 'firmware', 'state', 'date', 'seen', 'proof', 'missing']
STATES = {  # words in the file: name in the stylesheet, meaning on the page
    'Works on the Y2': ('works', 'It works on a real Y2. We use it on our own player, other owners report it, or a camera, a microphone or the computer at the other end showed it.'),
    'Works in part': ('part', 'It works on a real Y2, but something is missing, or it doesn’t work every time.'),
    'Known problem': ('problem', 'It went wrong the last time somebody tried it on a Y2.'),
    'Not checked on the Y2 yet': ('open', 'Nobody has confirmed it on a Y2. It may run on our test bench, or it isn’t built yet.')}
SEEN = {'owner': 'Used on our own player', 'public': 'Reported by owners', 'camera': 'Seen by our camera', 'microphone': 'Heard by our microphone', 'computer': 'Seen on the computer',
        'screen': 'Copy of the player’s screen', 'bench': 'Test bench only', 'none': 'Not tried yet'}
USED = ('owner', 'public')  # somebody used it on a Y2: full proof, collected in a note that names the day
MEDIA = re.compile(r'\.(png|jpe?g|wav|mp4|mov)$', re.I)

def read(path=os.path.join(ROOT, DATA)):
    """[(line number, cells)], without comments, empty lines and the column names."""
    lines = open(path, encoding='utf-8').read().split('\n')
    rows = [(n, l.split('\t')) for n, l in enumerate(lines, 1) if l.strip() and not l.startswith('#')]
    return rows[1:] if rows and rows[0][1] == COLUMNS else rows

def committed(paths):
    """The paths git knows, or None outside a git checkout. A note nobody committed is a dead link on the page."""
    try: r = subprocess.run(['git', '-C', ROOT, 'ls-files', '-z', '--'] + sorted(paths), capture_output=True, text=True)
    except OSError: return None
    return None if r.returncode else set(r.stdout.split('\0'))

def faults(rows):
    """One line of text per broken rule."""
    out, names, areas = [], set(), []
    known = committed({c[6] for _, c in rows if len(c) == 8 and c[6]})
    for n, c in rows:
        say = lambda text: out.append('%s:%d: %s' % (DATA, n, text))
        if len(c) != len(COLUMNS): say('%d columns, expected %d, separated by tabs' % (len(c), len(COLUMNS))); continue
        r = dict(zip(COLUMNS, c)); works = r['state'] == 'Works on the Y2'
        for k in COLUMNS[:7]:
            if not r[k].strip(): say('nothing in column "%s"' % k)
        if r['state'] not in STATES: say('unknown state "%s"; use one of: %s' % (r['state'], ', '.join(STATES)))
        if not works and not r['missing'].strip(): say('say what is missing')
        if (r['feature'], r['firmware']) in names: say('second row for "%s" on %s' % (r['feature'], r['firmware']))
        names.add((r['feature'], r['firmware']))
        if r['area'] in areas[:-1]: say('keep the rows of "%s" together' % r['area'])
        if r['area'] not in areas: areas.append(r['area'])
        try:
            if datetime.date.fromisoformat(r['date']) > datetime.date.today(): say('the date lies in the future')
        except ValueError: say('date "%s" is not YYYY-MM-DD' % r['date'])
        kind, _, shot = r['seen'].partition(' ')
        if kind not in SEEN: say('unknown "seen": %s; use one of: %s' % (kind, ', '.join(SEEN)))
        note = os.path.join(ROOT, r['proof'])
        if works:
            if kind not in USED + ('camera', 'microphone', 'computer'): say('"Works on the Y2" needs an owner who used it, a camera, a microphone or the computer at the other end')
            if kind in ('camera', 'microphone') and not shot: say('name the picture or recording: %s FILE' % kind)
            if not r['proof'].startswith('docs/evidence/'): say('"Works on the Y2" needs a note in docs/evidence')
            elif kind not in USED and r['date'].replace('-', '') not in r['proof'].replace('-', ''): say('"Works on the Y2" needs a note in a folder of that day (%s)' % r['date'])
            elif kind in USED and os.path.isfile(note) and r['date'] not in open(note, encoding='utf-8', errors='replace').read(): say('%s has no line for that day (%s)' % (r['proof'], r['date']))
        if not r['proof'].strip(): continue
        if not os.path.isfile(note): say('no such file: %s' % r['proof']); continue
        if MEDIA.search(note): say('give the note that describes the picture, not the picture: GitHub gets the notes only'); continue
        if known is not None and r['proof'] not in known: say('not committed yet: %s' % r['proof'])
        if shot:
            text, folder = open(note, encoding='utf-8', errors='replace').read(), os.path.dirname(note)
            if os.path.basename(shot) not in text: say('%s does not mention %s' % (r['proof'], shot))
            # The public copy of the repository has the notes without the pictures.
            if any(MEDIA.search(f) for f in os.listdir(folder)) and not os.path.isfile(os.path.join(folder, shot)): say('no such file: %s' % os.path.join(os.path.dirname(r['proof']), shot))
    return out

def load():
    """All rows as dictionaries. Stops the program when one of them breaks a rule."""
    rows = read(); bad = faults(rows)
    if bad or not rows: sys.exit('\n'.join(bad) or '%s: no rows' % DATA)
    return [dict(zip(COLUMNS, c)) for _, c in rows]

def day(iso):
    d = datetime.date.fromisoformat(iso); return '%d %s' % (d.day, d.strftime('%B %Y'))
def split(text):
    """(for everybody, for people who can help to map the hardware)"""
    now, _, todo = text.partition('To map: '); return now.strip(), todo.strip()

def switch(rows):
    """One button per state. The stylesheet hides the other rows, so it works without a script."""
    one = lambda key, name, n: '<label class="%s"><input type="radio" name="show" value="%s"%s><span>%s <b>%d</b></span></label>' % (key, key, ' checked' if key == 'all' else '', name, n)
    return '<fieldset class="sift"><legend>Show</legend>%s%s</fieldset>' % (one('all', 'Everything', len(rows)), ''.join(one(k, name, sum(r['state'] == name for r in rows)) for name, (k, _) in STATES.items()))
def meaning(): return '<dl class="states">%s</dl>' % ''.join('<div><dt><span class="state %s">%s</span></dt><dd>%s</dd></div>' % (k, name, text) for name, (k, text) in STATES.items())
def limits(rows):
    """The known problems, in words for somebody who owns the player. The one place other pages link to."""
    return '<ul class="limits">%s</ul>' % ''.join('<li><strong>%s</strong> <small>%s</small><br>%s</li>' % (html.escape(r['feature']), html.escape(r['firmware']), html.escape(split(r['missing'])[0])) for r in rows if r['state'] == 'Known problem')
def unmapped(rows):
    todo = [(r['feature'], split(r['missing'])[1]) for r in rows if split(r['missing'])[1]]
    return '<ul>%s</ul>' % ''.join('<li><strong>%s:</strong> %s</li>' % (html.escape(f), html.escape(t)) for f, t in todo)
def tables(rows):
    out = []
    for area in dict.fromkeys(r['area'] for r in rows):
        body = ''.join('<tr class="%s"><th scope="row">%s <small>%s</small></th><td><span class="state %s">%s</span></td><td><a href="%s">%s</a><br>%s</td><td>%s</td></tr>' % (
            STATES[r['state']][0], html.escape(r['feature']), html.escape(r['firmware']), STATES[r['state']][0], r['state'],
            REPO + r['proof'], SEEN[r['seen'].split(' ')[0]], day(r['date']), html.escape(r['missing'] or 'Nothing we know of.')) for r in rows if r['area'] == area)
        out.append('<section class="area"><h2 id="%s">%s</h2><div class="scroll spec"><table><thead><tr><th scope="col">What</th><th scope="col">State</th><th scope="col">How we know</th><th scope="col">What’s missing</th></tr></thead><tbody>%s</tbody></table></div></section>'
                   % (re.sub(r'[^a-z0-9]+', '-', area.lower()).strip('-'), html.escape(area), body))
    return ''.join(out)

def test():
    """Every rule has to refuse the row that breaks it, and pass a good one."""
    note, used = 'docs/evidence/2026-12-22-y2-first-start/README.md', 'docs/evidence/2026-12-26-owner-reports/README.md'
    good = ['Area', 'Feature', 'RepriseOS', 'Works on the Y2', '2026-12-22', 'computer', note, '']
    def with_(**k): return [k.get(c, v) for c, v in zip(COLUMNS, good)]
    for row in (good, with_(seen='owner', proof=used, date='2026-12-26'), with_(seen='public', proof=used, date='2026-12-25')): assert not faults([(1, row)]), faults([(1, row)])
    for word, row in (('nothing in column "proof"', with_(proof='')), ('no such file', with_(proof=note + 'x')), ('no such file', with_(seen='camera panel-after-sync-2.png')), ('unknown state', with_(state='Fine')),
                      ('needs an owner who used it', with_(seen='bench')), ('needs an owner who used it', with_(seen='screen')), ('has no line for that day', with_(seen='owner', proof=used, date='2026-12-01')), ('name the picture', with_(seen='camera')), ('in a folder of that day', with_(date='2026-12-21')), ('needs a note in docs/evidence', with_(proof='journal/2026-12-22.md')),
                      ('say what is missing', with_(state='Known problem')), ('future', with_(date='2999-01-01')), ('is not YYYY-MM-DD', with_(date='yesterday')), ('columns', good[:5]), ('not the picture', with_(proof=os.path.dirname(note) + '/panel-after-sync.png'))):
        got = faults([(1, row)]); assert any(word in g for g in got), (word, got)
    assert any('second row' in g for g in faults([(1, good), (2, good)]))
    print('progress --test: ok')

if __name__ == '__main__':
    if sys.argv[1:] == ['--test']: test()
    else: print('%s: ok, %d rows' % (DATA, len(load())))
