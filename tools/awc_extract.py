"""Extracts the Opus streams of an AWC bank to .wav (lossless remux to Ogg, then ffmpeg).

Usage: python -I awc_extract.py <file> <bank offset | all> <output dir> [max streams]
"""
import os, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse

CODEC_OPUS = 0x0B


def _crc_table():
    t = []
    for i in range(256):
        r = i << 24
        for _ in range(8):
            r = ((r << 1) ^ 0x04C11DB7) if r & 0x80000000 else (r << 1)
        t.append(r & 0xFFFFFFFF)
    return t


_CRC = _crc_table()


def _crc(data):
    c = 0
    for b in data:
        c = ((c << 8) ^ _CRC[((c >> 24) ^ b) & 0xFF]) & 0xFFFFFFFF
    return c


def _page(serial, seq, granule, packets, flags):
    lacing = b''.join(b'\xff' * (len(p) // 255) + bytes([len(p) % 255]) for p in packets)
    hdr = struct.pack('<4sBBqIIIB', b'OggS', 0, flags, granule, serial, seq, 0, len(lacing)) + lacing
    body = b''.join(packets)
    return hdr[:22] + struct.pack('<I', _crc(hdr + body)) + hdr[26:] + body


def write_ogg_opus(path, packets, channels, rate, total_samples, preskip=312):
    serial = 0x46525431
    head = b'OpusHead' + struct.pack('<BBHIhB', 1, channels, preskip, rate, 0, 0)
    tags = b'OpusTags' + struct.pack('<I', 12) + b'awc_extract.' + struct.pack('<I', 0)
    out = [_page(serial, 0, 0, [head], 0x02), _page(serial, 1, 0, [tags], 0)]
    seq, gran = 2, 0
    for i in range(0, len(packets), 50):
        chunk = packets[i:i + 50]
        gran += 960 * len(chunk)
        last = i + 50 >= len(packets)
        out.append(_page(serial, seq, min(gran, total_samples + preskip) if last else gran, chunk, 0x04 if last else 0))
        seq += 1
    open(path, 'wb').write(b''.join(out))


def opus_packets(d, base, size):
    """Splits AWC Opus data (2048-byte pages of [u16 size][packet]) into packets."""
    pk = []
    for page in range(0, size, 2048):
        p, end = base + page, base + min(page + 2048, size)
        while p + 2 <= end:
            n, = struct.unpack_from('<H', d, p)
            if n == 0 or n == 0xFFFF or p + 2 + n > end:
                break
            pk.append(d[p + 2:p + 2 + n])
            p += 2 + n
    return pk


def _to_wav(stem, packets, channels, rate, samples):
    write_ogg_opus(stem + '.opus', packets, channels, rate, samples)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', stem + '.opus', stem + '.wav'], check=True)
    os.remove(stem + '.opus')


def _format(d, awc_off, tags):
    fmt = d[awc_off + tags[0x76][2]:awc_off + tags[0x76][2] + 32]
    return struct.unpack_from('<I', fmt, 0)[0], struct.unpack_from('<H', fmt, 8)[0], fmt[28], fmt[29]


def extract_one(d, awc_off, sid, stem):
    """Extracts one stream to <stem>.wav. Returns its duration in seconds, or None."""
    for s, tags in parse(d, awc_off)['streams']:
        if s != sid:
            continue
        t = {x[0]: x for x in tags}
        samples, rate, codec, channels = _format(d, awc_off, t)
        if codec != CODEC_OPUS:
            return None
        _, size, off = t[0x55]
        _to_wav(stem, opus_packets(d, awc_off + off, size), channels, rate, samples)
        return samples / rate
    return None


def extract(d, awc_off, outdir, max_streams=None):
    done = 0
    for sid, tags in parse(d, awc_off)['streams']:
        t = {x[0]: x for x in tags}
        if 0x55 not in t or 0x76 not in t:
            continue
        _, size, off = t[0x55]
        if awc_off + t[0x76][2] + 32 > len(d) or awc_off + off + size > len(d):
            print(f'  {sid:#010x}: outside the available data, skipped')
            continue
        samples, rate, codec, channels = _format(d, awc_off, t)
        if codec != CODEC_OPUS:
            print(f'  {sid:#010x}: codec {codec:#x} not supported')
            continue
        pk = opus_packets(d, awc_off + off, size)
        stem = os.path.join(outdir, f'{awc_off:#x}_{sid:08x}')
        _to_wav(stem, pk, channels, rate, samples)
        print(f'  {sid:#010x}: {samples / rate:6.2f}s {channels}ch {len(pk)} packets -> {os.path.basename(stem)}.wav')
        done += 1
        if max_streams and done >= max_streams:
            break


if __name__ == '__main__':
    src, which, outdir = sys.argv[1:4]
    mx = int(sys.argv[4]) if len(sys.argv) > 4 else None
    os.makedirs(outdir, exist_ok=True)
    d = open(src, 'rb').read()
    if which == 'all':
        offs, i = [], d.find(b'ADAT')
        while i != -1:
            offs.append(i)
            i = d.find(b'ADAT', i + 1)
    else:
        offs = [int(which, 0)]
    for o in offs:
        print(f'bank at {o:#x}')
        extract(d, o, outdir, mx)
