# RecompLauncher

[RecompLauncher](https://github.com/elripalda/RecompLauncher) installs the release from GitHub, asks the player for
their copy of the game, runs a setup step and starts the game. It reads `recomplauncher.json` from the top of the
release zip; `release.bat` copies it there from the repository root. The launcher picks the release asset for the
player's PC by the system and processor words in its name, so the zip is `MOHRS-XBERecomp-Windows-x64.zip`. The format is in the launcher's
[developer guide](https://github.com/elripalda/RecompLauncher/blob/main/docs/DEVELOPERS.md) and
[schema](https://recomplauncher.com/schema/recomplauncher.json).

## What the manifest says

| Section | What |
|---|---|
| `inputs` | One input, `game`: a disc image (`.iso`, full Redump or game partition) or a folder of extracted files. `dumps` holds the Redump size and CRC-32 of the USA and Europe discs, for the launcher's verified badge. There is no `check`: the setup step reads the copy and refuses a wrong one. |
| `prepare` | `MOHRS.exe --prepare --game={input:game}`: builds `MOHRS.dll` and `MOHRSCoop.dll` (`done`). |
| `start` | `MOHRS.exe --game={input:game}`. The disc image stays where the player keeps it; nothing is copied into the install. |
| `config`, `settings` | Rows the launcher writes into `settings.toml` beside the executable: display mode, frame rate, VSync, render scale, field of view, widescreen, texture filtering, sound format, intros, cutscenes, keep bodies, modern aiming, dust, and the renderer (advanced). |
| `saves` | `hdd/E/UDATA/4541003f` (profiles and saved games) and `settings.toml`. |
| `folders`, `actions` | `logs`, sent with a crash report and opened by an action. |
| `exit_codes` | 0 normal quit, 1 an error (the log says why), 2 no usable copy. |

Everything the game writes is under the install folder (`{install}`): `settings.toml`, `hdd`, `logs`, `CrashDumps`,
`quicksave`, `shadercache`, the game code DLLs and `compiler/work`.

## Command line

| Argument | What |
|---|---|
| `--game=<path>`, `--game <path>` | The disc image or the folder of extracted files. Without it the game is looked for in `assets` (`sdk/runtime/app/game_files.cpp` `FindGame`). Title launches (co-op and back) keep it, as `kernel::Relaunch` passes the command line on. |
| `--prepare` | The setup step (`app::SetupStep`): no window and no questions. It finds the game, builds the game code that is missing or out of date (`PrepareGameCodeStep` in `game_code.cpp`) and exits. The log goes to `logs/mohrs-prepare.log` only, not to stderr. |

## Setup step output

The step prints UTF-8 lines on stdout. `MOHRS.exe` is a GUI program: it writes to the handle it was given, or to its
parent's console when started from one.

| Line | When |
|---|---|
| `progress 1 Already built` | Both DLLs are current for this executable and this copy (exit 0). |
| `progress <0-1> <stage>` | While it builds: translating 0.02, compiling 0.05 to 0.95 by bytes compiled, linking 0.96. A line each time the stage or the file count changes. |
| `progress 1 The game is ready` | The build finished (exit 0). |
| `wrong-input game <reason>` | The copy is missing, unreadable, has no `default.xbe`, or is an unknown release while `check_game_hash` is true (exit 2). The launcher reopens the copy's row with the reason. |
| the last lines of `logs/compile.log`, then `Preparing the game failed. <step>` | The build failed (exit 1). |

## Other changes under the launcher

- `RECOMPLAUNCHER` set: the build window's ready page has no "Delete the compiler files" box, since the launcher keeps
  the release's files and restores them on update.
- `settings.toml` is written with strings in double quotes (`display_mode = "borderless"`), the same way the
  launcher writes its settings rows, so a value reads the same from either side.

## Tests

`tests/game_files_test.cpp` covers `CommandArgument`, `--game` with a disc image and a folder outside `assets`, the
missing and declined cases, and the setup step's `wrong-input` lines (build line in its header).
