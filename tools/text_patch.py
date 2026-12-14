"""Replaces lines in a zlib-compressed RAGE string table (subtitles) and writes a .ftp patch.

Usage: python -I text_patch.py <edits.json> <output.ftp> --game <game folder> --rpf pack/story000/story000.rpf
                                --off 0x35a131010 --size 3168 [--crc <crc32>] [--block <local copy>]

  edits       subtitles.txt ("<code> = <text>" per line) or .json ({"<code>": "text"}, or {"__upper__": true}
              for a visual test); codes are the label hashes listed by strtbl.py

The block is read from the game (read-only) or from --block. The edited table is recompressed to the original
size (padded with standard empty deflate blocks), and the patch stores it XORed with the original block, so it
is useless without the player's own files. --res also writes the edited table, for checking.

Constraints: the table keeps its size (the string blob may grow up to the next region), and the stream must
fit the original compressed size (Zopfli deflate). Lines that do not fit in the string blob go to the empty
slots of the hash map, which lookups never read.
"""
import json, os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from strtbl import parse, T_BLOB, T_ENTRIES, T_MAP, VBASE



class Bits:
    def __init__(s, b):
        s.b, s.p = b, 0

    def get(s, n):
        v = 0
        for i in range(n):
            v |= ((s.b[s.p >> 3] >> (s.p & 7)) & 1) << i
            s.p += 1
        return v


def _huff(lengths):
    tbl, bl = {}, [0] * 16
    for l in lengths:
        if l:
            bl[l] += 1
    nxt, c = [0] * 16, 0
    for b in range(1, 16):
        c = (c + bl[b - 1]) << 1
        nxt[b] = c
    for sym, l in enumerate(lengths):
        if l:
            tbl[(l, nxt[l])] = sym
            nxt[l] += 1
    return tbl


def _sym(bs, t):
    code = l = 0
    while True:
        code = (code << 1) | bs.get(1)
        l += 1
        if (l, code) in t:
            return t[(l, code)]
        if l > 15:
            raise ValueError('invalid Huffman code')


LB = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258]
LE = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0]
DB = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
      6145, 8193, 12289, 16385, 24577]
DE = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13]


def inflate_raw(raw):
    """Raw deflate decoder. Returns (data, bit position of the last block header, bit position after it)."""
    bs, out = Bits(raw), bytearray()
    while True:
        hdr = bs.p
        final, typ = bs.get(1), bs.get(2)
        if typ == 0:
            bs.p = (bs.p + 7) & ~7
            n = bs.get(16)
            bs.get(16)
            out += raw[bs.p >> 3:(bs.p >> 3) + n]
            bs.p += 8 * n
        else:
            if typ == 1:
                lt, dt = _huff([8] * 144 + [9] * 112 + [7] * 24 + [8] * 8), _huff([5] * 30)
            else:
                hl, hd, hc = bs.get(5) + 257, bs.get(5) + 1, bs.get(4) + 4
                order = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]
                cl = [0] * 19
                for i in range(hc):
                    cl[order[i]] = bs.get(3)
                ct, ls = _huff(cl), []
                while len(ls) < hl + hd:
                    s = _sym(bs, ct)
                    if s < 16:
                        ls.append(s)
                    elif s == 16:
                        ls += [ls[-1]] * (3 + bs.get(2))
                    elif s == 17:
                        ls += [0] * (3 + bs.get(3))
                    else:
                        ls += [0] * (11 + bs.get(7))
                lt, dt = _huff(ls[:hl]), _huff(ls[hl:])
            while True:
                s = _sym(bs, lt)
                if s < 256:
                    out.append(s)
                elif s == 256:
                    break
                else:
                    s -= 257
                    n = LB[s] + bs.get(LE[s])
                    dc = _sym(bs, dt)
                    dist = DB[dc] + bs.get(DE[dc])
                    for _ in range(n):
                        out.append(out[-dist])
        if final:
            return bytes(out), hdr, bs.p


class BitWriter:
    def __init__(s, b, nbits):
        s.b, s.p = bytearray(b[:(nbits + 7) >> 3]), nbits

    def put(s, v, n):
        for i in range(n):
            if (s.p >> 3) >= len(s.b):
                s.b.append(0)
            if (v >> i) & 1:
                s.b[s.p >> 3] |= 1 << (s.p & 7)
            else:
                s.b[s.p >> 3] &= ~(1 << (s.p & 7)) & 0xFF
            s.p += 1

    def align(s):
        s.p = (s.p + 7) & ~7


def _pad_bits(end, n_fixed, n_stored):
    p = end + 10 * n_fixed
    for _ in range(n_stored):
        p = ((p + 3 + 7) & ~7) + 32
    return (p + 10 + 7) & ~7


def zlib_exact(raw, data, target):
    """Wraps a raw deflate stream as zlib of exactly `target` bytes: the last block loses its final flag,
    then empty fixed blocks (10 bits) and empty stored blocks (align + 32 bits) and an empty final block
    follow. Returns None when no combination lands on the exact size."""
    dec, last_hdr, end = inflate_raw(raw)
    assert dec == data
    want = (target - 6) * 8
    for n_fixed in range(8):
        for n_stored in range(target // 5 + 2):
            bits = _pad_bits(end, n_fixed, n_stored)
            if bits > want:
                break
            if bits != want:
                continue
            w = BitWriter(raw, end)
            w.p = last_hdr
            w.put(0, 1)
            w.p = end
            for _ in range(n_fixed):
                w.put(0, 1); w.put(1, 2); w.put(0, 7)
            for _ in range(n_stored):
                w.put(0, 1); w.put(0, 2); w.align(); w.put(0, 16); w.put(0xFFFF, 16)
            w.put(1, 1); w.put(1, 2); w.put(0, 7)
            w.align()
            out = b'\x78\xda' + bytes(w.b[:w.p >> 3]) + struct.pack('>I', zlib.adler32(data))
            assert len(out) == target and zlib.decompress(out) == data
            return out
    return None


def deflate(data, iterations=15, split=True):
    """Strong deflate (Zopfli); returns the raw deflate stream."""
    import zopfli.zlib
    return zopfli.zlib.compress(data, numiterations=iterations, blocksplitting=split)[2:-4]


def upper_keep_markup(s):
    """Upper-cases text outside ~...~ tags, only where the UTF-8 length stays the same."""
    out, inside = [], False
    for ch in s:
        if ch == '~':
            inside = not inside
            out.append(ch)
            continue
        u = ch if inside else ch.upper()
        out.append(u if len(u) == 1 and len(u.encode()) == len(ch.encode()) else ch)
    return ''.join(out)


def free_map_slots(d, t):
    """Runs of empty hash map slots (control byte & 0x80): the lookup never reads them. Returns [(offset, size)]."""
    mo, ms = t['desc'][T_MAP]
    runs = []
    for g in range(ms // 0x110):
        go = mo + g * 0x110
        ctrl, s = d[go:go + 16], 0
        while s < 16:
            if ctrl[s] & 0x80:
                e = s
                while e < 16 and ctrl[e] & 0x80:
                    e += 1
                runs.append((go + 16 + 16 * s, 16 * (e - s)))
                s = e
            else:
                s += 1
    return runs


def rebuild(res, edits, share=None, spill=None):
    """share=None: deduplicate identical strings only if the blob does not fit otherwise.
    spill=None: if it still does not fit, store some strings in the empty slots of the hash map."""
    if share is None:
        for sh, sp in ((False, False), (True, False), (True, True)):
            try:
                return rebuild(res, edits, sh, sp)
            except OverflowError as e:
                err = e
        raise err
    d = bytearray(res)
    t = parse(res)
    bo, _ = t['desc'][T_BLOB]
    eo, _ = t['desc'][T_ENTRIES]
    cap = min(o for o, _ in t['desc'].values() if o > bo) - bo
    known = {e['hash'] for e in t['entries']}
    unknown = [h for h in edits if not h.startswith('__') and int(h, 16) not in known]
    if unknown:
        raise SystemExit(f'hashes not in this table: {unknown}')
    texts, changed = {}, []
    for e in t['entries']:
        txt = upper_keep_markup(e['text']) if edits.get('__upper__') else e['text']
        txt = edits.get(f"{e['hash']:08x}", txt)
        if txt != e['text']:
            changed.append((f"{e['hash']:08x}", e['text'], txt))
        texts[e['index']] = txt
    enc = {i: texts[i].encode('utf-8') + b'\0' for i in texts}
    uniq = list(dict.fromkeys(enc[i] for i in sorted(enc))) if share else [enc[i] for i in sorted(enc)]
    spilled, placed = {}, {}
    if spill:
        need = sum(map(len, uniq)) - cap
        runs = [[o, n] for o, n in free_map_slots(d, t)]
        # the longest strings first, each into the run with the most room left, until the blob fits
        for b in sorted(set(uniq), key=len, reverse=True):
            if need <= 0:
                break
            r = max(runs, key=lambda x: x[1])
            if r[1] < len(b):
                continue
            spilled[b] = r[0] - bo
            d[r[0]:r[0] + len(b)] = b
            r[0] += len(b)
            r[1] -= len(b)
            need -= len(b) * (uniq.count(b) if not share else 1)
    blob = bytearray()
    for b in uniq:
        if b in spilled or (share and b in placed):
            continue
        placed[b] = len(blob)
        blob += b
    if len(blob) > cap:
        raise OverflowError(f'string blob too long: {len(blob)} bytes for {cap} available ({len(blob) - cap} over)')
    if spilled:
        print(f'{len(spilled)} strings stored in empty hash map slots ({sum(map(len, spilled))} bytes)')
    offs = {i: spilled.get(enc[i], placed.get(enc[i])) for i in enc}
    if not share:
        pos = 0
        for i in sorted(enc):
            if enc[i] not in spilled:
                offs[i] = pos
                pos += len(enc[i])
    d[bo:bo + cap] = bytes(blob) + bytes(cap - len(blob))
    for e in t['entries']:
        struct.pack_into('<Q', d, eo + 16 * e['index'] + 8, (offs[e['index']] << 20) | e['flags'])
    da = struct.unpack_from('<Q', d, 0x38)[0] - VBASE
    for i in range(struct.unpack_from('<I', d, 0x48)[0]):
        if struct.unpack_from('<I', d, da + 16 * i)[0] == T_BLOB:
            struct.pack_into('<I', d, da + 16 * i + 4, len(blob))
    chk = parse(bytes(d))
    assert [e['text'] for e in chk['entries']] == [texts[i] for i in range(len(texts))]
    assert [e['hash'] for e in chk['entries']] == [e['hash'] for e in t['entries']]
    return bytes(d), changed, (len(blob), cap)


def write_ftp(path, rpf, off, orig, new):
    """FTPATCH1 with a copied common prefix and suffix and an XOR op for the bytes in between."""
    pre = next((i for i in range(len(orig)) if orig[i] != new[i]), len(orig))
    suf = next((i for i in range(len(orig) - pre) if orig[-1 - i] != new[-1 - i]), len(orig) - pre)
    ops = b''
    if pre:
        ops += struct.pack('<BII', 1, pre, 0)
    mid = len(orig) - pre - suf
    if mid:
        ops += struct.pack('<BII', 4, mid, pre) + bytes(x ^ y for x, y in zip(orig[pre:pre + mid], new[pre:pre + mid]))
    if suf:
        ops += struct.pack('<BII', 1, suf, len(orig) - suf)
    nops = (pre > 0) + (mid > 0) + (suf > 0)
    name = rpf.encode('utf-8')
    hdr = b'FTPATCH1' + struct.pack('<QQIII', off, len(orig), zlib.crc32(orig), zlib.crc32(new), nops)
    open(path, 'wb').write(hdr + struct.pack('<H', len(name)) + name + ops)


def build(comp, edits, rpf_name, off, out_path, res_path=None):
    """comp: the original compressed block. Writes the patch (and the edited table to res_path); returns the new block."""
    z = zlib.decompressobj()
    res = z.decompress(comp)
    assert z.eof and not z.unused_data, 'the block must be one complete zlib stream'
    try:
        new_res, changed, (bl, cap) = rebuild(res, edits)
    except OverflowError as e:
        raise SystemExit(str(e))
    print(f'{len(changed)} lines changed; string blob {bl} / {cap} bytes; table {len(new_res)} bytes (unchanged)')
    for h, o, n in changed[:5]:
        print(f'  {h}: {o!r}\n          -> {n!r}')
    # some exact sizes cannot be reached from a given stream (10-bit steps), so try a few encoder settings
    blk, best = None, None
    for it, split in ((15, True), (30, True), (15, False), (60, True), (5, True), (100, True), (30, False)):
        raw = deflate(new_res, it, split)
        best = min(best or len(raw), len(raw))
        blk = zlib_exact(raw, new_res, len(comp))
        if blk is not None:
            break
    if blk is None:
        raise SystemExit(f'recompressed: at best {best + 6} bytes for {len(comp)} available' +
                         (' (too large)' if best + 6 > len(comp) else ' (exact size not reachable)'))
    print(f'recompressed: deflate {len(raw)} bytes, padded to {len(blk)} bytes')
    if res_path:
        open(res_path, 'wb').write(new_res)
    write_ftp(out_path, rpf_name, off, comp, blk)
    print(f'wrote {out_path}')
    return blk


def load_edits(path):
    """.json: {"code": "text"}; any other file: one "code = text" per line, # starts a comment line."""
    if path.endswith('.json'):
        return json.load(open(path, encoding='utf-8'))
    edits = {}
    for n, line in enumerate(open(path, encoding='utf-8-sig'), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        code, sep, text = line.partition('=')
        if not sep or len(code.strip()) != 8:
            raise SystemExit(f'{path}:{n}: expected "<code> = <text>"')
        edits[code.strip().lower()] = text.strip()
    return edits


def read_block(game, rpf, off, size, crc=None):
    with open(os.path.join(game, rpf), 'rb') as f:
        f.seek(off)
        comp = f.read(size)
    if len(comp) != size or (crc and f'{zlib.crc32(comp):08x}' != crc.lower()):
        raise SystemExit(f'unexpected block (crc {zlib.crc32(comp):08x}): different game version or language?')
    return comp


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('edits')
    ap.add_argument('out')
    ap.add_argument('--game')
    ap.add_argument('--block')
    ap.add_argument('--rpf', required=True)
    ap.add_argument('--off', required=True, type=lambda v: int(v, 0))
    ap.add_argument('--size', type=int)
    ap.add_argument('--crc')
    ap.add_argument('--res')
    a = ap.parse_args()
    comp = open(a.block, 'rb').read() if a.block else read_block(a.game, a.rpf, a.off, a.size, a.crc)
    edits = load_edits(a.edits)
    build(comp, edits, os.path.basename(a.rpf), a.off, a.out, a.res)


if __name__ == '__main__':
    main()
