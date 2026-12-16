"""Builds the dub patch of one scene, from the player's game files to a .ftp file.

    python -I tools/build_scene.py scenes/ch01-cs01/scene.json --game "<game folder>" [--work work] [--dist dist]

Steps (each one is skipped when its output already exists in the work folder):
  1. read the bank from the game archive (read-only, CRC32 checked)
  2. sample-exact decode of every track          streamed_exact.py
  3. Demucs voice separation of the game voice track and of each dub recording (and of the echo tracks, unless
     the scene sets "echo": "add")
  4. align each recording to the game            align_dub.py + refine_cuts.py (skipped if the scene ships its segments)
  5. place the dub on the voice track            place_dub.py
  6. carry the new voice into the echo tracks    echo_transfer.py
  7. rebuild the bank and write the patch        rebuild_streamed.py
  8. decode and compare                          verify_bank.py
  9. audio check against the game tracks         check_audio.py (reports only, changes nothing)
 10. speech lines, if the scene has "lines": lines the game plays from a speech bank (one line per stream)
     instead of the scene's bank, cut from the placed French voice      rebuild_speech.py
 11. subtitles, if the scene has a "subtitles" entry: <id>-text.ftt, served by the DLL in place of the game's lines
Outputs: <work>/<id>/ (working files, never published), <dist>/patches/<id>-audio-<archive>-<offset>.ftp,
<dist>/patches/<id>-lines-<archive>-<offset>.ftp and <dist>/patches/<id>-text.ftt

A scene can take several recordings (one per part of a long cutscene): "dubs" is a list of
{"file": recording, "segments": shipped segments file (optional)}. A single "dub" (+ "segments") also works.

"lines" is a list of speech banks: {"bank_offset", "bank_size", "bank_crc32", "archive_offset" (the archive
inside the .rpf that lists the bank), "streams": {"<stream id>": [start, end]}}, the span of each line in the
scene's game time.
"""
import argparse, glob, json, os, subprocess, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def step(title):
    print(f'\n=== {title}', flush=True)


def track_path(stems, k):
    hits = glob.glob(os.path.join(stems, f't{k}_*.wav'))
    if len(hits) != 1:
        raise SystemExit(f'track {k} not found in {stems}')
    return hits[0]


def patch_name(scene_id, kind, rpf, offset):
    """<scene id>-<kind>-<archive>-<offset>.ftp: readable, and unique because two patches never share a range."""
    return f'{scene_id}-{kind}-{os.path.splitext(os.path.basename(rpf))[0]}-{offset:x}.ftp'


def text_name(scene_id):
    return f'{scene_id}-text.ftt'


def write_texts(edits_path, out_path, scene_id):
    """<key> = <text> lines for the DLL (text.c), from the scene's subtitles file. Returns the line count."""
    import text_patch
    edits = text_patch.load_edits(edits_path)
    with open(out_path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(f'# French Touch texts, {scene_id}: <key> = <text>\n')
        for k, t in edits.items():
            if '\n' in t or '\r' in t:
                raise SystemExit(f'{k}: a line break must be written ~n~')
            f.write(f'{k:08x} = {t}\n' if isinstance(k, int) else f'{k} = {t}\n')
    return len(edits)


def read_bank(game, rpf, off, size, crc32):
    """A bank from the player's archive (read-only), CRC32 checked."""
    with open(os.path.join(game, rpf), 'rb') as f:
        f.seek(off)
        data = f.read(size)
    crc = f'{zlib.crc32(data):08x}'
    if len(data) != size or crc != crc32:
        raise SystemExit(f'unexpected bank at {off:#x} (crc {crc}, expected {crc32}): different game version?')
    return data


def demucs(src, outdir):
    """Splits src into vocals.wav / no_vocals.wav; returns their folder."""
    stem = os.path.splitext(os.path.basename(src))[0]
    dst = os.path.join(outdir, 'htdemucs', stem)
    if not os.path.exists(os.path.join(dst, 'vocals.wav')):
        subprocess.run([sys.executable, '-m', 'demucs', '--two-stems', 'vocals', '-n', 'htdemucs', '-o', outdir, src], check=True)
    return dst


def dub_list(sc):
    if 'dubs' in sc:
        return sc['dubs']
    return [{'file': sc['dub'], 'segments': sc.get('segments')}]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('scene')
    ap.add_argument('--game', required=True, help='game folder (the one that contains pack/)')
    ap.add_argument('--work', default='work')
    ap.add_argument('--dist', default='dist')
    a = ap.parse_args()
    sc = json.load(open(a.scene, encoding='utf-8'))
    scene_dir = os.path.dirname(os.path.abspath(a.scene))
    W = os.path.join(a.work, sc['id'])
    os.makedirs(W, exist_ok=True)
    tr, off, size = sc['tracks'], int(sc['bank_offset'], 0), sc['bank_size']

    step('1. game bank')
    bank = os.path.join(W, 'bank_original.awc')
    if not os.path.exists(bank):
        open(bank, 'wb').write(read_bank(a.game, sc['rpf'], off, size, sc['bank_crc32']))
    print(bank)

    step('2. tracks')
    stems = os.path.join(W, 'stems')
    if not glob.glob(os.path.join(stems, 't*_*.wav')):
        from streamed_exact import extract_all
        extract_all(bank, stems)
    T = lambda k: track_path(stems, k)

    step('3. separation (Demucs)')
    sep = os.path.join(W, 'separation')
    sep_voice = demucs(T(tr['voice']), sep)
    dubs = [(d, demucs(d['file'], sep)) for d in dub_list(sc)]

    step('4. alignment')
    refs = [T(k) for k in tr['music'] + tr['sfx']] + [os.path.join(sep_voice, 'no_vocals.wav')]
    placed = []
    for d, sep_dub in dubs:
        stem = os.path.splitext(os.path.basename(d['file']))[0]
        seg = os.path.join(scene_dir, d['segments']) if d.get('segments') else os.path.join(W, f'segments_{stem}.json')
        if not os.path.exists(seg):
            import align_dub, refine_cuts
            align = os.path.join(W, f'align_{stem}.json')
            align_dub.main(os.path.join(sep_dub, 'no_vocals.wav'), align, refs)
            refine_cuts.main(align, os.path.join(sep_dub, 'no_vocals.wav'), seg, refs)
        print(seg)
        placed.append({'voice': os.path.join(sep_dub, 'vocals.wav'), 'segments': seg})

    step('5. dub placement')
    dub = os.path.join(W, 'dub')
    os.makedirs(dub, exist_ok=True)
    n_tracks = len(glob.glob(os.path.join(stems, 't*_*.wav')))
    others = {f't{k}': T(k) for k in range(n_tracks) if k not in (tr['voice'], tr['audio_description'])}
    cfg = dict(t0=T(tr['voice']), en_voice=os.path.join(sep_voice, 'vocals.wav'), dubs=placed,
               out_dir=dub, others=others, preview=sc.get('preview', [0, 60]))
    for key in ('extra_gain_db', 'game_end_cap', 'leak_refs', 'line_gains', 'match_tone'):
        if key in sc:
            cfg[key] = sc[key]
    cfg_path = os.path.join(W, 'place.json')
    json.dump(cfg, open(cfg_path, 'w'), indent=1)
    voice_dub = os.path.join(dub, f't{tr["voice"]}_dub.wav')
    if not os.path.exists(voice_dub):
        import place_dub
        place_dub.main(cfg_path)
        os.replace(os.path.join(dub, 't0_dub.wav'), voice_dub)

    step('6. echo')
    import echo_transfer
    repl = {tr['voice']: voice_dub}
    replace = sc.get('echo', 'replace') == 'replace'
    for k in tr['echo']:
        out = os.path.join(dub, f't{k}_dub.wav')
        if not os.path.exists(out):
            sep_k = os.path.join(demucs(T(k), sep), 'vocals.wav') if replace else None
            echo_transfer.main(T(tr['voice']), voice_dub, T(k), out, replace=replace,
                               voicep=os.path.join(dub, 'dub_aligned.wav') if replace else None, track_voicep=sep_k)
        repl[k] = out

    step('7. bank and patch')
    import rebuild_streamed
    patches = os.path.join(a.dist, 'patches')
    os.makedirs(patches, exist_ok=True)
    ftp = os.path.join(patches, patch_name(sc['id'], 'audio', sc['rpf'], off))
    rebuild_streamed.main(bank, os.path.join(W, 'bank_dub.awc'), repl,
                          patch=dict(path=ftp, rpf=os.path.basename(sc['rpf']), offset=off))

    step('8. verification')
    import verify_bank
    verify_bank.main(os.path.join(W, 'bank_dub.awc'), {**repl, **{k: T(k) for k in tr['music'] + tr['sfx']}})
    print(f'\npatch ready: {ftp}')

    step('9. audio check')
    import check_audio
    warns = check_audio.scene_check(sc, W, sep)
    check_audio.report(sc['id'], warns)

    for ln in sc.get('lines', []):
        step('10. speech lines')
        import rebuild_speech
        loff = int(ln['bank_offset'], 0)
        LW = os.path.join(W, f'lines-{loff:x}')
        os.makedirs(LW, exist_ok=True)
        lbank = os.path.join(LW, 'bank_original.awc')
        if not os.path.exists(lbank):
            open(lbank, 'wb').write(read_bank(a.game, sc['rpf'], loff, ln['bank_size'], ln['bank_crc32']))
        lftp = os.path.join(patches, patch_name(sc['id'], 'lines', sc['rpf'], loff))
        rebuild_speech.main(lbank, os.path.join(LW, 'bank_dub.awc'), os.path.join(dub, 'dub_aligned.wav'),
                            {int(k, 16): v for k, v in ln['streams'].items()},
                            patch=dict(path=lftp, rpf=os.path.basename(sc['rpf']), offset=loff,
                                       archive_offset=int(ln['archive_offset'], 0)))
        print(f'\npatch ready: {lftp}')

    st = sc.get('subtitles')
    if st:
        step('11. subtitles')
        out = os.path.join(patches, text_name(sc['id']))
        n = write_texts(os.path.join(scene_dir, st['edits']), out, sc['id'])
        print(f'{n} lines: {out}')
    if warns:
        print(f'\n{len(warns)} audio warning(s), see step 9: listen to those spots before installing')

if __name__ == '__main__':
    main()
