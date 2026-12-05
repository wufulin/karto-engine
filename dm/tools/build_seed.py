#!/usr/bin/env python3
"""Persistent build-seed cache (Schema v1) shared between Karto Mac/iOS and Android builds.

Persists extracted game assets (ExeFS/, RomFS.img with DMROMFS1 header, control.nacp, icon.jpg,
and aoc/<index>.img) under `<seed-root>/<TitleID16>/` using APFS copy-on-write clones on macOS
so rebuilding for another target or refreshing after an engine update works without original
NSP/NSZ/XCI files or prod.keys.
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

SEED_SCHEMA_VERSION = 1
ROMFS_MAGIC = b"DMROMFS1"
_TID_RE = re.compile(r"^[0-9A-Fa-f]{16}$")
_VER_RE = re.compile(r"^v(\d+)$")
_AOC_RE = re.compile(r"^([1-9][0-9]*)\.img$")


class SeedError(RuntimeError):
    """Raised when a build seed is missing, malformed, or fails integrity checks."""


def default_seed_root(env: dict[str, str] | None = None) -> Path:
    env_map = os.environ if env is None else env
    override = env_map.get("KARTO_BUILD_SEEDS_DIR", "").strip()
    if override:
        return Path(override).expanduser()
    data_override = env_map.get("KARTO_DATA_DIR", "").strip()
    if data_override:
        return Path(data_override).expanduser() / "build-seeds"
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support" / "Karto" / "build-seeds"
    if os.name == "nt" and env_map.get("LOCALAPPDATA"):
        return Path(env_map["LOCALAPPDATA"]) / "Karto" / "build-seeds"
    xdg = env_map.get("XDG_DATA_HOME", "").strip()
    base = Path(xdg) if sys.platform.startswith("linux") and os.path.isabs(xdg) else Path.home() / ".local" / "share"
    return base / "Karto" / "build-seeds"


def _clone_file(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        dst.unlink()
    if sys.platform == "darwin":
        r = subprocess.run(["/bin/cp", "-c", str(src), str(dst)], capture_output=True)
        if r.returncode == 0:
            return
    shutil.copy2(src, dst)


def _clone_tree(src: Path, dst: Path) -> None:
    if dst.exists():
        shutil.rmtree(dst)
    dst.parent.mkdir(parents=True, exist_ok=True)
    if sys.platform == "darwin":
        r = subprocess.run(["/bin/cp", "-R", "-c", str(src), str(dst)], capture_output=True)
        if r.returncode == 0:
            return
    shutil.copytree(src, dst)


def _check_romfs_image(path: Path, expected_bytes: int | None = None) -> int:
    if not path.is_file():
        raise SeedError(f"Missing RomFS.img in seed: {path}")
    size = path.stat().st_size
    with path.open("rb") as f:
        magic = f.read(len(ROMFS_MAGIC))
    if magic != ROMFS_MAGIC:
        raise SeedError(f"Invalid RomFS.img header in {path} (expected {ROMFS_MAGIC!r}, got {magic!r})")
    if expected_bytes is not None and size != expected_bytes:
        raise SeedError(f"RomFS.img size mismatch in {path}: expected {expected_bytes:,} B, got {size:,} B")
    return size


def is_seed_dir(path: Path) -> bool:
    p = Path(path)
    manifest = p / "seed.json"
    if not (p.is_dir() and manifest.is_file()):
        return False
    try:
        meta = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return False
    return isinstance(meta, dict) and meta.get("schema") == SEED_SCHEMA_VERSION and bool(_TID_RE.fullmatch(str(meta.get("title_id", ""))))


def validate_seed(seed_dir: Path) -> dict:
    root = Path(seed_dir)
    manifest = root / "seed.json"
    if not manifest.is_file():
        raise SeedError(f"Not a build seed (missing seed.json): {root}")
    try:
        meta = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise SeedError(f"Corrupt seed.json in {root}: {exc}") from exc
    if meta.get("schema") != SEED_SCHEMA_VERSION:
        raise SeedError(f"Unsupported build seed schema {meta.get('schema')!r} in {root}")
    tid = str(meta.get("title_id", "")).upper()
    if not _TID_RE.fullmatch(tid):
        raise SeedError(f"Invalid title_id {tid!r} in {manifest}")
    versions = meta.get("versions") or {}
    if not isinstance(versions, dict) or not versions:
        raise SeedError(f"Seed {tid} has no extracted versions recorded in {manifest}")
    for ver, info in versions.items():
        if not _VER_RE.fullmatch(ver):
            raise SeedError(f"Invalid version key {ver!r} in {manifest}")
        vdir = root / "extract" / ver
        if not (vdir / "ExeFS" / "main").is_file():
            raise SeedError(f"Seed {tid} ({ver}) is missing ExeFS/main: {vdir}")
        _check_romfs_image(vdir / "RomFS.img", expected_bytes=info.get("romfs_bytes"))
    return meta


def scan_seed(seed_dir: Path, want: int | None = None) -> tuple[int, dict]:
    """Return `(app_int, fam)` matching `build_ipa_from_nsp.py`'s `scan_*` contract."""
    root = Path(seed_dir).resolve()
    meta = validate_seed(root)
    app = int(meta["title_id"], 16)
    if want is not None and want != app:
        raise SeedError(f"Seed {root} holds {app:016X}, not requested {want:016X}")
    base_dir = None
    updates: list[tuple[int, Path]] = []
    for ver in sorted(meta["versions"], key=lambda v: int(v[1:])):
        vdir = root / "extract" / ver
        vnum = int(ver[1:])
        if vnum == 0:
            base_dir = vdir
        else:
            updates.append((vnum, vdir))
    dlc: list[tuple[int, int, Path]] = []
    aoc_dir = root / "aoc"
    if aoc_dir.is_dir():
        for p in sorted(aoc_dir.iterdir()):
            m = _AOC_RE.fullmatch(p.name)
            if m and p.is_file():
                idx = int(m.group(1))
                dlc.append((app + 0x1000 + idx, 0, p))
    return app, {"base": base_dir, "updates": updates, "dlc": dlc, "seed": root, "seed_meta": meta}


def materialize_version(src_ver_dir: Path, dst_ver_dir: Path) -> Path:
    """Clone/copy a single version from a build seed into `<work>/extract/<ver>`."""
    src = Path(src_ver_dir)
    dst = Path(dst_ver_dir)
    if (dst / "ExeFS" / "main").is_file() and (dst / "RomFS.img").is_file():
        if (dst / "RomFS.img").stat().st_size == (src / "RomFS.img").stat().st_size:
            return dst
    tmp = dst.with_name(f".{dst.name}.seed-stage-{os.getpid()}")
    shutil.rmtree(tmp, ignore_errors=True)
    tmp.mkdir(parents=True, exist_ok=True)
    try:
        _clone_tree(src / "ExeFS", tmp / "ExeFS")
        _clone_file(src / "RomFS.img", tmp / "RomFS.img")
        for opt in ("control.nacp", "icon.jpg"):
            if (src / opt).is_file():
                _clone_file(src / opt, tmp / opt)
        if dst.exists():
            shutil.rmtree(dst)
        tmp.replace(dst)
    except Exception:
        shutil.rmtree(tmp, ignore_errors=True)
        raise
    return dst


def materialize_aoc(seed_dir: Path, dst_aoc: Path) -> Path | None:
    """Clone/copy DLC `.img` files from a build seed into `<work>/aoc`."""
    src_aoc = Path(seed_dir) / "aoc"
    if not src_aoc.is_dir():
        return None
    imgs = sorted(p for p in src_aoc.iterdir() if p.is_file() and _AOC_RE.fullmatch(p.name))
    if not imgs:
        return None
    dst_aoc.mkdir(parents=True, exist_ok=True)
    for img in imgs:
        target = dst_aoc / img.name
        if target.is_file() and target.stat().st_size == img.stat().st_size:
            continue
        _clone_file(img, target)
    return dst_aoc


def save_seed(
    title_id: str,
    pkg_ver: str,
    game_dir: Path,
    aoc_dir: Path | None = None,
    seed_root: Path | None = None,
    app_name: str = "",
    app_version: str = "",
) -> Path:
    """Atomically save or update `<seed_root>/<TitleID16>/` from an extracted version folder."""
    tid = title_id.strip().upper()
    if not _TID_RE.fullmatch(tid):
        raise SeedError(f"Invalid Title ID: {title_id!r}")
    if not _VER_RE.fullmatch(pkg_ver):
        raise SeedError(f"Invalid package version: {pkg_ver!r}")
    src = Path(game_dir)
    if not (src / "ExeFS" / "main").is_file():
        raise SeedError(f"Cannot save seed: missing ExeFS/main in {src}")
    romfs_size = _check_romfs_image(src / "RomFS.img")

    root = Path(seed_root) if seed_root else default_seed_root()
    root.mkdir(parents=True, exist_ok=True)
    final_dir = root / tid
    stage = root / f".{tid}.staging.{os.getpid()}"
    shutil.rmtree(stage, ignore_errors=True)
    try:
        existing_meta: dict = {}
        if is_seed_dir(final_dir):
            existing_meta = validate_seed(final_dir)
            _clone_tree(final_dir, stage)
        else:
            stage.mkdir(parents=True, exist_ok=True)

        dst_ver = stage / "extract" / pkg_ver
        shutil.rmtree(dst_ver, ignore_errors=True)
        dst_ver.mkdir(parents=True, exist_ok=True)
        _clone_tree(src / "ExeFS", dst_ver / "ExeFS")
        _clone_file(src / "RomFS.img", dst_ver / "RomFS.img")
        for opt in ("control.nacp", "icon.jpg"):
            if (src / opt).is_file():
                _clone_file(src / opt, dst_ver / opt)

        has_aoc = bool(existing_meta.get("has_aoc"))
        if aoc_dir and Path(aoc_dir).is_dir():
            imgs = sorted(p for p in Path(aoc_dir).iterdir() if p.is_file() and _AOC_RE.fullmatch(p.name))
            if imgs:
                dst_aoc = stage / "aoc"
                shutil.rmtree(dst_aoc, ignore_errors=True)
                dst_aoc.mkdir(parents=True, exist_ok=True)
                for img in imgs:
                    _clone_file(img, dst_aoc / img.name)
                has_aoc = True

        versions = dict(existing_meta.get("versions") or {})
        versions[pkg_ver] = {
            "romfs_bytes": romfs_size,
            "has_nacp": (dst_ver / "control.nacp").is_file(),
            "has_icon": (dst_ver / "icon.jpg").is_file(),
        }
        meta = {
            "schema": SEED_SCHEMA_VERSION,
            "title_id": tid,
            "pkg_ver": pkg_ver,
            "app_name": app_name or existing_meta.get("app_name", ""),
            "app_version": app_version or existing_meta.get("app_version", ""),
            "has_aoc": has_aoc,
            "has_icon": any(v.get("has_icon") for v in versions.values()),
            "versions": versions,
            "updated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        }
        (stage / "seed.json").write_text(json.dumps(meta, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

        backup = root / f".{tid}.old.{os.getpid()}"
        shutil.rmtree(backup, ignore_errors=True)
        if final_dir.exists():
            final_dir.rename(backup)
        try:
            stage.rename(final_dir)
        except Exception:
            if backup.exists() and not final_dir.exists():
                backup.rename(final_dir)
            raise
        finally:
            shutil.rmtree(backup, ignore_errors=True)
    except Exception:
        shutil.rmtree(stage, ignore_errors=True)
        raise
    return final_dir


def list_seeds(seed_root: Path | None = None) -> list[dict]:
    root = Path(seed_root) if seed_root else default_seed_root()
    if not root.is_dir():
        return []
    out: list[dict] = []
    for p in sorted(root.iterdir()):
        if is_seed_dir(p):
            try:
                out.append(validate_seed(p))
            except SeedError as exc:
                out.append({"title_id": p.name, "error": str(exc)})
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Karto shared build-seed cache manager")
    ap.add_argument("--seed-root", type=Path, help="Override build-seeds root directory")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list", help="List persisted build seeds as JSON")
    p_ins = sub.add_parser("inspect", help="Validate and inspect one seed")
    p_ins.add_argument("title_id")
    p_del = sub.add_parser("delete", help="Delete one seed")
    p_del.add_argument("title_id")
    args = ap.parse_args(argv)
    root = args.seed_root or default_seed_root()
    if args.cmd == "list":
        print(json.dumps(list_seeds(root), indent=2, ensure_ascii=False))
        return 0
    tid = args.title_id.strip().upper()
    target = root / tid
    if args.cmd == "inspect":
        print(json.dumps(validate_seed(target), indent=2, ensure_ascii=False))
        return 0
    if args.cmd == "delete":
        if target.exists():
            shutil.rmtree(target)
        return 0
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
