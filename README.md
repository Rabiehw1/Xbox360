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

## Game menu

Hold the controller's **Guide** button for one second (or **Back** and **Start** together, for
controllers without one), or press **Escape**, to pause the game and open the menu Arcadia's
emulators share: Resume game, Controllers, Settings, Change disc (dashboard only), Screenshot,
Restart game, Manage saves and Return to library (Quit Waternoose when not started by Arcadia).
Save state and Load state stay greyed out: the Xbox 360 core keeps no save states. B, Guide or
Escape closes the menu or goes back a page.

**Settings** holds every setting, on pages: Video, Audio, Controllers, System, Network and
Interface first, then one page per setting group. LB and RB change page; left and right change a
value; A toggles, picks the next choice, or types a number or text. Changes are saved to
`waternoose.config.toml` at once. **Manage saves** lists the game's saved games for every profile;
A, then A again, deletes one.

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
