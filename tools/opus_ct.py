"""Direct libopus access through ctypes: 20 ms CELT encoder and decoder, packet by packet.

libopus-0.dll is looked up in OPUS_DLL_DIR (default: the MSYS2 MINGW64 bin folder).
"""
import ctypes, os
import numpy as np

_DIR = os.environ.get('OPUS_DLL_DIR', r'C:\msys64\mingw64\bin')
os.add_dll_directory(_DIR)
lib = ctypes.CDLL(os.path.join(_DIR, 'libopus-0.dll'))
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

RESTRICTED_LOWDELAY, FULLBAND = 2051, 1105
SET_BITRATE, SET_VBR, SET_BANDWIDTH, SET_COMPLEXITY, SET_VBR_CONSTRAINT, GET_LOOKAHEAD = 4002, 4006, 4008, 4010, 4020, 4027
FRAME = 960


class Encoder:
    def __init__(self, bitrate=64000, complexity=10):
        err = ctypes.c_int()
        self.st = lib.opus_encoder_create(48000, 1, RESTRICTED_LOWDELAY, ctypes.byref(err))
        assert err.value == 0, err.value
        for req, val in ((SET_BITRATE, bitrate), (SET_VBR, 1), (SET_VBR_CONSTRAINT, 0),
                         (SET_BANDWIDTH, FULLBAND), (SET_COMPLEXITY, complexity)):
            assert lib.opus_encoder_ctl(ctypes.c_void_p(self.st), ctypes.c_int(req), ctypes.c_int(val)) == 0
        la = ctypes.c_int()
        lib.opus_encoder_ctl(ctypes.c_void_p(self.st), ctypes.c_int(GET_LOOKAHEAD), ctypes.byref(la))
        self.lookahead = la.value
        self.buf = ctypes.create_string_buffer(1500)

    def encode(self, pcm16, max_bytes=160):
        """int16 samples, length a multiple of 960 -> list of packets. max_bytes: one cap, or one per packet."""
        pcm16 = np.ascontiguousarray(pcm16, dtype=np.int16)
        out = []
        for i in range(0, len(pcm16), FRAME):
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


def decode(packets):
    """Fresh decoder, no pre-skip, like the game decodes one block; returns int16."""
    err = ctypes.c_int()
    st = lib.opus_decoder_create(48000, 1, ctypes.byref(err))
    assert err.value == 0
    out = np.zeros(len(packets) * FRAME, dtype=np.int16)
    try:
        for i, p in enumerate(packets):
            n = lib.opus_decode(st, p, len(p), out[i * FRAME:].ctypes.data, FRAME, 0)
            assert n == FRAME, n
    finally:
        lib.opus_decoder_destroy(st)
    return out
