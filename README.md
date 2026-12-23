<p align="center"><img src="mod/icon.png" width="128" alt="tetris-better-controls icon"></p>

# tetris-better-controls

A Puyo Puyo Tetris 2 (Steam) mod that adds **custom gamepad presets** to
**Options & Data → Options → Gamepad Controls**, with a menu inside the game to create them.
It is a mod for the [Tetris Better mod loader](https://github.com/compulsive-quake/tetris-better).

![The X Hard Drop preset in the game's Gamepad Controls screen](docs/controls.png)

- Up to 7 custom presets after "One-Hand", each with its own name, help text and controller diagram
- Any of the 12 buttons for any action, up to two buttons per action (the game's limit)
- Create and edit them right there, in the style of the game's own menus
- Each player can pick a custom preset on character select in local multiplayer

> Worried about bans? See [Will I get banned?](#will-i-get-banned).

Out of the box there is one preset, **X Hard Drop**: the "Normal" layout,
but D-Pad Up/Down do nothing. Hard drop moves to X and soft drop to Y.

| Action | Button |
|---|---|
| Move left / right | D-Pad ← / → (and left stick) |
| Quick / Hard Drop | **X** |
| Fast / Soft Drop | **Y** |
| D-Pad ↑ / ↓ | *(none)* |
| Rotate left / right | A / B |
| Hold | LB / RB |
| Skill 1 / 2 / 3 | Y / LT / RT |

The preset appears after "One-Hand" in the selector, with its own name, help text and controller
diagram. It is saved like any other preset.

In local multiplayer, each player can also pick it for their own controller on the character-select
screen's Controls setting. Player 1 starts with the preset chosen in Options.

Button names are Xbox (XInput) names. X is the left face button.

## Install

1. Close the game and install the [mod loader](https://github.com/compulsive-quake/tetris-better).
2. Download `controls.zip` from the latest
   [release](https://github.com/compulsive-quake/tetris-better-controls/releases/latest) and unpack it into the
   `mods` folder of the game, so that you have `mods\controls\controls.dll`
   (default game folder: `C:\Program Files (x86)\Steam\steamapps\common\PuyoPuyoTetris2`).
3. Start the game and pick a preset in Options & Data → Options → Gamepad Controls. The **Mods** tab of the main
   menu shows whether the mod is running.

**Updating from 1.x:** delete `dinput8.dll` from the game folder (and `tetris_better_editor.exe`, wherever you put
it). The mod copies your presets from `tetris_better_profiles.ini` on its first start.

### Verify the download

Releases are built by [GitHub Actions](.github/workflows/build.yml) from the tagged source, not
on anyone's PC. Each release lists:

- **A build attestation.** It proves the file came from this repo's build. With the
  [GitHub CLI](https://cli.github.com/):
  `gh attestation verify controls.zip --repo compulsive-quake/tetris-better-controls`
- **A VirusTotal scan.**
- **SHA-256 checksums.** Check yours with `Get-FileHash controls.zip` in PowerShell.

A few antivirus engines may flag `controls.dll` with a generic or heuristic name, as Microsoft's did with v1.1.2
(`Trojan:Win32/Wacatac.C!ml`, 1 of 70 engines). That is common for game mods: they change the game's code in memory,
which is what some malware does too. The full source is in `src/`, and the build is reproducible: building from source
gives a `controls.dll` identical to the release.

## Custom presets

In **Options & Data → Options → Gamepad Controls**, choose **Edit Presets**: X on a gamepad, E on the
keyboard, or click it.

![The list of custom presets, with the buttons of the selected one](docs/presets.png)

**The list:** edit, copy, delete and move presets, or add a new one (it starts from the Normal layout).

![Choosing the button for Quick/Hard Drop](docs/button.png)

**Buttons:** each action has up to two. Select one and press the button to use, or pick it. The menu tells you when
a button is used for several actions (allowed: the game does this itself in One-Hand).

![Typing a preset's name](docs/name.png)

**Name and description:** type them on the keyboard, or with a gamepad on the keys on screen.

**Saving:** changes to presets are saved at once. To **use** another preset, choose it under Type and Confirm, as usual. If
you open the menu from the Type row, the preset you edited is already chosen there.

The list order is the menu order, and the game remembers a preset by its position. When you move or delete
presets in the menu, the choice saved in Options moves along; if you delete the preset in use, it becomes
Normal.

The presets are in `mods\controls\controls.ini`. The file is plain UTF-8 text and can also be edited by hand (then a saved choice does not move along):

```ini
[profile]
name=X Hard Drop
help=D-Pad Up/Down are not used.\n* X: Quick/Hard Drop. Y: Fast/Soft Drop.
move_left=Left
move_right=Right
hard_drop=X
soft_drop=Y
rotate_left=A
rotate_right=B
hold=RB,LB
skill1=Y
skill2=LT
skill3=RT
```

Buttons: `Up Down Left Right A B X Y LB RB LT RT` (Xbox names). D-Pad buttons also respond to the
left stick, as in the built-in presets.

To uninstall, delete the folder `mods\controls`.
**Switch to a built-in preset first:** without the mod, a saved custom choice has no bindings, so
gamepad controls would not respond until you pick a preset again in Options.

## Build from source

Requirements: 64-bit Windows 10/11, [Git](https://git-scm.com/) (or the GitHub CLI), and internet
access for the one-time setup. No Visual Studio, Python or other tools are needed: `setup.ps1`
fetches the self-contained Zig C/C++ compiler into `tools\`. To run the result you need the Steam
version of Puyo Puyo Tetris 2 (the mod targets its current patch, 1.34).

```powershell
gh repo clone compulsive-quake/tetris-better-controls    # or git clone
cd tetris-better-controls
powershell -ExecutionPolicy Bypass -File setup.ps1   # once: downloads Zig 0.17.1 (checksum-verified) into tools\
powershell -ExecutionPolicy Bypass -File build.ps1   # -> build\controls
```

`build.ps1 -Install` also copies the mod into the game's `mods` folder. The game must be closed. Set `PPT2_DIR` if it is
not in the default Steam library. `sh tests/run.sh` (Git Bash) tests the build without starting the game.

## How it works

The game files are not modified. The mod loader starts the mod once the game is loaded, and the mod changes the game in
memory. It checks the exact bytes of every place first, and if the game version differs it changes nothing and the
**Mods** tab says why. Its messages are in `mods\loader.log`.

Supported build: Steam, `patch1_34` (see `image/x64/raw/revision.txt`).
Reverse-engineering notes are in [NOTES.md](NOTES.md).

## Will I get banned?

**Short answer: very unlikely, but nobody can guarantee it. Using this mod is your choice and your
risk.**

What was checked while building the mod:

- **No anti-cheat.** The game folder contains only the game, Steam's standard `steam_api64.dll`
  and a crash reporter. There is no Easy Anti-Cheat, BattlEye or similar, and the exe loads no
  anti-cheat module. Its only protection is Steam's DRM wrapper (SteamStub), which prevents
  piracy and does not look for mods.
- **No VAC.** A visible ban on a Steam profile comes from Valve Anti-Cheat (VAC), and only in
  games that use VAC. Puyo Puyo Tetris 2 does not, as far as can be seen, and none of its files
  refer to it. A VAC mark on your Steam profile is not a realistic outcome.
- **What the mod changes.** Only which button does which action, on your own PC. The game still
  just sees "hard drop pressed". The mod does not touch piece randomness, speed, timing or scores,
  sends nothing extra online, and automates nothing. Functionally it is the same as remapping
  buttons with Steam Input or controller software.
- **The one visible trace online.** Your controls preset is a number. With a custom preset
  selected, that number is past One-Hand, beyond the presets the normal game has. Players without
  the mod would see a blank preset name if the game shows them yours. It is harmless, but it
  is the only sign that you use the mod.
- **Other games.** Tetris 99, Tetris Effect and other Tetris games are separate games. This mod
  cannot affect them.

**Online play should be safe, but it is your decision.** SEGA runs the online servers and could in
principle check things that cannot be seen from the game files. If you want zero risk in online
or ranked play, switch to a built-in preset and remove `mods\controls` before playing online, or
use the mod only offline.

**Disclaimer.** This mod is unofficial and not affiliated with or endorsed by SEGA, Valve or The
Tetris Company. It is provided as is, without warranty of any kind. Use it at your own
discretion. The author is not responsible for any account suspension, ban or other consequence of
using it.

## Limitations

- Online, other players only see a custom preset's name if they also run the mod (it is cosmetic
  only; inputs are handled locally).
- The controller diagram for custom presets uses the Expert layout. The RT label has no row in
  the button list.
