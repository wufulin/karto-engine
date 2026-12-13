# Packs the Android app (no Gradle): the manifest linked by aapt2, lib/arm64-v8a/ (the loader libnxloader.so and a host per game, libdmhost_<title ID>.so), classes.dex
# from dm/android/java (javac, then d8), the self test in assets/selftest (the synthetic module of dm/android/tests/selftest_nso.py, rewritten with DM_TARGET=android),
# page-aligned by zipalign, signed by apksigner.
# Usage: build_apk.py --sdk <Android SDK> --loader <libnxloader.so> --so <libdmhost_<id>.so> [--so ...] --selftest <folder of main.patched.bin, main.fixups.tsv, ...>
#   [--lib <lib*.so> ...] [--demo <folder>] --keystore <.jks> -o <out.apk> [--label <app name>] [--icon <icon.jpg or .png>] [--build-tools 36.0.0] [--platform android-35]
# --lib: another library for lib/arm64-v8a/, in either kind of app: libadrenotools.so and its hooks libhook_impl.so and libmain_hook.so, which DM_VK_DRIVER opens a Vulkan
#   driver of the player's through (dm/android/vk_driver.c)
# The app is "DroidPlay" (package org.nxnative.android) with DroidPlay's adaptive icon in apk/res: its launcher shows the games' own icons and names. --label and
# --icon name it otherwise.
# A game app instead: build_apk.py --sdk <SDK> --game-app <title ID> --so libdmhost_<title ID>.so --game-dir <folder> [--romfs <RomFS.img>] --keystore <.jks> -o <out.apk>
#   --label <name> --icon <icon.jpg>: one game in an app of its own (apk/AndroidManifest.game.xml, package game_package(<title ID>)), entered through GameStart with no
#   launcher or loader. --game-dir is the game's folder as the launcher's games/<title ID>/ holds it, packed into assets/game/; --romfs packs the RomFS image there as a
#   stored entry, which GameStart hands to the host where it lies in the APK. The APK stays a plain ZIP (no ZIP64, which apksigner can't read): Python's zipfile
#   keeps it under 2 GiB, so a bigger game ships its RomFS, and its DLC if need be, beside the APK (build_android_from_nsp.py --game-apk, make_game_app).
# The keystore is made on first use (keytool, a debug key: alias nxnative, password "android"); keep it outside the repository.
import argparse, os, re, shutil, subprocess, sys, tempfile, zipfile
from xml.sax.saxutils import quoteattr

HERE = os.path.dirname(os.path.abspath(__file__))

DEFAULT_GAME_PKG_PREFIX = 'app.karto.game.t'
DEFAULT_LABEL = 'Karto'


def game_package(title_id):   # a game app's package: a name segment may not start with a digit, as a title ID does
    prefix = os.environ.get('KARTO_GAME_PKG_PREFIX', DEFAULT_GAME_PKG_PREFIX).strip() or DEFAULT_GAME_PKG_PREFIX
    return prefix + title_id.lower()


def rewrite_manifest_package(manifest, new_pkg, old_pkg=None):
    """Rewrite package and all package-derived attributes (permissions, authorities, taskAffinity).

    Guarantees two standalone game APKs never collide on DUPLICATE_PERMISSION or CONFLICTING_PROVIDER.
    """
    m = re.search(r'\bpackage="([^"]+)"', manifest)
    detected = old_pkg or (m.group(1) if m else '@PACKAGE@')
    out = manifest.replace('@PACKAGE@', new_pkg)
    if detected and detected != '@PACKAGE@' and detected != new_pkg:
        out = re.sub(r'(\bpackage=")' + re.escape(detected) + r'"', r'\1' + new_pkg + '"', out)
        # Rewrite package-derived permission names, provider authorities, and taskAffinity values.
        for attr in ('android:authorities', 'android:taskAffinity'):
            out = re.sub(
                r'(' + re.escape(attr) + r'=")([^"]*)"',
                lambda mm: mm.group(1) + ';'.join(
                    (new_pkg + part[len(detected):]) if part == detected or part.startswith(detected + '.') else part
                    for part in mm.group(2).split(';')
                ) + '"',
                out,
            )
        out = re.sub(
            r'(<(?:permission|uses-permission)\b[^>]*\bandroid:name=")([^"]+)"',
            lambda mm: mm.group(1) + (
                (new_pkg + mm.group(2)[len(detected):])
                if mm.group(2).startswith(detected + '.')
                else (new_pkg + '.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION')
                if mm.group(2).endswith('.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION')
                else mm.group(2)
            ) + '"',
            out,
        )
    else:
        out = re.sub(
            r'(<(?:permission|uses-permission)\b[^>]*\bandroid:name=")([^"]+\.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION)"',
            lambda mm: mm.group(1) + new_pkg + '.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION"',
            out,
        )
    return out

# Why a game app's ZIP stopped: zipfile raises the same LargeZipFile for each limit of a ZIP without ZIP64 ("Files count", or the bytes: "Filesize", "Zipfile size",
# "Central directory offset" / "size" … would require ZIP64 extensions), and the message once said 2 GiB for all of them, so a game with too many files was told its RomFS was too big (droidplay-core
# issue #169). writing: the entry being added, its size, how many entries the ZIP had and its bytes written
def zip64_message(out, why, writing):
    arc, size, entries, written = writing
    if str(why).startswith('Files count'):
        limit = f'reached {entries:,} entries, and an APK without ZIP64, which apksigner needs, holds at most 65,535'
    else:
        limit = f'passed 2 GiB ({written:,} bytes written), more than an APK without ZIP64, which apksigner needs, holds'
    return (f'{out}: the game app {limit}, while {arc} ({size:,} bytes) was being added ({why}). build_android_from_nsp.py --game-apk weighs the parts and counts '
            'their files before packing, packs the shaders into one file and puts the RomFS and the DLC beside the APK when they don\'t fit (make_game_app)')

def run(*a):
    r = subprocess.run(a, capture_output=True, text=True, errors='replace')
    if r.returncode: sys.exit(f'{a[0]} failed ({r.returncode}):\n{r.stdout}{r.stderr}')

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--sdk', help='Android SDK root (optional for --game-app when JDK-free DEX template is available)')
    ap.add_argument('--selftest', help='the self test module (the launcher app; not a game app)')
    ap.add_argument('--so', action='append', required=True, help='a game host, libdmhost_<title ID>.so (once per game)'); ap.add_argument('--loader', help='libnxloader.so (the launcher app; not a game app)')
    ap.add_argument('--lib', action='append', default=[], help='another native library for lib/arm64-v8a/ (libadrenotools.so and its hooks)')
    ap.add_argument('--game-app', metavar='TITLE_ID', help='a game app: that game alone, entered through GameStart (its host is the one --so)')
    ap.add_argument('--game-dir', help="a game app's files, the launcher's games/<title ID>/ layout, for assets/game/"); ap.add_argument('--romfs', help="a game app's RomFS image, stored in assets/game/")
    ap.add_argument('--demo', help='folder for assets/demo: the synthetic shaders and their SPIR-V (tests/synth_shaders.py, tools/spv_android.py)')
    ap.add_argument('--keystore', required=True); ap.add_argument('-o', '--out', required=True)
    ap.add_argument('--label', help="the app's name in the launcher (default Karto)"); ap.add_argument('--icon', help="the app's launcher icon: a JPEG or PNG (the game's icon.jpg)")
    ap.add_argument('--build-tools', default='36.0.0'); ap.add_argument('--platform', default='android-35')
    ap.add_argument('--version-name', help="the app's version, as Android's settings and Karto show it (the manifest's 0.1 otherwise)")
    ap.add_argument('--dex-template', help='precompiled classes.dex template for JDK-free / build-tools-free game APK packaging')
    ap.add_argument('--legacy-sdk-pack', action='store_true', help='force legacy aapt2 + javac + d8 + zipalign + apksigner path')
    a = ap.parse_args()
    for so in a.so:
        n = os.path.basename(so)
        if not (n.startswith('libdmhost_') and n.endswith('.so')): sys.exit(f'--so must be a game host named libdmhost_<title ID>.so: {so}')
    for lib in a.lib:
        n = os.path.basename(lib)
        if not (n.startswith('lib') and n.endswith('.so')) or n.startswith('libdmhost_') or n == 'libnxloader.so': sys.exit(f'--lib takes another lib<name>.so than a host or the loader: {lib}')
    ks_pass = os.environ.get('KARTO_KEYSTORE_PASS', 'android')
    ks_alias = os.environ.get('KARTO_KEY_ALIAS', 'karto')
    if a.game_app:
        if len(set(a.so)) != 1 or os.path.basename(a.so[0]) != f'libdmhost_{a.game_app.upper()}.so': sys.exit(f'--game-app {a.game_app} takes one --so, libdmhost_{a.game_app.upper()}.so')
        if not a.game_dir or not os.path.isfile(os.path.join(a.game_dir, 'game.json')): sys.exit('--game-app needs --game-dir with the game\'s files (game.json among them)')
        if not a.legacy_sdk_pack:
            from pathlib import Path
            sys.path.insert(0, HERE)
            import mkapk  # pyright: ignore[reportMissingImports]
            engine_root = Path(HERE).resolve().parents[2]
            dex_tpl, fallback_icon = mkapk.find_precompiled_dex(engine_root, explicit=a.dex_template)
            if dex_tpl is not None:
                try:
                    apk_size, cert_fp = mkapk.pack_game_apk(
                        title_id=a.game_app,
                        package_name=game_package(a.game_app),
                        so_path=a.so[0],
                        extra_libs=a.lib,
                        game_dir=a.game_dir,
                        dex_path=dex_tpl,
                        keystore_path=a.keystore,
                        out_apk=a.out,
                        label=a.label or DEFAULT_LABEL,
                        icon_path=a.icon,
                        fallback_icon_path=fallback_icon,
                        romfs_path=a.romfs,
                        version_name=a.version_name or '0.1',
                        keystore_password=ks_pass,
                        keystore_alias=ks_alias,
                    )
                except zipfile.LargeZipFile as why:
                    sys.exit(zip64_message(a.out, why, [a.out, 0, 0, 0]))
                print(f'{a.out}: {apk_size:,} bytes (mkapk/apksign v2, signer SHA-256 {cert_fp[:16]}...)')
                return
    elif not (a.loader and a.selftest): sys.exit('the launcher app needs --loader and --selftest')
    if not a.sdk:
        sys.exit('--sdk is required when precompiled classes.dex template is unavailable or --legacy-sdk-pack is set')
    bt = os.path.join(a.sdk, 'build-tools', a.build_tools); exe = '.exe' if os.name == 'nt' else ''; bat = '.bat' if os.name == 'nt' else ''
    jar = os.path.join(a.sdk, 'platforms', a.platform, 'android.jar')
    if not os.path.exists(a.keystore):
        os.makedirs(os.path.dirname(os.path.abspath(a.keystore)), exist_ok=True)
        is_p12 = a.keystore.lower().endswith('.p12')
        run('keytool', '-genkeypair', '-keystore', a.keystore,
            *(['-storetype', 'PKCS12'] if is_p12 else []),
            '-storepass', ks_pass, '-keypass', ks_pass, '-alias', ks_alias,
            '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000', '-dname', 'CN=Karto User')
    with tempfile.TemporaryDirectory() as d:
        base = os.path.join(d, 'base.apk'); aapt2 = os.path.join(bt, 'aapt2' + exe)
        # the manifest with the app's label and icon: the application element's label replaced, an icon attribute added beside it (a drawable compiled by aapt2)
        with open(os.path.join(HERE, '..', 'apk', 'AndroidManifest.game.xml' if a.game_app else 'AndroidManifest.xml'), encoding='utf-8') as f: manifest = f.read()
        if a.game_app:
            manifest = rewrite_manifest_package(manifest, game_package(a.game_app)).replace('@LIB@', f'dmhost_{a.game_app.upper()}')
        else:
            manifest = rewrite_manifest_package(manifest, 'app.karto.android')
        # the label always: the application element's is replaced whole, and an app with none shows its package name
        attrs, res = f' android:label={quoteattr(a.label or DEFAULT_LABEL)}', []
        if a.icon:
            ext = os.path.splitext(a.icon)[1].lower()
            if ext not in ('.jpg', '.jpeg', '.png'): sys.exit(f'--icon must be a JPEG or PNG: {a.icon}')
            rd = os.path.join(d, 'res', 'drawable'); os.makedirs(rd); shutil.copyfile(a.icon, os.path.join(rd, 'icon' + ('.jpg' if ext == '.jpeg' else ext)))
            run(aapt2, 'compile', '--dir', os.path.join(d, 'res'), '-o', os.path.join(d, 'res.zip')); res = ['-R', os.path.join(d, 'res.zip'), '--auto-add-overlay']
            attrs += ' android:icon="@drawable/icon" android:roundIcon="@drawable/icon"'
        else:   # the app's own adaptive icon (apk/res)
            run(aapt2, 'compile', '--dir', os.path.join(HERE, '..', 'apk', 'res'), '-o', os.path.join(d, 'res.zip')); res = ['-R', os.path.join(d, 'res.zip'), '--auto-add-overlay']
            attrs += ' android:icon="@mipmap/ic_launcher" android:roundIcon="@mipmap/ic_launcher"'
        if attrs:
            for placeholder in ('<application android:label="Karto"', '<application android:label="DroidPlay"'):
                if placeholder in manifest:
                    manifest = manifest.replace(placeholder, '<application' + attrs, 1)
                    break
            else:
                sys.exit('AndroidManifest.xml: no <application android:label="..."> placeholder to name the app in')
        mf = os.path.join(d, 'AndroidManifest.xml')
        with open(mf, 'w', encoding='utf-8') as f: f.write(manifest)
        # the version name only: the version code stays 1, as a lower code than the installed app's would make adb refuse the update
        ver = ['--version-name', a.version_name, '--replace-version'] if a.version_name else []
        run(aapt2, 'link', '-o', base, '--manifest', mf, '-I', jar, *res, '--min-sdk-version', '29', '--target-sdk-version', '34', *ver)
        # the Java side (the touch controls, the text box): javac for Java 8 against the platform's android.jar, then d8 to classes.dex
        src = os.path.join(HERE, '..', 'java'); cls = os.path.join(d, 'classes'); os.makedirs(cls)
        javas = [os.path.join(r, f) for r, _, fs in os.walk(src) for f in fs if f.endswith('.java')]
        run('javac', '-source', '8', '-target', '8', '-Xlint:-options', '-encoding', 'UTF-8', '-bootclasspath', jar, '-d', cls, *javas)
        # d8 gets the classes as one jar: on Windows d8.bat runs through cmd.exe, whose 8,191-character line the class files' paths passed in 0.8.7 (89 classes under
        # a temporary folder), so every APK build there failed (droidplay-core issue #462)
        cjar = os.path.join(d, 'classes.jar')
        with zipfile.ZipFile(cjar, 'w') as z:
            for r, _, fs in os.walk(cls):
                for f in sorted(fs):
                    if f.endswith('.class'): z.write(os.path.join(r, f), os.path.relpath(os.path.join(r, f), cls).replace(os.sep, '/'))
        run(os.path.join(bt, 'd8' + bat), '--lib', jar, '--min-api', '29', '--output', d, cjar)
        # a game app's ZIP without ZIP64 (allowZip64=False: past 2 GiB zipfile raises instead of writing records apksigner can't read). What was being written when it
        # did is named: the message used to advise packing the RomFS beside the APK, which a game whose other files passed 2 GiB already did (droidplay-core issue #169)
        writing = ['', 0, 0, 0]
        def put(z, path, arc, **kw): writing[:] = [arc, os.path.getsize(path), len(z.filelist), z.fp.tell() if z.fp else 0]; z.write(path, arc, **kw)
        try:
            with zipfile.ZipFile(base, 'a', zipfile.ZIP_DEFLATED, allowZip64=not a.game_app) as z:
                put(z, os.path.join(d, 'classes.dex'), 'classes.dex')
                # Store every .so uncompressed so zipalign -P 16 aligns them on 16 KiB page boundaries (Android 15+/16+ requirement),
                # while keeping extractNativeLibs="true" for libadrenotools hook extraction on Adreno devices.
                if a.loader: put(z, a.loader, 'lib/arm64-v8a/libnxloader.so', compress_type=zipfile.ZIP_STORED)
                for so in sorted(set(a.so)): put(z, so, f'lib/arm64-v8a/{os.path.basename(so)}', compress_type=zipfile.ZIP_STORED)
                for lib in sorted(set(a.lib), key=os.path.basename): put(z, lib, f'lib/arm64-v8a/{os.path.basename(lib)}', compress_type=zipfile.ZIP_STORED)
                if a.selftest:
                    n = 0
                    for f in sorted(os.listdir(a.selftest)):
                        if f.startswith('main.'): put(z, os.path.join(a.selftest, f), f'assets/selftest/{f}'); n += 1
                    if not n: sys.exit(f'no self test module (main.*) in {a.selftest}')
                for f in sorted(os.listdir(a.demo)) if a.demo else []: put(z, os.path.join(a.demo, f), f'assets/demo/{f}')
                if a.game_app:
                    # the game's files as games/<title ID>/ holds them (folders given as links are followed), then the RomFS image stored: GameStart opens it with
                    # AssetManager.openFd, which takes only an uncompressed entry, and the host reads it at its offset in the APK
                    for root, _, fs in sorted(os.walk(a.game_dir, followlinks=True)):
                        for f in sorted(fs):
                            path = os.path.join(root, f); rel = os.path.relpath(path, a.game_dir).replace(os.sep, '/')
                            if rel != 'RomFS.img':
                                put(z, path, f'assets/game/{rel}', **({'compress_type': zipfile.ZIP_STORED} if (rel == 'spv.zip' or rel.lower().endswith('.so')) else {}))
                    if a.romfs: put(z, a.romfs, 'assets/game/RomFS.img', compress_type=zipfile.ZIP_STORED)
        except zipfile.LargeZipFile as why:   # (only a game app's ZIP is written without ZIP64)
            sys.exit(zip64_message(a.out, why, writing))
        aligned = os.path.join(d, 'aligned.apk')
        run(os.path.join(bt, 'zipalign' + exe), '-f', '-P', '16', '4', base, aligned)   # stored entries (a game app's RomFS) on 4 bytes, the libraries on 16 KiB pages
        run(os.path.join(bt, 'apksigner' + bat), 'sign', '--ks', a.keystore, '--ks-pass', f'pass:{ks_pass}', '--key-pass', f'pass:{ks_pass}', '--out', a.out, aligned)
    print(f'{a.out}: {os.path.getsize(a.out):,} bytes')

if __name__ == '__main__':
    main()
