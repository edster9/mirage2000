#!/usr/bin/env python3
"""Mirage 2000: MirageMark's results, kept build by build (bench/).

   miragemark.py NAME "what's new in it"    runs Tools/MirageMark on the board (it needs the serial shell:
                                            boardshell.py --kick build/aros/core-remote.kick), keeps what it says
                                            in bench/NAME.txt, and writes the table again
   miragemark.py                            only writes the table again: bench/README.md
   miragemark.py --3d ...                   the same with Tools/MirageMark3D (OpenGL): bench/3d/
   miragemark.py --zune ...                 the same with Tools/MirageMarkZune (windows, gadgets, lists): bench/zune/

The names sort by age: a date first, e.g. 2026-12-30-before-the-blitter. MirageMark itself: our AROS fork,
workbench/tools/MirageMark. Its scores are relative to a table in its source; ours here to the first file."""
import glob, math, os, re, subprocess, sys

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
NAME, SUB, WHAT, WAIT = 'MirageMark', '', 'draws', 30
for option, *other in (('--3d', 'MirageMark3D', '3d', 'draws with OpenGL', 60),
                       ('--zune', 'MirageMarkZune', 'zune', 'runs Zune programs: windows, gadgets, lists', 50)):
    if option in sys.argv:
        sys.argv.remove(option)
        NAME, SUB, WHAT, WAIT = other
BENCH = os.path.join(TOP, 'bench', SUB) if SUB else os.path.join(TOP, 'bench')
PROGRAM = os.environ.get('MIRAGEMARK', 'SYS:Tools/' + NAME)      # e.g. RAM:MirageMark


def measure(name, news):
    out = subprocess.run([sys.executable, os.path.join(TOP, 'sw/tools/boardshell.py'), 'stack 100000',
                          PROGRAM + ' QUIT', f'sleep:{WAIT}'], capture_output=True, text=True).stdout
    m = re.search(r'(?s)' + NAME + r' \d+: .*?\nTotal[^\n]*\n', out)
    if not m: sys.exit('no results came:\n' + out[-1500:])
    if 'QUICK' in m[0]: sys.exit('a quick run: not to be kept')
    rev = subprocess.run(['git', '-C', TOP, 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True).stdout.strip()
    os.makedirs(BENCH, exist_ok=True)
    with open(os.path.join(BENCH, name + '.txt'), 'w') as f:
        f.write(f'{news}\n(after commit {rev})\n\n{m[0]}')
    print(m[0])


def read(path):
    text = open(path).read()
    rows = [[c.strip() for c in l.split('|')] for l in text.split('\n') if l.count('|') == 3]
    return text.split('\n')[0], {r[0]: (float(r[1]), r[2]) for r in rows if r[1]}


def table():
    runs = [(os.path.basename(p)[:-4], *read(p)) for p in sorted(glob.glob(os.path.join(BENCH, '*.txt')))]
    if not runs: return
    first = runs[0][2]
    o = [f'# {NAME}, build by build', '',
         f'How fast the real board {WHAT} ([{NAME}]({"../" if SUB else ""}../sw/tools/miragemark.py), '
         'a Workbench program in our AROS fork).',
         'Written by `sw/tools/miragemark.py`: don\'t edit. In brackets: how many times as fast as the first build.', '']
    o += [f'- **{n}**: {news}' for n, news, _ in runs] + ['']
    o += ['| Test | |' + ''.join(f' {n} |' for n, _, _ in runs), '|---|---|' + '---:|' * len(runs)]
    for test, (base, unit) in first.items():
        cells = []
        for i, (_, _, r) in enumerate(runs):
            v = r.get(test, (0, ''))[0]
            cells.append('–' if not v else f'{v:.4g}' + (f' ({v / base:.1f}x)' if i and base else ''))
        o.append(f'| {test} | {unit} | ' + ' | '.join(cells) + ' |')
    total = []
    for i, (_, _, r) in enumerate(runs):
        same = [math.log(r[t][0] / first[t][0]) for t in first if not t.startswith('(') and r.get(t, (0,))[0]]
        total.append(f'**{100 * math.exp(sum(same) / len(same)):.0f}**')
    o.append('| **Total** (the first = 100) | | ' + ' | '.join(total) + ' |')
    open(os.path.join(BENCH, 'README.md'), 'w').write('\n'.join(o) + '\n')
    print('\n'.join(o))


if len(sys.argv) > 1: measure(sys.argv[1], sys.argv[2])
table()
