# Assassin’s Creed The Ezio Collection (`0100670014482000`)

Switch update 1.3 (`v196608`) includes four AArch64 programs. They share Nintendo SDK 11.4.3, NVN and the Ubisoft Scimitar engine. Program 0 starts the collection selector and relaunches itself with the launcher disabled for Assassin’s Creed II.

| Program | Contents | Game data |
|---|---|---|
| 0 | Collection selector and Assassin’s Creed II | The base and update RomFS |
| 1 | [Assassin’s Creed Brotherhood](../0100670014482001/README.md) | Add-on `0100670014483001` |
| 2 | [Assassin’s Creed Revelations](../0100670014482002/README.md) | Add-on `0100670014483002` |
| 3 | [The Lost Archive](../0100670014482003/README.md) | The same Revelations add-on |

The host uses the standard [program handover](../../../docs/reference/services.md#multi-program-applications-oeexecuteprogram). The selector mounts Revelations at DLC index 2 and the Lineage and Embers films at indices 4 and 5. The supplied dump lacked the Brotherhood add-on at index 1. Add-on indices count from the collection title ID. [Program add-on content](../../../docs/reference/packing.md#a-program-of-a-multi-program-game-mounts-the-wrong-dlc)

Each program declares zero system-resource memory. The standard 4 GiB layout fits the 3.14 GiB heap requested by AC II in its 3.25 GiB heap region. AC II reports NVN API 55.15 and sets depth near to zero. The shader splitter uses the game’s Oodle decoder to read Scimitar archives from both the base RomFS and available DLC. [Scimitar and Anvil forge archives](../../../docs/reference/shaders.md#control-sections-and-code-areas-in-scimitar--anvil-forge-archives)

## Mac validation

The Mac development build used the shared rewriter and host. The split found 52,979 distinct shader keys for program 0 with the supplied DLC. The smoke tests use the libraries for the scenes exercised, built with chain `b1ae71a6f159`.

The selector rendered and relaunched program 0 into AC II. On a Mac mini with Apple M6 (`Mac18,5`), macOS 27.2.1 (`26B131`) and Xcode 27.2 (`27B52`), the HUD-enabled development host entered Story Mode and reached the playable Abstergo corridor. All 460 shaders in the test library compiled. The corridor retest had no shader misses, pipeline failures or audio underruns.

## Frame rate

AC II, [Revelations](../0100670014482002/README.md) and [The Lost Archive](../0100670014482003/README.md) default to 60 fps through the host’s [display pacing](../../../docs/reference/frame-rate.md#a-present-interval-that-is-the-games-only-limit-in-display-mode). The native window requests two display ticks per frame. The launcher’s **Frame rate** setting chooses one tick at 60 fps or two at 30 fps. The profiles use the same setting across builds. Brotherhood keeps its original pacing until its campaign can be tested.

In the Abstergo corridor at 1920 × 1080, AC II went from 29.8 fps on the original profile to 60.0 fps on the M6. The median displayed interval fell from 33.33 to 16.67 ms. Paired runs from the same save reached the same corridor view and dialogue on the same schedule. The steady corridor samples reported about 0.65 W of CPU power at 30 fps and 1.26 W at 60 fps. With chain `e817950f9e5c` and the profile defaults, the corridor presented at 59.95 fps over 10 seconds.

Frame-counted animations in some 2D-only scenes can advance faster at 60 fps. The **30 fps** setting restores the original presentation cadence. [FPSLocker’s AC II timing notes](https://github.com/masagrator/FPSLocker-Warehouse/blob/v4/SaltySD/plugins/FPSLocker/patches/0100670014482000/824B38A25986B2AB.yaml)

## Open

- Brotherhood gameplay requires add-on `0100670014483001`.
- Extended gameplay remains untested.
- Full shader compilation, final macOS and iOS builds, and on-device testing were skipped.

## iPad community report

[Discussion #4230](https://github.com/seedds/nxnative/discussions/4230) reports a short check of Assassin's Creed II (build 1.3) on an 11-inch M4 iPad Pro (`iPad16,3`, 8 GB, iPadOS 27.2.1) from Dec 12–18 `main`: **60 fps** in the controllable opening. Longer play remains untested.

## Android

### Samsung Galaxy S25 Edge

- **Tested 2026-11-13** (Adreno 830, Qualcomm's driver), from a private build of this branch with the provisional profile and its launch parameter in `env.txt` (`DM_LAUNCH_PARAM`). The build's own APK went on for the run, and the phone's own DroidPlay was put back afterwards. Scripted over adb with `DM_CTL` presses and `DM_KBD=Ezio`, from a new game in a private save folder. No hand play.
- **The build:** the split found the same 46,700 shaders with the Mac host as the game's Oodle decoder (1 min 16 s), and all 46,700 translated for Vulkan with none failed (3 min 2 s).
- **Route:** as on the Mac, through the movie, the load and the wall, into Abstergo's opening. The game wrote its first save there.
- **Resolved: the picture was black.** The titles, menus and loading screen drew their text and shapes on black, where the Mac draws them on a white backdrop, and nothing of the opening's 3D scene showed. The game reads a 48-element R32F buffer texture (texture ID 4610, slot 132 of compute shader `2405a4193559eaec` and others) through a slot the translator declares 2D, at `(x & 0x3FFF, x >> 14)` (res.json `fetch1d`). The Mac binds it as 2D rows (`tbuf_as_2d`); the Vulkan replay refused every buffer texture (`[RED] [vk] buffer textures are not on Vulkan yet`), so the slot read 0 and the lit passes multiplied by it. A Mac host with `tbuf_as_2d` switched off drew the S25's black picture. Fixed by #489 (`dm/android/tbuf_rows.h`; `DM_VK_TBUF_ROWS=0` turns it off): on 2026-11-14, with hosts from main a72a85c5 plus this profile and #489, the same route drew the title and menus on white, the Animus load's text, and the lab and corridor matching the Mac's frames after the same walk, at the same frame time (p50 33.4 ms, p95 41.4 ms) and GPU time (p50 14.9 ms), 2.89 GB PSS at most.
- **Current: at the spawn after the Animus load** the wall around the doorway in front of Desmond isn't drawn for the first moments, and the lab shows through; the Mac draws it. The white patch on the doorway's floor after about 30 s shows on the Mac too. `DM_VK_OCCLUSION=0` gives the same frame. Not traced yet.
- **Current: the compute pass that writes the buffer texture** is sometimes still pending when its reader comes, and that read waits for the submission (409 such waits over the route, 0 before #489); the frame rate is the same.
  - **Other red lines:** shaders `a8dcee323ede7253` and `97a3014bf67b9022` read uniform slot 0 with no buffer bound (8 lines), and `SetRenderEnableConditional`, as on the Mac.
- **Frame rate:** 30.0 fps in every 20 s window but one of the load (28.0): frame p50 33.4 ms, p95 about 41 ms in the opening.
- **Memory:** 2.9 GB PSS in the opening, 0.69 GB of it graphics.
- **Sound:** both audio outputs ran with no underrun; nobody listened.

## Shaders

- **Where they are:** 46,700 shaders in all: 3,488 vertex, 43,205 pixel and 7 compute. 20,417 are in II's 27 `.forge` archives (version 31), 26,123 in Brotherhood's 29 (version 25), and 160 in `main`. [`anvil_forge.py`](../../gfx/tools/anvil_forge.py) reads both versions ([AnvilNext .forge archives of versions 25 and 31](../../../docs/reference/shaders.md#anvilnext-forge-archives-of-versions-25-and-31-oodle-blocks-no-bnsh)).
  - **The format:** each entry's blocks are Oodle chunks of up to 32 KB, Leviathan in II's archives and Mermaid in Brotherhood's, which the game's own `OodleLZ_Decompress` decodes for the split (in the Mac host's tool mode). II's archives decode to 12.97 GB, Brotherhood's to 12.03 GB.
  - **No BNSH:** each shader is a 0x880-byte control section directly followed by its code area, at any byte offset, inside a resource of class `0xbcfb3c7a`. II has 539 such resources in 278 entries (1.87 GB decoded), such as `AC2_Tex2_PixelLit` (570 shaders) and the levels' own entries (`Firenze`, `Wetlands`). Most of them repeat: II's archives hold 224,124 shaders, 20,417 different.
  - **`main`** holds 224 shaders laid out the same way, 153 different, 8 of them compute shaders whose code areas have no header. None of them is in an archive.
- **Before the reader:** the split found none, in `main` or the RomFS. The Mac build stopped at the split, and an Android build of the provisional profile packed the game without shaders (the tester's report, 2026-11-13).
- **One stage per shader:** so the profile sets `shader_separate on`, as the Rebel Collection's does: the 3,488 vertex shaders are paired with a cover of two pixel shaders.
