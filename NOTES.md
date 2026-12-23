# Reverse-engineering notes (Steam build patch1_34)

All addresses are RVAs in `PuyoPuyoTetris2.exe`. The exe is SteamStub-protected (`.bind`
section), so `.text` is encrypted on disk. The analysis used a memory dump of the running game
(`re/dumpmod.py`) and capstone (`re/relib.py`, `re/disf.py`). `re/` is git-ignored scratch.

## Data

- `image/x64/raw/rfl/common.pac` (PACx403 = LZ4 chunks around a PACx402) holds the `key_config`
  reflection resource. Types from reflection metadata:
  - `KeyBindParam` (0x5A0) = `GameConfigKeyBindParam configKeyBindParam[9]`
  - `GameConfigKeyBindParam` (0xA0) = `ConfigKeyBindParam keyBindParam[10]`
  - `ConfigKeyBindParam` (0x10) = `KeyDirection keyDirection[2]`, `KeyDirection` = `{u32 key, u32 dir}`
- Action order: moveL, moveR, hardDrop, softDrop, rotL, rotR, hold, skill1, skill2, skill3.
- Button bits: A 0x1, B 0x2, Select 0x4, Start 0x8, → 0x10, ← 0x20, ↑ 0x40, ↓ 0x80, R 0x100,
  L 0x200, "X" 0x400 (Xbox Y), "Y" 0x800 (Xbox X), L2 0x4000, R2 0x8000. `dir` = 1 D-Pad | 2 stick | 4 right stick.
- XInput → virtual IDs (table near 0x93722c): ←0 ↑1 →2 ↓3 X4 Y5 B6 A7. Confirmed in play: bit
  0x800 ("TRG_Y") is the **Xbox X** button and 0x400 ("TRG_X") is Xbox Y.
- Presets 0–8: Normal, Normal (Rev), Swapped, Swapped (Rev), Table 1, Table 2, Expert,
  Expert (Rev), One-Hand. Names and help come from `mydata_keyconfig_text%02d` / `help%02d`.

## Code

| RVA | What |
|---|---|
| 0x0b8850 | `GetKeyMask(this, preset, action, dirmask)`: the only reader of `key_config`; returns 0 for preset > 8 |
| 0x0b8650 | current preset: save-data word `+0x48` bits 13..16 (4 bits), or a per-player byte & 0x7F |
| 0x05e960 | skill HUD glyphs per preset (u32[3]; table 0x7ba8b0, alt 0x7ba920); preset ≥ 9 → entry 0 |
| 0x424180 | UI text lookup `(key, lang)` (lang −1 = current) → entry {+0x10 style*, +0x18 wchar_t*, +0x20 len}; impl 0x422930(db @0x1ed7ad0, key, lang) |
| 0x387bb0 | set text: `(layer, scene, cast, textKey)` |
| vtable 0x816b00 | `MydataOption_KeyConfigTab` (Options → Gamepad Controls) |
| 0x1e93a0 | tab: diagram + labels, `if` chain on animation index 3..11 |
| 0x1e9230 | tab: plays layout animation `normalA…katate` |
| 0x1eaf00 / 0x1ead90 | tab: name panel / help message |
| 0x1e89a0 | option value (9..17) → animation index (3..11) |
| 0x1e90f0 / 0x1e8fc0 | save (`value-9` into 4 bits) / load (`9 + saved`) |
| 0x1e4250 | generic option-row cursor: wraps between row min/max |
| 0x2e24c0 | character select: per-player control type ±1, wraps 0..8 (`mov al,8` @0x2e24f1, `cmp edx,8` @0x2e24fa); stored in slot byte `+0x2ab` & 0x7F |
| 0x2e162b | character select: main player's slot starts from the Options preset |
| 0x1d2e9b0 | static row descriptor `pos_long_panel0` {min 9, max 17, cur 9}, copied into the tab |

Diagram slots (Expert layout, animation `expertA`): `sysf_btn_l_base_drop02/03` ↑/↓,
`l_base_move02/01` ←/→, `r_base_drop01` bit 0x400 (Xbox Y), `r_base_turn_01` bit 0x800 (Xbox X), `r_base_turn_02` B,
`r_base_drop02` A, `LR_base_skill01` R2, `LR_base_skill02` L2, `LR_base_drop01` R,
`LR_base_hold01` L. List rows (`control_list`): 01 ↑, 02 ←, 03 →, 04 ↓, 05 L, 06 L2, 07 Xbox X, 08 Xbox Y,
09 B, 10 A, 11 R.

## Custom profiles

Profile *i* (0-based) is preset 9 + *i*, so at most 7 fit the 4-bit save field. The mod reads
`tetris_better_profiles.ini` at startup and re-reads it when its timestamp changes (polled every
second). A new set is built and published by swapping a pointer; old sets are never freed, so the
game never sees a half-updated profile. On every load, the Options row max (`0x1d2e9c4`) and the
two picker immediates (`0x2e24f2`, `0x2e24fc`) are set to the last preset index. Diagram labels are
derived from each profile's bindings on the Expert layout. Skill glyph ids: ← 0, → 1, ↓ 2, ↑ 3
(guessed), B 4, A 5, X 6, Y 7, LB 8 (guessed), RB 9, LT 10, RT 11.

## The preset menu (`src/menu.cpp`, `src/overlay.cpp`)

Options > Gamepad Controls offers "Edit Presets" (X, or E on the keyboard; Y is the game's own Reset there). The menu is drawn over the game's two
panels with the canvas from the Championship mod (`src/canvas.cpp`), in the purple of the Options area. Every change is written to the ini
file and published at once.

| RVA | What |
|---|---|
| vtable 0x814df0 | `MydataOptionObj`, the Options screen. Slot 11 (0x814e48) = 0x1e0940, its update `(this, float dt)`, every frame on the game thread: **replaced in the vtable**. While the menu is open the original is not called, so the screen cannot react |
| options +0x510 | the open tab; ours if its vtable is 0x816b00 |
| options +0x527 | u8: a value was changed. Confirm saves only then, and Back asks first. Set by the game with every change of a row, so set it when writing to a row |
| options +0x526 | u8: a message box is open *(or similar: the hint is hidden then)* |
| tab +0x136 | u8: the tab has the cursor (set by its slot 5, cleared by slot 6) |
| tab +0x20 | its option rows, 0x20 bytes each: +0x10 min, +0x14 max, +0x18 value. Copied from 0x1d2e9b0 when the tab opens, so a changed number of presets must be written here, too |
| 0x1ead90 (tab) | shows name, help and diagram of the value |
| 0x1e90f0 (tab) | stores the value: bits 13..16 of the u32 at 0x1d81b70 |

`sysf_btn_LR_base_hold01` is always Hold in the game's presets, so for some (Normal) the game does not write it: `hk_KcDiagram` resets it.

When presets are moved or deleted, the stored choice (a position) is changed along with them.

Next to the mod loader (or Championship 1.0), both `xinput1_3.dll`: that DLL checks the original bytes of 0x2b0b80 and replaces import entries without calling the
previous one, so `overlay_install` waits until it is done. 0x461f0 is not needed here.

Drawing happens in the game's own present function, 0x6a1b80 `(renderer, flags)`, swap chain at +0x10: its only pointer, in the
vtable at 0x1c3fa68, is replaced. The first version replaced `Present` in the swap chain's table, as the mod loader does. With
both, the game crashed at start with Steam's overlay calling itself until the stack was full.

`sh tests/run.sh` drives the menu without the game and writes pictures of its screens to `build/test`.

## Patch

The row max goes from 17 to 18, so the selector gets value 18 = preset 9, which still fits the save
format. Preset 9 is then handled by hooks on GetKeyMask, text lookup, the diagram/anim/name/help
functions (temporarily presenting value 15 = Expert, then relabelling) and skill glyphs.
The character-select picker's two wrap constants become 9.
