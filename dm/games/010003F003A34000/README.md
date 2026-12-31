# Pokémon: Let's Go, Pikachu! (`010003F003A34000`)

Switch update 1.0.2 (`v131072`), Nintendo SDK 5.4.151. Game Freak's engine uses NintendoWare G3d, Ui2d and Vfx, NVN graphics, and Wwise audio. The profile loads `main`, `subsdk0` (GLSLC), `subsdk1` (NintendoSDK_movie), and `sdk`.

## What it needs

The NPDM declares no system resource. Startup requests a 3.14 GB heap, which fits in the 3.25 GB heap region of the standard 4 GB layout.

The split finds 11,160 distinct shaders: 4,710 vertex, 6,411 pixel, and 39 compute. Sources include loose BNSH files, BNSH in GFPAK and SARC archives, and YEBIS effects in `main`. All 11,160 compile for Mac and iOS with Xcode 27.2, with zero unresolved bindings or lost variants. The Mac pipeline prebuild compiles all 4,404 bases. The registered profile packs an unsigned 1.0.2 IPA with the RomFS bundled.

## Frame rate

The framework constructor initializes two frame periods from a table of nanoseconds per frame. At `main+0x38ba8` on 1.0.2 it takes the two-tick entry (33,333,334 ns). The renderer turns the first period into the NVN present interval at `main+0x29ea0`. The application's override at `main+0x7af0` writes the two-tick entry into the simulation period on every update. Timing consumers read that period, including the animation setup at `main+0x66351c`. In a render-only 60 fps test the simulation setter still supplied 33,333,334 ns per update.

The profile's matched cuts select the one-tick entry (16,666,667 ns) in the constructor and the simulation override. The game then requests its own one-tick interval. Both functions must match uniquely and the constructor's relocated two entries must agree before either cut is applied. Pikachu and [Eevee](../0100187003A36000/README.md#frame-rate) share this rule. Both editions' 1.0.0 and 1.0.2 executables match the code and table offline. Each profile opts in because its application's override supplies the simulation period. Builds outside the match retain the game's own timing.

## Mac verification

On Apple M6 with macOS 27.2.1, a fresh save reached controller selection, the VP9/Vorbis opening movie, language selection, Professor Oak's 3D introduction, and the playable bedroom in Pallet Town after choosing the trainer and rival names. The in-game menu wrote a 1 MiB save there. The run had no `[RED]` lines. In the bedroom, one 300-frame window measured 33.34 ms median and 33.83 ms p95, with 2,013 MB resident and 1,547 MB allocated by Metal in the same log interval. The 450 prewarm seeds cover this route and the save menu.

On the same Mac at 1920 × 1080, 1.0.2 reloaded the bedroom save and opened the save menu with both timing cuts active. The game requested interval 1 and supplied 16,666,667 ns to its simulation setter once per update. In the bedroom timing samples the original ran at 30.0 fps (33.34 ms median, 33.73 ms p95) and the patched run averaged 56.5 fps (16.67 ms median, 31.33 ms p95), with 60 fps sustained for 15 seconds in that window. A second patched run with the probes removed averaged 51.6 fps over 14 seconds in the bedroom (16.87 ms median, 34.51 ms p95). These runs had no `[RED]` lines. The cause of the missed ticks is open. Consumers of the fixed step can fall behind wall time during drops. The unsigned 1.0.2 IPA contains both cuts and passed its ZIP integrity check.

The game opened a six-channel audio output that the Mac folded to stereo. Its separate movie output reported startup underruns in the cold run.

In docked mode the game accepts the host's single right Joy-Con mapping for the Mac keyboard after the controller selection. Press J for A, K for B, and U for X to open the in-game menu. WASD moves the stick. The HUD can be enabled with `DM_METAL_HUD=1`.

## Found on this game

- [A comma in the build path stops the shader split](../../../docs/reference/packing.md#a-comma-in-the-build-path-stops-the-shader-split).

## Open

- Gameplay outside the bedroom, physical Joy-Con motion, Poké Ball Plus, Pokémon GO connectivity, and iPhone gameplay still need verification.

## Android

First run on Android, 2026-11-10: a Galaxy Z Fold 8 (SM-F971U1: Snapdragon 8 Elite Gen 5, Adreno 840 with Qualcomm's driver 0x8034a013, Android 17), folded, on its cover screen, with the on-screen controls. DroidPlay Core `main` at `61eb7c31` (0.7.2), packed and installed with `build_android_from_nsp.py`. Seven launches, about 40 minutes in all, the longest 24 minutes.

- **Plays from a new game into Pallet Town**, with nothing wrong seen in the picture, no crash and no hang:
  - the controller screen, the opening movie, Professor Oak's introduction and choosing the player's look;
  - the names (`DM_KBD` answers both the player's and the rival's);
  - the bedroom, where the rival comes up the stairs;
  - downstairs past Mom, and out of the front door into Pallet Town.
- **On to Route 1, Pikachu and the first catches** (a 24-minute launch from a save outside the house):
  - Professor Oak's scene in Route 1's grass and the catch tutorial on Pikachu;
  - Oak's lab: the middle Poké Ball, Pikachu as the partner, the rival's choice and the Pokédex;
  - Mom's Town Map outside the lab;
  - two wild catches on Route 1, a Pidgey and a Rattata, each with its first throw.
- **Catching in handheld mode works with the buttons:** A readies a Poké Ball with the aim circle on the Pokémon, and A throws.
  - The game says to move the system to look around (motion aiming), but the circle starts on the Pokémon, so a throw at one in front needs no motion.
  - The host logs nothing about motion input. Whether DroidPlay hands the phone's gyroscope to the game wasn't checked.
- **No trainer battle on this stretch:** wild Pokémon in Let's Go are caught, not fought, and no trainer battled on the way to Route 1's first catches.
- **A save:** the X menu's Save, then "Save your progress", commits (`save commit #1`) and shows "You saved your progress!". After a restart the title offers "Continue your adventure" with the trainer card's name and play time, and the game goes on where it was saved: in the bedroom, outside the house, and at Route 1's edge after the catches (Pokédex 3 Pokémon, play time 0:34).
- **30 fps throughout, as on the Switch:**
  - the bedroom: frame p50 33.3 ms, p95 35.7 ms, GPU 5.7 ms;
  - the opening's 3D scenes: GPU up to 12.6 ms (15 s means);
  - walking in Pallet Town: frame p50 33.4 ms, p95 39.3 ms, p99 41.4 ms, max 43.1 ms, GPU 15.2–15.5 ms;
  - the two catches (the encounter and the throw): frame p50 33.3 ms, p95 35.4–35.6 ms, GPU p50 9.1–9.2 ms, p95 15.0–15.3 ms;
  - the whole 24-minute launch: frame p95 36.4 ms, 54 frames over 50 ms (the longest 131 ms) at scene changes and loads, GPU p50 10.7 ms, p95 17.5 ms.
- **Starting:** the first frame comes about 0.4 s after the host starts, and the controller screen is up within 10 s. With a save, the Game Freak and Pokémon logos and the title screen come next; without one, the game goes straight into the opening.
- **Sound:** Wwise opens its 10 banks (`Init.bnk`, `System_Common.bnk` and the others in `bin/sound/NX64/wwise/bank`) and streams its `.wem` music, on AAudio at 48 kHz stereo with no underrun.
  - It asks for an `English(US)` copy of each bank first, which the RomFS doesn't have: Wwise's localized lookup, not an error.
  - Confirmed by an audio dump (`DM_AUDIO_DUMP`, 156 s from the Route 1 save: walking and a catch). The front channels carry the mix at about −22 dBFS RMS, peaks to −6.4 dBFS; the centre and LFE channels are silent, the rear pair nearly so.
  - The music runs from the title on, steady at −24 dBFS on Route 1. The menu's confirm sound is the only signal before it, at each A press on the controller screen. The level changes at the wild encounter, and louder peaks come with the catch fanfare and Pikachu's level-up.
- **Two `[RED]` lines,** each kind at boot only:
  - `more than 16 font engines with a small work buffer: this one keeps the game's`, 5 times. The game makes 21 `nn::fontll` engines with small work buffers, and `hle_sdk16.c` gives host memory to 16. Every text seen drew.
  - `a second NVN queue submits: the Vulkan replay shares one state between queues`, as in Pokémon Shield. Nothing in the picture showed it.
- **Driving it over adb:** the on-screen buttons need a held touch (`input swipe x y x y 150`), since a plain `input tap` is shorter than one 30 fps frame and is sometimes missed. In the X menu, the ▶ cursor is moved onto SAVE with the stick; SAVE's highlight alone doesn't select it. A wild Pokémon that walks into the player starts an encounter, which B and then Yes leave.
- **Not tried:** a trainer battle (the first, the rival's in Oak's lab once Oak's Parcel is delivered, was reached on the Pixel 9 Pro XL below), aiming with motion, docked mode, the other devices and the Mac.

**On a Google Pixel 9 Pro XL**, 2026-11-10: Tensor G4, Mali-G715 with Arm's driver 0xd803000 and Vulkan 1.4.343, Android 17. The hosts from `main` at `898ac92f`, the game files from the same build folder; handheld, the on-screen controls, played by hand with adb input:

- **From a new game:** the controller screen, the opening, the language, Oak, the player and the rival (`DM_KBD`), the bedroom, the rival's visit, Mom downstairs, then Pallet Town. Nothing wrong was seen in the picture, and there was no crash and no hang.
- **A catch, from the Z Fold 8's Route 1 save:** a wild Pidgey (Lv 3) caught with the buttons on its first throw, then the Pokédex entry.
- **30 fps, as on the Switch:** 29.7–30.0 fps per 30 s over the new game; the bedroom GPU p50 11–12 ms; walking in Pallet Town 30.0 fps, frame p50 33.2 / p95 43.5 ms, GPU p50 16.6 / p95 23.5 ms; the catch 29.9–30.0 fps, GPU p50 15–18 ms.
- **Saves:** the X menu's Save committed (`save commit #1`), and after a restart "Continue your adventure" loaded it in Pallet Town.
- **Sound:** an audio dump from the Continue start (47 s): silent on the controller screen, as on the Z Fold 8, then the confirm sound and the music from about 20 s at −21 to −24 dBFS RMS on the front pair.
- **`[RED]`:** the same two kinds.
- **Not tried:** Route 1 from a save made on this phone, trainer battles, aiming with motion.

**Past Route 1, on the Pixel 9 Pro XL**, later on 2026-11-10: Let's Go's host from `main` at `5736949c`, the same game files; played by hand with adb input from the Z Fold 8's Route 1 save (Pokédex 3, play time 0:34), in one 35-minute launch:

- **The stretch:** north through Route 1's terraces and grass to Viridian City. The Poké Mart's clerk, outside his shop, hands over Oak's Parcel and offers to send the player straight back to the lab. Professor Oak takes the parcel, and the rival joins him.
- **The first trainer battle:** the rival stops the player at the lab's door ("You are challenged by Pokémon Trainer Red!", the name `DM_KBD` gave him on the Z Fold 8). His Eevee (Lv 6) against Pikachu (Lv 6), turn by turn with FIGHT and Thunder Shock; won with Pikachu at 15/23 HP, then the prize money (₽3,120 after it) and Exp. Points.
- **Catches on Route 1:** wild Oddish and Pidgey caught with the buttons (Pokédex 3 to 4), and wild Rattata and Pidgey that walked into the player run from. Route 1's wild Pokémon walk into a player standing at the grass's edge again and again, which made the walk back north slow by adb.
- **30 fps, as on the Switch:** every minute of the 35-minute launch at 29.6–30.0 fps; frame p50 33.3 / p95 41.5 ms over the launch, GPU p50 15.7 / p95 25.1 ms (per minute 13.9–16.9 ms). 290 frames over 50 ms, at scene changes, encounters and loads.
- **Saves:** the X menu's SAVE in the lab after the battle (`save commit #1`) and again on Route 1 (`save commit #2`, play time 1:08). After a cold start the title showed Route 1, Pokédex 4 and 1:08, and "Continue your adventure" loaded the player where the save was made.
- **Sound:** an audio dump of the cold start (113 s): the title music at −21 to −25 dBFS RMS on the front pair, silence on the Continue menu, then Route 1's music at −21 to −24 dBFS. No underrun in 1,108,000 callbacks over both launches.
- **`[RED]`:** the same two kinds, once each per boot; no crash.
- **Not tried:** the Pokémon Center and the Mart inside, Route 2, Viridian Forest and its trainers, Pewter City.

**On a Samsung Galaxy Z Flip 7**, 2026-11-10: Exynos 2500, Xclipse 950 with Samsung's driver 0x6000215 and Vulkan 1.3.279, Android 16, open, on its inner screen. The hosts from `main` at `898ac92f`, the game files from the same build folder; the on-screen controls, played by hand with adb input from a new game:

- **The stretch:** the controller screen, the opening movie, Oak's introduction, the default look, both names (`DM_KBD`), then walking in the bedroom.
- **30 fps, as on the Switch:** 29.8 fps over the 6.6-minute first launch, 29.9 walking; frame p50 33.4 ms, p95 37–40 ms; GPU p50 5.0–7.2 ms.
- **Saves:** the X menu's SAVE committed (`save commit #1`), and the title's "Continue your adventure" loaded it in the bedroom.
- **Sound:** an audio dump: the title music at −20 to −27 dBFS and the bedroom's at −23 to −26 dBFS on the front pair; no underrun in 256,000 callbacks.
- **`[RED]`:** the same two kinds.
- **Not tried:** downstairs and Pallet Town, catches, aiming with motion.

**Onto Route 2 and into Viridian Forest on the Z Flip 7**, 2026-11-10/11 (job q120): Let's Go's host from `main` at `90379f4e`, the game files from the same build folder (no shader translated again, none sent). Played by hand with adb input from the Pixel 9 Pro XL's save after the rival's battle (`saves/route1_after_rival`, a save made on an Android phone), about 40 minutes:

- **The stretch:**
  - Route 1's terraces north. Its ledges only drop, so the way up is at their ends: past the sign on the west side, then the gap between the ledge and the raised block in the middle.
  - On the way: two wild catches with the buttons (a Rattata, a Pidgey). The Poké Mart clerk hands over a Potion. Youngster Ronny's battle is won (his Rattata against Pikachu's Thunder Shock, ₽60).
  - Viridian City: the rival's advice about the Pokémon Center, then north through the town onto **Route 2**.
  - Route 2's way round its ledges to the forest's gatehouse, and through it into **Viridian Forest**, where a wild Weedle was caught (its second throw; Pokédex 4 to 5).
  - It stopped in the forest's first stretch of grass, before its Bug Catchers battled.
- **Wild Pokémon walk into the player** on Route 1, Route 2 and in the forest, an encounter every few steps. Leaving each one is down three times to Run away, then A twice. A script that does that after every move (an orange pixel of the encounter menu's "Get ready" bar) made the walk possible by adb.
- **Saves and Continue:** three commits, in Viridian City, on Route 2 and in Viridian Forest (play time 1:39). A cold start's title card showed Viridian Forest, and Continue loaded it there. Kept as `saves/viridian_forest_flip`.
- **30 fps, but for one place:** 242 windows of 300 frames over the first 40-minute launch, frame p50 median 33.3 ms. GPU p50 median 11.8 ms, the most 15.2.
- **Slower by the forest's first Bug Catcher, both times:** walking past him just inside the forest ran at 21–28 fps for about 90 s on the first visit and about 40 s after the Continue start, then held 30 again for the rest of the forest.
  - The frame there is the game's own work: frame work p50 47 ms, against the replay's submit and present at 8.6 ms and the GPU at 13.7 ms.
  - No pipelines were built and no textures uploaded in those frames, and the phone's thermal status was 0.
  - Not compared with the Mac or another phone (none has been in the forest yet). The Android host doesn't log per-thread CPU, so which game thread is busy isn't known.
- **Sound:** `DM_AUDIO_DUMP` over the Continue start (202 s): silent on the controller screen and the Continue menu, as on the other phones; the title music and then the forest's on the front pair. No underrun in 616 reports during play or 49 after the restart.
- **`[RED]`:** the same two kinds; no crash, no hang, and nothing wrong seen in the picture (Route 1, Viridian City, Route 2, the gatehouse, the forest's light).
- **Open, the Z Flip 7 (Xclipse): a dark band over the lower third of the picture in Viridian Forest.** Seen on 2026-11-11 (Let's Go's host from `main` 526e4b77 with enjoyerofslop/droidplay-core#252, the `viridian_forest_flip` save): from the first frame after Continue, a flat near-black band with a faint straight top edge covers the bottom ~28% of the game's picture, where the path and grass south of the player should be. It's there before and after a wild battle, the menus and a save; the battle scene itself fills the whole frame.
  - Not compared yet with another phone or the Mac in the same place, and the q120 run's screenshots weren't kept. Whether the band is the game's own darkness, a missing draw (the forest's lower canopy or a fog or shadow layer), or Xclipse-only isn't known.
  - 2026-11-12: the same band on the Pixel 9 Pro XL (Mali-G715) and the OnePlus Pad 3 (Adreno 830), from the same save (with 0.8.4 on both, and with `main` on the Pixel): so it isn't Xclipse-only. The field's frame holds no 16-bit packed texture.
- **Not played:** Viridian Forest's trainers and its exit, Pewter City, aiming with motion.

**Options → Open Pokémon GO Settings**, 2026-11-11 on the Z Flip 7 (enjoyerofslop/droidplay-core#220):
- **Before the fix:** from the title's "Change your options" or the X menu's Options, the entry ended the game at once with `Break#1 reason=0` at `sdk+0xd989c`. The cause was `nn::bluetooth::RegisterGattOperationNotification`, which reached btm:u with no session ([Bluetooth LE at boot](../../../docs/reference/services.md#bluetooth-le-at-boot)).
- **With the fix:** both routes show the Pokémon GO notice and then "Would you like to pair your game with a Pokémon GO account". Yes leads to "Searching for a Pokémon GO account…", which keeps searching, as a Switch with no phone nearby does, until B Quit returns to the options.
- **After the menu:** Continue loaded `viridian_forest_flip`. The player walked, met a wild Pidgey and ran from it, opened the menu again, and made a save (`save commit #1`). There was no new `[RED]` line.

**The menus' Pokémon and item sprites in the wrong colours (enjoyerofslop/droidplay-core#417), resolved** 2026-11-12:
- **Before:** on every Android GPU, the party, bag and Catching Pocket sprites (68×56 RGB5A1 textures) had red and blue exchanged: a cyan Pikachu, a blue Pidgey, a brown Oddish, a blue Poké Ball and blue pocket frames. The menus' own art was right. Reported on an Adreno 825; reproduced with 0.8.4 on the OnePlus Pad 3 (Adreno 830) and the Pixel 9 Pro XL (Mali-G715).
- **The fix:** [RGB565-family and RGBA4 textures in Vulkan's channel order](../../../docs/reference/rendering.md#rgb565-family-and-rgba4-textures-in-vulkans-channel-order-android).
- **Checked** from `saves/viridian_forest_flip` on the Pad 3, the Pixel and the Galaxy Z Flip 7 (Xclipse 950): the party (yellow Pikachu, brown Pidgey, purple Rattata, blue Oddish), the bag's pocket frames and the Catching Pocket (red and white Poké Ball, red Razz Berry) in their own colours. A control host from `main` without the fix, on the same Pixel and save, still swapped them. The title, the X menu and the field are otherwise the same with and without it.

## 60 fps

The game runs at 30 on the Switch. Its engine is Pokémon Legends: Arceus's older sibling, with the same frame-time object ([Arceus's 60 fps](../01001F5010DFA000/README.md#60-fps)), and here the present interval is made from that object's period too, so one frame step stub in `patches.py` moves both to the host's frame step ([`fps_target`](../README.md), the launcher's **Frame rate**):

- **The frame period.** The game steps its time by a stored period, not by the clock. The frame-time object (built at `main+0x38b84`, at +0x110 of its owner, vtable `main+0x1529968`) holds two {0, ns} pairs, both 33,333,334 ns from the table {16,666,667, 33,333,334, 50,000,000, 66,666,667, 83,333,334} at `main+0xf7eeb8`. The game's updates read pair 1 through the getter (`main+0x395f0`) and turn it into seconds (11 callers, `main+0x5fc338` and `main+0x687584` among them). The owner's class sets both pairs to the table's 1/30 (`main+0x7af0`, `main+0x7b10`, overriding the base class's measured choice); no code picks 1/60. The stub in the getter stores the host's step, the vsyncs the frame stays on screen, times 16,666,667 ns in the pair read: 1/60 s at 60 fps, 1/30 s when the host holds 30 (target 30, heat, a movie, late frames).
- **The present interval.** The present (`main+0x29d30`, once a frame) reads pair 0 and hands clamp(period / 16,666,666, 1, 5) to `main+0x5e7960`, which calls `nvnWindowSetPresentInterval` when it differs from the window's: with the stub, interval 1 at a one-vsync step and 2 at two. The host presents by its own hold while the frame step is on, so the game's interval only follows. A byte at owner +0x659d would skip the read and ask for interval 0 (no vsync), but only the owner's constructor writes it, clearing it (`main+0x28924`), so the retail game never takes that path. A second stub at `main+0x29e80` counts the vsyncs each present steps, for the host's `frame step: game time` line.
- **Target 0** keeps the game's own period and interval 2. It is the profile's `fps_target`, so the Mac and iOS run at 30 as before; Android's default is 60 ([`android_defaults.txt`](android_defaults.txt)).
- **The interval lines.** The game sets its interval again whenever the host's step changes (a vsync paid back after a late frame, a change of hold), and the host logs each change (`the game sets present interval 1 → 2`): 26–40 lines in runs of 3–11 minutes on the Z Fold 8 at 60 (7 at 30), 104 in 13 minutes on the Mac at 60, 217 in 6 minutes on the Pixel 9 Pro XL in Viridian Forest, where the hold went between 1 and 2. Nothing else follows from them.
- **Checked on the Mac** (M5 Max, a `--platform mac` build, headless, handheld mode, the pipeline archive of the build's prebuild; from the Z Fold 8's Pallet Town save, 2026-11-13):

  | Target | Frame rate (30 s windows) | Frame p50 / p95 | Host |
  |---|---|---|---|
  | 60 | 59.7–59.9 fps, worst window 58.6 (13 minutes) | 16.7 / 18.1–18.9 ms | every frame held 1 vsync; `game time` 0.999–1.001 of real time in all 26 windows of 1,800 frames |
  | 30 | 30.0 | 33.3 / 34.5 ms | every frame held 2; `game time 60.00 s in 60.00 s` |
  | 0 | 29.9–30.0 | 33.3 / 33.8 ms | `frame step as the game sets it`; the game sets interval 1 → 2 itself |

  A save made at 60 (play time 0:14) loads at target 0, in Pallet Town where it was saved.
- **Checked on a Galaxy Z Fold 8** (Adreno 840, its cover screen, handheld; the Let's Go host from this branch's `main` in a one-game test APK, 2026-11-13), from Android-made saves (the Z Fold 8's Pallet Town save, the Galaxy Z Flip 7's Viridian Forest save) in a private save folder. The first run built its pipelines (new shaders), the others had them:

  | Target, place | Frame rate (30 s windows) | Frame p50 / p95 | GPU p50 / p95 | Host |
  |---|---|---|---|---|
  | 60, Pallet Town (2 runs, 4.6 min) | 59.6–60.0 fps, worst window 58.6 | 16.7 / 17.2–17.3 ms | 12.4 / 12.5–12.7 ms | held 1; one step to 2 and a probe back in each run (31 frames); `game time` 0.999–1.001 |
  | 60, Viridian Forest (11 min) | 60.0, worst window 59.9 | 16.7 / 17.2 ms | 13.6 / 13.6 ms | held 1 but for 31 frames; `game time` 0.999–1.001 |
  | 60, a wild Pidgey there, thrown at and caught | 59.3–59.9 | 16.7 / 17.2–18.8 ms | 7.9–11.6 / 13.6–13.8 ms | |
  | 60, walking past the forest's first Bug Catcher (21–28 fps on the Galaxy Z Flip 7 at 30) | 60.0 | 16.7 / 19.1 ms | 12.8 / 13.2 ms | |
  | 30, Pallet Town (3 min) | 30.0 | 33.3 / 38.0 ms | 15.0 / 15.1 ms | held 2; `game time 60.00 s in 60.00 s` |
  | 0, Pallet Town (2.7 min) | 30.0 | 33.3 / 34.0 ms | 15.0 / 15.3 ms | the game's own interval 2 |

  The GPU takes less time at 60 than at 30: the governor raises the clock for the shorter frame. A save made at 60 (play time 0:12) loads at target 0 where it was saved. The phone went from thermal status 0 to 1 (battery 30.4 → 35.0 °C) over about 25 minutes, mostly at 60. No new red line.
- **Checked on a Pixel 9 Pro XL** (Mali-G715, the same test APK), at 60 only: Pallet Town 57.8 fps (30 s windows 57.8–58.2; frame p50 16.9 / p95 22.1 ms; GPU 10.0 / 12.9 ms), the frames that run long paid back so that `game time` stays 1.000. Viridian Forest's field doesn't fit 60 there (GPU 16.4–16.7 ms p50, 20–21 p95, at 2 vsyncs): the frame step holds 2 vsyncs, 30.1–30.3 fps with probes back to 1, and 48.7 fps through the wild catch; `game time` 0.996–1.000 in every window.
- **Game speed.** Beside the host's own `game time` lines:
  - **Play time:** the game's play time (the save screen and the title's card) moved with the clock at 60: 0:10 → 0:14 in about 3.5 minutes on the Mac, 0:10 → 0:12 in about 2 minutes on the Z Fold 8.
  - **Walks:** the scenery's shift between screenshots before and after a held stick (`DM_CTL` `LLeft~<seconds>`, the camera settled), from the save's spot in Pallet Town. The walking speed, the 1.2 s walk less the 0.6 s one, is the same at every target: 184 / 176 / 190 px (of the 1280×720 picture) at 60 / 30 / 0 on the Mac, 266 / 256 / 261 px (of the Z Fold 8's 1,758-pixel-wide picture) on the Z Fold 8. A walk at 60 covers a little less ground in all: the 0.6 s walk 174–176 px at 60 against 169–208 at 30 and 0 on the Mac, 247–256 against 298–305 on the Z Fold 8, the 1.2 s walk 359 against 382–383 and 518 against 558–562. The difference is the same for both lengths, about 0.1 s of walking per walk, so something at a walk's start or end (not its speed) differs at 60; what, isn't known. It was the same with the player already facing the way he walks.
- **Not run:** iOS; the stretch of the Game Status row (Viridian City and the rival's battle) at 60 by hand; a trainer battle at 60; a movie at 60 (the host holds 30 while one plays); the OnePlus Pad 3 and the Galaxy Z Flip 7.
