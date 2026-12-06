# MIT License
# Copyright (c) 2026 seedds (from shirai91/nx2android nxnative/dm/android/apk/apksign.py)
#
# Extended for Karto (2026):
#   - Streaming disk-backed ZIP writer (ZIP_STORED with 16 KiB / 4-byte alignment via 0xd935 extra field,
#     plus ZIP_DEFLATED for compressible entries) with ZIP32 overflow guard.
#   - Streaming 1 MiB chunked SHA-256 APK Signature Scheme v2 signer (low peak RAM for >1 GiB game APKs).
#   - Zero-JDK PKCS#12 (.p12) keystore generation and loading via system openssl, plus pure-Python .json fallback.
from __future__ import annotations

import hashlib
import json
import os
import secrets
import shutil
import struct
import subprocess
import tempfile
import zipfile
import zlib
from pathlib import Path
from typing import Iterable, Tuple, Union

ZIP_STORED = zipfile.ZIP_STORED
ZIP_DEFLATED = zipfile.ZIP_DEFLATED
MAX_ZIP32_BYTES = (1 << 31) - 1
MAX_ZIP32_ENTRIES = 65535
STREAM_CHUNK = 4 << 20
V2_CHUNK = 1 << 20


# ---------------- Pure-Python RSA, DER, X.509 certificate (fallback & signing) ----------------
def is_prime(n: int) -> bool:
    if n < 2:
        return False
    for p in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37):
        if n % p == 0:
            return n == p
    d, r = n - 1, 0
    while d % 2 == 0:
        d //= 2
        r += 1
    for _ in range(40):
        x = pow(secrets.randbelow(n - 3) + 2, d, n)
        if x in (1, n - 1):
            continue
        for _ in range(r - 1):
            x = pow(x, 2, n)
            if x == n - 1:
                break
        else:
            return False
    return True


def gen_prime(bits: int) -> int:
    while True:
        p = secrets.randbits(bits) | (3 << (bits - 2)) | 1
        if p % 65537 != 1 and is_prime(p):
            return p


def gen_key() -> dict[str, int]:
    p, q = gen_prime(1024), gen_prime(1024)
    n, e = p * q, 65537
    return {"n": n, "e": e, "d": pow(e, -1, (p - 1) * (q - 1))}


def der(tag: int, body: bytes) -> bytes:
    l = len(body)
    if l < 0x80:
        ln = bytes([l])
    else:
        b = l.to_bytes((l.bit_length() + 7) // 8, "big")
        ln = bytes([0x80 | len(b)]) + b
    return bytes([tag]) + ln + body


def der_int(v: int) -> bytes:
    return der(0x02, v.to_bytes(v.bit_length() // 8 + 1, "big"))


def der_seq(*xs: bytes) -> bytes:
    return der(0x30, b"".join(xs))


def der_oid(s: str) -> bytes:
    a = [int(x) for x in s.split(".")]
    out = bytes([a[0] * 40 + a[1]])
    for v in a[2:]:
        b = [v & 0x7F]
        v >>= 7
        while v:
            b.append(0x80 | (v & 0x7F))
            v >>= 7
        out += bytes(reversed(b))
    return der(0x06, out)


NULL = b"\x05\x00"
ALG_SHA256_RSA = der_seq(der_oid("1.2.840.113549.1.1.11"), NULL)


def spki(k: dict[str, int]) -> bytes:
    return der_seq(
        der_seq(der_oid("1.2.840.113549.1.1.1"), NULL),
        der(0x03, b"\0" + der_seq(der_int(k["n"]), der_int(k["e"]))),
    )


def rsa_sign(k: dict[str, int], msg: bytes) -> bytes:
    di = bytes.fromhex("3031300d060960864801650304020105000420") + hashlib.sha256(msg).digest()
    kl = (k["n"].bit_length() + 7) // 8
    em = b"\x00\x01" + b"\xff" * (kl - len(di) - 3) + b"\x00" + di
    return pow(int.from_bytes(em, "big"), k["d"], k["n"]).to_bytes(kl, "big")


def cert(k: dict[str, int], cn: str = "Karto User") -> bytes:
    name = der_seq(der(0x31, der_seq(der_oid("2.5.4.3"), der(0x0C, cn.encode("utf-8")))))
    validity = der_seq(der(0x17, b"260101000000Z"), der(0x18, b"20560101000000Z"))
    tbs = der_seq(der(0xA0, der_int(2)), der_int(secrets.randbits(62) | 1), ALG_SHA256_RSA, name, validity, name, spki(k))
    return der_seq(tbs, ALG_SHA256_RSA, der(0x03, b"\0" + rsa_sign(k, tbs)))


# ---------------- Minimal ASN.1 DER parser for RSAPrivateKey ----------------
def _der_read(buf: bytes, pos: int) -> tuple[int, bytes, int]:
    tag = buf[pos]
    pos += 1
    first = buf[pos]
    pos += 1
    if first < 0x80:
        length = first
    else:
        nbytes = first & 0x7F
        length = int.from_bytes(buf[pos : pos + nbytes], "big")
        pos += nbytes
    return tag, buf[pos : pos + length], pos + length


def parse_pkcs1_rsa_private_key_der(der_bytes: bytes) -> dict[str, int]:
    tag, seq_body, _ = _der_read(der_bytes, 0)
    if tag != 0x30:
        raise ValueError("Expected ASN.1 SEQUENCE for RSAPrivateKey")
    pos = 0
    ints: list[int] = []
    while pos < len(seq_body) and len(ints) < 4:
        t, val, pos = _der_read(seq_body, pos)
        if t == 0x02:
            ints.append(int.from_bytes(val, "big"))
        elif t == 0x04 and len(ints) == 1:
            # PKCS#8 PrivateKeyInfo wraps PKCS#1 inside an OCTET STRING after algorithm SEQUENCE
            return parse_pkcs1_rsa_private_key_der(val)
    if len(ints) < 4:
        raise ValueError("Incomplete RSA private key DER structure")
    return {"n": ints[1], "e": ints[2], "d": ints[3]}


def _find_openssl() -> str | None:
    cands: list[str | None] = []
    if os.name == "nt":
        cands.extend([
            r"C:\Program Files\Git\usr\bin\openssl.exe",
            r"C:\Program Files (x86)\Git\usr\bin\openssl.exe",
        ])
        local = os.environ.get("LOCALAPPDATA", "")
        if local:
            cands.append(str(Path(local) / r"Programs\Git\usr\bin\openssl.exe"))
    else:
        cands.extend(["/usr/bin/openssl", "/opt/homebrew/bin/openssl"])
    cands.append(shutil.which("openssl"))
    for cand in cands:
        if cand and os.path.isfile(cand) and os.access(cand, os.X_OK):
            return cand
    return None


def _run_openssl(args: list[str], stdin_bytes: bytes | None = None) -> bytes:
    ossl = _find_openssl()
    if not ossl:
        raise RuntimeError("openssl binary not found")
    res = subprocess.run([ossl, *args], input=stdin_bytes, capture_output=True, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"openssl {' '.join(args[:2])} failed ({res.returncode}): {res.stderr.decode('utf-8', 'replace').strip()}")
    return res.stdout


def create_pkcs12_keystore(
    keystore_path: Union[str, Path],
    password: str = "android",
    alias: str = "karto",
    cn: str = "Karto User",
) -> None:
    """Create a standard RSA-2048 PKCS#12 keystore without requiring JDK keytool."""
    ks = Path(keystore_path)
    ks.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="karto-p12-") as td:
        d = Path(td)
        key_pem = d / "key.pem"
        crt_pem = d / "crt.pem"
        _run_openssl([
            "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-keyout", str(key_pem), "-out", str(crt_pem),
            "-days", "10000", "-subj", f"/CN={cn}", "-sha256",
        ])
        _run_openssl([
            "pkcs12", "-export",
            "-inkey", str(key_pem), "-in", str(crt_pem),
            "-out", str(ks), "-name", alias,
            "-passout", f"pass:{password}",
        ])
    try:
        os.chmod(ks, 0o600)
    except OSError:
        pass


def load_pkcs12_key_and_cert(
    keystore_path: Union[str, Path],
    password: str = "android",
) -> tuple[dict[str, int], bytes]:
    """Load RSA (n, e, d) and DER X.509 leaf certificate from a PKCS#12 (.p12) keystore without JDK."""
    ks = str(keystore_path)
    cert_pem: bytes | None = None
    key_pem: bytes | None = None
    last_err: Exception | None = None
    for extra in ([], ["-legacy"]):
        try:
            cert_pem = _run_openssl(["pkcs12", *extra, "-in", ks, "-passin", f"pass:{password}", "-nokeys", "-clcerts"])
            key_pem = _run_openssl(["pkcs12", *extra, "-in", ks, "-passin", f"pass:{password}", "-nocerts", "-nodes"])
            break
        except Exception as exc:
            last_err = exc
    if cert_pem is None or key_pem is None:
        raise RuntimeError(f"Failed to read PKCS#12 keystore {ks}: {last_err}")

    cert_der = _run_openssl(["x509", "-outform", "DER"], stdin_bytes=cert_pem)
    rsa_der = _run_openssl(["rsa", "-outform", "DER"], stdin_bytes=key_pem)
    k = parse_pkcs1_rsa_private_key_der(rsa_der)
    return k, cert_der


def load_or_create_signing_key(
    keystore_path: Union[str, Path],
    password: str = "android",
    alias: str = "karto",
    cn: str = "Karto User",
) -> tuple[dict[str, int], bytes]:
    """Load or create signing key from `.p12`, `.json`, or (when keytool is available) `.jks`."""
    ks = Path(keystore_path)
    ext = ks.suffix.lower()
    if ext == ".json":
        if ks.is_file():
            raw = json.loads(ks.read_text(encoding="utf-8"))
            k = {a: int(raw[a]) for a in ("n", "e", "d")}
            crt = bytes.fromhex(raw["cert"])
            return k, crt
        ks.parent.mkdir(parents=True, exist_ok=True)
        k = gen_key()
        crt = cert(k, cn=cn)
        ks.write_text(json.dumps({**{a: str(v) for a, v in k.items()}, "cert": crt.hex()}, indent=2) + "\n", encoding="utf-8")
        try:
            os.chmod(ks, 0o600)
        except OSError:
            pass
        return k, crt

    if not ks.is_file():
        if _find_openssl():
            create_pkcs12_keystore(ks, password=password, alias=alias, cn=cn)
        elif shutil.which("keytool"):
            ks.parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(
                [
                    "keytool", "-genkeypair", "-keystore", str(ks),
                    *(["-storetype", "PKCS12"] if ext == ".p12" else []),
                    "-storepass", password, "-keypass", password, "-alias", alias,
                    "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", f"CN={cn}",
                ],
                check=True,
                capture_output=True,
            )
        else:
            # Pure-Python fallback: write a sidecar JSON key beside requested path if openssl/keytool unavailable
            raise RuntimeError(
                f"Cannot create PKCS#12 keystore {ks} without openssl or keytool; pass a .json keystore path for pure-Python keygen"
            )

    if ext == ".p12":
        return load_pkcs12_key_and_cert(ks, password=password)

    # Support existing .jks/.keystore files: try PKCS12 first (modern keytool writes PKCS12 even with .jks extension),
    # then convert via keytool only if truly legacy JKS.
    try:
        return load_pkcs12_key_and_cert(ks, password=password)
    except Exception:
        kt = shutil.which("keytool")
        if not kt:
            raise RuntimeError(f"Legacy JKS keystore {ks} requires keytool or conversion to PKCS#12 (.p12)")
        with tempfile.TemporaryDirectory(prefix="karto-jks-conv-") as td:
            tmp_p12 = Path(td) / "converted.p12"
            subprocess.run(
                [
                    kt, "-importkeystore",
                    "-srckeystore", str(ks), "-srcstorepass", password,
                    "-destkeystore", str(tmp_p12), "-deststoretype", "PKCS12", "-deststorepass", password,
                ],
                check=True,
                capture_output=True,
            )
            return load_pkcs12_key_and_cert(tmp_p12, password=password)


# ---------------- Pure-memory build_zip / sign_v2 (kept for small APKs & tests) ----------------
def build_zip(entries: Iterable[Tuple[str, bytes, int]]) -> tuple[bytes, bytes, bytes]:
    out, cd = bytearray(), bytearray()
    dos_time, dos_date = 0, ((2026 - 1980) << 9) | (1 << 5) | 1
    count = 0
    for name, data, align in entries:
        count += 1
        nb = name.encode("utf-8")
        crc = zlib.crc32(data) & 0xFFFFFFFF
        pad = -(len(out) + 30 + len(nb)) % align if align > 1 else 0
        if 0 < pad < 4:
            pad += align
        extra = struct.pack("<HH", 0xD935, pad - 4) + b"\0" * (pad - 4) if pad else b""
        off = len(out)
        out += struct.pack("<IHHHHHIIIHH", 0x04034B50, 10, 0, 0, dos_time, dos_date, crc, len(data), len(data), len(nb), len(extra)) + nb + extra + data
        cd += struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 10, 10, 0, 0, dos_time, dos_date, crc, len(data), len(data), len(nb), 0, 0, 0, 0, 0, off) + nb
    eocd = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, count, count, len(cd), len(out), 0)
    return bytes(out), bytes(cd), eocd


def lp(b: bytes) -> bytes:
    return struct.pack("<I", len(b)) + b


def chunked_sha256(sections: Iterable[bytes]) -> bytes:
    digests = []
    for sec in sections:
        for i in range(0, len(sec), V2_CHUNK):
            c = sec[i : i + V2_CHUNK]
            digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", len(c)) + c).digest())
    return hashlib.sha256(b"\x5a" + struct.pack("<I", len(digests)) + b"".join(digests)).digest()


def _make_v2_block(digest: bytes, k: dict[str, int], crt: bytes) -> bytes:
    alg = 0x0103  # RSASSA-PKCS1-v1_5 with SHA2-256
    signed = lp(lp(struct.pack("<I", alg) + lp(digest))) + lp(lp(crt)) + lp(b"")
    signer = lp(signed) + lp(lp(struct.pack("<I", alg) + lp(rsa_sign(k, signed)))) + lp(spki(k))
    value = lp(lp(signer))
    pair = struct.pack("<QI", 4 + len(value), 0x7109871A) + value
    size = len(pair) + 8 + 16
    return struct.pack("<Q", size) + pair + struct.pack("<Q", size) + b"APK Sig Block 42"


def sign_v2(zip_entries: bytes, cd: bytes, eocd: bytes, k: dict[str, int], crt: bytes) -> bytes:
    digest = chunked_sha256([zip_entries, cd, eocd])
    block = _make_v2_block(digest, k, crt)
    new_eocd = eocd[:16] + struct.pack("<I", len(zip_entries) + len(block)) + eocd[20:]
    return zip_entries + block + cd + new_eocd


# ---------------- Streaming disk-backed APK builder + v2 signer ----------------
def _hash_stream_v2(fh, cd_offset: int, cd: bytes, eocd: bytes) -> bytes:
    digests: list[bytes] = []
    fh.seek(0)
    remaining = cd_offset
    while remaining > 0:
        chunk = fh.read(min(V2_CHUNK, remaining))
        if not chunk:
            break
        digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", len(chunk)) + chunk).digest())
        remaining -= len(chunk)
    for sec in (cd, eocd):
        for i in range(0, len(sec), V2_CHUNK):
            c = sec[i : i + V2_CHUNK]
            digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", len(c)) + c).digest())
    return hashlib.sha256(b"\x5a" + struct.pack("<I", len(digests)) + b"".join(digests)).digest()


def write_signed_apk(
    out_path: Union[str, Path],
    entries: Iterable[Tuple[str, Union[bytes, Path, str], int, int]],
    k: dict[str, int],
    crt: bytes,
    allow_zip64: bool = False,
) -> tuple[int, str]:
    """Stream-build a page-aligned ZIP32 APK and sign with APK Signature Scheme v2.

    Each item in `entries` is `(arc_name, source, compress_type, align)`:
      - `source`: `bytes` or filesystem path (`Path`/`str`)
      - `compress_type`: `ZIP_STORED` (0) or `ZIP_DEFLATED` (8)
      - `align`: byte alignment for stored data (`16384` for `.so`, `4` for `resources.arsc`/stored assets, `1` for deflated)
    Returns `(apk_size_bytes, cert_sha256_hex)`.
    """
    out = Path(out_path)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(f".{out.name}.{os.getpid()}.part")
    dos_time, dos_date = 0, ((2026 - 1980) << 9) | (1 << 5) | 1
    cd = bytearray()
    count = 0

    try:
        with tmp.open("w+b") as fh:
            for arc_name, src, compress_type, align in entries:
                count += 1
                if not allow_zip64 and count > MAX_ZIP32_ENTRIES:
                    raise zipfile.LargeZipFile("Files count would require ZIP64 extensions")

                nb = arc_name.encode("utf-8")
                off = fh.tell()
                if not allow_zip64 and off > MAX_ZIP32_BYTES:
                    raise zipfile.LargeZipFile("Central directory offset would require ZIP64 extensions")

                if compress_type == ZIP_STORED and align > 1:
                    pad = -(off + 30 + len(nb)) % align
                    if 0 < pad < 4:
                        pad += align
                    extra = struct.pack("<HH", 0xD935, pad - 4) + b"\0" * (pad - 4) if pad else b""
                else:
                    extra = b""

                method = ZIP_DEFLATED if compress_type == ZIP_DEFLATED else ZIP_STORED
                ver_needed = 20 if method == ZIP_DEFLATED else 10

                # Write placeholder local file header (CRC/csize/usize patched after streaming)
                fh.write(struct.pack("<IHHHHHIIIHH", 0x04034B50, ver_needed, 0, method, dos_time, dos_date, 0, 0, 0, len(nb), len(extra)))
                fh.write(nb)
                if extra:
                    fh.write(extra)

                crc = 0
                usize = 0
                csize = 0
                comp = zlib.compressobj(6, zlib.DEFLATED, -15) if method == ZIP_DEFLATED else None

                if isinstance(src, (bytes, bytearray, memoryview)):
                    raw = bytes(src)
                    crc = zlib.crc32(raw) & 0xFFFFFFFF
                    usize = len(raw)
                    if comp is not None:
                        compressed = comp.compress(raw) + comp.flush()
                        fh.write(compressed)
                        csize = len(compressed)
                    else:
                        fh.write(raw)
                        csize = usize
                else:
                    with open(src, "rb") as sf:
                        while True:
                            chunk = sf.read(STREAM_CHUNK)
                            if not chunk:
                                break
                            crc = zlib.crc32(chunk, crc) & 0xFFFFFFFF
                            usize += len(chunk)
                            if comp is not None:
                                piece = comp.compress(chunk)
                                if piece:
                                    fh.write(piece)
                                    csize += len(piece)
                            else:
                                fh.write(chunk)
                                csize += len(chunk)
                    if comp is not None:
                        tail = comp.flush()
                        if tail:
                            fh.write(tail)
                            csize += len(tail)

                end_pos = fh.tell()
                if not allow_zip64 and (usize > MAX_ZIP32_BYTES or csize > MAX_ZIP32_BYTES or end_pos > MAX_ZIP32_BYTES):
                    raise zipfile.LargeZipFile("Zipfile size would require ZIP64 extensions")

                # Patch CRC32, compressed size, uncompressed size in local header
                fh.seek(off + 14)
                fh.write(struct.pack("<III", crc, csize, usize))
                fh.seek(end_pos)

                cd += (
                    struct.pack(
                        "<IHHHHHHIIIHHHHHII",
                        0x02014B50, ver_needed, ver_needed, 0, method, dos_time, dos_date,
                        crc, csize, usize, len(nb), 0, 0, 0, 0, 0, off,
                    )
                    + nb
                )

            cd_offset = fh.tell()
            if not allow_zip64 and (cd_offset + len(cd) + 65536 > MAX_ZIP32_BYTES):
                raise zipfile.LargeZipFile("Central directory offset would require ZIP64 extensions")

            eocd_pre = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, count, count, len(cd), cd_offset, 0)
            fh.flush()

            digest = _hash_stream_v2(fh, cd_offset, bytes(cd), eocd_pre)
            sig_block = _make_v2_block(digest, k, crt)
            eocd_post = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, count, count, len(cd), cd_offset + len(sig_block), 0)

            fh.seek(cd_offset)
            fh.write(sig_block)
            fh.write(cd)
            fh.write(eocd_post)
            fh.flush()
            final_size = fh.tell()

        os.replace(tmp, out)
    except BaseException:
        try:
            tmp.unlink(missing_ok=True)
        except OSError:
            pass
        raise

    return final_size, hashlib.sha256(crt).hexdigest()
