<p align="center">
    <img height="192px" src="assets/icon/256.png" />
</p>

<h1 align="center">Waternoose - Xbox 360 Emulator</h1>

Waternoose is an Xbox 360 emulator for Windows and the Xbox 360 emulator of
[Arcadia](https://github.com/Rabiehw1/Arcadia). It started from a clean copy of
[Xenia Edge](https://github.com/has207/xenia-edge) (itself based on Xenia Canary and
[Xenia](https://xenia.jp)) at commit `6a51130c99` and is maintained independently from there.
The name is the codename of the Xbox 360's CPU core.

## Download

Every push to `main` builds a release: [Latest](https://github.com/Rabiehw1/xbox360/releases/latest)
◦ [All](https://github.com/Rabiehw1/xbox360/releases). Unzip `waternoose-<version>-windows-x86_64.zip`
anywhere and run `waternoose.exe`.

Needs 64-bit Windows 10 or 11, a CPU with AVX, and a graphics card with Vulkan.

## Games and keys

Waternoose contains none of Microsoft's secret keys. Most retail game executables are encrypted:

- **Decrypted games** (`default.xex` already decrypted, in an extracted game folder or a rebuilt
  disc image) run without any keys.
- **Encrypted games** need the player's own keys. Put them in `keys.txt` next to
  `waternoose.exe` (or in the `--storage_root` folder), one per line:

  ```
  xex2_retail_key = <32 hex digits>
  roamable_obfuscation_key = <32 hex digits>
  ```

  Known names: `xex1_retail_key`, `xex1_devkit_key`, `xex2_retail_key`,
  `roamable_obfuscation_key`, `roamable_obfuscation_devkit_key`. Text after `#` is a comment.
  Values are never written to the log.
- **Title updates** applied at launch need `xex2_retail_key`; without it, apply the update to the
  game beforehand.
- **Saves and profiles** made in Waternoose work without keys. Saves and profiles copied from a
  console need `roamable_obfuscation_key`.

Formats: `.iso`, `.xex` (extracted games), Games on Demand / Arcade packages (STFS), `.zar`.

## Running

- `waternoose.exe <game>` starts a game; without one, the game list opens.
- Everything (settings in `waternoose.config.toml`, saves in `content`, caches, `keys.txt`) is kept
  next to the executable. `--storage_root=<folder>` keeps it elsewhere; Arcadia passes its data
  folder this way. The Documents folder is never used.
- `--fullscreen` starts in full screen.
- `--version` prints `Waternoose <version>` and exits.
- `--list-settings` prints every setting as JSON (the catalogue Arcadia reads) and exits.

## Startup and game menu

When Arcadia launches a game, its Power On film and the Waternoose opening run in the
game window while the title loads. Direct command-line game launches play the Waternoose
opening alone. Press A, Start, Enter or Escape after releasing the launch button to skip.
The in-game audio and controls stay muted during playback. The library and unattended
runs do not play the opening.

When Arcadia launches a game with an empty storage folder, Waternoose creates
and signs in a local **Player** profile for normal in-game saves. If existing
data needs migration, Waternoose offers the profile setup dialog instead.
Check the profile in the top right before starting a campaign.

Waternoose keeps the prior session log beside the active log with a
`.previous` suffix. In Arcadia, check `consoles/xbox360/logs/waternoose.log`
and `waternoose.log.previous` when troubleshooting across a restart.

Press **Guide** or **Escape**, or hold **Back + Start** for one second, to pause and
open the game menu. B, Guide and Escape go back one level.

**Save state** writes an offline gameplay checkpoint on Windows with Vulkan. Wait
for the confirmation before quitting. **Load state** restores that point, including
after closing Waternoose and launching the same game again. Use the same player
profile, game build, graphics scale and XMA decoder. Load is disabled when there
is no matching slot. Saving again replaces the previous checkpoint for that slot.

Checkpoints can take hundreds of megabytes. Keep your regular in-game saves.
Loading a checkpoint does not rewind files already written to storage. Use only
states you created locally. See [save state compatibility and tests](docs/save-state-validation.md).

**Settings → General** includes Screenshot, Manage saves, Change disc (dashboard only)
and Restart game. Manage saves lists saved games by profile and asks for confirmation
before deleting one. Use the page list or LB/RB (Page Up/Page Down) for all native
options, including Video, Audio, Controllers, System, Network and Interface. Left and
right adjust values. A selects or starts editing. Changes persist in
`waternoose.config.toml`. The selected row explains when each change takes effect.

## Online

Nothing connects to the internet unless you turn it on. The network is `off` by default; set
`network_transport` to `tunnel` (other Waternoose instances on the LAN and, through public relays,
over the internet) or `kai` (XLink Kai, which reaches real consoles in System Link games) in the
settings. Discord Rich Presence is off by default. Cross-platform System Link with consoles is not
available, because its keys come from a Microsoft secret.

## Building

Visual Studio 2022 or later with the C++ workload, the Windows 11 SDK, CMake 3.10+ and Python 3.
See [docs/building.md](docs/building.md):

```
python xenia-build.py slang
git submodule update --init --recursive
python xenia-build.py fetchdata
python xenia-build.py build --config=Release --target=xenia-app
```

The executable is `build\bin\Windows\Release\waternoose.exe`.

## Licence and credits

BSD 3-Clause, see [LICENSE](LICENSE). Waternoose is built on the work of Ben Vanik and the Xenia,
Xenia Canary and Xenia Edge contributors; their copyright notices are kept in the source.
Third-party libraries in `third_party` keep their own licences. UI fonts: Inter and M PLUS 1p
(SIL OFL 1.1); stand-in system fonts built from Pretendard and Noto Sans TC (SIL OFL 1.1).
