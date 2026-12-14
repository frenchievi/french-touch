"""Places a dubbed voice (separated by Demucs, aligned by refine_cuts.py) on the game's voice track.

new_t0 = t0 + mask * (placed_dub * gain - en_voice)
  en_voice  Demucs estimate of the English voice inside t0; the rest of t0 (close SFX) is kept as is
  mask      1 where the dub is placed, 20 ms fades at the edges, 0 elsewhere (original English)
  gain      matches the level of each recording to the English voice (active parts), plus extra_gain_db, then per line
            (line_level, on by default) so every line sits at the level of the English voice around it;
            line_gains [[start s, end s, dB], ...] are applied last, for lines too soft to be heard over the music
  match_tone  (off by default; true or a limit in dB, 9 for true) gives the dub the long-term spectrum of the English
            voice, in third-octave bands, before the line levels; the echo tracks are then computed from a voice with
            the same tone as the original, so a bright recording does not give a bright, ringing echo

The config lists the recordings in "dubs": [{"voice": separated voice, "segments": segments file}, ...]
(or a single "dub_voice" + "segments").
Writes t0_dub.wav, dub_aligned.wav (dub alone at game timing) and stereo previews preview_original/dub.wav.
Usage: python -I place_dub.py <config.json>
"""
import json, os, subprocess, sys, wave
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np

SR = 48000
MONO = 'pan=mono|c0=0.5*c0+0.5*c1'


def channels(path):
    out = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'a:0', '-show_entries', 'stream=channels',
                          '-of', 'csv=p=0', path], capture_output=True, text=True).stdout.strip()
    return int(out or 1)


def load(path, stereo_to_mono=True):
    args = ['ffmpeg', '-v', 'error', '-i', path, '-ar', str(SR)]
    args += ['-af', MONO] if stereo_to_mono and channels(path) == 2 else ['-ac', '1']
    raw = subprocess.run(args + ['-f', 'f32le', '-'], check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=np.float32).astype(np.float64)


def save(path, x):
    # x32768 matches the read scale, so an untouched t0 is written back bit-exact
    pcm = np.clip(np.round(x * 32768), -32768, 32767).astype(np.int16)
    with wave.open(path, 'wb') as w:
        w.setnchannels(1 if pcm.ndim == 1 else pcm.shape[1])
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def active_rms(x, thr_db=-40):
    f = 1024
    n = len(x) // f
    e = np.sqrt((x[:n * f].reshape(n, f) ** 2).mean(1))
    on = e > 10 ** (thr_db / 20)
    return float(np.sqrt((e[on] ** 2).mean())) if on.any() else 0.0


def limit_peaks(x, thr, attack=0.002, release=0.060, where=None):
    """Local limiter: around each group of peaks the gain drops just enough, with a 2 ms cosine ramp
    before and a 60 ms one after. `where` restricts it to a region. Returns (signal, number of groups)."""
    over = np.abs(x) > thr
    if where is not None:
        over &= where
    idx = np.nonzero(over)[0]
    if not len(idx):
        return x, 0
    gain = np.ones(len(x))
    A, R = int(attack * SR), int(release * SR)
    groups = np.split(idx, np.nonzero(np.diff(idx) > A + R)[0] + 1)
    for gr in groups:
        need = float(thr / np.abs(x[gr]).max())
        a, b = gr[0], gr[-1] + 1
        lo, hi = max(0, a - A), min(len(x), b + R)
        curve = np.ones(hi - lo)
        curve[a - lo:b - lo] = need
        up = np.arange(a - lo)[::-1] / max(A, 1)
        curve[:a - lo] = need + (1 - need) * (0.5 - 0.5 * np.cos(np.pi * np.clip(up, 0, 1)))
        dn = np.arange(hi - b) / max(R, 1)
        curve[b - lo:] = need + (1 - need) * (0.5 - 0.5 * np.cos(np.pi * np.clip(dn, 0, 1)))
        gain[lo:hi] = np.minimum(gain[lo:hi], curve)
    return x * gain, len(groups)


def ramp(n, fade):
    m = np.ones(n)
    k = min(fade, n // 2)
    m[:k] = np.linspace(0, 1, k)
    m[n - k:] = np.linspace(1, 0, k)
    return m


def trim_english_edges(mask, en, fade, max_s, thr_db=-55, quiet_s=0.3):
    """Extends the replaced span over English speech that touches a dubbed span but that the recording
    does not cover (a line cut off by a video edit), until the English voice goes quiet, at most max_s."""
    f = SR // 100
    nf = len(en) // f
    loud = np.sqrt((en[:nf * f].reshape(nf, f) ** 2).mean(1)) > 10 ** (thr_db / 20)
    on = mask[:nf * f:f] > 0
    ext, spans = np.zeros(nf, bool), []
    q, lim = int(quiet_s * 100), int(max_s * 100)
    for edge in np.nonzero(on[1:] != on[:-1])[0] + 1:
        step = 1 if on[edge - 1] else -1
        i = edge if step == 1 else edge - 1
        start, quiet = i, 0
        while 0 <= i < nf and not on[i] and abs(i - start) < lim and quiet < q:
            quiet = quiet + 1 if not loud[i] else 0
            i += step
        end = i - step * quiet
        if (end - start) * step > 0:
            a, b = sorted((start, end))
            ext[a:b + 1] = True
            spans.append((a / 100, (b + 1) / 100))
    if not spans:
        return mask, spans
    m = np.repeat(ext, f).astype(float)
    m = np.concatenate([m, np.zeros(len(mask) - len(m))])
    m = np.convolve(m, np.ones(fade) / fade, 'same')
    return np.maximum(mask, np.clip(m * 2, 0, 1)), spans


def level_lines(voice, en, max_up_db=8.0, max_down_db=4.0, thr_db=-40, gap_s=0.3, ctx_s=1.0):
    """Per-line level matching: each dubbed line (speech run, pauses under gap_s merged) gets the level of the
    English voice around it (+-ctx_s), or the median English line level when there is none (a line the
    dub adds). Gains are clamped and crossfaded over 60 ms. Returns (voice, [(start s, gain dB)])."""
    f = SR // 100
    n = len(voice) // f

    def frames(x):
        return np.sqrt((x[:n * f].reshape(n, f) ** 2).mean(1))

    def level(e):
        e = np.sort(e)[len(e) // 2:]
        return 20 * np.log10(np.sqrt((e ** 2).mean()) + 1e-12)
    ev, ee = frames(voice), frames(en[:len(voice)])
    on = ev > 10 ** (thr_db / 20)
    idx = np.nonzero(on)[0]
    if not len(idx):
        return voice, []
    runs = np.split(idx, np.nonzero(np.diff(idx) > gap_s * 100)[0] + 1)
    runs = [(r[0], r[-1] + 1) for r in runs if r[-1] - r[0] >= 15]
    refs = []
    for a, b in runs:
        c = int(ctx_s * 100)
        w = ee[max(0, a - c):b + c]
        refs.append(level(w[w > 10 ** (thr_db / 20)]) if (w > 10 ** (thr_db / 20)).sum() >= 20 else None)
    known = [r for r in refs if r is not None]
    fallback = float(np.median(known)) if known else None
    gains = np.zeros(n)
    out = []
    for (a, b), r in zip(runs, refs):
        r = fallback if r is None else r
        if r is None:
            continue
        g = float(np.clip(r - level(ev[a:b]), -max_down_db, max_up_db))
        gains[a:b] = g
        out.append((a / 100, g))
    centers = [(a + b) / 2 for a, b in runs]
    if len(runs) > 1:
        lab = np.searchsorted((np.array(centers[1:]) + np.array(centers[:-1])) / 2, np.arange(n))
        gains = np.array([gains[int((runs[k][0] + runs[k][1]) / 2)] for k in lab])
    k = 6
    gains = np.convolve(np.pad(gains, k, mode='edge'), np.ones(2 * k + 1) / (2 * k + 1), 'valid')
    curve = np.repeat(10 ** (gains / 20), f)
    curve = np.concatenate([curve, np.full(len(voice) - len(curve), curve[-1])])
    return voice * curve, out


def match_tone(voice, en, zone, max_db=9.0):
    """Filters voice (zero phase) so that its spectrum over zone matches en's; returns the filtered voice and the
    gains per band."""
    nfft = 4096
    def spectrum(x):
        x = x[zone]
        n = len(x) // nfft
        fr = x[:n * nfft].reshape(n, nfft) * np.hanning(nfft)
        return (np.abs(np.fft.rfft(fr, axis=1)) ** 2).mean(0)
    pe, pv = spectrum(en), spectrum(voice)
    f = np.fft.rfftfreq(nfft, 1 / SR)
    centres = 100 * 2 ** (np.arange(0, 22) / 3)                 # 100 Hz .. 12.7 kHz
    gdb = []
    for fc in centres:
        sel = (f >= fc / 2 ** (1 / 6)) & (f < fc * 2 ** (1 / 6))
        gdb.append(10 * np.log10((pe[sel].sum() + 1e-20) / (pv[sel].sum() + 1e-20)))
    gdb = np.convolve(np.pad(np.array(gdb), 2, mode='edge'), np.ones(5) / 5, 'valid')   # about an octave: tone, not voice
    gdb = np.clip(gdb, -max_db, max_db)
    gdb -= np.average(gdb, weights=[pv[(f >= c / 2 ** (1 / 6)) & (f < c * 2 ** (1 / 6))].sum() for c in centres])
    curve = np.interp(np.log2(np.maximum(f, 1)), np.log2(centres), gdb)
    h = np.fft.irfft(10 ** (curve / 20), nfft)
    h = np.roll(h, nfft // 2) * np.hanning(nfft)
    m = 1 << (len(voice) + nfft).bit_length()
    y = np.fft.irfft(np.fft.rfft(voice, m) * np.fft.rfft(h, m), m)[nfft // 2:nfft // 2 + len(voice)]
    y *= active_rms(voice[zone]) / max(active_rms(y[zone]), 1e-9)
    return y, dict(zip(centres.round().astype(int).tolist(), gdb.round(1).tolist()))


def main(cfg):
    c = json.load(open(cfg))
    t0, en = load(c['t0']), load(c['en_voice'])
    n = len(t0)
    en = en[:n]
    dubs = c.get('dubs') or [{'voice': c['dub_voice'], 'segments': c['segments']}]
    end_cap = c.get('game_end_cap')
    voice, mask = np.zeros(n), np.zeros(n)
    fade = int(0.020 * SR)
    gains = []
    for d in dubs:
        dub = load(d['voice'])
        placed, m = np.zeros(n), np.zeros(n)
        for s in json.load(open(d['segments'])):
            gs, ge = int(round(s['game_start'] * SR)), int(round(s['game_end'] * SR))
            if end_cap:
                ge = min(ge, int(end_cap * SR))
            ge = min(ge, n)
            if ge <= gs:
                continue
            rs = gs - int(round(s['offset'] * SR))
            if rs < 0:  # rounding can put a segment that starts the recording one sample before it
                gs, rs = gs - rs, 0
            chunk = dub[rs:rs + (ge - gs)]
            if len(chunk) < ge - gs - SR // 100:
                print(f'warning: recording too short for game {gs / SR:.2f}-{ge / SR:.2f} s '
                      f'({len(chunk) / SR:.2f} of {(ge - gs) / SR:.2f} s placed)')
            placed[gs:gs + len(chunk)] += chunk * ramp(len(chunk), fade)
            m[gs:gs + len(chunk)] = np.maximum(m[gs:gs + len(chunk)], ramp(len(chunk), fade))
        zone = m > 0.5
        g = active_rms(en[zone]) / max(active_rms(placed[zone]), 1e-9) * 10 ** (c.get('extra_gain_db', 0) / 20)
        gains.append(20 * np.log10(g))
        voice += placed * g
        mask = np.maximum(mask, m)
    zone = mask > 0.5
    if c.get('match_tone'):
        mt = c['match_tone']
        voice, bands = match_tone(voice, en, zone, 9.0 if mt is True else float(mt))
        print('tone matched to the English voice (dB per band): ' + ' '.join(f'{k}:{v:+.1f}' for k, v in bands.items()))
    if c.get('line_level', True):
        voice, lines = level_lines(voice, en, c.get('line_level_max_db', 8.0))
        print(f'line levels matched to the English voice: {len(lines)} lines, '
              f'{min(x[1] for x in lines):+.1f} to {max(x[1] for x in lines):+.1f} dB')
    for a, b, db in c.get('line_gains', []):
        r = np.zeros(n)
        r[int(a * SR):int(b * SR)] = 1
        r = np.convolve(r, np.ones(int(0.05 * SR)) / int(0.05 * SR), 'same')
        voice *= 10 ** (db * r / 20)
    out = c['out_dir']
    if c.get('leak_refs'):
        from cancel_leak import cancel
        refs = [sum(load(p)[:n] for p in grp) for grp in c['leak_refs']]
        save(f'{out}/dub_aligned_raw.wav', voice)
        voice, frac = cancel(voice, refs, active=mask)
        print(f'game leak removed from the dub: {frac * 100:.1f}% of its energy')
    mask, trimmed = trim_english_edges(mask, en, fade, c.get('english_edge_max_s', 1.5))
    for a, b in trimmed:
        print(f'English voice also removed at {a:.2f}-{b:.2f} s (line cut off in the recording)')
    new_t0 = t0 + mask * (voice - en)
    new_t0, nfix = limit_peaks(new_t0, 10 ** (-1 / 20), where=mask > 0)
    if nfix:
        print(f'limiter: {nfix} peak groups brought under -1 dBFS')
    print(f'dub gain {", ".join(f"{x:+.1f}" for x in gains)} dB; dubbed span {zone.sum() / SR:.1f} s; '
          f't0_dub peak {20 * np.log10(np.abs(new_t0).max()):.1f} dBFS')
    save(f'{out}/t0_dub.wav', new_t0)
    save(f'{out}/dub_aligned.wav', voice)
    # rough mono previews of the game mix, without audio description
    rest = sum(load(p)[:n] for p in c['others'].values())
    a, b = int(c['preview'][0] * SR), int(c['preview'][1] * SR)

    def mix(v):
        m = np.stack([v + rest] * 2, 1)[a:b]
        return m / max(1.0, np.abs(m).max() / 0.98)
    save(f'{out}/preview_original.wav', mix(t0))
    save(f'{out}/preview_dub.wav', mix(new_t0))


if __name__ == '__main__':
    main(sys.argv[1])
