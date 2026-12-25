import ctypes as C


class Buffer(C.Structure):
    _fields_ = [('flash', C.c_ubyte * (128 * 1024 * 1024)),
                ('flash_cursor', C.c_size_t), ('buf_pos', C.c_size_t),
                ('buf', C.c_ubyte * 24)]


class Codec:
    def __init__(self, path):
        self.lib = C.CDLL(str(path))
        for name in ['fdec_compress', 'fdec_decompress']:
            getattr(self.lib, name).argtypes = [C.POINTER(Buffer), C.POINTER(C.c_double), C.c_size_t]
        self.buffer = Buffer()
        self.stats = {}
        if hasattr(self.lib, 'stats_get_field_count'):
            self.lib.stats_get_field_count.restype = C.c_size_t
            self.lib.stats_get_field_name.restype = C.c_char_p
            self.lib.stats_get_field_value_ptr.restype = C.POINTER(C.c_size_t)
            for i in range(self.lib.stats_get_field_count()):
                name = self.lib.stats_get_field_name(i).decode()
                self.stats[name] = self.lib.stats_get_field_value_ptr(i)

    def encode(self, raw):
        n = len(raw)//8
        values = (C.c_double*n).from_buffer_copy(raw)
        C.memset(C.addressof(self.buffer), 255, n*16+64)
        C.memset(C.addressof(self.buffer.buf), 255, 24)
        self.buffer.flash_cursor = self.buffer.buf_pos = 0
        for p in self.stats.values():
            p[0] = 0
        self.lib.fdec_compress(C.byref(self.buffer), values, n)
        bits = self.buffer.flash_cursor
        return bits, C.string_at(C.addressof(self.buffer), (bits+7)//8), {k: p[0] for k, p in self.stats.items()}

    def decode(self, n):
        out = (C.c_double*n)()
        self.buffer.flash_cursor = 0
        self.buffer.buf_pos = 24*8
        self.lib.fdec_decompress(C.byref(self.buffer), out, n)
        return bytes(out)
