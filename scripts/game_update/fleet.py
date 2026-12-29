"""Export every vehicle of the catalogue once (colours, no pictures) and keep what the package says.
usage: python scripts/game_update/fleet.py <scviewer.exe> <catalog.json> <out folder>"""
import io, json, os, subprocess, sys, tarfile, time, zlib
exe, cat, out = map(os.path.abspath, sys.argv[1:4])
os.makedirs(out, exist_ok=True)
names = [v['id'] for v in json.load(open(cat, encoding='utf-8'))['vehicles']]
tmp = os.path.join(out, 'tmp.tar')
for n, name in enumerate(names):
    dest = os.path.join(out, name + '.tar.gz')
    if os.path.exists(dest) or os.path.exists(os.path.join(out, name + '.failed.txt')): continue
    t = time.time()
    r = subprocess.run([exe, 'decomposed-tar', name, tmp, '--no-cache', '--materials', 'colors'], capture_output=True, text=True, encoding='utf-8', errors='replace')
    log = r.stdout + r.stderr
    if r.returncode or not os.path.exists(tmp):
        open(os.path.join(out, name + '.failed.txt'), 'w', encoding='utf-8').write(log); print(n, name, 'FAILED', r.returncode, flush=True); continue
    rows = []
    with tarfile.open(tmp) as i, tarfile.open(dest + '.part', 'w:gz') as o:
        def put(m, b):
            x = tarfile.TarInfo(m); x.size = len(b); o.addfile(x, io.BytesIO(b))
        for m in i:
            if not m.isfile(): continue
            b = i.extractfile(m).read(); rows.append(f'{m.name}\t{m.size}\t{zlib.crc32(b):08x}')
            if m.name.endswith('.json'): put(m.name, b)
        put('files.tsv', '\n'.join(sorted(rows)).encode()); put('log.txt', log.encode())
    os.replace(dest + '.part', dest); os.remove(tmp)
    print(n, name, len(rows), f'{time.time()-t:.0f}s', flush=True)
print('done', len(names))
