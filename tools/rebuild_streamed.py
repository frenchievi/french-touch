"""Rebuilds a multi-track streamed AWC bank (Opus) with some tracks replaced, keeping the file size
and the block timing unchanged, and optionally writes the matching .ftp patch.

For each block of a replaced track: same packet count, same `samples`, same `skip` overlap and same
start, compensating the encoder lookahead. A block with an overlap (`skip` > 0) is decoded by the game with
a fresh decoder, so it gets a fresh encoder; a block without one is decoded by the game as the continuation
of the previous block (a game capture matches only that), so its encoder goes on from the previous block's. Each page holds the same packets as in the original, so block headers and seek
tables are unchanged (packet sizes are capped to the page budget). Blocks whose audio did not change
keep their original packets.

The page budget follows the original audio: a page where the game track was silent holds many packets in
2048 bytes, down to a few kb/s. The page budget is shared out by what each packet needs (speech, not pauses),
and each page is coded for what its speech packets get, in Opus's speech modes when that is little, instead of
cutting full-band packets to size.

Usage: python -I rebuild_streamed.py <bank.awc> <output.awc> <k=track.wav> [...] [--identity]
       [--patch <output.ftp> <archive name.rpf> <bank offset in the archive>]
"""
import os, struct, sys, wave, zlib
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from streamed_exact import read_layout
from awc_extract import opus_packets
import opus_ct as O

PAGE = 2048
RATES = [64000, 60000, 56000, 52000, 48000, 44000, 40000, 36000, 32000, 28000, 24000]


def pack_pages(packets):
    """Packs [u16 size][packet] records into zero-padded 2048-byte pages.
    Returns (bytes, index of the first packet of each page)."""
    pages, firsts, cur, first = [], [], bytearray(), 0
    for i, p in enumerate(packets):
        if len(cur) + 2 + len(p) > PAGE - 2:  # the game always leaves room for a 0000 terminator
            pages.append(bytes(cur) + bytes(PAGE - len(cur)))
            firsts.append(first)
            cur, first = bytearray(), i
        cur += struct.pack('<H', len(p)) + p
    if cur or not pages:
        pages.append(bytes(cur) + bytes(PAGE - len(cur)))
        firsts.append(first)
    return b''.join(pages), firsts


def pack_pages_as(packets, firsts):
    """Packs the packets into pages that start at the given packet indices (the original layout)."""
    bounds = list(firsts) + [len(packets)]
    pages = []
    for a, b in zip(bounds, bounds[1:]):
        cur = b''.join(struct.pack('<H', len(p)) + p for p in packets[a:b])
        assert len(cur) <= PAGE - 2, (a, b, len(cur))
        pages.append(cur + bytes(PAGE - len(cur)))
    return b''.join(pages)


def page_caps(sizes, firsts, weights=None):
    """Per-packet size caps so that each page of the original layout holds its packets. A page with room gives
    each packet the size the encoder wanted; a page short of room shares its budget in proportion to those
    sizes times `weights`, never above what a packet wanted, the rest going to the others."""
    sizes = np.asarray(sizes, dtype=float)
    weights = np.ones(len(sizes)) if weights is None else np.asarray(weights, dtype=float)
    bounds = list(firsts) + [len(sizes)]
    caps = []
    for a, b in zip(bounds, bounds[1:]):
        want, w = sizes[a:b], weights[a:b]
        budget = PAGE - 2 - 2 * (b - a)
        if want.sum() <= budget:
            c = want.copy()
        else:
            c, free, left = np.zeros(b - a), np.ones(b - a, bool), float(budget)
            for _ in range(8):                      # water-filling
                share = want * w * free
                if not free.any() or share.sum() <= 0:
                    break
                c[free] = share[free] * left / share.sum()
                over = free & (c > want)
                if not over.any():
                    break
                c[over] = want[over]
                free &= ~over
                left = budget - c[~free].sum()
        c = np.maximum(3, np.floor(c)).astype(int)
        while c.sum() > budget:  # the 3-byte floor can push a dense page over
            c[np.argmax(c)] -= 1
        caps += list(c)
    return caps


def loudness_weights(seg, firsts):
    """Per-packet weight from its loudness against its page: speech gets the budget before the quiet ambience
    under it, which costs as much in full-band CELT."""
    fr = seg[:len(seg) // O.FRAME * O.FRAME].astype(np.float64).reshape(-1, O.FRAME)
    rms = np.sqrt((fr ** 2).mean(1)) + 1.0
    out = np.ones(len(rms))
    bounds = list(firsts) + [len(rms)]
    for a, b in zip(bounds, bounds[1:]):
        out[a:b] = np.clip(rms[a:b] / np.median(rms[a:b]), 0.2, 6)
    return out


def packet_rates(caps):
    """Bitrate to code each packet at: what its cap allows, smoothed over its neighbours so that the codec mode
    does not flip at every packet."""
    r = np.asarray(caps, dtype=float) * 8 * 48000 / O.FRAME
    r = np.maximum(r, np.maximum(np.r_[r[1:], r[-1]], np.r_[r[0], r[:-1]]) * 0.8)
    return np.clip(r, 6000, 64000)


def load_wav(p):
    w = wave.open(p)
    assert w.getframerate() == 48000 and w.getnchannels() == 1 and w.getsampwidth() == 2, p
    return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16)


def block_bytes(hdrs, seeks, datas, srcs):
    """srcs[k] is where datas[k] sits in the original bank (copied) or None (new bytes).
    Returns (block bytes, ops [('data', bytes) | ('copy', src, n)])."""
    head = b''.join(struct.pack('<6I', *h) for h in hdrs) + b''.join(struct.pack(f'<{len(s)}I', *s) for s in seeks)
    head += bytes(-len(head) % PAGE)
    ops = [('data', head)] + [('copy', src, len(x)) if src is not None else ('data', x) for x, src in zip(datas, srcs)]
    return head + b''.join(datas), ops


def write_patch(path, ops, rpf_name, target_off, orig, new, archive_off=None):
    """Writes an FTPATCH1 file: only new bytes plus copy ranges from the player's original. When the result
    has another size than the original, an FTPATCH2 file: the DLL moves the entry, listed by the archive
    that starts at archive_off (docs/FORMATS.md)."""
    merged = []
    for op in ops:
        if op[0] == 'data' and not any(op[1]):
            op = ('zero', len(op[1]))
        if merged and merged[-1][0] == op[0] == 'copy' and merged[-1][1] + merged[-1][2] == op[1]:
            merged[-1] = ('copy', merged[-1][1], merged[-1][2] + op[2])
        elif merged and merged[-1][0] == op[0] == 'zero':
            merged[-1] = ('zero', merged[-1][1] + op[1])
        elif merged and merged[-1][0] == op[0] == 'data':
            merged[-1] = ('data', merged[-1][1] + op[1])
        else:
            merged.append(op)
    name = rpf_name.encode('utf-8')
    body = bytearray()
    for op in merged:
        if op[0] == 'copy':
            body += struct.pack('<BII', 1, op[2], op[1])
        elif op[0] == 'data':
            body += struct.pack('<BI', 2, len(op[1])) + op[1]
        else:
            body += struct.pack('<BI', 3, op[1])
    moved = len(new) != len(orig)
    if moved and archive_off is None:
        raise ValueError('the result has another size than the original: the archive offset is needed')
    hdr = b'FTPATCH2' if moved else b'FTPATCH1'
    hdr += struct.pack('<QQIII', target_off, len(orig), zlib.crc32(orig), zlib.crc32(new), len(merged))
    hdr += struct.pack('<H', len(name)) + name
    if moved:
        hdr += struct.pack('<QQ', archive_off, len(new))
    open(path, 'wb').write(hdr + body)
    nd = sum(len(o[1]) for o in merged if o[0] == 'data')
    nc = sum(o[2] for o in merged if o[0] == 'copy')
    print(f'{path}: {len(merged)} ops, {nd} new bytes, {nc} bytes copied from the original')


def main(src, dst, repl, identity=False, patch=None):
    d = open(src, 'rb').read()
    lay = read_layout(d)
    ntr, bsz = len(lay['tracks']), lay['block_size']
    out = bytearray(d[:lay['data_off']])
    all_ops = [('copy', 0, lay['data_off'])]
    news = {k: load_wav(p) for k, p in repl.items()}
    D = O.lookahead()
    report, kept = [], []
    enc_after = {}   # track -> (encoder state at the end of the previous block, next input sample)
    for b, per in enumerate(lay['blocks']):
        p = lay['data_off'] + b * bsz
        cap = min(bsz, len(d) - p)  # the last block is truncated in the file
        hdr0 = [struct.unpack_from('<6I', d, p + 24 * k) for k in range(ntr)]
        q = p + 24 * ntr
        seek0 = []
        for k in range(ntr):
            seek0.append(list(struct.unpack_from(f'<{per[k]["pages"]}I', d, q)))
            q += 4 * per[k]['pages']
        orig = [d[per[k]['data']:per[k]['data'] + per[k]['pages'] * PAGE] for k in range(ntr)]
        start = [seek0[k][0] for k in range(ntr)]
        npk = [len(opus_packets(d, per[k]['data'], per[k]['pages'] * PAGE)) for k in range(ntr)]

        same = set()
        for k in news:
            sk = per[k]['skip']
            ref = O.decode(opus_packets(d, per[k]['data'], per[k]['pages'] * PAGE)).astype(np.int32)[sk:]
            x = news[k][start[k] + sk:start[k] + sk + len(ref)].astype(np.int32)
            ref = ref[:len(x)]
            if not sk:                     # decoded here without the previous block: its first frame differs
                x, ref = x[O.FRAME:], ref[O.FRAME:]
            if len(x) and np.abs(x - ref).max() <= 3:
                same.add(k)
        kept.append(len(same))

        def build(rate_idx, ends):
            hdrs, seeks, datas, srcs = [], [], [], []
            for k in range(ntr):
                if (k in news and k in same) or (k not in news and not identity):
                    hdrs.append(hdr0[k])
                    seeks.append(seek0[k])
                    datas.append(orig[k])
                    srcs.append(per[k]['data'])
                    continue
                h, st = list(hdr0[k]), start[k]
                if k in news:
                    # same packet count and same packets per page as the original, so the header and the
                    # seek table stay identical: at some shot changes the game seeks by page, not by time
                    seg = np.zeros(npk[k] * O.FRAME, dtype=np.int16)
                    part = news[k][st + D:st + D + len(seg)]
                    seg[:len(part)] = part
                    firsts = [(x - st) // O.FRAME for x in seek0[k]]
                    go_on = per[k]['skip'] == 0 and k in enc_after and enc_after[k][1] == st + D
                    base = enc_after[k][0] if go_on else O.Encoder(RATES[rate_idx])
                    # the page budget goes to the packets that need it (speech), not evenly (pauses cost little)
                    free = base.clone().encode(seg, bitrates=np.full(npk[k], RATES[rate_idx]))
                    caps = page_caps([len(p) for p in free], firsts, loudness_weights(seg, firsts))
                    rate = packet_rates(caps)
                    enc = base.clone()
                    pk = enc.encode(seg, caps, bitrates=rate)
                    ends[k] = (enc, st + D + len(seg))
                    hdrs.append(tuple(h))
                    seeks.append(seek0[k])
                    datas.append(pack_pages_as(pk, firsts))
                    srcs.append(None)
                    continue
                pk = opus_packets(d, per[k]['data'], per[k]['pages'] * PAGE)
                data, firsts = pack_pages(pk)
                seeks.append([st + O.FRAME * i for i in firsts])
                h[1] = len(firsts)
                hdrs.append(tuple(h))
                datas.append(data)
                srcs.append(per[k]['data'] if (identity and k not in news) else None)
            return block_bytes(hdrs, seeks, datas, srcs)

        ri = 0
        ends = {}
        blk, ops = build(ri, ends)
        while len(blk) > cap:
            ri += 1
            if ri >= len(RATES):
                raise SystemExit(f'block {b}: cannot fit in {cap} bytes')
            ends = {}
            blk, ops = build(ri, ends)
        enc_after = ends     # a track kept as is in this block leaves the next one a fresh encoder
        report.append((b, RATES[ri] // 1000, cap - len(blk)))
        out += blk + bytes(cap - len(blk))
        all_ops += ops + [('data', bytes(cap - len(blk)))]
    assert len(out) == len(d), (len(out), len(d))
    open(dst, 'wb').write(out)
    if patch:
        write_patch(patch['path'], all_ops, patch['rpf'], patch['offset'], d, bytes(out))
    rates = [r for _, r, _ in report]
    print(f'{dst}: {len(out)} bytes (same size as the original: {len(out) == len(d)}); '
          f'track-blocks kept as is: {sum(kept)}; bitrate per block {min(rates)}-{max(rates)} kb/s; '
          f'lowered blocks {[(b, r) for b, r, _ in report if r < 64]}')


if __name__ == '__main__':
    argv = sys.argv[3:]
    patch = None
    if '--patch' in argv:
        i = argv.index('--patch')
        patch = dict(path=argv[i + 1], rpf=argv[i + 2], offset=int(argv[i + 3], 0))
        del argv[i:i + 4]
    repl = {int(a.split('=', 1)[0]): a.split('=', 1)[1] for a in argv if '=' in a}
    main(sys.argv[1], sys.argv[2], repl, identity='--identity' in argv, patch=patch)
