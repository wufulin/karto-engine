#!/usr/bin/env python3
"""Pack a Switch 1 / Switch 2 game you own for Windows 11 x64 using droidplay-core + dynarmic.

Reuses Karto's cross-platform build-seeds, dm/tools/patch_nso.py (DM_TARGET=x64),
dm/android/tools/spv_build.py (Vulkan SPIR-V shaders), and dm/windows_x64/CMakeLists.txt
(llvm-mingw + dynarmic + Vulkan + WASAPI + XInput).

Personal self-use only: do not distribute exported executables or game assets.
SPDX-License-Identifier: MIT
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))
try:
    import fcntl  # noqa: F401
except ImportError:
    sys.path.append(str(REPO / "dm" / "android" / "tools" / "compat"))
if os.name == "nt":
    os.environ.setdefault("DM_REWRITE_J", "1")
os.environ.setdefault("PYTHONUTF8", "1")


def emit(progress_mode: str, event: dict) -> None:
    if progress_mode == "json":
        print(json.dumps(event, ensure_ascii=False), flush=True)
    else:
        msg = event.get("msg") or event.get("step") or ""
        pct = event.get("pct")
        if pct is not None:
            print(f"[{int(pct):3d}%] {msg}", flush=True)
        elif msg:
            print(msg, flush=True)


def default_data_dir() -> Path:
    override = os.environ.get("KARTO_DATA_DIR", "").strip()
    if override:
        return Path(override).expanduser()
    if os.name == "nt":
        base = os.environ.get("LOCALAPPDATA") or str(Path.home() / "AppData" / "Local")
        return Path(base) / "Karto"
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support" / "Karto"
    xdg = os.environ.get("XDG_DATA_HOME", "").strip()
    return (Path(xdg) if xdg else Path.home() / ".local" / "share") / "Karto"


def sanitize_filename(name: str) -> str:
    cleaned = re.sub(r'[<>:"/\\|?*\x00-\x1f]+', "_", name).strip(" .")
    return cleaned or "KartoGame"


def find_first(candidates: list[Path]) -> Path | None:
    for c in candidates:
        if c and c.exists():
            return c
    return None


def discover_toolchains(args: argparse.Namespace, data_dir: Path) -> dict[str, Path]:
    tc = data_dir / "toolchains"
    out: dict[str, Path] = {}

    # 1. llvm-mingw (x86_64-w64-mingw32-clang.exe)
    mingw_cands: list[Path] = []
    if args.llvm_mingw:
        mingw_cands.append(Path(args.llvm_mingw))
    if os.environ.get("KARTO_LLVM_MINGW"):
        mingw_cands.append(Path(os.environ["KARTO_LLVM_MINGW"]))
    if tc.is_dir():
        for d in sorted(tc.glob("llvm-mingw*"), reverse=True):
            mingw_cands.append(d)
    for d in mingw_cands:
        cc = d / "bin" / ("x86_64-w64-mingw32-clang.exe" if os.name == "nt" else "x86_64-w64-mingw32-clang")
        cxx = d / "bin" / ("x86_64-w64-mingw32-clang++.exe" if os.name == "nt" else "x86_64-w64-mingw32-clang++")
        if cc.is_file() and cxx.is_file():
            out["llvm_mingw"] = d
            out["cc"] = cc
            out["cxx"] = cxx
            break

    # 2. dynarmic install + build dir
    dyn_cands: list[Path] = []
    if args.dynarmic:
        dyn_cands.append(Path(args.dynarmic))
    if os.environ.get("KARTO_DYNARMIC_DIR"):
        dyn_cands.append(Path(os.environ["KARTO_DYNARMIC_DIR"]))
    dyn_cands.append(tc / "dynarmic-install")
    for d in dyn_cands:
        if (d / "lib" / "libdynarmic.a").is_file() and (d / "include" / "dynarmic").is_dir():
            out["dynarmic"] = d
            break

    dyn_build_cands: list[Path] = []
    if args.dynarmic_build:
        dyn_build_cands.append(Path(args.dynarmic_build))
    if os.environ.get("KARTO_DYNARMIC_BUILD_DIR"):
        dyn_build_cands.append(Path(os.environ["KARTO_DYNARMIC_BUILD_DIR"]))
    dyn_build_cands.append(tc / "dynarmic-build")
    for d in dyn_build_cands:
        if d.is_dir():
            out["dynarmic_build"] = d
            break

    # 3. CMake & Ninja
    cmake_cands = [Path(args.cmake)] if args.cmake else []
    ninja_cands = [Path(args.ninja)] if args.ninja else []
    sdk_dir = tc / "android-sdk"
    if sdk_dir.is_dir():
        for cm in sorted((sdk_dir / "cmake").glob("*"), reverse=True):
            cmake_cands.append(cm / "bin" / ("cmake.exe" if os.name == "nt" else "cmake"))
            ninja_cands.append(cm / "bin" / ("ninja.exe" if os.name == "nt" else "ninja"))
    for name, cands, key in (("cmake", cmake_cands, "cmake"), ("ninja", ninja_cands, "ninja")):
        found = find_first([p for p in cands if p.is_file()])
        if not found:
            w = shutil.which(name)
            if w:
                found = Path(w)
        if found:
            out[key] = found

    # 4. glslc (from NDK shader-tools or Vulkan SDK or PATH)
    glslc_cands = [Path(args.glslc)] if args.glslc else []
    if os.environ.get("KARTO_GLSLC"):
        glslc_cands.append(Path(os.environ["KARTO_GLSLC"]))
    if sdk_dir.is_dir():
        tag = "windows-x86_64" if os.name == "nt" else "darwin-x86_64"
        exe_name = "glslc.exe" if os.name == "nt" else "glslc"
        for ndk in sorted((sdk_dir / "ndk").glob("*"), reverse=True):
            glslc_cands.append(ndk / "shader-tools" / tag / exe_name)
    vk_sdk = os.environ.get("VULKAN_SDK")
    if vk_sdk:
        glslc_cands.append(Path(vk_sdk) / "Bin" / ("glslc.exe" if os.name == "nt" else "glslc"))
    found_glslc = find_first([p for p in glslc_cands if p.is_file()])
    if not found_glslc:
        w = shutil.which("glslc")
        if w:
            found_glslc = Path(w)
    if found_glslc:
        out["glslc"] = found_glslc

    return out


def resolve_existing_build(input_path: Path, title_id_arg: str | None) -> dict | None:
    """Detect if input_path is an existing <TID>_build directory or a Karto build-seed directory."""
    if input_path.is_dir() and (input_path / "seed.json").is_file():
        meta = json.loads((input_path / "seed.json").read_text(encoding="utf-8"))
        tid = (meta.get("titleId") or meta.get("title_id") or title_id_arg or input_path.name).upper()
        exefs = Path(meta.get("exefsDir") or (input_path / "exefs"))
        romfs = Path(meta.get("romfsPath") or (input_path / "RomFS.img"))
        if not romfs.exists():
            alt = input_path / "RomFS"
            if alt.exists():
                romfs = alt
        return {
            "title_id": tid,
            "game_name": meta.get("gameName") or meta.get("title") or tid,
            "version": str(meta.get("version") or "v0"),
            "work_dir": input_path,
            "exefs_dir": exefs,
            "romfs_path": romfs if romfs.exists() else None,
            "spv_dir": (input_path / "spv") if (input_path / "spv").is_dir() else None,
            "font_dir": (input_path / "font") if (input_path / "font").is_dir() else None,
            "aoc_dir": (input_path / "aoc") if (input_path / "aoc").is_dir() else None,
        }

    # Detect <TID>_build layout produced by build_android_from_nsp.py / build_ipa_from_nsp.py
    m = re.match(r"^([0-9A-Fa-f]{16})_build$", input_path.name)
    if input_path.is_dir() and m and (input_path / "extract").is_dir():
        tid = m.group(1).upper()
        vers = sorted(
            [d for d in (input_path / "extract").iterdir() if d.is_dir() and (d / "ExeFS").is_dir()],
            key=lambda p: p.name,
            reverse=True,
        )
        if vers:
            vdir = vers[0]
            romfs = vdir / "RomFS.img"
            if not romfs.exists():
                romfs = vdir / "RomFS"
            return {
                "title_id": tid,
                "game_name": read_profile_name(tid),
                "version": vdir.name,
                "work_dir": input_path,
                "exefs_dir": vdir / "ExeFS",
                "romfs_path": romfs if romfs.exists() else None,
                "spv_dir": (input_path / "spv") if (input_path / "spv").is_dir() else None,
                "font_dir": (input_path / "font") if (input_path / "font").is_dir() else None,
                "aoc_dir": (input_path / "aoc") if (input_path / "aoc").is_dir() else None,
            }
    return None


def read_profile_name(tid: str) -> str:
    prof = REPO / "dm" / "games" / tid / "game.toml"
    if prof.is_file():
        for line in prof.read_text(encoding="utf-8", errors="ignore").splitlines():
            m = re.match(r'^\s*name\s*=\s*"([^"]+)"', line)
            if m:
                return m.group(1)
    return tid


def rewrite_x64_modules(exefs_dir: Path, out_code_dir: Path, tid: str, progress_mode: str) -> Path:
    """Rewrite ARM64 NSOs in exefs_dir into out_code_dir using dm/tools/patch_nso.py with DM_TARGET=x64."""
    key_file = out_code_dir.parent / f"{out_code_dir.name}.key"
    patch_script = REPO / "dm" / "tools" / "patch_nso.py"
    nso_asm = REPO / "dm" / "tools" / "nso_asm.py"

    h = hashlib.sha256()
    for p in (patch_script, nso_asm):
        if p.is_file():
            h.update(p.read_bytes())
    mods = [n for n in ("main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4", "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9", "sdk") if (exefs_dir / n).is_file()]
    if "main" not in mods:
        raise RuntimeError(f"ExeFS missing 'main' NSO in {exefs_dir}")
    for n in mods:
        st = (exefs_dir / n).stat()
        h.update(f"{n}:{st.st_size}:{int(st.st_mtime)}".encode())
    digest = f"x64:{h.hexdigest()[:24]}"

    all_present = out_code_dir.is_dir() and all(
        (out_code_dir / f"{m}.patched.bin").is_file() and (out_code_dir / f"{m}.fixups.tsv").is_file()
        for m in mods
    )
    if all_present and key_file.is_file() and key_file.read_text(encoding="utf-8").strip() == digest:
        emit(progress_mode, {"ev": "step", "step": "rewrite", "pct": 38, "msg": f"Reusing cached DM_TARGET=x64 modules ({out_code_dir.name})"})
        return out_code_dir

    out_code_dir.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["DM_TARGET"] = "x64"
    env["DM_REWRITE_J"] = "1"
    env["PYTHONUTF8"] = "1"

    emit(progress_mode, {"ev": "step", "step": "rewrite", "pct": 25, "msg": f"Rewriting {len(mods)} NSO modules for Windows x64 (DM_TARGET=x64)..."})
    for idx, mod in enumerate(mods):
        if (out_code_dir / f"{mod}.patched.bin").is_file() and (out_code_dir / f"{mod}.fixups.tsv").is_file():
            # Reuse existing patched module if newer than source NSO & patch scripts
            out_mtime = (out_code_dir / f"{mod}.patched.bin").stat().st_mtime
            src_mtime = max((exefs_dir / mod).stat().st_mtime, patch_script.stat().st_mtime, nso_asm.stat().st_mtime)
            if out_mtime >= src_mtime:
                continue
        cmd = [sys.executable, "-B", str(patch_script), str(exefs_dir / mod), str(out_code_dir / mod)]
        r = subprocess.run(cmd, env=env, cwd=str(REPO))
        if r.returncode != 0:
            raise RuntimeError(f"patch_nso.py (DM_TARGET=x64) failed on '{mod}' with exit code {r.returncode}")
        pct = 25 + int(17 * (idx + 1) / len(mods))
        emit(progress_mode, {"ev": "step", "step": "rewrite", "pct": pct, "msg": f"Rewrote {mod} ({idx + 1}/{len(mods)})"})
    key_file.write_text(digest + "\n", encoding="utf-8")
    emit(progress_mode, {"ev": "step", "step": "rewrite", "pct": 42, "msg": f"Rewrote {len(mods)} modules into {out_code_dir}"})
    return out_code_dir


CJK_PROBE_CODEPOINTS = (0x4E2D, 0x6587, 0x5B9D, 0x53EF)   # 中 文 宝 可

STANDARD_FONT_CANDIDATES = (
    r"C:\Windows\Fonts\arialuni.ttf",
    r"C:\Windows\Fonts\msyh.ttc",
    r"C:\Windows\Fonts\msjh.ttc",
    r"C:\Windows\Fonts\Deng.ttf",
    r"C:\Windows\Fonts\simhei.ttf",
    r"C:\Windows\Fonts\simsun.ttc",
    r"C:\Windows\Fonts\YuGothR.ttc",
    r"C:\Windows\Fonts\malgun.ttf",
    r"C:\Windows\Fonts\arial.ttf",
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
)

WIN_LANGID_TO_DM_LANG = {
    0x0804: "zh-Hans",  # zh-CN
    0x1004: "zh-Hans",  # zh-SG
    0x0404: "zh-Hant",  # zh-TW
    0x0C04: "zh-Hant",  # zh-HK
    0x1404: "zh-Hant",  # zh-MO
    0x0411: "ja",
    0x0412: "ko",
    0x040C: "fr",
    0x0C0C: "fr-CA",
    0x0407: "de",
    0x040A: "es",
    0x080A: "es-419",
    0x0410: "it",
    0x0413: "nl",
    0x0419: "ru",
    0x0416: "pt-BR",
    0x0816: "pt",
    0x0809: "en-GB",
}


def map_locale_to_dm_lang(tag: str | None) -> str:
    """Map an OS locale tag (e.g. zh_CN, zh-Hans-CN, ja_JP) to a Horizon DM_LANG code."""
    if not tag:
        return "en-US"
    norm = tag.split(".", 1)[0].split("@", 1)[0].replace("_", "-").strip().lower()
    if not norm or norm in ("c", "posix"):
        return "en-US"
    if norm.startswith("zh"):
        if any(tok in norm for tok in ("hant", "-tw", "-hk", "-mo")):
            return "zh-Hant"
        return "zh-Hans"
    if norm.startswith("ja"):
        return "ja"
    if norm.startswith("ko"):
        return "ko"
    if norm.startswith("fr-ca"):
        return "fr-CA"
    if norm.startswith("fr"):
        return "fr"
    if norm.startswith("de"):
        return "de"
    if norm.startswith("it"):
        return "it"
    if norm.startswith("nl"):
        return "nl"
    if norm.startswith("ru"):
        return "ru"
    if norm.startswith("pt-br"):
        return "pt-BR"
    if norm.startswith("pt"):
        return "pt"
    if norm.startswith("es-419") or norm.startswith("es-mx") or norm.startswith("es-ar"):
        return "es-419"
    if norm.startswith("es"):
        return "es"
    if norm.startswith("en-gb"):
        return "en-GB"
    return "en-US"


def detect_default_dm_lang(explicit: str | None = None) -> str:
    if explicit and explicit.strip():
        return explicit.strip()
    env_lang = os.environ.get("DM_LANG", "").strip()
    if env_lang:
        return env_lang
    if os.name == "nt":
        try:
            import ctypes

            lang_id = int(ctypes.windll.kernel32.GetUserDefaultUILanguage())
            if lang_id in WIN_LANGID_TO_DM_LANG:
                return WIN_LANGID_TO_DM_LANG[lang_id]
            primary = lang_id & 0x3FF
            if primary == 0x04:  # LANG_CHINESE
                sub = (lang_id >> 10) & 0x3F
                return "zh-Hans" if sub in (0x02, 0x04) else "zh-Hant"
            if primary == 0x11:
                return "ja"
            if primary == 0x12:
                return "ko"
        except Exception:
            pass
    import locale

    loc = locale.getlocale()[0] or os.environ.get("LC_ALL") or os.environ.get("LANG")
    return map_locale_to_dm_lang(loc)


def _inspect_ttf(path: Path) -> tuple[bool, bool] | None:
    """Return (is_hinted, has_cjk) using fontTools, or None if fontTools is unavailable."""
    try:
        from fontTools.ttLib import TTCollection, TTFont
    except ImportError:
        return None
    try:
        if path.suffix.lower() == ".ttc":
            ttc = TTCollection(path, lazy=True)
            try:
                if not ttc.fonts:
                    return False, False
                f = ttc.fonts[0]
                ok_hint = "glyf" in f and "fpgm" in f and "prep" in f
                cm = f.getBestCmap() or {}
                return ok_hint, all(cp in cm for cp in CJK_PROBE_CODEPOINTS)
            finally:
                for font in ttc.fonts:
                    font.close()
        with TTFont(path, lazy=True) as f:
            ok_hint = "glyf" in f and "fpgm" in f and "prep" in f
            cm = f.getBestCmap() or {}
            return ok_hint, all(cp in cm for cp in CJK_PROBE_CODEPOINTS)
    except Exception:
        return False, False


def _extract_ttc_face0(src: Path, dst: Path) -> bool:
    try:
        from fontTools.ttLib import TTCollection
    except ImportError:
        return False
    tmp = dst.with_name(f".{dst.name}.{os.getpid()}.tmp")
    ttc = TTCollection(src)
    try:
        if not ttc.fonts:
            return False
        ttc.fonts[0].save(tmp)
    finally:
        for font in ttc.fonts:
            font.close()
    try:
        info = _inspect_ttf(tmp)
        if info is not None and not info[0]:
            tmp.unlink(missing_ok=True)
            return False
        os.replace(tmp, dst)
        return True
    except Exception:
        tmp.unlink(missing_ok=True)
        return False


def ensure_fonts(font_dir: Path, candidates: tuple[str, ...] | list[str] | None = None) -> Path:
    """Ensure font_dir/standard.ttf is a hinted standalone TrueType font with CJK coverage when available."""
    font_dir.mkdir(parents=True, exist_ok=True)
    std = font_dir / "standard.ttf"

    named = os.environ.get("STD_FONT", "").strip()
    raw_cands = [Path(named)] if named else [Path(p) for p in (candidates if candidates is not None else STANDARD_FONT_CANDIDATES)]
    existing_cands = [p for p in raw_cands if p.is_file()]

    std_info = _inspect_ttf(std) if std.is_file() else None
    if not named and std.is_file() and std_info is not None and std_info[0] and std_info[1]:
        return font_dir

    selected: Path | None = None
    selected_cjk = False
    for cand in existing_cands:
        info = _inspect_ttf(cand)
        if info is None:
            # fontTools unavailable: only standalone .ttf can be copied directly
            if cand.suffix.lower() != ".ttc":
                selected = cand
                selected_cjk = cand.stat().st_size >= 4 * 1024 * 1024
                break
            continue
        is_hinted, has_cjk = info
        if not is_hinted:
            continue
        if selected is None or (has_cjk and not selected_cjk):
            selected = cand
            selected_cjk = has_cjk
            if has_cjk:
                break

    if selected is None:
        return font_dir

    if not named and std.is_file():
        if std_info is not None:
            if std_info[0] and (std_info[1] or not selected_cjk):
                return font_dir
        elif not selected_cjk or std.stat().st_size >= 4 * 1024 * 1024:
            return font_dir

    if selected.suffix.lower() == ".ttc":
        _extract_ttc_face0(selected, std)
    elif not std.is_file() or std.stat().st_size != selected.stat().st_size:
        tmp = std.with_name(f".{std.name}.{os.getpid()}.tmp")
        try:
            shutil.copy2(selected, tmp)
            os.replace(tmp, std)
        except Exception:
            tmp.unlink(missing_ok=True)
            raise
    return font_dir


def build_host_exe(
    tid: str,
    build_dir: Path,
    tc: dict[str, Path],
    gfx_mode: str,
    games_dir: Path | None,
    progress_mode: str,
) -> Path:
    for req in ("cc", "cxx", "dynarmic", "cmake", "ninja"):
        if req not in tc:
            raise RuntimeError(f"Missing required Windows x64 toolchain component: {req}")
    if gfx_mode == "vk" and "glslc" not in tc:
        raise RuntimeError("Missing required glslc compiler for DM_GFX=vk")

    build_dir.mkdir(parents=True, exist_ok=True)
    cmake_args = [
        str(tc["cmake"]),
        "-G",
        "Ninja",
        "-S",
        (REPO / "dm" / "windows_x64").as_posix(),
        "-B",
        build_dir.as_posix(),
        f"-DCMAKE_MAKE_PROGRAM={tc['ninja'].as_posix()}",
        f"-DCMAKE_C_COMPILER={tc['cc'].as_posix()}",
        f"-DCMAKE_CXX_COMPILER={tc['cxx'].as_posix()}",
        f"-DPython3_EXECUTABLE={Path(sys.executable).as_posix()}",
        f"-DDYNARMIC_DIR={tc['dynarmic'].as_posix()}",
        f"-DGAME={tid}",
        f"-DDM_GFX={gfx_mode}",
    ]
    if "dynarmic_build" in tc:
        cmake_args.append(f"-DDYNARMIC_BUILD_DIR={tc['dynarmic_build'].as_posix()}")
    if "glslc" in tc:
        cmake_args.append(f"-DGLSLC_EXE={tc['glslc'].as_posix()}")
    if games_dir:
        cmake_args.append(f"-DDM_GAMES_DIR={games_dir.as_posix()}")

    emit(progress_mode, {"ev": "step", "step": "cmake", "pct": 62, "msg": f"Configuring dmhost_x64_{tid}.exe (DM_GFX={gfx_mode})..."})
    r = subprocess.run(cmake_args, cwd=str(REPO))
    if r.returncode != 0:
        raise RuntimeError(f"CMake configure failed ({r.returncode})")

    emit(progress_mode, {"ev": "step", "step": "compile", "pct": 72, "msg": f"Compiling dmhost_x64_{tid}.exe..."})
    r = subprocess.run([str(tc["cmake"]), "--build", build_dir.as_posix(), "-j", str(max(2, os.cpu_count() or 4))], cwd=str(REPO))
    if r.returncode != 0:
        raise RuntimeError(f"CMake build failed ({r.returncode})")

    exe = build_dir / f"dmhost_x64_{tid}.exe"
    if not exe.is_file():
        raise RuntimeError(f"Expected host executable not produced: {exe}")
    return exe


def link_or_copy_file(src: Path, dst: Path, portable: bool) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        dst.unlink()
    if not portable:
        try:
            os.link(src, dst)
            return
        except OSError:
            pass
    shutil.copy2(src, dst)


def stage_dir(src: Path, dst: Path, portable: bool, allow_junction: bool = False) -> None:
    if dst.is_symlink():
        dst.unlink()
    elif dst.exists():
        # Remove existing junction or directory safely
        if os.name == "nt":
            try:
                os.rmdir(dst)
            except OSError:
                shutil.rmtree(dst)
        else:
            shutil.rmtree(dst)
    if not portable and allow_junction and os.name == "nt":
        r = subprocess.run(["cmd", "/c", "mklink", "/J", str(dst), str(src)], capture_output=True)
        if r.returncode == 0:
            return
    shutil.copytree(src, dst)


def pack_output(
    out_dir: Path,
    exe_path: Path,
    tid: str,
    game_name: str,
    code_dir: Path,
    romfs_path: Path | None,
    spv_dir: Path | None,
    font_dir: Path | None,
    aoc_dir: Path | None,
    save_dir: Path,
    cache_file: Path,
    portable: bool,
    progress_mode: str,
    default_lang: str = "en-US",
) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    emit(progress_mode, {"ev": "step", "step": "pack", "pct": 88, "msg": f"Packing Windows bundle → {out_dir}"})

    out_exe = out_dir / exe_path.name
    shutil.copy2(exe_path, out_exe)

    stage_dir(code_dir, out_dir / "code", portable=True)
    if font_dir and font_dir.is_dir():
        stage_dir(font_dir, out_dir / "font", portable=True)
    if aoc_dir and aoc_dir.is_dir():
        out_aoc = out_dir / "aoc"
        out_aoc.mkdir(parents=True, exist_ok=True)
        for f in aoc_dir.iterdir():
            if f.is_file():
                link_or_copy_file(f, out_aoc / f.name, portable)

    staged_romfs: Path | None = None
    if romfs_path and romfs_path.exists():
        if romfs_path.is_file():
            staged_romfs = out_dir / "RomFS.img"
            link_or_copy_file(romfs_path, staged_romfs, portable)
        else:
            staged_romfs = out_dir / "RomFS"
            stage_dir(romfs_path, staged_romfs, portable=portable, allow_junction=True)

    staged_spv: Path | None = None
    if spv_dir and spv_dir.is_dir():
        staged_spv = out_dir / "spv"
        stage_dir(spv_dir, staged_spv, portable=portable, allow_junction=True)

    save_dir.mkdir(parents=True, exist_ok=True)
    cache_file.parent.mkdir(parents=True, exist_ok=True)

    manifest = {
        "schemaVersion": 1,
        "brand": "Karto",
        "engine": "droidplay-x64",
        "titleId": tid,
        "gameName": game_name,
        "executable": out_exe.name,
        "codeDir": "code",
        "romfsPath": staged_romfs.name if staged_romfs else None,
        "spvDir": "spv" if staged_spv else None,
        "fontDir": "font" if (out_dir / "font").is_dir() else None,
        "aocDir": "aoc" if (out_dir / "aoc").is_dir() else None,
        "saveDir": str(save_dir),
        "pipelineCachePath": str(cache_file),
        "defaultLang": default_lang,
        "saveCompat": "四端同源 · 与 Mac / iOS / Android (DM_SAVE) 存档互通",
        "disclaimer": "仅限自用 — 由您合法拥有的游戏备份在本地生成，禁止分享或二次分发。",
    }
    (out_dir / "karto-win.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    bat = f"""@echo off
chcp 65001 >nul
setlocal
set "ROOT=%~dp0"
set "DM_ROMFS=%ROOT%{staged_romfs.name if staged_romfs else 'RomFS.img'}"
set "DM_SPV_DIR=%ROOT%spv"
set "DM_FONT_DIR=%ROOT%font"
if exist "%ROOT%aoc" set "DM_AOC_DIR=%ROOT%aoc"
set "DM_SAVE={save_dir}"
set "DM_PIPELINE_CACHE={cache_file}"
set "DM_AUDIO=1"
set "DM_OPMODE=1"
if not defined DM_LANG set "DM_LANG={default_lang}"
"%ROOT%{out_exe.name}" "%ROOT%code" %*
"""
    (out_dir / "Launch.bat").write_text(bat, encoding="utf-8", newline="\r\n")
    (out_dir / "README-SELF-USE-ONLY.txt").write_text(
        "Karto Windows 11 x64 原生导出产物（droidplay-x64 引擎）\n"
        "======================================================\n"
        f"游戏：{game_name} ({tid})\n"
        f"存档目录（四端同源 DM_SAVE）：{save_dir}\n"
        "声明：本产物仅限个人合法备份自用，禁止上传、分享或用于任何商业用途。\n",
        encoding="utf-8",
    )
    emit(progress_mode, {"ev": "done", "pct": 100, "outputDir": str(out_dir), "executable": str(out_exe), "msg": f"Windows x64 bundle ready: {out_exe}"})
    return out_exe


def parse_args(argv: list[str]) -> argparse.Namespace:
    ap = argparse.ArgumentParser(description="Build & pack a Switch game for Windows 11 x64 (droidplay-x64).")
    ap.add_argument("input", nargs="?", help="Game NSP/XCI/NUP folder, build-seed folder, or <TID>_build folder")
    ap.add_argument("-k", "--keys", help="Path to prod.keys (not needed for .nup or existing build-seed)")
    ap.add_argument("--title-id", help="Override 16-hex Title ID")
    ap.add_argument("--out", help="Output bundle folder (default: <KARTO_DATA_DIR>/exports/windows/<Game>)")
    ap.add_argument("--save-seed", help="Optional Karto build-seeds root directory")
    ap.add_argument("--save-dir", help="Isolated DM_SAVE directory (default: <KARTO_DATA_DIR>/saves/<TID>/save)")
    ap.add_argument("--work-dir", help="Working build directory")
    ap.add_argument("--llvm-mingw", help="Path to llvm-mingw root (containing bin/x86_64-w64-mingw32-clang.exe)")
    ap.add_argument("--dynarmic", help="Path to dynarmic install prefix (include/ + lib/libdynarmic.a)")
    ap.add_argument("--dynarmic-build", help="Path to dynarmic build directory (for libZycore.a if outside install)")
    ap.add_argument("--cmake", help="Path to cmake executable")
    ap.add_argument("--ninja", help="Path to ninja executable")
    ap.add_argument("--glslc", help="Path to glslc shader compiler")
    ap.add_argument("--gfx", choices=("vk", "null"), default="vk", help="Graphics replay backend (default: vk)")
    ap.add_argument("--lang", help="Default Horizon DM_LANG written to Launch.bat (default: auto-detect host UI language)")
    ap.add_argument("--portable", action="store_true", help="Copy RomFS.img and spv/ instead of hardlinking/junctioning")
    ap.add_argument("--no-build", action="store_true", help="Only inspect/check toolchain without compiling")
    ap.add_argument("--check", action="store_true", help="Print discovered Windows x64 toolchain JSON and exit")
    ap.add_argument("--progress", choices=("text", "json"), default="text")
    ap.add_argument("--experimental", action="store_true", help="Allow provisional profile for games without dm/games/<TID>")
    return ap.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    data_dir = default_data_dir()
    tc = discover_toolchains(args, data_dir)

    if args.check:
        report = {
            "ready": all(k in tc for k in ("cc", "cxx", "dynarmic", "cmake", "ninja")) and (args.gfx != "vk" or "glslc" in tc),
            "dataDir": str(data_dir),
            "toolchains": {k: str(v) for k, v in tc.items()},
        }
        print(json.dumps(report, ensure_ascii=False, indent=2))
        return 0 if report["ready"] else 1

    if not args.input:
        print("error: input path is required (or pass --check)", file=sys.stderr)
        return 2

    input_path = Path(args.input).resolve()
    info = resolve_existing_build(input_path, args.title_id)

    if info is None:
        # Delegate extraction + SPIR-V shader translation to build_android_from_nsp.py (--no-push / extract)
        emit(args.progress, {"ev": "step", "step": "extract", "pct": 8, "msg": f"Extracting & translating shaders from {input_path.name}..."})
        android_script = REPO / "scripts" / "build_android_from_nsp.py"
        if not android_script.is_file():
            raise RuntimeError(f"Missing {android_script}")
        # Run build_ipa_from_nsp extraction + spv_build through build_android_from_nsp if no existing build dir
        cmd = [sys.executable, "-B", str(android_script), str(input_path), "--no-push", "--progress", args.progress]
        if args.keys:
            cmd += ["-k", args.keys]
        if args.save_seed:
            cmd += ["--save-seed", args.save_seed]
        r = subprocess.run(cmd, cwd=str(REPO))
        if r.returncode != 0:
            raise RuntimeError(f"Extraction/shader step failed ({r.returncode})")
        # Locate newly produced <TID>_build beside input
        parent = input_path if input_path.is_dir() else input_path.parent
        candidates = sorted(parent.glob("*_build"), key=lambda p: p.stat().st_mtime, reverse=True)
        for c in candidates:
            info = resolve_existing_build(c, args.title_id)
            if info:
                break
        if info is None:
            raise RuntimeError(f"Could not locate extracted <TID>_build directory under {parent}")

    tid = info["title_id"]
    game_name = info["game_name"]
    work_dir = Path(args.work_dir) if args.work_dir else info["work_dir"]
    games_dir = None
    if not (REPO / "dm" / "games" / tid).is_dir():
        prov = work_dir / "profile"
        if args.experimental and prov.is_dir():
            games_dir = prov
        else:
            raise RuntimeError(f"No game profile dm/games/{tid}; pass --experimental if using a provisional profile")

    code_dir = rewrite_x64_modules(info["exefs_dir"], work_dir / f"patched_x64_{info['version']}", tid, args.progress)
    font_dir = ensure_fonts(info["font_dir"] or (work_dir / "font"))
    default_lang = detect_default_dm_lang(args.lang)

    if args.no_build:
        emit(args.progress, {"ev": "done", "pct": 100, "msg": f"Dry check complete for {game_name} ({tid})"})
        return 0

    host_build_dir = data_dir / "build-work" / tid / f"x64-host-{args.gfx}"
    exe_path = build_host_exe(tid, host_build_dir, tc, args.gfx, games_dir, args.progress)

    out_dir = Path(args.out) if args.out else data_dir / "exports" / "windows" / sanitize_filename(game_name)
    save_dir = Path(args.save_dir) if args.save_dir else data_dir / "saves" / tid / "save"
    cache_file = data_dir / "cache" / tid / "pipeline.cache"

    pack_output(
        out_dir=out_dir,
        exe_path=exe_path,
        tid=tid,
        game_name=game_name,
        code_dir=code_dir,
        romfs_path=info["romfs_path"],
        spv_dir=info["spv_dir"],
        font_dir=font_dir,
        aoc_dir=info["aoc_dir"],
        save_dir=save_dir,
        cache_file=cache_file,
        portable=args.portable,
        progress_mode=args.progress,
        default_lang=default_lang,
    )
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
