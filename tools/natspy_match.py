"""Finds which script natives receive the subtitle keys, from a natspy capture and a mod log with textlog.on.

Usage: python -I natspy_match.py <natspy .csv> <mod .log> [--streams <index streams.csv> ...]

1. strings the natives got whose joaat is a subtitle key (a label);
2. with the .bin next to the .csv: calls where an argument or the return value is a subtitle key, by native;
   for those calls, the other arguments that are sound ids of the index (29-bit stream ids).
"""
import collections, csv, os, re, struct, sys


def joaat(s):
    h = 0
    for c in s.lower().encode():
        h = (h + c) & 0xffffffff
        h = (h + (h << 10)) & 0xffffffff
        h ^= h >> 6
    h = (h + (h << 3)) & 0xffffffff
    h ^= h >> 11
    return (h + (h << 15)) & 0xffffffff


def text_keys(log):
    keys = {}
    for line in open(log, encoding='utf-8', errors='replace'):
        m = re.search(r'textlog ([0-9a-f]{8}): (.*)', line)
        if m and m.group(2) not in ('(no text)',):
            keys[int(m.group(1), 16)] = m.group(2).strip()
    return keys


def main(argv):
    csv_path, log = argv[0], argv[1]
    streams = argv[argv.index('--streams') + 1:] if '--streams' in argv else []
    keys = text_keys(log)
    print(f'{len(keys)} subtitle keys in {os.path.basename(log)}')
    ids = {}
    for p in streams:
        for r in csv.DictReader(open(p)):
            ids.setdefault(int(r['stream_id'], 16), (os.path.dirname(p), int(r['awc_off']), float(r['seconds'])))
    if streams:
        print(f'{len(ids)} sound ids in the index')

    print('\n1. strings that hash to a subtitle key')
    strings = [l.rstrip('\n').split(',', 4) for l in open(csv_path, encoding='utf-8', errors='replace') if l.startswith('S,')]
    found = 0
    for _, t, rva, k, s in strings:
        if joaat(s) in keys:
            found += 1
            print(f'  {float(t) / 1000:8.1f}s native +{rva} arg {k}: "{s}" -> {keys[joaat(s)]!r}')
    print(f'  {found} of {len(strings)} strings')

    binp = csv_path[:-4] + '.bin'
    if not os.path.exists(binp):
        return
    freq = 1e7
    for l in open(csv_path, encoding='utf-8', errors='replace'):
        if l.startswith('#qpc_freq,'):
            freq = float(l.split(',')[1])
    print('\n2. calls with a subtitle key in an argument or the return value')
    per = collections.defaultdict(list)
    rec = struct.Struct('<qII5QQ')
    n = 0
    with open(binp, 'rb') as f:
        while True:
            b = f.read(rec.size)
            if len(b) < rec.size:
                break
            q, rva, tid, *rest = rec.unpack(b)
            a, ret = rest[:5], rest[5]
            n += 1
            for i, v in enumerate(list(a) + [ret]):
                if v & 0xffffffff in keys and (v >> 32 == 0 or v >> 32 == 0xffffffff):
                    per[(rva, i)].append((q / freq, a, ret, v & 0xffffffff))
    print(f'  {n} calls recorded')
    for (rva, i), calls in sorted(per.items(), key=lambda kv: -len(set(c[3] for c in kv[1]))):
        where = 'return value' if i == 5 else f'arg {i}'
        print(f'  native +{rva:x}, {where}: {len(calls)} calls, {len(set(c[3] for c in calls))} distinct keys')
        for t, a, ret, k in calls[:12]:
            others = []
            for j, v in enumerate(list(a) + [ret]):
                if j == i:
                    continue
                hit = ids.get(v & 0x1fffffff) if ids and v and v >> 32 == 0 else None
                others.append(f'{v:x}' + (f'=sound {hit[1]:#x} {hit[2]:.1f}s' if hit else ''))
            print(f'    {t:8.2f}s {k:08x} {keys[k][:50]!r}  others: {" ".join(others)}')


if __name__ == '__main__':
    main(sys.argv[1:])
