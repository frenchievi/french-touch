"""AWC ('ADAT') bank parser. Layout documented in docs/FORMATS.md.

Usage: python -I awc.py <file> <bank offset>   (lists the chunks of one bank)
"""
import struct

NAMES = {0x55: 'data', 0x76: 'format', 0x48: 'streamformat', 0x36: 'peaks', 0xA3: 'blockstarts',
         0x5C: 'anim', 0xBD: 'markers', 0xB2: 'facial'}


def parse(d, o):
    magic, ver, flags, n, hsize = struct.unpack_from('<IHHII', d, o)
    assert magic == 0x54414441, 'not an ADAT bank'
    pos = o + 16
    if flags & 0x40:
        pos += 4
    if flags & 0x1:
        pos += 2 * n
    extra = []
    if flags & 0x20:
        extra = list(struct.unpack_from(f'<{n + 1}I', d, pos))
        pos += 4 * (n + 1)
    infos = struct.unpack_from(f'<{n}I', d, pos)
    pos += 4 * n
    streams = []
    for v in infos:
        tags = []
        for _ in range(v >> 29):
            t, = struct.unpack_from('<Q', d, pos)
            pos += 8
            tags.append((t >> 56, (t >> 28) & 0x0FFFFFFF, t & 0x0FFFFFFF))
        streams.append((v & 0x1FFFFFFF, tags))
    return dict(off=o, ver=ver, flags=flags, n=n, hsize=hsize, extra=extra, streams=streams, end=pos)


if __name__ == '__main__':
    import sys
    d = open(sys.argv[1], 'rb').read()
    o = int(sys.argv[2], 0)
    a = parse(d, o)
    print(f"flags={a['flags']:#x} streams={a['n']} header_size={a['hsize']:#x}")
    for sid, tags in a['streams']:
        print(f'stream {sid:#010x}')
        for typ, size, off in tags:
            print(f"   {typ:#04x} {NAMES.get(typ, ''):12} size={size:9} off={off:#9x}  {d[o + off:o + off + min(size, 32)].hex(' ')}")
