"""Reads a RAGE string table (decompressed '0DRP' resource): subtitles, texts, UI strings.

Usage: python -I strtbl.py <resource.bin> [output.tsv]
TSV columns: index, label hash (hex), offset in the string blob, flags, text. Layout in docs/FORMATS.md.
"""
import struct, sys

T_ENTRIES, T_MAP, T_BLOB = 0xa8478889, 0x101, 0x10
VBASE = 0x50000000


def parse(d):
    p = lambda o: struct.unpack_from('<Q', d, o)[0] - VBASE
    assert d[0x10:0x14] == b'0DRP', 'not a 0DRP resource'
    desc = {}
    for i in range(struct.unpack_from('<I', d, 0x48)[0]):
        h, sz, ptr = struct.unpack_from('<IIQ', d, p(0x38) + 16 * i)
        desc[h] = (ptr - VBASE, sz)
    if not all(k in desc for k in (T_ENTRIES, T_MAP, T_BLOB)):
        raise ValueError('not a string table')
    eo, es = desc[T_ENTRIES]
    mo, ms = desc[T_MAP]
    bo, _ = desc[T_BLOB]
    entries = []
    for i in range(es // 16):
        rt, packed = struct.unpack_from('<QQ', d, eo + 16 * i)
        off, flags = packed >> 20, packed & 0xFFFFF
        end = d.index(b'\0', bo + off)
        entries.append({'index': i, 'off': off, 'flags': flags, 'rt': rt,
                        'text': d[bo + off:end].decode('utf-8', 'replace'), 'hash': None})
    for g in range(ms // 0x110):
        go = mo + g * 0x110
        ctrl = d[go:go + 16]
        for s in range(16):
            if ctrl[s] & 0x80:
                continue
            h, _, packed = struct.unpack_from('<IIQ', d, go + 16 + 16 * s)
            entries[packed >> 24]['hash'] = h
            entries[packed >> 24]['slot'] = (g, s, packed)
    return {'desc': desc, 'entries': entries}


if __name__ == '__main__':
    t = parse(open(sys.argv[1], 'rb').read())
    out = open(sys.argv[2], 'w', encoding='utf-8') if len(sys.argv) > 2 else sys.stdout
    for e in t['entries']:
        h = f"{e['hash']:08x}" if e['hash'] is not None else '????????'
        out.write(f"{e['index']}\t{h}\t{e['off']}\t{e['flags']:#x}\t{e['text']}\n")
