# Contributing

Issues and pull requests are welcome. This page says how a change gets in; what the code does and where things are is in [AGENTS.md](AGENTS.md) and [docs/development.md](docs/development.md).

## <a id="droidnative"></a>DroidPlay Core

DroidPlay Core (droidnative until 2026-11-09) is nxnative with an Android port ([README](README.md#branch-strategy)). The rest of this page is nxnative's and holds here too; this section adds what is
particular to the port.

- **Where a change goes.** Android code lives in `dm/android`: the Vulkan replay of NVN (`gfx_vk.c`, `gfx_vk_draw.inc`), the front end and Java app, the Darwin
  stand-ins (`compat/`), the shader post-processing and packing tools (`tools/`), and `scripts/build_android_from_nsp.py`. A shared file (`dm/host`, `dm/gfx`,
  `scripts/build_ipa_from_nsp.py`) changes only through a small hook: a weak symbol, `#ifdef __ANDROID__` / `DM_ANDROID`, a function the replay implements. Every
  line changed there is a line that can conflict at the next merge from nxnative.
- **A fix for the Mac or the iPhone** goes to [seedds/nxnative](https://github.com/seedds/nxnative) first and reaches DroidPlay Core with the next merge.
- **Staying in step with nxnative.** Its `main` is merged into DroidPlay Core's `main` often (weekly or sooner: it moves fast), never rebased:
  `git remote add upstream https://github.com/seedds/nxnative.git`, `git fetch upstream`, `git merge upstream/main`. Conflicts are resolved keeping the Android
  behaviour, and what git cannot see is followed by hand: a new or changed NVN record (`dm/gfx/nvn/nvn_obj.h`) needs the Vulkan replay's handling (compare
  `nvn_mtl.m`), a new `mtl_*` function in the replay interface needs one in `gfx_vk.c` and `gfx_null.c`, and new host code with Apple-only calls needs a stand-in
  in `dm/android/compat` or an `#ifdef`. The merge commit lists what was resolved and how.
- **Checks before a pull request**, besides nxnative's that apply:
  - the Android host builds: `cmake -G Ninja -S dm/android -B <build dir> -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a
    -DANDROID_PLATFORM=android-29 -DGAME=<title ID>`, then `ninja -C <build dir> dmhost_app` (the Android CI job does this);
  - `python -m unittest test_android_cli test_romfs_image test_spv_cb_extents test_spv_cbsize` in `dm/tools/tests`;
  - on a device: which games you ran, for how long, with what result (frame times from the log's `timing up to frame` lines), and the device, its GPU and
    Android version. Say what you did not run.
- **Commits** follow nxnative's form (below), with an `Android:` subject for a change to the port.

## Reporting a problem

Open an issue with the bug report form. It asks for what a problem is traced with: the nxnative commit, the shader chain version, the game's title ID and version, the device and OS, how the game was built and run, environment overrides, and the whole log of the run. [Playing](docs/playing.md) says where the iPhone app's log is; a Mac app writes `~/Library/Logs/nxnative/<title ID>.log`.

`python3 scripts/bug_report.py <title ID | path to the .app | NSP folder>` collects most of this into one zip to attach: `report.md` with the game, commit, chain version, device, settings, the mods the last run started with and the list of files, plus the Mac app's logs, the NSP script's logs under `<title ID>_build/logs` and recent crash reports. Add `--ios-log log.txt` for an iPhone log. It reads only text logs and settings, never game files or keys; it writes your home folder as `~` and drops lines that look like key material. Look at the zip before you attach it.

## Never game files or keys

Never commit or attach game files, keys, title keys or anything extracted from a game: RomFS, code modules, shaders, dumps. Game files and their extractions stay in the game's NSP folder ([AGENTS.md](AGENTS.md)). Logs, screenshots, title IDs, build IDs and offsets are fine.

## Before you start

- Read [AGENTS.md](AGENTS.md): it lists where to start for each kind of task, and the rules for profiles, per-build knowledge and the shader translation chain.
- A crash, a hang or a wrong picture: search the [symptom index](docs/agents/symptoms.md) for the text in the log first.
- Another game: run `scripts/build_ipa_from_nsp.py` on its NSP folder and follow [Port another game](docs/development.md#port-another-game).
- Prefer a fix that holds for every game to a game-specific rule, and fix a bug at its cause ([AGENTS.md](AGENTS.md)).

## A pull request

- **One change per PR, off `main`.** Rebase on `main` rather than merging it in.
- **Commits.** Each commit message says what changed and why, in plain English sentences, as the history does: the symptom, the cause, the fix, and what was measured or checked.
- **Front ends.** A change a front end has to act on takes a `Front-ends:` line in the commit message and the PR text, unless git already shows it ([Following main](docs/frontends.md#following-main)). A change that makes the host read saves or other kept data differently also carries the old form forward.
- **Where findings go.** A fact about one game goes in its note (`dm/games/<id>/README.md`). A general mechanism gets an entry in `docs/reference/<subsystem>.md` (Symptom, Cause, Fix, Found on), followed by `python3 dm/tools/docs_symptoms.py`. A new game takes its profile, its note and its row in the games table ([dm/games/README.md](dm/games/README.md)).
- **The README games list.** Keep README text-only. After Mac gameplay testing, add a Switch 2 game to its list with a link to the game's note. Every supported game, including original Switch games, belongs in the [full games table](dm/games/README.md#games). Record tested builds, devices, IPA sizes and remaining limitations in the game's note.
- **The shader chain.** After changing one of its tools, run `python3 dm/gfx/tools/dmsh_chain.py --header` and commit `dm/gfx/nvn/dmsh_chain.h` with the change. Every game's shaders are then rebuilt, so say which games you checked.
- **Tests.** CI runs the host tests, the CPU-only graphics tests, the tool tests and the builds ([Continuous integration](docs/development.md#continuous-integration)). GitHub's runners have no Metal 4, so run the GPU tests on an Apple-silicon Mac: `make -C dm/gfx/tests GAME=<id> run`.
- **The PR text.** Fill in the template: what and why, what was checked (tests, games, devices), and which docs changed.

## Large changes and other platforms

- **Agree on the scope first.** Open an issue before writing a change that adds a platform or device class, adds a second implementation of an existing path (for example a rendering path for GPUs without Metal 4), or runs to more than about 1,000 lines. A large PR built on an older `main` can rarely be reviewed or merged, however well it was tested.
- **One concern per PR.** A new front end, a platform baseline and one game's fixes are separate PRs, each on current `main`.
- **Supported devices** are the ones [README.md](README.md) names: iOS / iPadOS 26 or later on an iPhone with an A17 Pro chip or later or an iPad with an M1 chip or later, and Macs with Apple silicon. Supporting older devices or Intel Macs is the maintainer's decision, so ask in an issue first: it would add code paths that every later change has to keep working and that few contributors can test.

## Graphical front ends

This repository includes a minimal single-page macOS GUI ([`gui/`](gui/README.md)) as a bare-minimum alternative to the CLI (`scripts/build_ipa_from_nsp.py` and launching built Mac apps). Richer game libraries, device sideloading, and full-featured front ends remain separate projects that build on nxnative rather than parts of this repository. [NX2Apple](https://github.com/LNPANDY/NX2Apple) is one, and [README.md](README.md) points players to it. Such an app needs no changes here to work: the NSP script reports its stages as JSON lines (`--progress json`), a built Mac app or IPA carries the list of its game's settings (`dm/launcher.json`, from `dm/games/settings.tsv`), and the app takes those settings as environment switches or as saved choices in its preferences, which every start reads ([Front ends](docs/frontends.md)). When a front end needs more from nxnative (a new event, a field in the settings list), open an issue or a small PR for that piece.

The settings screen inside the iPhone and iPad app and the settings window inside a Mac app are part of nxnative ([Settings](docs/settings.md)): they draw the same list and keep the same saved choices as any front end.

## How changes get in

The maintainer reviews every PR. A PR is often taken in as a squashed or reworked commit on `main` that credits its author (`Co-authored-by`), and the PR is then closed rather than merged; that is expected. The maintainer may rebase or rework a PR that conflicts with `main` while taking it in.
