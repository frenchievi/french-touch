"""Details each audio.rpf read of an iospy log: target bank, kind, streams covered. Writes reads_detail.csv next to the log.

Usage: python -I analyse_capture.py <iospy log> <copy of audio.rpf> <index dir> [from_ms] [to_ms]
"""
import bisect, collections, csv, mmap, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse
from map_reads import bank_kind, load_iospy


def main(log, rpf, idx, t_from=0.0, t_to=1e12):
    reads, _, _ = load_iospy(log)
    banks = sorted((int(r['awc_off']), int(r['bank_size']), r['tagset'], int(r['n_streams']))
                   for r in csv.DictReader(open(os.path.join(idx, 'banks.csv'))))
    starts = [b[0] for b in banks]
    fh = open(rpf, 'rb')
    mm = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
    kinds, sizes, rows = collections.Counter(), collections.defaultdict(list), []
    for t, off, ln in reads:
        if not t_from <= t <= t_to:
            continue
        k = bisect.bisect_right(starts, off) - 1
        if k < 0 or off >= banks[k][0] + banks[k][1]:
            kinds['outside'] += 1
            rows.append((t, off, ln, '-', '', 0, 0))
            continue
        bo, _, tagset, ns = banks[k]
        kind = bank_kind(tagset)
        covered = 0
        if kind != 'streamed':
            for _, tags in parse(mm, bo)['streams']:
                d = {x[0]: x for x in tags}
                if 0x55 in d and bo + d[0x55][2] < off + ln and bo + d[0x55][2] + d[0x55][1] > off:
                    covered += 1
        what = 'header' if off == bo else kind
        kinds[what] += 1
        sizes[what].append(ln)
        rows.append((t, off, ln, what, f'{bo:#x}', ns, covered))
    print('reads per kind:', dict(kinds))
    for w, l in sizes.items():
        l.sort()
        print(f'  {w:10} median size {l[len(l) // 2]:>9}  max {l[-1]:>9}')
    w = csv.writer(open(os.path.join(os.path.dirname(os.path.abspath(log)), 'reads_detail.csv'), 'w', newline=''))
    w.writerow(['t_ms', 'offset', 'length', 'kind', 'bank', 'bank_streams', 'streams_covered'])
    w.writerows(rows)


if __name__ == '__main__':
    a = sys.argv[1:]
    main(*a[:3], *(float(v) for v in a[3:5]))
