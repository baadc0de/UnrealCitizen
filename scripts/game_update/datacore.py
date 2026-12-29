"""What changed in the DataCore between two game versions, and which of it our code reads.
usage: python -I scripts/game_update/datacore.py <old Game2.dcb> <new Game2.dcb> <repository> <report.md>
Structs, their fields with types, enumerations, the number of records per type. "Read" means: the name stands as a word in our
sources (Rust, C++, JSON of the configuration), so a name that is common elsewhere is listed once too often, never too seldom."""
import collections, os, re, struct, subprocess, sys
TYPES = {1:'bool',2:'i8',3:'i16',4:'i32',5:'i64',6:'u8',7:'u16',8:'u32',9:'u64',10:'string',11:'f32',12:'f64',13:'locale',14:'guid',15:'enum',16:'class',0x110:'strong',0x210:'weak',0x310:'reference'}
SIZES = [1,2,4,8,1,2,4,8]
def load(path):
    d = open(path, 'rb').read()
    h = struct.unpack_from('<IIII24iII', d)
    ver = h[1]
    if ver not in (6, 8): print(f'{path}: DataCore version {ver}: the record size is a guess')
    (ns, np, ne, nm, nr, nbool, *ints), tail = h[4:18], h[18:]
    # ints: i8 i16 i32 i64 u8 u16 u32 u64
    single, double, guid, strid, loc, enumv, strong, weak, ref, opts, t1, t2 = tail
    o = 120
    def table(fmt, n):
        nonlocal o
        s = struct.calcsize(fmt); r = list(struct.iter_unpack(fmt, d[o:o + s * n])); o += s * n; return r
    S, P, E, M = table('<iiHHI', ns), table('<iHHHH', np), table('<iHH', ne), table('<Ii', nm)
    R = table('<iiii16sHH' if ver >= 8 else '<iii16sHH', nr)
    o += sum(n * s for n, s in zip(ints, SIZES)) + nbool + single * 4 + double * 8 + guid * 16 + (strid + loc + enumv) * 4 + (strong + weak) * 8 + ref * 20
    O = table('<i', opts)
    text2 = d[o + t1:o + t1 + t2]
    assert o + t1 + t2 <= len(d), 'the tables do not fit the file'
    def s2(i): e = text2.index(b'\0', i); return text2[i:e].decode('utf-8', 'replace')
    names = [s2(s[0]) for s in S]; enums = [s2(e[0]) for e in E]
    out = {'version': ver, 'structs': {}, 'enums': {}, 'records': collections.Counter(), 'names': {}}
    for i, (n, parent, count, first, size) in enumerate(S):
        fields = {}
        for f in P[first:first + count]:
            t = TYPES.get(f[2], hex(f[2]))
            if f[2] in (0x10, 0x110, 0x210, 0x310): t += ' ' + (names[f[1]] if f[1] < len(names) else '?')
            if f[2] == 15: t += ' ' + (enums[f[1]] if f[1] < len(enums) else '?')
            fields[s2(f[0])] = t + ('[]' if f[3] else '')
        out['structs'][names[i]] = (names[parent] if parent >= 0 else '', fields)
    for (n, count, first), name in zip(E, enums): out['enums'][name] = [s2(x[0]) for x in O[first:first + count]]
    for r in R:
        si = r[3] if ver >= 8 else r[2]
        out['records'][names[si]] += 1; out['names'].setdefault(names[si], set()).add(s2(r[0]))
    return out
def words(repo):
    w = set()
    for root in (repo, os.path.join(repo, 'vendor', 'StarBreaker')):
        for f in subprocess.run(['git', '-C', root, 'ls-files', '-z', '*.rs', '*.cpp', '*.h', '*.json', '*.py', '*.ini'], capture_output=True).stdout.decode().split('\0'):
            p = os.path.join(root, f)
            if f and os.path.isfile(p) and os.path.getsize(p) < 2_000_000: w.update(re.findall(r'[A-Za-z_][A-Za-z0-9_]{2,}', open(p, encoding='utf-8', errors='replace').read()))
    return w
if __name__ == '__main__':
    a, b, w = load(sys.argv[1]), load(sys.argv[2]), words(sys.argv[3])
    out = [f"# DataCore version {a['version']} -> {b['version']}", '', f"structs {len(a['structs'])} -> {len(b['structs'])}, enumerations {len(a['enums'])} -> {len(b['enums'])}, records {sum(a['records'].values())} -> {sum(b['records'].values())}", '']
    A, B = a['structs'], b['structs']
    gone = [s for s in A if s not in B]; new = [s for s in B if s not in A]
    out += [f'## Structs gone: {len(gone)}, of them read: {sum(s in w for s in gone)}', ''] + [f"- {'**' + s + '** (read)' if s in w else s}" for s in sorted(gone, key=lambda s: (s not in w, s))] + ['']
    read, rest = [], []
    for s in sorted(set(A) & set(B)):
        (pa, fa), (pb, fb) = A[s], B[s]
        rows = [f'field {f}: {fa[f]} -> {fb.get(f, "gone")}' for f in fa if fb.get(f) != fa[f]]
        hit = [f for f in fa if fb.get(f) != fa[f] and f in w]
        if pa != pb: rows.append(f'parent {pa or "none"} -> {pb or "none"}')
        more = [f'{f} ({fb[f]})' for f in fb if f not in fa]
        if rows or more: (read if (hit or (pa != pb and rows)) and s in w else rest).append((s, rows, more, hit))
    out += [f'## Structs that our code names, with a changed field that it reads: {len(read)}', '']
    for s, rows, more, hit in read: out += [f'- **{s}**: ' + '; '.join(rows) + (' | new: ' + ', '.join(more) if more else '')]
    out += ['', f'## Other changed structs: {len(rest)} (named by our code are in bold)', '']
    for s, rows, more, hit in sorted(rest, key=lambda r: (r[0] not in w, r[0])): out += [f"- {'**' + s + '**' if s in w else s}: " + '; '.join(rows) + (' | new: ' + ', '.join(more) if more else '')]
    out += ['', f'## New structs: {len(new)}', '', ', '.join(sorted(new)), '', '## Enumerations', '']
    for e in sorted(set(a['enums']) | set(b['enums'])):
        x, y = a['enums'].get(e), b['enums'].get(e)
        if x == y: continue
        mark = '**' if e in w or any(v in w for v in (x or []) if v not in (y or [])) else ''
        out.append(f'- {mark}{e}{mark}: ' + ('gone' if y is None else 'new' if x is None else f"gone {[v for v in x if v not in y]}, new {[v for v in y if v not in x]}" + ('' if set(x) != set(y) else ' (another order)')))
    out += ['', '## Records per type', '', '| type | before | now |', '|---|---|---|']
    for s, _ in sorted(((s, 0) for s in a['records'] | b['records'] if a['records'][s] != b['records'][s]), key=lambda t: (t[0] not in w, t[0])): out.append(f"| {s} | {a['records'][s]} | {b['records'][s]} |")
    open(sys.argv[4], 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
    print(sys.argv[4], f'structs gone and read {sum(s in w for s in gone)}, changed and read {len(read)}, other {len(rest)}, new {len(new)}')
