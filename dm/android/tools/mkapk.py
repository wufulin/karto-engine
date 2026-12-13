#!/usr/bin/env python3
# MIT License
# Copyright (c) 2026 seedds (from shirai91/nx2android nxnative/dm/android/apk/mkapk.py)
#
# Adapted for Karto standalone game APKs (2026):
#   - Encodes AndroidManifest.xml (binary AXML) matching AndroidManifest.game.xml with zero aapt2/JDK.
#   - Encodes resources.arsc for the game's JPEG/PNG launcher icon (or bundled Karto fallback PNG).
#   - Packs precompiled classes.dex + 16 KiB-aligned ZIP_STORED arm64-v8a .so libs + assets/game/ + APK v2 signature.
from __future__ import annotations

import hashlib
import json
import os
import struct
import zipfile
from pathlib import Path
from typing import Iterable, Tuple, Union

import apksign

ANDROID_NS = "http://schemas.android.com/apk/res/android"
MIN_SDK = 29
TARGET_SDK = 34
COMPILE_SDK = 35
COMPILE_SDK_CODENAME = "15"

# Exact android:configChanges from AndroidManifest.game.xml:
# orientation|screenSize|smallestScreenSize|screenLayout|keyboardHidden|keyboard|navigation|uiMode|density
GAME_CONFIG_CHANGES = 0x00001FF0

# Framework public attribute resource IDs (verified against aapt2 dump xmltree on AndroidManifest.game.xml)
ATTR_IDS = {
    "theme": 0x01010000,
    "label": 0x01010001,
    "icon": 0x01010002,
    "name": 0x01010003,
    "hasCode": 0x0101000C,
    "debuggable": 0x0101000F,
    "exported": 0x01010010,
    "launchMode": 0x0101001D,
    "screenOrientation": 0x0101001E,
    "configChanges": 0x0101001F,
    "value": 0x01010024,
    "resource": 0x01010025,
    "minSdkVersion": 0x0101020C,
    "versionCode": 0x0101021B,
    "versionName": 0x0101021C,
    "targetSdkVersion": 0x01010270,
    "glEsVersion": 0x01010281,
    "required": 0x0101028E,
    "isGame": 0x010103F4,
    "extractNativeLibs": 0x010104EA,
    "resizeableActivity": 0x010104F6,
    "version": 0x01010519,
    "roundIcon": 0x0101052C,
    "appCategory": 0x01010545,
    "compileSdkVersion": 0x01010572,
    "compileSdkVersionCodename": 0x01010573,
    "shell": 0x01010594,
}

# Typed value types
T_REF = 0x01
T_STRING = 0x03
T_INT_DEC = 0x10
T_INT_HEX = 0x11
T_BOOL = 0x12

ICON_ID = 0x7F010000
THEME_MATERIAL_NOACTIONBAR_FULLSCREEN = 0x0103022F
THEME_NOTITLEBAR_FULLSCREEN = 0x01030007


def _walk_attrs(node):
    for a in node[1]:
        yield a
    for k in node[2]:
        yield from _walk_attrs(k)


def _utf16_pool_entry(text: str) -> bytes:
    u = text.encode("utf-16-le")
    nchars = len(u) // 2
    if nchars >= 0x8000:
        header = struct.pack(">HH", 0x8000 | (nchars >> 16), nchars & 0xFFFF)
        # UTF-16 length in ResStringPool uses little-endian 16-bit units (high word first with 0x8000 bit)
        header = struct.pack("<HH", 0x8000 | (nchars >> 16), nchars & 0xFFFF)
    else:
        header = struct.pack("<H", nchars)
    return header + u + b"\0\0"


def encode_axml(root) -> bytes:
    """Encode an XML tree into Android binary XML (AXML) with zero external tools."""
    res_names = sorted({name for is_ns, name, _ in _walk_attrs(root) if is_ns and name in ATTR_IDS}, key=lambda n: ATTR_IDS[n])
    strings: list[str] = list(res_names)

    def s(x: str) -> int:
        if x not in strings:
            strings.append(x)
        return strings.index(x)

    s("android")
    s(ANDROID_NS)
    body: list[bytes] = []

    def chunk(t: int, hsize: int, payload: bytes) -> bytes:
        return struct.pack("<HHI", t, hsize, 8 + len(payload)) + payload

    line = [1]

    def emit_node(n) -> None:
        tag, attrs, kids = n
        enc = []
        for is_ns, name, v in attrs:
            ns = s(ANDROID_NS) if is_ns else 0xFFFFFFFF
            if isinstance(v, bool):
                raw, dt, data = 0xFFFFFFFF, T_BOOL, 0xFFFFFFFF if v else 0
            elif isinstance(v, int):
                raw, dt, data = 0xFFFFFFFF, T_INT_DEC, v
            elif isinstance(v, tuple):
                raw, dt, data = 0xFFFFFFFF, (T_REF if v[0] == "ref" else T_INT_HEX), v[1]
            else:
                idx = s(str(v))
                raw, dt, data = idx, T_STRING, idx
            sort_key = ATTR_IDS.get(name, 0xFFFFFFFF) if is_ns else 0xFFFFFFFF
            enc.append((sort_key, struct.pack("<IIIHBBI", ns, s(name), raw, 8, 0, dt, data)))
        enc.sort(key=lambda item: item[0])
        a_bytes = b"".join(e for _, e in enc)
        body.append(
            chunk(
                0x0102,
                16,
                struct.pack("<II", line[0], 0xFFFFFFFF)
                + struct.pack("<IIHHHHHH", 0xFFFFFFFF, s(tag), 20, 20, len(attrs), 0, 0, 0)
                + a_bytes,
            )
        )
        line[0] += 1
        for k in kids:
            emit_node(k)
        body.append(chunk(0x0103, 16, struct.pack("<IIII", line[0], 0xFFFFFFFF, 0xFFFFFFFF, s(tag))))
        line[0] += 1

    ns_payload = struct.pack("<IIII", 1, 0xFFFFFFFF, s("android"), s(ANDROID_NS))
    emit_node(root)
    nodes = chunk(0x0100, 16, ns_payload) + b"".join(body) + chunk(0x0101, 16, ns_payload)

    offs: list[int] = []
    data = bytearray()
    for x in strings:
        offs.append(len(data))
        data += _utf16_pool_entry(x)
    while len(data) % 4:
        data.append(0)
    hdr = struct.pack("<IIIII", len(strings), 0, 0, 28 + 4 * len(strings), 0)
    pool = chunk(0x0001, 28, hdr + b"".join(struct.pack("<I", o) for o in offs) + bytes(data))
    rmap = chunk(0x0180, 8, b"".join(struct.pack("<I", ATTR_IDS[n]) for n in res_names))
    return chunk(0x0003, 8, pool + rmap + nodes)


def _rchunk(t: int, hsize: int, header: bytes, body: bytes = b"") -> bytes:
    return struct.pack("<HHI", t, hsize, hsize + len(body)) + header + body


def _string_pool(strings: list[str]) -> bytes:
    offs: list[int] = []
    data = bytearray()
    for x in strings:
        offs.append(len(data))
        data += _utf16_pool_entry(x)
    while len(data) % 4:
        data.append(0)
    return _rchunk(
        0x0001,
        28,
        struct.pack("<IIIII", len(strings), 0, 0, 28 + 4 * len(strings), 0),
        b"".join(struct.pack("<I", o) for o in offs) + bytes(data),
    )


def encode_icon_resources_arsc(package_name: str, icon_res_path: str) -> bytes:
    """Build a minimal valid resources.arsc declaring drawable/icon (0x7f010000) -> icon_res_path."""
    default_cfg = struct.pack("<I", 64) + b"\0" * 60
    paths = [icon_res_path]
    types = _string_pool(["drawable"])
    keys = _string_pool(["icon"])
    type_spec = _rchunk(0x0202, 16, struct.pack("<BBHI", 1, 0, 0, 1), struct.pack("<I", 0))
    entry = struct.pack("<HHI", 8, 0, 0) + struct.pack("<HBBI", 8, 0, T_STRING, 0)
    type_chunk = _rchunk(
        0x0201,
        20 + 64,
        struct.pack("<BBHII", 1, 0, 0, 1, 20 + 64 + 4) + default_cfg,
        struct.pack("<I", 0) + entry,
    )
    typs = type_spec + type_chunk
    name_utf16 = package_name.encode("utf-16-le")[:254].ljust(256, b"\0")
    pkg = _rchunk(
        0x0200,
        288,
        struct.pack("<I", 0x7F) + name_utf16 + struct.pack("<IIIII", 288, 1, 288 + len(types), 1, 0),
        types + keys + typs,
    )
    return _rchunk(0x0002, 12, struct.pack("<I", 1), _string_pool(paths) + pkg)


def _manifest_activity_classes(manifest_xml_path: Path) -> tuple[str, str]:
    """Read the launcher and game Activity class names from AndroidManifest.game.xml."""
    import xml.etree.ElementTree as ET

    ns = "{http://schemas.android.com/apk/res/android}"
    root = ET.parse(manifest_xml_path).getroot()
    names = [
        el.attrib[f"{ns}name"]
        for el in root.findall(".//activity")
        if f"{ns}name" in el.attrib
    ]
    start_cls = next((n for n in names if n.endswith(".GameStart")), None)
    game_cls = next((n for n in names if n.endswith(".GameActivity")), None)
    if not start_cls or not game_cls:
        raise ValueError(f"Could not find GameStart/GameActivity classes in {manifest_xml_path}")
    return start_cls, game_cls


def build_game_manifest_tree(
    package_name: str,
    lib_name: str,
    label: str,
    start_activity_class: str,
    game_activity_class: str,
    version_name: str = "0.1",
    version_code: int = 1,
    has_icon: bool = True,
):
    app_attrs: list[tuple[bool, str, object]] = [(True, "label", label)]
    if has_icon:
        app_attrs.append((True, "icon", ("ref", ICON_ID)))
        app_attrs.append((True, "roundIcon", ("ref", ICON_ID)))
    app_attrs.extend([
        (True, "hasCode", True),
        (True, "isGame", True),
        (True, "extractNativeLibs", True),
        (True, "resizeableActivity", False),
        (True, "appCategory", 0),
    ])

    return (
        "manifest",
        [
            (False, "package", package_name),
            (True, "versionCode", version_code),
            (True, "versionName", version_name),
            (True, "compileSdkVersion", COMPILE_SDK),
            (True, "compileSdkVersionCodename", COMPILE_SDK_CODENAME),
        ],
        [
            ("uses-sdk", [(True, "minSdkVersion", MIN_SDK), (True, "targetSdkVersion", TARGET_SDK)], []),
            (
                "uses-feature",
                [
                    (True, "name", "android.hardware.vulkan.version"),
                    (True, "version", ("hex", 0x00401000)),
                    (True, "required", True),
                ],
                [],
            ),
            ("uses-feature", [(True, "glEsVersion", ("hex", 0x00030000))], []),
            ("uses-permission", [(True, "name", "android.permission.VIBRATE")], []),
            (
                "application",
                app_attrs,
                [
                    ("profileable", [(True, "shell", True)], []),
                    (
                        "activity",
                        [
                            (True, "name", start_activity_class),
                            (True, "exported", True),
                            (True, "screenOrientation", 6),
                            (True, "theme", ("ref", THEME_MATERIAL_NOACTIONBAR_FULLSCREEN)),
                            (True, "configChanges", ("hex", GAME_CONFIG_CHANGES)),
                        ],
                        [
                            (
                                "intent-filter",
                                [],
                                [
                                    ("action", [(True, "name", "android.intent.action.MAIN")], []),
                                    ("category", [(True, "name", "android.intent.category.LAUNCHER")], []),
                                ],
                            )
                        ],
                    ),
                    (
                        "activity",
                        [
                            (True, "name", game_activity_class),
                            (True, "exported", False),
                            (True, "launchMode", 2),
                            (True, "screenOrientation", 6),
                            (True, "theme", ("ref", THEME_NOTITLEBAR_FULLSCREEN)),
                            (True, "configChanges", ("hex", GAME_CONFIG_CHANGES)),
                        ],
                        [
                            (
                                "meta-data",
                                [
                                    (True, "name", "android.app.lib_name"),
                                    (True, "value", lib_name),
                                ],
                                [],
                            )
                        ],
                    ),
                ],
            ),
        ],
    )


def hash_java_sources(java_dir: Path) -> str:
    h = hashlib.sha256()
    for p in sorted(java_dir.rglob("*.java"), key=lambda item: item.relative_to(java_dir).as_posix()):
        if not p.is_file():
            continue
        rel = p.relative_to(java_dir).as_posix()
        h.update(rel.encode("utf-8") + b"\0" + p.read_bytes().replace(b"\r\n", b"\n") + b"\0")
    return h.hexdigest()


def find_precompiled_dex(engine_root: Path, explicit: str | None = None) -> tuple[Path | None, Path | None]:
    """Locate a verified precompiled `classes.dex` template and optional default PNG icon."""
    candidates: list[Path] = []
    if explicit:
        candidates.append(Path(explicit).expanduser())
    env_dex = os.environ.get("KARTO_DEX_TEMPLATE", "").strip()
    if env_dex:
        candidates.append(Path(env_dex).expanduser())
    candidates.extend([
        engine_root.parent / "tools" / "dex_template" / "classes.dex",
        engine_root / "dm" / "android" / "apk" / "classes.dex",
    ])
    java_dir = engine_root / "dm" / "android" / "java"
    java_sha = hash_java_sources(java_dir) if java_dir.is_dir() else None

    for dex in candidates:
        if not dex.is_file():
            continue
        manifest_path = dex.parent / "manifest.json"
        if manifest_path.is_file():
            try:
                manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            except Exception:
                continue
            expected_dex = manifest.get("dex_sha256", "")
            actual_dex = hashlib.sha256(dex.read_bytes()).hexdigest()
            if expected_dex and actual_dex != expected_dex:
                continue
            expected_java = manifest.get("java_sources_sha256", "")
            if java_sha and expected_java and expected_java != java_sha:
                continue
        fallback_icon = dex.parent / "default_icon.png"
        return dex, (fallback_icon if fallback_icon.is_file() else None)
    return None, None


def pack_game_apk(
    *,
    title_id: str,
    package_name: str,
    so_path: Union[str, Path],
    extra_libs: Iterable[Union[str, Path]],
    game_dir: Union[str, Path],
    dex_path: Union[str, Path],
    keystore_path: Union[str, Path],
    out_apk: Union[str, Path],
    label: str,
    icon_path: Union[str, Path, None] = None,
    fallback_icon_path: Union[str, Path, None] = None,
    romfs_path: Union[str, Path, None] = None,
    version_name: str = "0.1",
    keystore_password: str = "android",
    keystore_alias: str = "karto",
) -> tuple[int, str]:
    """Assemble, 16 KiB-align, and APK v2-sign a Karto standalone game APK without JDK or Android build-tools."""
    tid_upper = title_id.upper()
    lib_name = f"dmhost_{tid_upper}"

    chosen_icon = Path(icon_path) if icon_path else (Path(fallback_icon_path) if fallback_icon_path else None)
    icon_res_path: str | None = None
    if chosen_icon and chosen_icon.is_file():
        ext = chosen_icon.suffix.lower()
        if ext not in (".jpg", ".jpeg", ".png"):
            raise ValueError(f"--icon must be a JPEG or PNG: {chosen_icon}")
        icon_res_path = "res/drawable/icon" + (".jpg" if ext == ".jpeg" else ext)

    manifest_xml_path = Path(__file__).resolve().parent.parent / "apk" / "AndroidManifest.game.xml"
    start_cls, game_cls = _manifest_activity_classes(manifest_xml_path)
    manifest_tree = build_game_manifest_tree(
        package_name=package_name,
        lib_name=lib_name,
        label=label,
        start_activity_class=start_cls,
        game_activity_class=game_cls,
        version_name=version_name or "0.1",
        version_code=1,
        has_icon=icon_res_path is not None,
    )
    manifest_bytes = encode_axml(manifest_tree)

    entries: list[tuple[str, Union[bytes, Path, str], int, int]] = [
        ("AndroidManifest.xml", manifest_bytes, apksign.ZIP_DEFLATED, 1),
    ]
    if icon_res_path and chosen_icon is not None:
        # Android 11+ (targetSdk >= 30) requires resources.arsc to be uncompressed (ZIP_STORED) and 4-byte aligned.
        arsc_bytes = encode_icon_resources_arsc(package_name, icon_res_path)
        entries.append((icon_res_path, chosen_icon, apksign.ZIP_STORED, 4))
        entries.append(("resources.arsc", arsc_bytes, apksign.ZIP_STORED, 4))

    entries.append(("classes.dex", Path(dex_path), apksign.ZIP_DEFLATED, 1))

    # Every arm64-v8a native library MUST be ZIP_STORED and aligned on 16 KiB page boundaries.
    entries.append((f"lib/arm64-v8a/{os.path.basename(str(so_path))}", Path(so_path), apksign.ZIP_STORED, 16384))
    for lib in sorted(set(str(p) for p in extra_libs), key=os.path.basename):
        entries.append((f"lib/arm64-v8a/{os.path.basename(lib)}", Path(lib), apksign.ZIP_STORED, 16384))

    gdir = Path(game_dir)
    for root, _, fs in sorted(os.walk(gdir, followlinks=True)):
        for f in sorted(fs):
            path = Path(root) / f
            rel = path.relative_to(gdir).as_posix()
            if rel == "RomFS.img":
                continue
            if rel == "spv.zip":
                entries.append((f"assets/game/{rel}", path, apksign.ZIP_STORED, 4))
            elif rel.lower().endswith(".so"):
                entries.append((f"assets/game/{rel}", path, apksign.ZIP_STORED, 16384))
            else:
                entries.append((f"assets/game/{rel}", path, apksign.ZIP_DEFLATED, 1))

    if romfs_path:
        # GameStart opens assets/game/RomFS.img with AssetManager.openFd, which requires uncompressed ZIP_STORED + 4-byte alignment.
        entries.append(("assets/game/RomFS.img", Path(romfs_path), apksign.ZIP_STORED, 4))

    k, crt = apksign.load_or_create_signing_key(
        keystore_path,
        password=keystore_password,
        alias=keystore_alias,
        cn="Karto User",
    )
    return apksign.write_signed_apk(out_apk, entries, k, crt, allow_zip64=False)
