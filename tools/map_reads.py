"""Maps an iospy read log of an archive (audio.rpf, story000.rpf...) to the banks and streams of an index made by
index_audio.py. The archive is the one whose file name matches the copy given.

Usage: python -I map_reads.py <iospy log> <copy of the archive> <index dir> <output dir> [--extract]
Writes hits.csv (one sound per row, in order of first read); --extract also writes numbered .wav files.
The time column reads "mm:ss.mmm segN", N being the number of F8 marks already passed.
"""
import bisect, csv, mmap, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse


def load_iospy(path, archive='audio.rpf'):
    """Returns (reads of `archive` as (t_ms, offset, length), F8 marks, per-archive summary)."""
    files, reads, marks, per_file = {}, [], [], {}
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.strip()
        if line.startswith('#file,'):
            _, idx, p = line.split(',', 2)
            files[idx] = p.replace('\\\\?\\', '')
        elif line.startswith('MARK,'):
            _, t, n = line.split(',')
            marks.append((float(t), int(n)))
        elif line and line[0].isdigit():
            t, idx, off, ln, _tid = line.split(',')
            name = os.path.basename(files.get(idx, '?')).lower()
            pf = per_file.setdefault(name, [0, 0, float(t), float(t)])
            pf[0] += 1
            pf[1] += int(ln)
            pf[3] = float(t)
            if name == archive:
                reads.append((float(t), int(off), int(ln)))
    return reads, marks, per_file


def fmt_t(ms):
    s = ms / 1000
    return f'{int(s // 60):02d}:{s % 60:06.3f}'


def bank_kind(tagset):
    tags = tagset.split('.')
    return 'streamed' if '48' in tags else 'dialogue' if '5c' in tags else 'sfx'


def main(log, rpf, idx, out, do_extract):
    os.makedirs(out, exist_ok=True)
    archive = os.path.basename(rpf).lower()
    reads, marks, per_file = load_iospy(log, archive)
    print('Reads per archive (count, MiB, first -> last):')
    for name, (n, b, t0, t1) in sorted(per_file.items(), key=lambda x: -x[1][1]):
        print(f'  {name:32} {n:8} {b / 2**20:10.1f} MiB  {fmt_t(t0)} -> {fmt_t(t1)}')
    print('F8 marks:', ', '.join(f'#{n} at {fmt_t(t)}' for t, n in marks) or 'none')
    seg = lambda t: sum(1 for mt, _ in marks if mt <= t)

    banks = sorted((int(r['awc_off']), int(r['bank_size']), r['tagset']) for r in csv.DictReader(open(os.path.join(idx, 'banks.csv'))))
    starts = [b[0] for b in banks]
    f = open(rpf, 'rb')
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    parsed, seen, hits, unmapped = {}, set(), [], 0
    for t_ms, off, ln in reads:
        t = f'{fmt_t(t_ms)} seg{seg(t_ms)}'
        end = off + ln
        k = bisect.bisect_right(starts, end - 1) - 1
        mapped = False
        while k >= 0 and banks[k][0] + banks[k][1] > off:
            bo, bs, tagset = banks[k]
            kind = bank_kind(tagset)
            if kind == 'streamed':
                if (bo, None) not in seen:
                    seen.add((bo, None))
                    hits.append((t, bo, kind, '', '', '', bs))
                mapped = True
            else:
                parsed.setdefault(bo, parse(mm, bo))
                for sid, tags in parsed[bo]['streams']:
                    tg = {x[0]: x for x in tags}
                    if 0x55 not in tg:
                        continue
                    _, sz, so = tg[0x55]
                    if bo + so < end and bo + so + sz > off:
                        mapped = True
                        if (bo, sid) not in seen:
                            seen.add((bo, sid))
                            secs = ''
                            if 0x76 in tg:
                                fo = bo + tg[0x76][2]
                                smp, = struct.unpack_from('<I', mm, fo)
                                rate, = struct.unpack_from('<H', mm, fo + 8)
                                secs = f'{smp / rate:.2f}' if rate else ''
                            hits.append((t, bo, kind, f'{sid:08x}', secs, len(parsed[bo]['streams']), bs))
            k -= 1
        unmapped += not mapped
    print(f'{len(reads)} reads of {archive}')
    with open(os.path.join(out, 'hits.csv'), 'w', newline='') as h:
        w = csv.writer(h)
        w.writerow(['n', 'time', 'awc_off', 'kind', 'stream_id', 'seconds', 'bank_streams'])
        for n, x in enumerate(hits, 1):
            w.writerow([n, *x[:6]])
    kinds = {}
    for x in hits:
        kinds[x[2]] = kinds.get(x[2], 0) + 1
    print(f'distinct sounds: {kinds}  reads outside any bank (headers, tables): {unmapped}')
    if do_extract:
        from awc_extract import extract_one
        from streamed_exact import extract_bank
        for n, (t, bo, kind, sid, secs, _, bs) in enumerate(hits, 1):
            if kind == 'dialogue':
                extract_one(mm, bo, int(sid, 16), os.path.join(out, f'{n:04d}_dialogue_{sid}'))
            elif kind == 'streamed':
                extract_bank(mm[bo:bo + bs], os.path.join(out, f'{n:04d}_streamed_{bo:#x}'))


if __name__ == '__main__':
    a = [x for x in sys.argv[1:] if not x.startswith('--')]
    main(*a[:4], '--extract' in sys.argv)
