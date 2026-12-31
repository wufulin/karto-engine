# Divinity: Original Sin 2 - Definitive Edition (`010027400CDC6000`)

Update 1.0.12 (v786432), SDK 9.3.0, NVN, Larian's engine and Wwise. Modules `main`, `subsdk0` and `sdk`; the two SDK modules have the same build ID. The RomFS has 47 Larian packages/parts, 10.58 GB. **Plays on the Mac** (M6, 16 GB, macOS 27.2, 2026-11-15): title, New Game, character creation, opening ship, Magister Siwan's dialogue, player movement, an autosave and reloading it with Continue. Gameplay testing stayed under ten minutes. No iPhone or iPad run.

## What it needs

The NSP script's provisional profile, with the memory split and depth mode measured by its Mac checks. No game-specific host code or rewriter cuts. The general [UDP loopback service](../../../docs/reference/services.md#udp-loopback-works-offline) lets RakNet initialize offline; there is no networking profile flag.

| Setting | Where | Why |
|---|---|---|
| `modules main subsdk0 sdk` | [`game.tsv`](game.tsv) | `main` imports both SDK modules |
| `mem_reserve 0x140000000`, `mem_alias 0x60000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | a 5 GB block; the measured heap request is `0xbd400000` (2.96 GB), so the heap region is 3 GB and the alias region 1.5 GB. The address-region checks reach alias +1.25–1.27 GB in the first 15 seconds of `nnMain` |
| `sys_resource 0x200000` | `game.tsv` | the NPDM declares 2 MB of system resource, enabling virtual address memory |
| `depth_mode zero` | `game.tsv` | the game sets near = 0 at boot; offline pipeline bases use the same convention |
| `fps_target 60`, `present_interval display` | `game.tsv` | the general host present cap removes the game's interval-2 limit; the launcher's **Frame rate** offers 30 or 60 |

## Frame rate

**Current: 60 fps on the Mac**, with 30 available in the launcher's **Frame rate** (`DM_FPS_TARGET=30`). The game creates an interval-2 window. The existing [present cap in display mode](../../../docs/reference/frame-rate.md#a-present-interval-that-is-the-games-only-limit-in-display-mode) is sufficient to present every tick; no engine field, SDK patch, executable cut or build address is needed. The two profile keys have `game` binding, at goal: selecting a different present interval requires checking this game's timing, rather than changing NVN semantics for every game or assuming every Larian title steps the same way.

The test save and runs are separate from the established autosave, under `010027400CDC6000-work/fps60` beside the NSPs. [`bench.tsv`](bench.tsv) records the Continue route and an equal-duration walk. Use `--env DM_FOCUS_KEEP=1` for automation: the game falls back to 30 fps after focus loss. The player's app retains normal focus handling.

Measured on an Apple M6, macOS 27.2 (2026-11-15), with `scripts/bench.py`, the same opening-ship save, host, shader libraries and pipeline archive, one paired run (`fps60/bench6`), 20 seconds per variant:

| Target | Frames/s | Frame p50 | Frame p99 | GPU p50 |
|---|---:|---:|---:|---:|
| 30 | 29.9 | 33.34 ms | 33.82 ms | 6.55 ms |
| 60 | 59.8 | 16.67 ms | 17.04 ms | 5.95 ms |

Both runs have zero red lines. The same one-second walk to the right (`LRight`) starts at map coordinates `(6, -311)` and ends at `(4, -308)`, with the same position relative to the operating tables. Movement speed matches. The camera tutorial is disabled only in the benchmark save (`TutorialBoxMode=2`); the player's save is untouched. Rendering twice as many frames means roughly twice the rendering work per second (estimate); GPU time per frame remains about 6 ms.

Validation is limited to the title and opening ship on update 1.0.12. Combat, later areas and iPhone performance at 60 remain untested. Regression reach is low: only this game's profile changes, so no other game needs a regression run. The documentation, profile, settings, launcher-settings and patch checks pass (55 tests).

The local Mac app was repacked with its existing tested host and `d254f45e8002` shader libraries, display pacing in the bundled environment and the refreshed launcher choice (60 by default). Its title scene has 16.67 ms median frames without an explicit frame-rate override, zero red lines, and a valid deep/strict code signature. The development `run/boot.sh` defaults to the same 60 setting and retains environment overrides. Future host builds take both defaults from the profile.

## Shaders

12,329 (6,132 vertex, 6,192 pixel, 5 compute), with 6,147 program pairs. `main` contributes 73 and the Larian packages 12,256. The archive reader takes about one second on an M6, against 39 seconds for the earlier scan that found only the executable's shaders. All 93 missing shader keys captured during the first boot occur in the package extraction.

The shader archives are `Engine.pak`, `EngineShaders.pak`, `CommunityMods.pak` and `Materials.pak`. Their indices also name compiled programs for other platforms; only GLSLC stages are taken. See [Larian LSPK packages and BSHD programs](../../../docs/reference/shaders.md#larian-lspk-packages-and-bshd-programs) for the format and reader.

## Driving it on the Mac

`scripts/build_ipa_from_nsp.py <NSP folder> -k <prod.keys> --platform mac-app` makes a self-contained, double-clickable `Divinity Original Sin 2.app` beside the NSPs. The tested build is 11.9 GB, with all shaders, the M6's pipeline archive and the recorded prewarm pipelines; its ad-hoc signature verifies with `codesign --verify --deep --strict`. The app uses its normal per-title save and log locations in the player's Library.

The work folder `010027400CDC6000-work` beside the NSPs holds `run/boot.sh <log> [seconds]` (window and Metal HUD, sound, cloud save sync off). It uses the NSP script's build beside it, a separately named `dos2host`, and `DM_CTL=run/ctl.txt`. Append button presses or `shot <absolute PNG path>` to that file while the host runs. Saves and logs stay under `run/`.

From a fresh save: A at the title, B to decline Steam cross-save, then Story, Single Player, a difficulty and Begin. Wait for each menu transition. Character creation's tutorial needs A held for about a second; Plus starts the game, followed by A to confirm. The opening leads to the ship and Magister Siwan. A advances dialogue; the left stick moves the character. Tutorial acknowledgements also need a held A.

Before the 60 fps setting, the opening hold's frame-5100 sample reported frame time p50 33.34 / p95 33.71 ms and GPU p50 6.45 ms, with about 1.93 GiB resident memory. These are diagnostic samples with sound and scripted frame captures, not a controlled performance comparison. Sound was enabled, but not listened to or dumped. The prewarm list records the menus, character creation and opening ship; later areas are not covered.

## Validation

The host and graphics unit suites pass. The LSPK parser has 13 synthetic tests; the focused parser suite, documentation/profile/chain checks and Python lint pass. The broader Python run's extraction fixtures need `DOTNET_ROLL_FORWARD=Major` to use the installed .NET 11 runtime; their ten-test rerun passes. Both networking tests pass with ASan/UBSan and ThreadSanitizer.

LLVM 23.1.4 reports no finding in the changed networking sources and tests. The full 313-source ratchet is not green: 215 findings against 211 in the baseline, with nine file/check pairs above and three below. The above-baseline graphics files are unchanged by this port; no unrelated baseline was altered.

Regression reach is uncertain because the shared descriptor service changes. The Binding of Isaac: Rebirth covers the older SDK path; Fast Fusion covers SDK 20 startup and menus, with fewer shaders than the other available titles. Full regression runs cover both. The first Fast Fusion baseline hung on entering a race, and another baseline received an external SIGTERM; its comparison was repeated on a menu route using a private executable name. These runs were on a busy Mac and are correctness checks, not performance measurements.

Isaac's comparison passes. Fast Fusion's uninterrupted baseline and candidate both finish (3,445 / 3,457 frames, about 59.2 fps, all 2,976 shaders unchanged). The latest harness report is `REGRESSION` because its candidate logs the known cube-view warning and that single menu baseline does not. The exact warning also occurs in this unchanged revision's earlier quick and race baselines and is already listed in [Fast Fusion's open findings](../040041E0212AE000/README.md#open). The report was not edited or its baseline counters suppressed.

After rebasing onto `f226affd`, the rebuilt Mac host reloads the autosave into the opening ship. The 48 documentation/profile/chain/LSPK checks, both socket tests with ASan/UBSan, and Python lint pass again; the rebuilt app's signature verifies. The broader graphics and regression runs above preceded the rebase.

## Found on this game

- [Larian LSPK packages and BSHD programs](../../../docs/reference/shaders.md#larian-lspk-packages-and-bshd-programs): black rendering with the executable's shaders alone.
- [UDP loopback works offline](../../../docs/reference/services.md#udp-loopback-works-offline): New Game stayed on the loading artwork with an empty progress bar. Before the fix both socket attempts failed; afterward the first socket succeeded and the bind, send and receive calls executed, reaching the opening ship.
- [Time zone rules, calendar conversion and the network clock](../../../docs/reference/services.md#time-zone-rules-calendar-conversion-and-the-network-clock): found earlier on the Android host fork; the Mac host already has the general fix.
- [Alpha-test comparisons without an alpha export](../../../docs/reference/rendering.md#alpha-test-comparisons-without-an-alpha-export): the depth-pass warnings described below.

## Alpha-test warnings

**Resolved on the Mac (2026-11-15).** Character creation used to warn on `faca851c03a852eb`, `ATM_Wind_Tree_AlphaTest_2S_PBR_ST_DEP_NX.bshd`; directly reloading the ship warned on `7ffa2f2d8d5c5c26`, `Base_AlphaTest_PBR_ST_DEP_NX.bshd`. Both programs have an original output map of zero, no colour outputs and their own fragment discard. The host's comparison-eligibility check requested an alpha-test entry despite the absent alpha export. The general [output-map fix](../../../docs/reference/rendering.md#alpha-test-comparisons-without-an-alpha-export) leaves their shader bodies intact and needs no profile rule or shader rebuild.

Fresh-save character creation and Continue into the opening ship both render with zero red lines. A one-frame pass dump from each scene confirms the affected shader actually draws. The test profile is separate from the established autosave; testing stayed under ten minutes. The Mac app was rebuilt and its signature verified.

The expanded alpha replay passes 1,216 checks (168 failed before the fix), including an RGB-only export with padded MSL alpha and the unconditional `NEVER` case. The eight alpha Python tests compile the variants for Mac and iPhone; all pass, as do the 31 documentation/chain checks and Python lint. The full graphics suite passes its 167 native targets and two final Python targets; six optional reflection-cache sample checks are skipped because their fixtures are absent. Targeted LLVM 23.1.4 lint reports no new findings. Regression level is moderate because RGB-only exports with an existing side variant also change pipeline selection: a full Isaac comparison passes with all 19 shaders unchanged and no new red lines. This is the light local NVN regression game; the run was busy, so its timings are not performance evidence.

## Open

- Later areas, combat, manual saving, multiplayer and online features are untested.
- No iPhone run or IPA yet. Later memory use in the alias region is unmeasured.
- Only update 1.0.12 is registered; the base game alone is untested.

## iPad community report

[Discussion #4230](https://github.com/seedds/nxnative/discussions/4230) reports **60 fps** on an 11-inch M4 iPad Pro (`iPad16,3`, 8 GB, iPadOS 27.2.1) from Dec 12–18 `main` (title, menu or intro only; gameplay remains untested).

## On the Pixel 9 Pro XL

Played by hand on a Google Pixel 9 Pro XL (Mali-G715, Android 16) from `saves/combat`'s `AutoSave_2`, at the foot of the stairs to the top deck (2026-11-10, `main` at `cd1be830` with [#185](https://github.com/enjoyerofslop/droidplay-core/pull/185)'s network clock, adb button and stick events, a private `DM_SAVE` copy):

- The fight: the two Viscous Voidlings, won in four rounds with Dragon's Blaze, Decaying Touch and plain attacks; the second died on its own turn, Burning. The turn order, action points, the cone's aim, targeting (R), surfaces and damage numbers all worked.
- Quick Save after the fight (`QuickSave_2`, in-game Day 1 14:47), Main Menu, then the app stopped and started again: Continue loaded `QuickSave_2` on the top deck. The Load list dates it 22:47:56 10/11/2026, at the top, above the folder's older saves.
- 30 fps, as on the Odin 2: over the 47 windows of 300 frames from the top deck's load to the Quick Save the median frame time stayed between 33.0 and 33.6 ms, with a p95 median of 38.9 ms (40.7 at most); the one frame over 100 ms (144 ms) came at the Quick Save. The GPU takes about 26 ms a frame (about 16 on the Odin 2), with 1,692 draws and 24 ms of replay CPU a frame. BC textures are decoded on the CPU, as the Mali-G715 has none (resident 2.4 GB); ASTC is native.
- Sound: 187 s of AudioOut #0 from the cold start through Continue (`DM_AUDIO_DUMP`): 5 s of silence at boot, then L and R about −33 dBFS, the rear pair about −39, centre −77, LFE silent, no clipping, spectra like music (flatness 0.00–0.01); 0 underruns in the log.
- Red lines: the same as the Odin 2's, `SetRenderEnableConditional` and the four alpha-test shaders ([Below deck](#below-deck)). 2,254 draws were left out while new pipelines built in the background, over the first launch's 15 minutes of title, menus, two loads and the fight. Nothing Mali-only showed, on screen or in the log.

## On the Moto Razr Plus 2023

- **Resolved: every start crashed** on a Moto Razr Plus 2023 (Adreno 730, Qualcomm's driver V@0615.98, Android 16), about 8 s in, before the title: `CRASH sig=11 addr=0x4 pc=…(vulkan.adreno.so+0x16ff5c)` on the replay thread, in `vkCmdEndRenderPass` (`rp_end`). The pass it ended: one colour slot, empty, a 1152×648 `D32_SFLOAT_S8_UINT` target, and one full-screen draw with every colour channel masked off. Qualcomm's driver crashes on this shape as on the empty colour slot 0 that crashed Mario Kart 8 Deluxe. A pass whose colour slots are all empty is now made with none ([rendering.md](../../../docs/reference/rendering.md#a-render-pass-with-colour-slot-0-empty-hangs-or-crashes-qualcomms-adreno-driver-android)). The game's 1536×1536 shadow-map passes have this shape too ([Shadows](#shadows)).
- **Played** on 2026-11-13 with the phone's own APK and Divinity's host from `main` 25bcaf95 plus that change, from a private copy of `saves/combat`'s `AutoSave_2`, with `DM_CTL` presses:
  - at the game's interval: Continue, the walk below deck and the top deck's first fight, about 7 minutes. 30.0 fps below deck (frame p50 33.3 / p95 35.3 ms, GPU 24.9 ms, replay CPU 21.8 ms). 23.4 fps in the fight (42.4 / 48.8 ms, GPU 34 ms, replay CPU 41 ms), as the GPU and the replay both run past 33 ms. The party lost the fight to the blind presses (Game Over), not to the host.
  - with `DM_PRESENT_INTERVAL=display`, a second launch: 58.7 fps below deck (GPU 13.0 ms).
  - red lines: the usual `SetRenderEnableConditional` and the four alpha-test shaders ([Below deck](#below-deck)).

## Below deck

Played by hand on the Ayn Odin 2 from `saves/combat`'s `QuickSave_1` (2026-11-10, `main` at `0a33aa37` with [#185](https://github.com/enjoyerofslop/droidplay-core/pull/185)'s network clock, `DM_CTL` button and stick lines, a private `DM_SAVE` copy):

- From the top deck, burning and in rain, forward along the deck to the lifeboat ("A lifeboat! That means there's still a chance…"). A fire there made the Red Prince Warm; he was Wet from the rain, so not Burning. Leave at the lifeboat starts Gil's and Trice's dialogue; the first answer sends him back down for survivors (journal: *Troubled Waters*).
- The ladder through the hatch near the lifeboat (the one under the tentacles only joins the lifeboat deck to a walkway) comes down below deck. Through the door beside the stairs, "Voidwoken!" starts the second fight: Void Hatchlings, with Lohse and Beast fighting on the player's side.
- The fight, turn-based: Restoration (8 to 15 vitality, Regenerating), Dragon's Blaze aimed past a tied-up survivor (5 fire damage, Burning), Blood Sucker on the deck's blood, then "Hold B to end turn". Lohse's Electric Discharge and a water skill froze and shattered a Hatchling; the fight ended in its second round (75 XP).
- The quest marker then lies at the far end of that deck, behind a locked Greasy Door (434 vitality; an Attack took 3). No other way round was found, so the stretch ends there.
- Quick Saves at the lifeboat, after the fight and at the door read 22:03:26, 22:16:59 and 22:23:54 10/11/2026 in the Load list, newest first; the folder's older saves, made before the fix, keep 18:00:02 31/12/1969 below them. After a cold start, Continue loaded the newest, at the door.
- 30 fps throughout: 213 windows of 300 frames over two launches (about 26 minutes), median frame time 33.2–33.4 ms in each, p95 about 34–35 ms, GPU 9–16 ms; the longest frames (325 and 506 ms) at loads and saves. 228 and 71 draws were left out while the new areas' pipelines built in the background.
- Sound: AudioOut #0's six channels, L and R about −35 dBFS, the rear pair about −62, centre and LFE silent (`DM_AUDIO_DUMP`); 2 and 1 underruns, around loads.
- Red lines: besides `SetRenderEnableConditional`, four fragment shaders (`08733b8aaa14e146`, `278dbcf7be929822`, `b7c32f113d8b0ee8`, `f6361d15a3d1ae5c`): "an alpha test is set, but the shader has no float vec4 colour 0 to test … the draw keeps the shader as it is". Nothing wrong showed on screen.

## Shadows

- **`DM_VK_SKIP_SHADOWS=1` leaves the shadows out** (`env.txt`; off by default), for a cheaper frame on a slower phone: the profile's `vk_shadow_rt square512` names the game's shadow maps, and the replay drops the draws of depth-only passes on a square target of 512 or more (`gfx_vk_shadow.inc`). The game's own clears of the map still run, so every lookup reads "nothing in front" and the scene is lit throughout. A tester asked for it (issue #113): their own patch, which left out square depth passes of 512 or more, ran Fort Joy faster on an Adreno 735, with the battery under 40 °C instead of 47 °C.
- **Where the game draws them:** a 1536x1536 D16 map (`vk124`), with one empty colour slot beside it: on the title screen and the main menu behind it about 970 draws a frame in four passes, in character creation about 200; the hold and the cabin deck, lit by lanterns below deck, draw none (pass profiles, `files/prof_now`). Fort Joy's maps are not measured yet: with the switch on, the log's `shadow map … set as the target` lines name each shape caught.
- **Measured on the title screen** (`boot`, uncapped with `DM_PRESENT_INTERVAL=display`, OnePlus Pad 3, Adreno 830, two runs each in turn, 2026-11-10): the shadow passes are 915 of the frame's 2,094 draws and 3.4 ms of its 11.4–11.6 ms of pass time on the GPU (one profiled frame each). Left out: 1,123–1,132 draws a frame, the replay's CPU time 8.6–9.0 ms a frame instead of 10.0–10.4, GPU p50 9.75–9.9 ms instead of 10.2–10.5; 60 fps both ways (the display's rate). Every surface is lit instead of shaded; nothing else in the picture changed.
