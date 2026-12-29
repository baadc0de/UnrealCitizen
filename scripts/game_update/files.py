"""Files of the archive: what is gone, new and changed, by folder and ending.
usage: python -I scripts/game_update/files.py <old list> <new list> <report.md>, each list what `starbreaker p4k list --crc` prints"""
import collections, re, sys
def read(p):
    with open(p, encoding='utf-8') as f: rows = [l.rstrip('\n').split('\t') for l in f]
    return {r[0].replace('\\', '/').lower(): (int(r[1]), r[2]) for r in rows if len(r) == 3}
a, b = read(sys.argv[1]), read(sys.argv[2])
if min(len(a), len(b)) < 1000: sys.exit(f'{len(a)} and {len(b)} files read: a list has another shape')
where = lambda n: '/'.join(n.split('/')[1:3]) if n.count('/') > 2 else n.split('/')[1] if n.count('/') > 1 else '.'
rows = collections.defaultdict(lambda: [0, 0, 0, 0]); ends = collections.defaultdict(lambda: [0, 0, 0, 0])
for n in a.keys() | b.keys():
    k = 3 if n in a and n in b and a[n][1] == b[n][1] else 2 if n in a and n in b else 0 if n in a else 1
    rows[where(n)][k] += 1; ends[re.sub(r'\d+$', '#', n.rsplit('/', 1)[-1].rsplit('.', 1)[-1])[:12]][k] += 1
out = [f'# {len(a)} files -> {len(b)}', '']
for title, d in (('By folder', rows), ('By ending', ends)):
    out += [f'## {title}', '', '| | gone | new | changed | same |', '|---|---|---|---|---|']
    out += [f'| {k} | {v[0]} | {v[1]} | {v[2]} | {v[3]} |' for k, v in sorted(d.items(), key=lambda x: -(x[1][0] + x[1][1] + x[1][2])) if v[0] + v[1] + v[2]][:60] + ['']
used = [n for n in a if n not in b and re.match(r'data/(libs|scripts|objects/(spaceships|default)|objectcontainers/pu/loc/mod/common/hangar|materials)', n) and not re.search(r'\.dds(\.\w+)?$', n)]
out += [f'## Gone, in folders that we read (no textures): {len(used)}', ''] + ['- ' + n for n in sorted(used)[:300]]
open(sys.argv[3], 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n'); print(sys.argv[3], len(out), 'lines')
