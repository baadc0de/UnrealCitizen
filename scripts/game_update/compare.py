"""Compare two folders that fleet.py wrote (the same exporter, two game versions).
usage: python -I scripts/game_update/compare.py <old vehicles> <new vehicles> <report.md>
What it counts per vehicle: every key path of its JSON files that has a value (list places as [], keys that are names as *),
the files by folder and ending with their bytes, and the lines of the log. It reports, over the fleet, the paths that are gone,
shrunk or new, then every vehicle whose counts moved by more than a quarter."""
import collections, json, os, re, sys, tarfile
from concurrent.futures import ProcessPoolExecutor
FIELD = re.compile(r'^[a-z][a-z0-9_]*$')
def kind(name):
    base = name.rsplit('/', 1)[-1]
    if name.endswith('.materials.json'): return 'materials'
    if '/animations/' in name: return 'animation'
    return base[:-5]
def walk(v, path, out):
    if v is None or v == '' or v == [] or v == {}: return
    out[path] += 1
    if isinstance(v, dict):
        named = any(not FIELD.match(k) for k in v)
        for k, x in v.items(): walk(x, path + '.' + ('*' if named else k), out)
    elif isinstance(v, list):
        if v and isinstance(v[0], (int, float)): out[path + '[numbers]'] += len(v); return
        for x in v: walk(x, path + '[]', out)
def one(path):
    paths, files, size, log = collections.Counter(), collections.Counter(), collections.Counter(), collections.Counter()
    with tarfile.open(path) as t:
        for m in t:
            b = t.extractfile(m).read()
            if m.name == 'files.tsv':
                for l in b.decode('utf-8').splitlines():
                    n, s, _ = l.split('\t'); k = ('Package' if n.startswith('Packages/') else n.split('/')[0]) + '/*.' + n.rsplit('.', 1)[-1]
                    files[k] += 1; size[k] += int(s)
            elif m.name == 'log.txt':
                for l in b.decode('utf-8').splitlines():
                    if 'bytes written to' in l or l.startswith('cache:'): continue
                    log[re.sub(r'[0-9a-f]{8,}|\d+', '#', l)[:200]] += 1
            elif not m.name.endswith('.export_stamp.json'):
                walk(json.loads(b), kind(m.name), paths)
    return paths, files, size, log
def load(folder):
    names = sorted(f[:-7] for f in os.listdir(folder) if f.endswith('.tar.gz'))
    with ProcessPoolExecutor(12) as x: rows = dict(zip(names, x.map(one, [os.path.join(folder, n + '.tar.gz') for n in names])))
    return rows, sorted(f[:-11] for f in os.listdir(folder) if f.endswith('.failed.txt'))
if __name__ == '__main__':
    (old, oldf), (new, newf) = load(sys.argv[1]), load(sys.argv[2])
    both = [n for n in old if n in new]
    out = [f'# {len(old)} vehicles before, {len(new)} now, {len(both)} in both', '',
           'Gone: ' + (', '.join(n for n in old if n not in new and n not in newf) or 'none'), '',
           'New: ' + (', '.join(n for n in new if n not in old and n not in oldf) or 'none'), '',
           'Failed now, not before: ' + (', '.join(n for n in newf if n not in oldf) or 'none'), '',
           'Failed before, not now: ' + (', '.join(n for n in oldf if n not in newf) or 'none'), '']
    for part, title in ((0, 'Values in the descriptions'), (1, 'Files'), (2, 'Bytes'), (3, 'Log lines')):
        gone, less, more, first = collections.defaultdict(list), collections.defaultdict(list), collections.defaultdict(list), collections.defaultdict(list)
        for n in both:
            a, b = old[n][part], new[n][part]
            for k in a.keys() | b.keys():
                x, y = a[k], b[k]
                if x and not y: gone[k].append(n)
                elif y and not x: first[k].append(n)
                elif y < x * .75: less[k].append(n)
                elif y > x * 1.25: more[k].append(n)
        out += [f'## {title}', '']
        for name, d in (('gone', gone), ('less than three quarters', less), ('new', first), ('more than five quarters', more)):
            # A path below one that is listed with the same vehicles says nothing more.
            keep = [k for k in d if not any(k != p and k.startswith(p) and k[len(p)] in '.[' and d[p] == d[k] for p in d)]
            out += [f'### {name}: {len(d)} ({len(keep)} without what lies below another)', '', '| what | vehicles | before | now | examples |', '|---|---|---|---|---|']
            for k in sorted(keep, key=lambda k: (-len(d[k]), k))[:120]:
                out.append(f"| `{k}` | {len(d[k])} | {sum(old[n][part][k] for n in d[k])} | {sum(new[n][part][k] for n in d[k])} | {', '.join(d[k][:3])} |")
            if len(keep) > 120: out.append(f'({len(keep) - 120} more rows left out)')
            out.append('')
    out += ['## Vehicles', '', '| vehicle | values | files | MB |', '|---|---|---|---|']
    for n in both:
        s = [(sum(old[n][p].values()), sum(new[n][p].values())) for p in range(3)]
        if any(abs(b - a) > a * .25 for a, b in s): out.append(f'| {n} | {s[0][0]} -> {s[0][1]} | {s[1][0]} -> {s[1][1]} | {s[2][0]>>20} -> {s[2][1]>>20} |')
    open(sys.argv[3], 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
    print(sys.argv[3], len(out), 'lines')
