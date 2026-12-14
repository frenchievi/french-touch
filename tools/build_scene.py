"""Builds the dub patch of one scene, from the player's game files to a .ftp file.

    python -I tools/build_scene.py scenes/ch01-cs01/scene.json --game "<game folder>" [--work work] [--dist dist]

Steps (each one is skipped when its output already exists in the work folder):
  1. read the bank from the game archive (read-only, CRC32 checked)
  2. sample-exact decode of every track          streamed_exact.py
  3. Demucs voice separation of the game voice track and of the dub recording
  4. align the recording to the game             align_dub.py + refine_cuts.py (skipped if the scene ships segments)
  5. place the dub on the voice track            place_dub.py
  6. carry the new voice into the echo tracks    echo_transfer.py
  7. rebuild the bank and write the patch        rebuild_streamed.py
  8. decode and compare                          verify_bank.py
  9. subtitles, if the scene has a "subtitles" entry   text_patch.py
Outputs: <work>/<id>/ (working files, never published) and <dist>/patches/<id>-<audio|subs>-<archive>-<offset>.ftp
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


def demucs(src, outdir):
    """Splits src into vocals.wav / no_vocals.wav; returns their folder."""
    stem = os.path.splitext(os.path.basename(src))[0]
    dst = os.path.join(outdir, 'htdemucs', stem)
    if not os.path.exists(os.path.join(dst, 'vocals.wav')):
        subprocess.run([sys.executable, '-m', 'demucs', '--two-stems', 'vocals', '-n', 'htdemucs', '-o', outdir, src], check=True)
    return dst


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
        with open(os.path.join(a.game, sc['rpf']), 'rb') as f:
            f.seek(off)
            data = f.read(size)
        crc = f'{zlib.crc32(data):08x}'
        if len(data) != size or crc != sc['bank_crc32']:
            raise SystemExit(f'unexpected bank (crc {crc}, expected {sc["bank_crc32"]}): different game version?')
        open(bank, 'wb').write(data)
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
    sep_dub = demucs(sc['dub'], sep)

    step('4. alignment')
    refs = [T(k) for k in tr['music'] + tr['sfx']] + [os.path.join(sep_voice, 'no_vocals.wav')]
    seg = os.path.join(scene_dir, sc['segments']) if sc.get('segments') else os.path.join(W, 'segments.json')
    if not os.path.exists(seg):
        import align_dub, refine_cuts
        align_dub.main(os.path.join(sep_dub, 'no_vocals.wav'), os.path.join(W, 'align.json'), refs)
        refine_cuts.main(os.path.join(W, 'align.json'), os.path.join(sep_dub, 'no_vocals.wav'), seg, refs)
    print(seg)

    step('5. dub placement')
    dub = os.path.join(W, 'dub')
    os.makedirs(dub, exist_ok=True)
    others = {f't{k}': T(k) for k in range(8) if k not in (tr['voice'], tr['audio_description'])}
    cfg = dict(t0=T(tr['voice']), en_voice=os.path.join(sep_voice, 'vocals.wav'), dub_voice=os.path.join(sep_dub, 'vocals.wav'),
               segments=seg, out_dir=dub, others=others, preview=sc.get('preview', [0, 60]))
    for key in ('extra_gain_db', 'game_end_cap', 'leak_refs', 'line_gains'):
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
    for k in tr['echo']:
        out = os.path.join(dub, f't{k}_dub.wav')
        if not os.path.exists(out):
            echo_transfer.main(T(tr['voice']), voice_dub, T(k), out)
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

    st = sc.get('subtitles')
    if st:
        step('9. subtitles')
        import text_patch
        st_off = int(st['offset'], 0)
        rpf = st.get('rpf', sc['rpf'])
        block = os.path.join(W, 'subtitles_original.bin')
        if not os.path.exists(block):
            open(block, 'wb').write(text_patch.read_block(a.game, rpf, st_off, st['size'], st['crc32']))
        edits = text_patch.load_edits(os.path.join(scene_dir, st['edits']))
        text_patch.build(open(block, 'rb').read(), edits, os.path.basename(rpf), st_off,
                         os.path.join(patches, patch_name(sc['id'], 'subs', rpf, st_off)),
                         os.path.join(W, 'subtitles_edited.res'))


if __name__ == '__main__':
    main()
