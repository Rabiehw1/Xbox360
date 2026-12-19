# Waternoose: notes for agents

Waternoose is an Xbox 360 emulator for Windows, maintained independently. The initial source came
from [Xenia Edge](https://github.com/has207/xenia-edge) at the import commit `6a51130c99`, itself a
fork of Xenia Canary and Xenia. Preserve the original copyright notices and the BSD-3-Clause
licence; third-party libraries keep their own notices.

- **Names:** player-visible names and links come from `src/xenia/base/product.h`. Code, namespaces
  and most file names keep Xenia's names.
- **Clean-room rules:** no vendor BIOS, firmware or system software in the repository; no
  disassembly of game code and no printing of bytes from a game's executable sections; no
  copy-protection bypass; no leaked or confidential material. Microsoft's secret keys stay out of
  the code: players supply their own in `keys.txt` (`src/xenia/base/player_keys.h`), and games
  whose executables are already decrypted need none. Public keys may stay. Behaviour is written
  from public documentation and from observing the emulator.
- **Universal fixes only:** fixes must be correct console behaviour for every title, never
  per-game workarounds.
- **Services off by default:** nothing connects to the internet until the player asks
  (network `off`, Discord presence off).
- **Releases:** every push to `main` publishes a Windows release (`.github/workflows/release.yml`);
  fetch and rebase before pushing, never force-push.
- **Arcadia:** Waternoose is the Xbox 360 emulator in [Arcadia](https://github.com/Rabiehw1/Arcadia).
  Its game menu follows Arcadia's `docs/game-menu-and-settings.md`.
