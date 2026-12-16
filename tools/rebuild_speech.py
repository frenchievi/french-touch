"""Rebuilds a speech bank (one line per stream, Opus) with French lines cut from a scene's placed French voice,
and writes the matching .ftp patch.

Each stream gets its line at the original quality (160-byte CBR packets, 12 per 2048-byte page, 64 kb/s) and
the length it needs. Its data, format, page starts and peaks are rebuilt; lip sync, facial and markers stay
the game's. The level of each line is matched to the English one. A bank that ends up longer than the original
is moved by the DLL (FTPATCH2); one that fits is padded with zeros (FTPATCH1).

Usage: python -I rebuild_speech.py <bank.awc> <output.awc> <voice.wav> <stream id>=<start>:<end> [...]
       [--patch <output.ftp> <archive name.rpf> <bank offset> <archive offset>]
"""
import os, struct, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse
from awc_extract import opus_packets
from place_dub import load, save, SR
from rebuild_streamed import write_patch
import opus_ct as O

PAGE, PER_PAGE, PACKET = 2048, 12, 160
PAD, FADE = int(0.01 * SR), int(0.008 * SR)


def active_rms(x):
    f = x[:len(x) // 480 * 480].reshape(-1, 480)
    e = (f ** 2).mean(1)
    return np.sqrt(e[e > e.max() * 1e-3].mean())


def encode(x):
    """Pages of [u16 size][packet], the page starts (+ the last packet's) and the sample count."""
    D = O.lookahead()
    n = -(-(len(x) + D) // 960)
    pcm = np.zeros(n * 960)
    pcm[:len(x)] = x
    enc = O.Encoder(bitrate=PACKET * 400)
    enc.ctl(O.SET_VBR, 0)
    pk = enc.encode(np.clip(pcm * 32768, -32768, 32767).astype(np.int16), max_bytes=PACKET)
    pages = []
    for i in range(0, len(pk), PER_PAGE):
        cur = b''.join(struct.pack('<H', len(p)) + p for p in pk[i:i + PER_PAGE])
        pages.append(cur + bytes(PAGE - len(cur)))
    starts = [960 * i for i in range(0, len(pk), PER_PAGE)] + [960 * (len(pk) - 1)]
    return b''.join(pages), starts, len(x) + D


def peaks(x, count):
    v = [np.abs(x[(i + 1) * 4096:(i + 2) * 4096]).max() if (i + 1) * 4096 < len(x) else 0 for i in range(count)]
    return struct.pack(f'<{count}H', *[min(int(p * 65535), 52056) for p in v])


def cut_lines(d, voice, spans, out_dir):
    """The French line of each stream, from its span (seconds) in the placed voice, at the English level.
    Written to out_dir/fr_<stream id>.wav; the 16-bit file is what gets encoded."""
    streams = {sid: {t[0]: t for t in tags} for sid, tags in parse(d, 0)['streams']}
    lines = {}
    for sid, (a, b) in spans.items():
        if sid not in streams:
            raise SystemExit(f'stream {sid:08x} is not in the bank')
        t = streams[sid]
        en = O.decode(opus_packets(d, t[0x55][2], t[0x55][1])).astype(float) / 32768
        x = voice[int(a * SR):int(b * SR)].copy()
        x[:FADE] *= np.linspace(0, 1, FADE)
        x[-FADE:] *= np.linspace(1, 0, FADE)
        x = np.concatenate([np.zeros(PAD), x, np.zeros(PAD)])
        g = active_rms(en) / active_rms(x)
        path = os.path.join(out_dir, f'fr_{sid:08x}.wav')
        save(path, x * g)
        lines[sid] = load(path)
        print(f'{sid:08x}: French {len(x) / SR:.2f} s (English {len(en) / SR:.2f} s), gain {20 * np.log10(g):+.1f} dB')
    return lines


def rebuild(d, lines):
    """The new bank and its ops (header data, then data / copies per chunk, in the original chunk order)."""
    a = parse(d, 0)
    regions = sorted(a['streams'], key=lambda s: min(o for _, _, o in s[1]))
    body, newtags, ops = bytearray(), {}, []
    for sid, tags in regions:
        chunk = {}
        if sid in lines:
            t = {x[0]: x for x in tags}
            data, starts, samples = encode(lines[sid])
            fmt = bytearray(d[t[0x76][2]:t[0x76][2] + t[0x76][1]])
            struct.pack_into('<I', fmt, 0, samples)
            struct.pack_into('<I', fmt, 12, samples)
            chunk = {0x55: data, 0x76: bytes(fmt), 0xa3: struct.pack(f'<{len(starts)}I', *starts),
                     0x36: peaks(np.concatenate([np.zeros(O.lookahead()), lines[sid]]), max(samples // 4096 - 1, 1))}
        out = []
        for typ, size, off in sorted(tags, key=lambda x: x[2]):
            c = chunk.get(typ, d[off:off + size])
            out.append((typ, len(c), a['end'] + len(body)))
            ops.append(('data', c) if typ in chunk else ('copy', off, size))
            body += c
        newtags[sid] = {x[0]: x for x in out}
    new = bytearray(d[:a['end']]) + body
    p = a['end'] - 8 * sum(len(x[1]) for x in a['streams'])
    for sid, tags in a['streams']:
        for typ, _, _ in tags:
            _, size, off = newtags[sid][typ]
            if size >= 1 << 28 or off >= 1 << 28:
                raise SystemExit(f'stream {sid:08x}: chunk too large for the bank header')
            struct.pack_into('<Q', new, p, (typ << 56) | (size << 28) | off)
            p += 8
    if len(new) <= len(d):
        ops.append(('zero', len(d) - len(new)))
        new += bytes(len(d) - len(new))
    return bytes(new), [('data', bytes(new[:a['end']]))] + ops


def verify(new, lines):
    """Decodes each new stream and compares it with its line."""
    D = O.lookahead()
    for sid, tags in parse(new, 0)['streams']:
        if sid not in lines:
            continue
        t = {x[0]: x for x in tags}
        pk = opus_packets(new, t[0x55][2], t[0x55][1])
        ref = lines[sid]
        y = O.decode(pk).astype(float)[D:D + len(ref)] / 32768
        snr = 10 * np.log10((ref ** 2).sum() / max(((ref - y) ** 2).sum(), 1e-12))
        print(f'{sid:08x}: {len(pk)} packets of {max(len(p) for p in pk)} bytes, {len(ref) / SR:.2f} s, SNR {snr:.1f} dB')


def main(src, dst, voice_path, spans, patch=None):
    d = open(src, 'rb').read()
    lines = cut_lines(d, load(voice_path), spans, os.path.dirname(os.path.abspath(dst)))
    new, ops = rebuild(d, lines)
    open(dst, 'wb').write(new)
    print(f'bank: {len(new)} bytes (original {len(d)}){", moved by the DLL" if len(new) != len(d) else ""}')
    verify(new, lines)
    if patch:
        write_patch(patch['path'], ops, patch['rpf'], patch['offset'], d, new, patch['archive_offset'])


if __name__ == '__main__':
    args = sys.argv[1:]
    patch = None
    if '--patch' in args:
        i = args.index('--patch')
        patch = dict(path=args[i + 1], rpf=args[i + 2], offset=int(args[i + 3], 0), archive_offset=int(args[i + 4], 0))
        args = args[:i] + args[i + 5:]
    spans = {}
    for s in args[3:]:
        sid, span = s.split('=')
        a, b = span.split(':')
        spans[int(sid, 16)] = (float(a), float(b))
    main(args[0], args[1], args[2], spans, patch)
