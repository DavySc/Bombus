"""Checks the checker and the formatter against the golden files (run by build.sh
from the repo root).

- The formatter turns each `.in.sql` into its `.out.sql` (line endings aside: the
  output keeps the input's), without falling back to the input, and leaves each
  `.out.sql` as it is.

- A `.out.sql` file has no layout finding (lint may remain), except the doc's own
  syntax error in update.out.sql.
- In a `.in.sql` file, every hunk the formatter changes holds a finding of the rule
  the change implies: `indent` when only the leading whitespace of its lines
  changes, `break` or `blank` when lines are joined, split or removed, any layout
  rule otherwise. The finding may sit on the line before the hunk (a join) or
  after it (a removed blank line).
- A finding on a `.in` line that the formatter leaves alone (not in or next to a
  changed hunk) is a false positive, unless it is an `indent` finding under a
  moved anchor (the line keeps its column while its anchor moves: listed in
  ANCHORED).

Usage: python -I tests/golden.py build/bmparse.exe spec/golden
"""
import difflib, glob, os, re, subprocess, sys

LINT = {'long', 'caps', 'or', 'declare', 'columns', 'comment', 'version'}
KNOWN = {('update.out.sql', 21, 'parse'), ('update.in.sql', 21, 'parse')}
# indent findings on lines that keep their column while the formatter moves their
# anchor (the select above them, written with a tab)
ANCHORED = {('cte.in.sql', 11), ('cte.in.sql', 12)}

def findings(exe, paths):
    run = subprocess.run([exe, '-t', '--check'], input='\n'.join(paths) + '\n', capture_output=True, text=True)
    if run.returncode != 0 or ('files %d,' % len(paths)) not in run.stderr:
        sys.exit('golden check: bmparse failed (exit %d): %s' % (run.returncode, run.stderr[-300:]))
    res = {}
    for line in run.stdout.splitlines():
        m = re.match(r'(.*?):(\d+):(\d+): (\w+): ', line)
        if m and m.group(4) not in LINT:
            res.setdefault(os.path.normpath(m.group(1)), []).append((int(m.group(2)), m.group(4), line))
    return res

def main():
    exe, root = os.path.abspath(sys.argv[1]), sys.argv[2]
    ins = sorted(glob.glob(os.path.join(root, '*', '*.in.sql')))
    if not ins:
        sys.exit('golden check: no .in.sql files under ' + root)
    outs = [p[:-len('.in.sql')] + '.out.sql' for p in ins]
    f = findings(exe, ins + outs)
    bad = 0
    for p in outs:
        for line, rule, text in f.get(os.path.normpath(p), []):
            if (os.path.basename(p), line, rule) not in KNOWN:
                print('golden .out has a layout finding:', text); bad += 1
    for pin, pout in zip(ins, outs):
        a = open(pin, encoding='utf-8').read().split('\n')
        b = open(pout, encoding='utf-8').read().split('\n')
        found = f.get(os.path.normpath(pin), [])
        near = set()
        for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
            if tag == 'equal':
                continue
            span = range(i1, i2 + 2)   # 1-based lines i1 .. i2+1
            near.update(span)
            rules = {rule for line, rule, _ in found if line in span}
            if tag == 'replace' and i2 - i1 == j2 - j1 and all(x.strip() == y.strip() for x, y in zip(a[i1:i2], b[j1:j2])):
                need = {'indent', 'whitespace'}   # leading (or trailing) whitespace only
            elif i2 - i1 != j2 - j1:
                need = {'break', 'blank'}
            else:
                need = rules or {'(any)'}
            if not rules & need:
                print(f'golden .in hunk without a {"/".join(sorted(need))} finding: {pin}:{i1 + 1}-{i2}: '
                      f'{a[i1] if i1 < len(a) else ""!r} (found: {sorted(rules)})'); bad += 1
        for line, rule, text in found:
            if line not in near and (os.path.basename(pin), line, rule) not in KNOWN and (os.path.basename(pin), line) not in ANCHORED:
                print('golden .in finding on a line the formatter keeps:', text); bad += 1
    for pin, pout in zip(ins, outs):
        want = open(pout, encoding='utf-8', newline='').read().replace('\r\n', '\n')
        for src in (pin, pout):
            run = subprocess.run([exe, '-t', '--format', src], capture_output=True)
            got = run.stdout.decode('utf-8').replace('\r\n', '\n')
            if run.returncode != 0 or ': format: ' in run.stderr.decode('utf-8', 'replace'):
                print('golden format: not formatted:', src, run.stderr.decode('utf-8', 'replace')[-300:]); bad += 1
            elif got != want:
                diff = difflib.unified_diff(want.split('\n'), got.split('\n'), 'expected', 'formatted', lineterm='', n=1)
                print('golden format: %s does not format to %s:' % (src, os.path.basename(pout)))
                print('\n'.join(list(diff)[:20])); bad += 1
    print(f'golden check: {len(ins)} pairs, {bad} problems')
    return 1 if bad else 0

sys.exit(main())
