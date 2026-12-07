#!/usr/bin/env python3
"""Write the game.manifest.json that travels inside a Route C game framework (adapted from LNPANDY/NX2Apple, MIT).

build_ipa.sh's DM_FRAMEWORK_ONLY mode calls this before xcodegen, so the file is a resource of
DmGame<title ID>.framework: <framework>/game.manifest.json. The Karto shared iOS shell discovers
embedded game frameworks through this manifest and verifies schema, title ID, chain, and RomFS identity.
"""
import argparse
import json
import re
from pathlib import Path

SCHEMA = 1
FRAMEWORK_EXECUTABLE = 'DmGame'
IMAGE_MARKER = 'dmgame_image_marker'
PROFILE = 'profile.tsv'
SHADER_MAP = 'dm/shader_map.tsv'
LAUNCHER = 'dm/launcher.json'
TITLE_ID = re.compile(r'^[0-9A-F]{16}$')
CHAIN = re.compile(r'^b-[0-9A-Za-z._-]+$')


def nro_count(table):
    if table is None:
        return 0
    rows = (line.split('\t')[0] for line in Path(table).read_text(encoding='utf-8').splitlines())
    return sum(1 for name in rows if name and not name.startswith('#') and name != 'refused')


def console_of(profile):
    if not profile:
        return None
    try:
        with open(profile, encoding='utf-8', errors='replace') as f:
            first = f.readline()
    except OSError:
        return None
    return 'switch2' if first.startswith('#') and '(Switch 2' in first else 'switch1'


def manifest(args):
    title_id = args.game.upper()
    modules = args.modules.split()
    if not TITLE_ID.match(title_id):
        raise SystemExit(f'[RED] gen_manifest: --game {args.game!r} is not a 16-digit hex title ID')
    if not modules or any(not re.match(r'^[A-Za-z0-9]+$', m) for m in modules):
        raise SystemExit(
            f"[RED] gen_manifest: --modules {args.modules!r} names no module or a module with an underscore"
        )
    if not re.match(r'^[A-Za-z][A-Za-z0-9_]*$', args.framework_name):
        raise SystemExit(f'[RED] gen_manifest: --framework-name {args.framework_name!r} is not a bundle executable name')
    if not CHAIN.match(args.chain):
        raise SystemExit(f'[RED] gen_manifest: --chain {args.chain!r} is not written b-<version>')
    if args.romfs_identity and not args.romfs_identity.startswith('DMROMFSID1 '):
        raise SystemExit('[RED] gen_manifest: --romfs-identity is not a romfs_image.py identity line (DMROMFSID1 ...)')
    data = {
        'schema': SCHEMA,
        'title_id': title_id,
        'name': args.name,
        'display_version': args.display_version,
        'package_version': args.package_version,
        'modules': modules,
        'nro_count': nro_count(args.nro_table),
        'chain': args.chain,
        'loader': args.loader,
        'framework': args.framework_name + '.framework',
        'framework_executable': args.framework_name,
        'image_marker': IMAGE_MARKER,
        'profile': PROFILE,
        'shader_map': SHADER_MAP,
        'launcher': LAUNCHER,
        'romfs_marker': args.romfs_marker,
        'romfs_identity': args.romfs_identity or '',
        'min_os': args.min_os,
    }
    console = console_of(args.profile)
    if console:
        data['console'] = console
    if args.built_by:
        data['built_by'] = args.built_by
    return data


def main(argv=None):
    ap = argparse.ArgumentParser(description='Write a Route C game framework game.manifest.json.')
    ap.add_argument('out', help='the file to write (<Gen>/framework/game.manifest.json)')
    ap.add_argument('--game', required=True, help='the base game title ID (16 hex digits)')
    ap.add_argument('--name', required=True, help='the game display name')
    ap.add_argument('--display-version', required=True, help='the packed version display version')
    ap.add_argument('--package-version', required=True, help='the packed package version')
    ap.add_argument('--modules', required=True, help='space-separated game module names')
    ap.add_argument('--nro-table', help='the rewriter nro.tsv for nro_count')
    ap.add_argument('--chain', required=True, help='the shader chain version, b-<version>')
    ap.add_argument('--romfs-marker', required=True, help='the profile romfs_marker')
    ap.add_argument('--romfs-identity', default='', help='DMROMFSID1 identity line (empty for a folder)')
    ap.add_argument('--min-os', default='26.0', help='minimum iOS deployment target')
    ap.add_argument('--framework-name', default=FRAMEWORK_EXECUTABLE, help='framework product name (e.g. DmGame<TID>)')
    ap.add_argument('--loader', default='FH', choices=('FR', 'FH'), help='FH: self-contained framework host')
    ap.add_argument('--profile', help='the game profile game.tsv (console tag comes from its header comment)')
    ap.add_argument('--built-by', default='Karto', help='builder identifier')
    args = ap.parse_args(argv)
    data = manifest(args)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(data, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    print(out)
    return data


if __name__ == '__main__':
    main()
