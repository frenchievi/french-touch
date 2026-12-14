"""Sample-exact decoding of a multi-track streamed AWC bank.

Each block is decoded with a fresh decoder, its first `skip` samples (overlap with the previous
block) are dropped, then everything is joined and cut to the declared length.

Usage: python -I streamed_exact.py <bank.awc> <output dir> [--check]
"""
import os, struct, subprocess, sys, tempfile, wave
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from awc import parse
from awc_extract import opus_packets, write_ogg_opus


def decode_packets(packets, channels=1):
    """Decodes 48 kHz Opus packets with a fresh decoder and no pre-skip; returns int16."""
    fd, path = tempfile.mkstemp(suffix='.opus')
    os.close(fd)
    try:
        write_ogg_opus(path, packets, channels, 48000, len(packets) * 960, preskip=0)
        raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-f', 's16le', '-ac', str(channels), '-'],
                             check=True, capture_output=True).stdout
    finally:
        os.remove(path)
    return np.frombuffer(raw, dtype=np.int16)


def read_layout(d, o=0):
    a = parse(d, o)
    tags = {t[0]: t for _, tl in a['streams'] for t in tl if t[0] in (0x48, 0x55)}
    p48 = o + tags[0x48][2]
    nblk, bsz, ntr = struct.unpack_from('<III', d, p48)
    tracks = [dict(zip(('id', 'samples', 'headroom', 'rate', 'codec', 'channels'), struct.unpack_from('<IIHHBB', d, p48 + 12 + 16 * k)))
              for k in range(ntr)]
    blocks = []
    for b in range(nblk):
        p = o + tags[0x55][2] + b * bsz
        hdr = [struct.unpack_from('<6I', d, p + 24 * k) for k in range(ntr)]
        q = (24 * ntr + sum(4 * h[1] for h in hdr) + 2047) // 2048 * 2048
        per = []
        for h in hdr:
            per.append(dict(pages=h[1], skip=h[2], samples=h[3], data=p + q))
            q += h[1] * 2048
        blocks.append(per)
    return dict(n_blocks=nblk, block_size=bsz, tracks=tracks, blocks=blocks, data_off=o + tags[0x55][2], p48=p48)


def decode_track(d, lay, k, check=False):
    """With check, measures how the skipped head of each block lines up with the previous block's tail."""
    parts, report, prev_full = [], [], None
    for b, per in enumerate(lay['blocks']):
        blk = per[k]
        pcm = decode_packets(opus_packets(d, blk['data'], blk['pages'] * 2048))
        if check and prev_full is not None and blk['skip'] >= 4800:
            ov = pcm[2400:min(blk['skip'], 2400 + 9600)].astype(np.float64)
            tail = prev_full[-(blk['skip'] + 4000):].astype(np.float64)
            expected = 4000 + 2400
            cand = range(max(0, expected - 2000), min(len(tail) - len(ov), expected + 2000) + 1)
            best = max(cand, key=lambda s: float(np.dot(tail[s:s + len(ov)], ov)))
            err = np.abs(tail[best:best + len(ov)] - ov).max() if len(ov) else 0
            report.append((b, best - expected, int(err)))
        prev_full = np.concatenate(parts + [pcm[blk['skip']:]]) if check else None
        parts.append(pcm[blk['skip']:])
    return np.concatenate(parts)[:lay['tracks'][k]['samples']], report


def write_wav(path, pcm, rate=48000):
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())


def extract_bank(d, outdir, check=False):
    """Decodes every track of a bank (bytes) to <outdir>/t<k>_<id>.wav; returns the paths."""
    os.makedirs(outdir, exist_ok=True)
    lay = read_layout(d)
    paths = []
    for k, t in enumerate(lay['tracks']):
        pcm, rep = decode_track(d, lay, k, check=check and k in (0, 3))
        path = os.path.join(outdir, f't{k}_{t["id"]:08x}.wav')
        write_wav(path, pcm)
        paths.append(path)
        msg = f'track {k}: {len(pcm)} samples ({len(pcm) / 48000:.3f}s)'
        if rep:
            msg += f'  block joins (block, shift, max diff): {rep[:6]}'
        print(msg, flush=True)
    return paths


def extract_all(src, outdir, check=False):
    return extract_bank(open(src, 'rb').read(), outdir, check)


if __name__ == '__main__':
    extract_all(sys.argv[1], sys.argv[2], check='--check' in sys.argv)
