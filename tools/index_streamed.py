"""Describes the streamed banks (chunk 0x48) of an index made by index_audio.py: tracks, durations, codecs.

Usage: python -I index_streamed.py <copy of audio.rpf> <index dir>     (writes streamed.csv in the index dir)
"""
import collections, csv, mmap, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse


def main(src, idx):
    f = open(src, 'rb')
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    out = csv.writer(open(os.path.join(idx, 'streamed.csv'), 'w', newline=''))
    out.writerow(['awc_off', 'n_blocks', 'block_size', 'n_tracks', 'seconds', 'track_ids', 'track_channels', 'codecs', 'has_markers', 'bank_size'])
    shape, dur = collections.Counter(), collections.defaultdict(float)
    for r in csv.DictReader(open(os.path.join(idx, 'banks.csv'))):
        if '48' not in r['tagset'].split('.'):
            continue
        o = int(r['awc_off'])
        a = parse(mm, o)
        t48 = [t for _, tags in a['streams'] for t in tags if t[0] == 0x48][0]
        b = mm[o + t48[2]:o + t48[2] + t48[1]]
        nblk, bsz, ntr = struct.unpack_from('<III', b, 0)
        tr = [struct.unpack_from('<IIHHBBH', b, 12 + 16 * k) for k in range(ntr)]
        secs = max(t[1] / t[3] for t in tr) if tr else 0
        markers = any(t[0] == 0xBD for _, tags in a['streams'] for t in tags)
        out.writerow([o, nblk, bsz, ntr, f'{secs:.2f}', '.'.join(f'{t[0]:08x}' for t in tr), '.'.join(str(t[5]) for t in tr),
                      '.'.join(sorted({f'{t[4]:02x}' for t in tr})), int(markers), r['bank_size']])
        key = (ntr, '+'.join(str(t[5]) for t in tr) if ntr <= 4 else f'{ntr} tracks')
        shape[key] += 1
        dur[key] += secs
    print('shape (tracks, channels)            banks    hours   avg(s)')
    for k, v in shape.most_common(25):
        print(f'{str(k):34} {v:6} {dur[k] / 3600:8.1f} {dur[k] / v:8.1f}')


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
