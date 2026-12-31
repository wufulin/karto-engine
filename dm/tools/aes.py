"""Block-aligned AES decryption (ECB/CBC, 128/192/256) using OS-native crypto, shared by archive readers."""
import ctypes
import sys

_backend = None


def _common_crypto():
    cc = ctypes.CDLL('/usr/lib/libSystem.B.dylib').CCCrypt
    cc.restype = ctypes.c_int32
    cc.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_size_t,
                   ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t,
                   ctypes.POINTER(ctypes.c_size_t)]

    def _dec(key, data, iv=None):
        out, moved = ctypes.create_string_buffer(len(data)), ctypes.c_size_t()
        if cc(1, 0, 2 if iv is None else 0, key, len(key), iv, data, len(data), out, len(data), ctypes.byref(moved)):
            raise ValueError('CCCrypt failed')
        return out.raw[:moved.value]

    return _dec


def _cng():
    bc = ctypes.WinDLL('bcrypt')  # pyright: ignore[reportAttributeAccessIssue]
    H, U = ctypes.c_void_p, ctypes.c_ulong
    for name, args in (('BCryptOpenAlgorithmProvider', [ctypes.POINTER(H), ctypes.c_wchar_p, ctypes.c_wchar_p, U]),
                       ('BCryptCloseAlgorithmProvider', [H, U]),
                       ('BCryptSetProperty', [H, ctypes.c_wchar_p, ctypes.c_void_p, U, U]),
                       ('BCryptGenerateSymmetricKey', [H, ctypes.POINTER(H), ctypes.c_void_p, U, ctypes.c_char_p, U, U]),
                       ('BCryptDecrypt', [H, ctypes.c_char_p, U, ctypes.c_void_p, ctypes.c_void_p, U, ctypes.c_void_p, U, ctypes.POINTER(U), U]),
                       ('BCryptDestroyKey', [H])):
        f = getattr(bc, name)
        f.argtypes, f.restype = args, ctypes.c_long

    def ok(status, what):
        if status:
            raise ValueError(f'{what} failed (NTSTATUS {status & 0xffffffff:#010x})')

    algs = {}

    def _open(mode_name):
        alg = algs.get(mode_name)
        if alg is None:
            alg = H()
            ok(bc.BCryptOpenAlgorithmProvider(ctypes.byref(alg), 'AES', None, 0), 'BCryptOpenAlgorithmProvider')
            mode = ctypes.create_unicode_buffer(mode_name)
            try:
                ok(bc.BCryptSetProperty(alg, 'ChainingMode', mode, ctypes.sizeof(mode), 0), f'BCryptSetProperty {mode_name}')
            except ValueError:
                bc.BCryptCloseAlgorithmProvider(alg, 0)
                raise
            algs[mode_name] = alg
        return alg

    def _dec(key, data, iv=None):
        alg = _open('ChainingModeECB' if iv is None else 'ChainingModeCBC')
        k, out, moved = H(), ctypes.create_string_buffer(len(data)), U()
        iv_buf = ctypes.create_string_buffer(iv, 16) if iv is not None else None
        ok(bc.BCryptGenerateSymmetricKey(alg, ctypes.byref(k), None, 0, key, len(key), 0), 'BCryptGenerateSymmetricKey')
        try:
            ok(bc.BCryptDecrypt(k, data, len(data), None, iv_buf, 16 if iv is not None else 0, out, len(data), ctypes.byref(moved), 0), 'BCryptDecrypt')
        finally:
            bc.BCryptDestroyKey(k)
        return out.raw[:moved.value]

    return _dec


def _libcrypto():
    import ctypes.util
    for name in filter(None, ('libcrypto.so.3', 'libcrypto.so.4', 'libcrypto.so.1.1', ctypes.util.find_library('crypto'))):
        try:
            lc = ctypes.CDLL(name)
            break
        except OSError:
            pass
    else:
        raise OSError('no libcrypto.so.3, .so.4 or .so.1.1')
    P, I = ctypes.c_void_p, ctypes.c_int
    for name, res, args in (('EVP_CIPHER_CTX_new', P, []), ('EVP_CIPHER_CTX_free', None, [P]),
                            ('EVP_aes_128_ecb', P, []), ('EVP_aes_192_ecb', P, []), ('EVP_aes_256_ecb', P, []),
                            ('EVP_aes_128_cbc', P, []), ('EVP_aes_192_cbc', P, []), ('EVP_aes_256_cbc', P, []),
                            ('EVP_DecryptInit_ex', I, [P, P, P, ctypes.c_char_p, ctypes.c_char_p]),
                            ('EVP_CIPHER_CTX_set_padding', I, [P, I]),
                            ('EVP_DecryptUpdate', I, [P, P, ctypes.POINTER(I), ctypes.c_char_p, I]),
                            ('EVP_DecryptFinal_ex', I, [P, P, ctypes.POINTER(I)])):
        f = getattr(lc, name)
        f.restype, f.argtypes = res, args
    ciphers = {
        (16, False): lc.EVP_aes_128_ecb, (24, False): lc.EVP_aes_192_ecb, (32, False): lc.EVP_aes_256_ecb,
        (16, True): lc.EVP_aes_128_cbc, (24, True): lc.EVP_aes_192_cbc, (32, True): lc.EVP_aes_256_cbc,
    }

    def _dec(key, data, iv=None):
        ctx = lc.EVP_CIPHER_CTX_new()
        if not ctx:
            raise MemoryError('EVP_CIPHER_CTX_new')
        try:
            out, n, tail = ctypes.create_string_buffer(len(data) + 16), I(), I()
            cipher = ciphers[(len(key), iv is not None)]()
            if not (lc.EVP_DecryptInit_ex(ctx, cipher, None, key, iv)
                    and lc.EVP_CIPHER_CTX_set_padding(ctx, 0)
                    and lc.EVP_DecryptUpdate(ctx, out, ctypes.byref(n), data, len(data))
                    and lc.EVP_DecryptFinal_ex(ctx, ctypes.byref(out, n.value), ctypes.byref(tail))):
                raise ValueError('OpenSSL AES decryption failed')
            return out.raw[:n.value + tail.value]
        finally:
            lc.EVP_CIPHER_CTX_free(ctx)

    return _dec


def load_backend():
    if sys.platform == 'darwin':
        return _common_crypto()
    if sys.platform == 'win32':
        return _cng()
    return _libcrypto()


def decrypt(key, data, iv=None):
    """AES ECB without an IV, CBC with a 16-byte IV; neither mode removes padding."""
    if len(key) not in (16, 24, 32) or len(data) % 16 or (iv is not None and len(iv) != 16):
        raise ValueError('invalid AES key, data or IV length')
    global _backend
    if _backend is None:
        _backend = load_backend()
    return _backend(key, data, iv)
