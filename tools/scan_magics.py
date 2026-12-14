"""Looks for known format signatures in a file and prints a rough entropy profile.

Usage: python -I scan_magics.py <file>
"""
import collections, math, sys

MAGICS = {b'9FPR': 'RPF9', b'ADAT': 'AWC', b'0DRP': 'RAGE resource', b'RIFF': 'RIFF', b'OggS': 'Ogg',
          b'OpusHead': 'OpusHead', b'XMA2': 'XMA2', b'\x28\xb5\x2f\xfd': 'zstd', b'\x78\xda': 'zlib (best)'}


def entropy(b):
    c, n = collections.Counter(b), len(b)
    return -sum(v / n * math.log2(v / n) for v in c.values()) if n else 0


def main(path):
    data = open(path, 'rb').read()
    for m, name in MAGICS.items():
        first, i = [], data.find(m)
        while i != -1 and len(first) < 8:
            first.append(i)
            i = data.find(m, i + 1)
        print(f'{name:14} count={data.count(m):7}  first={[hex(x) for x in first]}')
    print('entropy per 4 MiB block:', [round(entropy(data[o:o + (1 << 20)]), 2) for o in range(0, len(data), 4 << 20)])


if __name__ == '__main__':
    main(sys.argv[1])
