"""Indexes every AWC bank and RPF9 sub-archive of an archive (read-only, mmap).

Usage: python -I index_audio.py <copy of audio.rpf> <output dir>
Writes banks.csv (one row per bank), streams.csv (one row per stream), rpf9.csv and summary.txt.
"""
import csv, mmap, os, struct, sys, time, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse


def plausible(mm, o, size):
    if o + 16 > size:
        return False
    _, ver, flags, n, hsize = struct.unpack_from('<IHHII', mm, o)
    return ver == 1 and (flags >> 8) == 0xFF and 0 < n < 20000 and 16 < hsize < 8_000_000


def main(path, outdir):
    os.makedirs(outdir, exist_ok=True)
    f = open(path, 'rb')
    size = os.fstat(f.fileno()).st_size
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    t0 = time.time()

    rpfs = []
    i = mm.find(b'9FPR')
    while i != -1:
        hdr = struct.unpack_from('<4sIII', mm, i)
        rpfs.append((i, hdr[1], hdr[2], hdr[3], struct.unpack_from('<HHI', mm, i + 0x20)))
        i = mm.find(b'9FPR', i + 4)

    bf = open(os.path.join(outdir, 'banks.csv'), 'w', newline='')
    sf = open(os.path.join(outdir, 'streams.csv'), 'w', newline='')
    bw, sw = csv.writer(bf), csv.writer(sf)
    bw.writerow(['awc_off', 'flags', 'n_streams', 'header_size', 'bank_size', 'total_seconds', 'max_channels', 'codecs', 'tagset'])
    sw.writerow(['awc_off', 'stream_id', 'samples', 'rate', 'seconds', 'channels', 'codec', 'tags'])

    flags_c, codec_c, ch_c, tag_c = (collections.Counter() for _ in range(4))
    n_awc = n_bad = 0
    next_report = 0
    i = mm.find(b'ADAT')
    while i != -1:
        if i >= next_report:
            print(f'  {i / size * 100:5.1f}%  {n_awc} banks  {time.time() - t0:.0f}s', flush=True)
            next_report += size // 20
        try:
            a = parse(mm, i) if plausible(mm, i, size) else None
        except Exception:
            a = None
        if a is None:
            n_bad += 1
            i = mm.find(b'ADAT', i + 4)
            continue
        n_awc += 1
        bank_end, total_s, maxch, codecs, tagset = a['hsize'], 0.0, 0, set(), set()
        for sid, tags in a['streams']:
            tg = {t[0]: t for t in tags}
            for typ, sz, off in tags:
                bank_end = max(bank_end, off + sz)
                tagset.add(typ)
                tag_c[typ] += 1
            smp = rate = ch = codec = 0
            if 0x76 in tg and tg[0x76][1] >= 30:
                fo = i + tg[0x76][2]
                smp, = struct.unpack_from('<I', mm, fo)
                rate, = struct.unpack_from('<H', mm, fo + 8)
                codec, ch = mm[fo + 28], mm[fo + 29]
                codecs.add(codec)
                codec_c[codec] += 1
                ch_c[ch] += 1
            secs = smp / rate if rate else 0
            total_s += secs
            maxch = max(maxch, ch)
            sw.writerow([i, f'{sid:08x}', smp, rate, f'{secs:.3f}', ch, codec, '.'.join(f'{t[0]:02x}' for t in tags)])
        bw.writerow([i, f'{a["flags"]:#x}', a['n'], a['hsize'], bank_end, f'{total_s:.2f}', maxch,
                     '.'.join(f'{c:02x}' for c in sorted(codecs)), '.'.join(f'{t:02x}' for t in sorted(tagset))])
        flags_c[a['flags']] += 1
        i = mm.find(b'ADAT', i + max(16, a['hsize']))

    with open(os.path.join(outdir, 'rpf9.csv'), 'w', newline='') as rf:
        w = csv.writer(rf)
        w.writerow(['off', 'f4', 'f8', 'fC', 'type_u16', 'one_u16', 'count_u32'])
        for o, a4, a8, aC, (ty, one, cnt) in rpfs:
            w.writerow([o, a4, a8, aC, ty, one, cnt])
    summary = [f'file={path} size={size}', f'banks={n_awc} rejected_ADAT_hits={n_bad} rpf9_headers={len(rpfs)}',
               f'flags={ {hex(k): v for k, v in flags_c.items()} }',
               f'codecs={ {hex(k): v for k, v in codec_c.items()} }', f'channels={dict(ch_c)}',
               f'tags={ {hex(k): v for k, v in tag_c.most_common()} }', f'time={time.time() - t0:.0f}s']
    open(os.path.join(outdir, 'summary.txt'), 'w').write('\n'.join(summary) + '\n')
    print('\n'.join(summary))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
