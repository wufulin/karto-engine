# Crash Bandicoot N. Sane Trilogy (`0100D1B006744000`)

The Switch base version 1.0.0 (`v0`) uses Vicarious Visions' Alchemy engine, Havok, FMOD, Bink and NVN from Nintendo SDK 3.5.3. The three games are one program: `main` loads them from the archives of the RomFS. The [profile](game.tsv) loads `main`, the GLSLC compiler (`subsdk0`) and `sdk` through the standard rewriter.

## Profile

- The NPDM declares zero system resource. `main` sets a heap of at most the application pool minus 64 MB: a 3,328 MB heap region.

## Shaders

`archives/shaders_nx.pak` is an Alchemy IGA archive of version 12, where [Crash Team Racing Nitro-Fueled](../0100F9F00C696000/README.md#shaders) has version 13; the layout is the same. The split takes 1,635 stages from that archive and the executable, and a boot capture adds the ones `main` compiles at run time from its 5 GLSL sources. All 1,635 translate for the Mac and for iOS.

## Frame rate

The game asks for two refreshes per frame. `CClock::update` advances it by the elapsed system ticks. The [profile](game.tsv) uses the existing [display pacing](../../../docs/reference/frame-rate.md#a-present-interval-that-is-the-games-only-limit-in-display-mode) at 60 FPS, with one refresh per frame. The Frame rate setting or `DM_FPS_TARGET=30` uses two.

The same scripted moves in N. Sanity Beach (Crash Bandicoot), with the player's position and the game clock read once per frame from the Mac host's memory by a local test build, at each setting:

| | 30 FPS | 60 FPS |
|---|---|---|
| Frames per second of game time | 30.0 | 59.8 |
| Game clock / real time | 0.9999 | 1.0000 |
| Height of a held jump (5 jumps) | 177.0 to 183.4 | 180.1 to 180.2 |
| Time in the air, held jump | 0.83 to 0.87 s | 0.78 to 0.80 s |
| Height of a tapped jump (3 jumps) | 106.1 to 114.8 | 115.3 to 118.9 |
| Median running speed (units / s) | 458.1 | 459.2 |

The time in the air is read to the nearest frame, 33 ms at 30 FPS. The physics of the vehicle levels was not measured.

## Found on this game

- [LZMA-compressed shaders in Alchemy IGA archives](../../../docs/reference/shaders.md#lzma-compressed-shaders-in-alchemy-iga-archives) (version 12).

## Running on the Mac

Run the [NSP build script](../../../scripts/build_ipa_from_nsp.py) with `--platform mac`, then run the command it prints.

Buttons, found by playing: B jumps, Y spins, A or R crouches and slides (Crash Bandicoot 2), X skips a cutscene, + pauses. In Crash Bandicoot: Warped, with the powers unlocked, ZL aims the bazooka and A fires it, and ZR runs; on the motorcycle B accelerates and Y brakes; in the plane Y shoots.

## Verification

On a Mac Studio (M2 Max, 32 GB) running macOS 27.0.1, headless and driven through `DM_CTL`, on the build of 2026-12-28 at 1280x720: a fresh save from the logos to the title and the license page; from a save, Crash Bandicoot's map and the start of Jungle Rollers, and the opening of Crash Bandicoot 2 up to its first moves. No `[RED]` line. In 300-frame windows the title ran at 59.6 to 60.0 FPS. With two or three copies running at once, play ran at 55 to 60 FPS and the windows that hold a level load at 29 to 58. It took about 1.7 GB resident and 0.8 GB of Metal allocations.

On a checkout of 2026-12-27, the same Mac also played N. Sanity Beach, and in Crash Bandicoot: Warped the hub, a level on foot, a motorcycle level and a plane level.

The license page of a fresh save starts on Decline: press up, then A, once the board has stopped moving.

On an iPhone Duo (`iPhone19,4`, A20 Pro, iOS 27.3), a personal build from a checkout of 2026-12-27 (`65ef5cb`) with this profile plus the author's own touch-control, picture-shape and startup changes ran two short sessions: across 22 post-start 300-frame windows, 58.9 to 60.0 FPS (except two windows at 51.1 and 55.6 FPS and two while backgrounded), footprint up to 767 MiB, thermal state 0; the log had 10 `[RED]` lines from one moment (frames 1472 to 1475, command buffers discarded as `InnocentVictim` half a second after losing focus, cause unknown, game continued). The IPA of this profile alone builds (95 MB with `--romfs separate`, the RomFS image is 5.6 GB); it has not been run on an iPhone or iPad.

Not checked: the jet ski and submarine levels, most of Crash Bandicoot 2, a whole playthrough of any of the three games.

## Earlier port notes

## Crash Bandicoot N. Sane Trilogy (`0100D1B006744000`)

Base game 1.0.0 (`v0`), SDK **3.5.3** (`NintendoSdk_nnSdk-3_5_3`, `NintendoSDK_NVN-3_5_3`). Vicarious Visions' Alchemy engine (IGA archives of IGZ files), with Havok and FMOD, on NVN. Modules `main`, `subsdk0` (GLSLC, NVN's runtime shader compiler) and `sdk`. The RomFS holds 171 files in 5.21 GB: 166 IGA archives under `archives/` (`.pak`), two Bink movies (`bumper_atvi.bk2`, `credits.bk2`), `build.xml`, `cachenonce.txt` and `memoryconfiguration.igz`.

- **On Android:** In-game on a Galaxy Z Fold 8 (Adreno 840, its cover screen): from a new game through the intros, the title, the game select and Crash Bandicoot's opening cinematic into N. Sanity Beach under the player's control, at 30 fps (as on the Switch), with sound; its save loads by Continue after a cold start. See [Android](#android).
- **On the Mac:** the boot, the intros and the title screen at 30 fps, in a headless run of the Mac host; not played further.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `modules main subsdk0 sdk` | [`game.tsv`](game.tsv) | every module `main` imports from |
| `sys_resource 0x0`, `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | the NPDM declares no system resource, so no virtual address memory; `main` sets a heap of at most the pool − 64 MB |
| `mem_used 0x5c00000` | [`game.tsv`](game.tsv) | the rewritten modules take 92 MB, more than the default 64 MB |
| `romfs_marker archives/l300_hub.pak`, `zip_store .bk2:.pak:.metallib` | [`game.tsv`](game.tsv) | every game file is an IGA archive or a Bink movie, already compressed |
| `shader_groups /archives/=archives /glslc_capture/=runtime` | [`game.tsv`](game.tsv) | the archive's shaders and the run-time captures in packages of their own |

The survey's provisional profile is unchanged in its keys but for the shader groups. The rewriter needed one more form of switch table, now general ([Index copied right before the check, table base built after it](../../../docs/reference/rewriter.md#index-copied-right-before-the-check-table-base-built-after-it), droidplay-core #446). Nothing for SDK 3.5.3 needed changing: the host's NVN device reports API 53.313 for SDK 3, and the audio renderer takes its SDK 4 DeviceSink command (`audren: … taking it as the SDK 4 DeviceSink`).

## Shaders

- **Where:** 1,635 shaders, 1,267 pixel, 367 vertex and 1 geometry:
  - 1,623 from `archives/shaders_nx.pak`: the 83 `.igz` files under `shaders/` hold 2,249 whole GLSLC outputs, in the archive's LZMA pieces ([GLSLC outputs in Alchemy's IGA archives](../../../docs/reference/shaders.md#glslc-outputs-in-alchemys-iga-archives)). Inflating all 166 archives (9.9 GB) found no other member holding a GLSLC output or BNSH;
  - 10 GLSLC outputs in `main`;
  - 2 that the game compiles at run time (below).
  Every output holds one stage, so the vertex shaders get the pixel input cover (`071b3f825a0d03e6`). The whole RomFS splits in about 1 s.
- **Before the reader (resolved):** the split found only `main`'s 10, and the first boot on Android (2026-11-13) showed the copyright notice and then stayed black, with `no translated shader` for 16 keys (`96d397221a3f9209`, `76ac0c21fc88433d`, …). All 16 are vertex shaders of `shaders_nx.pak` (Skybox, Bloom, TiledLight, BloomApply, LutGenerator, the bilateral and tile-max passes, ScreenSpaceShadows, ReflectionBlend, AmbientOcclusion, DepthDownsample, FurBlur, ColorGenerator).
- **Run-time shaders:** `main` holds 5 GLSL sources (`#version 440 core`): the Bink movie's vertex shader and its YUV → RGB pixel shaders without and with alpha, and a textured vertex / pixel pair (`ig_texture_bind`). Two compile at boot, before the Activision bumper: `5bd75993ec1facc2.glslc` (vertex, key `501595e5351f0131`) and `88e276f8d34c2fbc.glslc` (pixel, `68cecab93682bb22`). The phone's capture and a Mac capture (`DM_GLSLC_CAPTURE`) are byte-identical. Nothing else compiled up to N. Sanity Beach; the alpha shader may come with the credits movie, untested. Since the shader map names these two, the NSP script builds the game for Android from a Mac build's captures, as for the other games that compile shaders at run time ([droidplay-core#441](https://github.com/enjoyerofslop/droidplay-core/issues/441)).
- **Android:** all 1,635 translate for Vulkan, none fail.
- **Mac:** all 1,635 build.

## Android

Tested 2026-11-14 on a Galaxy Z Fold 8 (SM-F971U1: Snapdragon SM8850, Adreno 840 with Qualcomm's driver 0x8034a013, Vulkan 1.4.295, Android 17), closed, on its cover screen, with the on-screen controls and `DM_CTL` presses. DroidPlay Core `main` at `4db3b789` with the IGA reader. Four launches, about 20 minutes, with saves in a folder of the test's own (the fourth launch took the third's, for Continue).

- **Boot:** a black screen for about 5 s, the copyright and autosave notice, the Activision bumper (`bumper_atvi.bk2`, a Bink movie), the Vicarious Visions intro (crates in real time), then the title, about 60 s after launch.
- **Menus:** A at the title opens the License & Privacy Policy screen (Accept / Decline; it was accepted once in the test's save folder), then the game select: Crash Bandicoot, Crash Bandicoot 2: Cortex Strikes Back, Crash Bandicoot: Warped and Stormy Ascent, with A Select, Y License, X Credits.
- **Crash Bandicoot, NEW GAME:** the opening cinematic (Cortex's lab, Tawna), then N. Sanity Beach under control: walking, a spin that breaks a crate, a jump, the B / Y / X hint, a crab that costs a life with the death animation and the restart at the start, the pause menu (progress, time trials, relics) and back.
- **Save:** the new game writes `MACK_0.sav` and `MACK_OPTIONS.sav` (153,600 bytes each). After a cold start the license screen doesn't come again, and the game select shows CONTINUE, which loads Crash Bandicoot's island map (N. Sanity Beach, "Stormy Ascent is now available!"); A there starts N. Sanity Beach again. That launch made four save commits.
- **30 fps throughout:** after the boot's first 30 s, every 30 s window of the frame times holds 29.7–30.0 fps (median frame 33.33 ms; 19 windows over two launches). GPU p50 21.5 ms at the title and the license screen, 24.7–25.1 ms in N. Sanity Beach; NVN submit + present 16–18 ms in the level.
- **Memory:** 2.15–2.19 GB PSS in N. Sanity Beach, 0.81 GB of it graphics.
- **Sound:** the AudioRenderer and an AudioOut on AAudio at 48 kHz stereo, no underrun; 83,930 of the renderer's first 84,000 frames hold sound. Not listened to.
- **No `[RED]` line** in any launch.
- **Against the Mac:** the intros and the title look the same. The Mac run wasn't taken past the license screen, so the game select, the cinematic and the level weren't compared.
- **Not shown:** a level played through (real-time platforming can't be played over adb), Crash Bandicoot 2 and Warped, the credits movie, the open phone's main screen, other devices.

## Found on this game

- [GLSLC outputs in Alchemy's IGA archives](../../../docs/reference/shaders.md#glslc-outputs-in-alchemys-iga-archives).
- [Index copied right before the check, table base built after it](../../../docs/reference/rewriter.md#index-copied-right-before-the-check-table-base-built-after-it).
