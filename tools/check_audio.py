"""Compares a scene's rebuilt tracks with the game's and flags what is likely to sound wrong in game.

    python -I tools/check_audio.py scenes/ch01-cs01/scene.json [--work work] [--dub <folder>]

Checks, on each replaced track (the voice and the echo tracks):
  burst    a 100 ms window louder than the loudest window of the game track, by more than BURST_DB
  level    over the dubbed span, in blocks of BLOCK_S seconds: an echo track off the game level by more than LEVEL_DB
  effects  in "echo": "replace" mode (the default), the share of the echo track's non-voice part (Demucs) still in the output,
           outside EFFECTS_RANGE: effects carried by the echo track were lost or doubled
  clip     a sample peak above CLIP_DBFS
and on the mix of all tracks but the audio description, the same burst check.
--dub reads the rebuilt tracks from another folder of the scene's work folder (missing ones from dub/).
"""
import argparse, glob, json, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from place_dub import SR, load

BURST_DB = 3.0
LEVEL_DB = 5.5
BLOCK_S = 10
EFFECTS_RANGE = (0.8, 1.2)
CLIP_DBFS = -0.3
SHORT = SR // 10
LONG = SR // 2


def fit(x, n):
    return np.pad(x[:n], (0, max(0, n - len(x))))


def power(x, w):
    m = len(x) // w
    return (x[:m * w].reshape(m, w) ** 2).mean(1)


def db(p):
    return 10 * np.log10(p + 1e-12)


def spans(mask, w):
    out, start = [], None
    for i, v in enumerate(np.append(mask, False)):
        if v and start is None:
            start = i
        elif not v and start is not None:
            out.append(f'{start * w / SR:.1f}-{i * w / SR:.1f} s')
            start = None
    return out


def bursts(name, old, new, warn):
    po, pn = db(power(old, SHORT)), db(power(new, SHORT))
    top = po.max()
    hot = pn > top + BURST_DB
    if hot.any():
        warn(f'{name}: burst up to {pn[hot].max() - top:+.1f} dB over the loudest game window ({top:.1f} dB) '
             f'at {", ".join(spans(hot, SHORT)[:5])}')


def check(orig, new, voice, echo, track_voices=None, mix_extra=()):
    """orig/new: {track: path}; voice: the voice track; echo: echo tracks; track_voices: {track: Demucs vocals}."""
    warns = []
    warn = lambda s: warns.append(s)
    o = {k: load(p) for k, p in orig.items()}
    n = len(o[voice])
    o = {k: fit(x, n) for k, x in o.items()}
    y = {k: fit(load(p), n) for k, p in new.items()}
    dubbed = power(y[voice] - o[voice], LONG) > 1e-7
    blk = BLOCK_S * SR // LONG
    for k in y:
        pk = 20 * np.log10(np.abs(y[k]).max() + 1e-12)
        if pk > CLIP_DBFS:
            warn(f't{k}: peak at {pk:.1f} dBFS')
        bursts(f't{k}', o[k], y[k], warn)
        if k not in echo or not dubbed.any():
            continue
        po, pn = power(o[k], LONG), power(y[k], LONG)
        for b in range(0, len(dubbed), blk):
            m = dubbed[b:b + blk]
            if m.sum() < blk // 2:
                continue
            lo, ln = db(po[b:b + blk][m].mean()), db(pn[b:b + blk][m].mean())
            if lo > -60 and abs(ln - lo) > LEVEL_DB:
                warn(f't{k}: {ln - lo:+.1f} dB against the game at {b * LONG / SR:.0f}-{(b + blk) * LONG / SR:.0f} s')
        if track_voices and k in track_voices:
            e = o[k] - fit(load(track_voices[k]), n)
            sel = np.repeat(dubbed, LONG)[:n]
            sel = np.pad(sel, (0, n - len(sel)))
            ee = (e[sel] ** 2).sum()
            if ee > 1e-6:
                keep = (y[k][sel] * e[sel]).sum() / ee
                if not EFFECTS_RANGE[0] <= keep <= EFFECTS_RANGE[1]:
                    warn(f't{k}: {100 * keep:.0f}% of its effects left over the dubbed span')
    rest = sum((fit(load(p), n) for p in mix_extra), np.zeros(n))
    bursts('mix', rest + sum(o.values()), rest + sum(y.values()), warn)
    return warns


def scene_check(sc, w, sep, dub='dub'):
    tr = sc['tracks']
    T = lambda k: glob.glob(os.path.join(w, 'stems', f't{k}_*.wav'))[0]
    ks = [tr['voice']] + tr['echo']

    def rebuilt(k):
        p = os.path.join(w, dub, f't{k}_dub.wav')
        return p if os.path.exists(p) else os.path.join(w, 'dub', f't{k}_dub.wav')
    tv = None
    if sc.get('echo', 'replace') == 'replace':
        tv = {k: os.path.join(sep, 'htdemucs', os.path.splitext(os.path.basename(T(k)))[0], 'vocals.wav')
              for k in tr['echo']}
    extra = [T(k) for k in tr['music'] + tr['sfx']]
    return check({k: T(k) for k in ks}, {k: rebuilt(k) for k in ks}, tr['voice'], tr['echo'], tv, extra)


def report(sid, warns):
    if warns:
        print(f'{sid}: {len(warns)} audio warning(s), listen to these spots before installing:')
        for s in warns:
            print('  ' + s)
    else:
        print(f'{sid}: audio check passed')


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('scene')
    ap.add_argument('--work', default='work')
    ap.add_argument('--dub', default='dub')
    a = ap.parse_args()
    sc = json.load(open(a.scene, encoding='utf-8'))
    w = os.path.join(a.work, sc['id'])
    report(sc['id'], scene_check(sc, w, os.path.join(w, 'separation'), a.dub))
