"""Direct libopus access through ctypes: 20 ms encoder and decoder, packet by packet.

The encoder picks its mode per packet: CELT full band at high bitrates, like the game's own packets, SILK or
hybrid where a page leaves only a few kb/s. The runners decode with libopus (VODKA: libopus 1.5.2), which
plays every mode.

On Windows, libopus-0.dll is looked up in OPUS_DLL_DIR (default: the MSYS2 MINGW64 bin folder); elsewhere, the
system libopus (libopus0 on Debian).
"""
import ctypes, ctypes.util, os
import numpy as np

if os.name == 'nt':
    _DIR = os.environ.get('OPUS_DLL_DIR', r'C:\msys64\mingw64\bin')
    os.add_dll_directory(_DIR)
    lib = ctypes.CDLL(os.path.join(_DIR, 'libopus-0.dll'))
else:
    lib = ctypes.CDLL(ctypes.util.find_library('opus') or 'libopus.so.0')
lib.opus_encoder_create.restype = ctypes.c_void_p
lib.opus_encoder_create.argtypes = [ctypes.c_int32, ctypes.c_int, ctypes.c_int, ctypes.POINTER(ctypes.c_int)]
lib.opus_encode.restype = ctypes.c_int32
lib.opus_encode.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_int32]
lib.opus_encoder_destroy.argtypes = [ctypes.c_void_p]
lib.opus_decoder_create.restype = ctypes.c_void_p
lib.opus_decoder_create.argtypes = [ctypes.c_int32, ctypes.c_int, ctypes.POINTER(ctypes.c_int)]
lib.opus_decode.restype = ctypes.c_int
lib.opus_decode.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int32, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
lib.opus_decoder_destroy.argtypes = [ctypes.c_void_p]
lib.opus_encoder_get_size.restype = ctypes.c_int
lib.opus_encoder_get_size.argtypes = [ctypes.c_int]

APPLICATION_AUDIO, SIGNAL_VOICE = 2049, 3001
SET_BITRATE, SET_VBR, SET_BANDWIDTH, SET_COMPLEXITY, SET_VBR_CONSTRAINT, SET_SIGNAL, GET_LOOKAHEAD = \
    4002, 4006, 4008, 4010, 4020, 4024, 4027
SET_FORCE_MODE, SILK, HYBRID, CELT = 11002, 1000, 1001, 1002
NB, MB, WB, SWB, FB = 1101, 1102, 1103, 1104, 1105
FRAME = 960


def mode_for(bitrate):
    """(mode, bandwidth) for a packet that can have this bitrate: CELT full band like the game's packets when
    there is room, hybrid then SILK wide band (speech codecs) when there is little."""
    if bitrate >= 44000:
        return CELT, FB
    if bitrate >= 24000:
        return HYBRID, FB
    if bitrate >= 14000:
        return HYBRID, SWB
    return SILK, WB


class Encoder:
    def __init__(self, bitrate=64000, complexity=10):
        err = ctypes.c_int()
        self.st = lib.opus_encoder_create(48000, 1, APPLICATION_AUDIO, ctypes.byref(err))
        assert err.value == 0, err.value
        for req, val in ((SET_BITRATE, bitrate), (SET_VBR, 1), (SET_VBR_CONSTRAINT, 0),
                         (SET_SIGNAL, SIGNAL_VOICE), (SET_COMPLEXITY, complexity)):
            assert lib.opus_encoder_ctl(ctypes.c_void_p(self.st), ctypes.c_int(req), ctypes.c_int(val)) == 0
        la = ctypes.c_int()
        lib.opus_encoder_ctl(ctypes.c_void_p(self.st), ctypes.c_int(GET_LOOKAHEAD), ctypes.byref(la))
        self.lookahead = la.value
        self.buf = ctypes.create_string_buffer(1500)

    def clone(self):
        """A copy of this encoder, state included (libopus states hold no pointers into themselves)."""
        c = Encoder.__new__(Encoder)
        err = ctypes.c_int()
        c.st = lib.opus_encoder_create(48000, 1, APPLICATION_AUDIO, ctypes.byref(err))
        assert err.value == 0, err.value
        ctypes.memmove(c.st, self.st, lib.opus_encoder_get_size(1))
        c.lookahead, c.buf = self.lookahead, ctypes.create_string_buffer(1500)
        return c

    def ctl(self, req, val):
        assert lib.opus_encoder_ctl(ctypes.c_void_p(self.st), ctypes.c_int(req), ctypes.c_int(val)) == 0, (req, val)

    def encode(self, pcm16, max_bytes=160, bitrates=None):
        """int16 samples, length a multiple of 960 -> list of packets. max_bytes: one cap, or one per packet.
        bitrates: a target per packet, so that a packet with a small budget is coded for it (mode_for), not
        cut to it. Without, every packet is CELT full band."""
        pcm16 = np.ascontiguousarray(pcm16, dtype=np.int16)
        out, rate, mode = [], None, None
        for i in range(0, len(pcm16), FRAME):
            r = int(bitrates[i // FRAME]) if bitrates is not None else None
            m = mode_for(r) if r is not None else (CELT, FB)
            if r is not None and r != rate:
                rate = r
                self.ctl(SET_BITRATE, r)
            if m != mode:
                mode = m
                self.ctl(SET_FORCE_MODE, m[0])
                self.ctl(SET_BANDWIDTH, m[1])
            cap = max_bytes if isinstance(max_bytes, int) else int(max_bytes[i // FRAME])
            n = lib.opus_encode(self.st, pcm16[i:i + FRAME].ctypes.data, FRAME, self.buf, cap)
            assert n > 0, n
            out.append(self.buf.raw[:n])
        return out

    def __del__(self):
        if getattr(self, 'st', None):
            lib.opus_encoder_destroy(self.st)


def lookahead():
    return Encoder().lookahead


class Decoder:
    """A decoder that keeps its state from one call to the next, no pre-skip."""
    def __init__(self):
        err = ctypes.c_int()
        self.st = lib.opus_decoder_create(48000, 1, ctypes.byref(err))
        assert err.value == 0

    def decode(self, packets):
        out = np.zeros(len(packets) * FRAME, dtype=np.int16)
        for i, p in enumerate(packets):
            n = lib.opus_decode(self.st, p, len(p), out[i * FRAME:].ctypes.data, FRAME, 0)
            assert n == FRAME, n
        return out

    def __del__(self):
        if getattr(self, 'st', None):
            lib.opus_decoder_destroy(self.st)


def decode(packets):
    """Fresh decoder, no pre-skip, like the game decodes a block that starts with an overlap; returns int16."""
    return Decoder().decode(packets)
