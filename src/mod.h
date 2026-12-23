// What the parts of the mod share.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include "profiles.h"

// controls.cpp
extern uint8_t *g_base;         // where PuyoPuyoTetris2.exe is loaded
extern wchar_t g_dir[MAX_PATH]; // the game folder, with a trailing backslash
#define RVA(x) (g_base + (x))
bool code_is(uint32_t rva, const void *bytes, int n); // the game's original code?
bool hook(uint32_t rva, int steal, void *detour, void **next); // both through the mod loader, see tetris_better.h
void logf(const char *fmt, ...);
void profiles_current(ProfileSet *out);
int profiles_commit(const ProfileSet *set); // writes the file and uses the new set at once; 0 = could not write

// menu.cpp: the preset menu in Options > Gamepad Controls
enum MouseEvent { MOUSE_MOVE, MOUSE_DOWN, MOUSE_RIGHT };
enum { NAV_START = 0x10000, NAV_VIEW = 0x20000 }; // next to the BTN_* bits
bool menu_install();
bool menu_blocks_input();                // the game must not see pads, keys or the mouse
bool menu_visible();                     // something to draw
bool menu_take_dirty();
void menu_draw();
void menu_mouse(float x, float y, MouseEvent what); // 1920x1080 units
void menu_key(int vk, wchar_t ch, bool repeat); // a key went down; ch = the character it types or 0

// overlay.cpp: shows the menu on top of the game and reads the devices
struct IDXGISwapChain;
bool overlay_install();
void overlay_present(IDXGISwapChain *sc);
bool overlay_ok();                       // installed, and drawing has not failed
uint32_t input_pads(uint32_t *sticks);   // BTN_* and NAV_* bits held on any pad; stick directions separately
bool input_idle();                       // no pad button and no key is down
bool input_is_pad();                     // the last one used was a pad: name its buttons, not keys
