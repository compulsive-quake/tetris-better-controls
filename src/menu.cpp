// The preset menu: a screen in Options > Gamepad Controls to add, edit, copy, move and delete custom presets with a
// pad, the keyboard or the mouse. It covers the game's two panels with panels of the same place, size and look.
// While it is open the Options screen's own update does not run, so nothing underneath can react.
#include "mod.h"
#include "canvas.h" // the canvas: 1920x1080 units
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum {
    RVA_OPTIONS_UPDATE = 0x1e0940,        // MydataOptionObj: void (this, float dt), every frame
    RVA_OPTIONS_UPDATE_SLOT = 0x814e48,   // its place in the vtable
    RVA_KEYCONFIG_VTABLE = 0x816b00,      // MydataOption_KeyConfigTab
    RVA_KEYCONFIG_REFRESH = 0x1ead90,     // void (tab): name, help and diagram of the chosen preset
    RVA_KEYCONFIG_SAVE = 0x1e90f0,        // void (tab): stores the chosen preset
    RVA_SAVED_PRESET = 0x1d81b28 + 0x48,  // u32, bits 13..16
    RVA_SOUND = 0x29ea60, RVA_SOUND_READY = 0x1ecfa90,
};
enum { FIRST_CUSTOM = 9, ROW_BASE = 9 };  // preset number of our first one; the option row holds preset + 9
enum { NAME_MAX = 24, HELP_MAX = 120 };   // what can be typed; longer ones from the file are kept
enum Mode { CLOSED, LIST, EDIT, PICK, TEXT, ASK };
enum { ROW_NAME, ROW_HELP, ROW_ACTION, ROWS = ROW_ACTION + ACTION_COUNT };

static CRITICAL_SECTION g_cs; // game thread (tick), window thread (keys, mouse) and the thread that presents
struct Lock { Lock() { EnterCriticalSection(&g_cs); } ~Lock() { LeaveCriticalSection(&g_cs); } };

static volatile Mode g_mode;
static bool g_hint_in;                  // the game shows Reset next to it
static volatile bool g_hint, g_release;  // "Edit Presets" is on offer / closed, waiting for all buttons to be up
static volatile DWORD g_seen;            // last update of the Options screen
static bool g_dirty, g_deaf, g_touched, g_write_failed;
static void *g_tab;
static ProfileSet g_set;
static Profile g_before;                 // the preset as it was when editing began
static int g_sel, g_row, g_slot, g_pick, g_yes;
static uint32_t g_prev, g_prev_raw, g_keys;
static DWORD g_repeat_at;
static float g_mx = -1, g_my = -1;

// the text being typed
static wchar_t g_text[PROFILE_HELP_LEN];
static bool g_upper;
static int g_kr, g_kc;                   // cursor on the on-screen keyboard
static wchar_t g_typed[32];
static int g_typed_n;

static void sound(const char *name) { if (*(void **)RVA(RVA_SOUND_READY)) ((void (*)(const char *))RVA(RVA_SOUND))(name); }
static void snd_move() { sound("se_sys05_cursor"); }
static void snd_ok() { sound("se_sys02_decide"); }
static void snd_back() { sound("se_sys03_cancel"); }
static void snd_no() { sound("se_sys09_bubu"); }

static void go(Mode m) { g_mode = m; g_deaf = true; g_dirty = true; g_typed_n = 0; }
static Profile &cur() { return g_set.p[g_sel]; }

// --- geometry, for drawing and for the mouse --------------------------------------------------------
struct Box { float x, y, w, h; bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; } };
static const Box LEFT_PANEL = {38, 308, 876, 666}, HEAD = {172, 236, 582, 96}, RIGHT_PANEL = {936, 46, 942, 922};
static Box list_box(int i) { return {74, 356 + i * 70.f, 804, 60}; }
static Box field_box(int r) { return {974, 84 + r * 62.f, 866, 54}; }
static Box action_box(int a) { return {974, 216 + a * 56.f, 866, 50}; }
static Box bind_box(int a, int k) { Box b = action_box(a); return {b.x + 398 + k * 234.f, b.y, 228, b.h}; }
static const Box PICK_WIN = {460, 210, 1000, 640}, TEXT_WIN = {330, 150, 1260, 760}, ASK_WIN = {510, 330, 900, 400};
static Box pick_box(int i) { // the 12 buttons and "None"
    if (i == BUTTON_COUNT) return {PICK_WIN.x + 330, PICK_WIN.y + 520, 340, 76};
    return {PICK_WIN.x + 70 + i % 4 * 220.f, PICK_WIN.y + 200 + i / 4 * 104.f, 200, 90};
}
static Box answer_box(int yes) { return {ASK_WIN.x + (yes ? 110.f : 480.f), ASK_WIN.y + 250, 310, 100}; }

static const wchar_t *const KEYS[2][4] = {{L"1234567890-_", L"qwertyuiop()", L"asdfghjkl'!?", L"zxcvbnm,.:/+"},
                                          {L"1234567890-_", L"QWERTYUIOP()", L"ASDFGHJKL\"!?", L"ZXCVBNM;.*&="}};
enum { K_SHIFT, K_SPACE, K_LINE, K_DELETE, K_DONE, K_COUNT };
static const wchar_t *const K_NAME[K_COUNT] = {L"Shift", L"Space", L"New Line", L"Delete", L"Done"};
static const float K_X[K_COUNT + 1] = {0, 198, 528, 748, 946, 1164};
static Box key_box(int r, int c) {
    float x = TEXT_WIN.x + 48, y = TEXT_WIN.y + 268 + r * 90.f;
    if (r < 4) return {x + c * 97.f, y, 91, 82};
    return {x + K_X[c], y, K_X[c + 1] - K_X[c] - 6, 82};
}
static bool k_usable(int k) { return k != K_LINE || g_row == ROW_HELP; } // names have one line

// --- text entry --------------------------------------------------------------------------------------
static void type(wchar_t c) {
    size_t n = wcslen(g_text);
    int lines = 1;
    for (size_t i = 0; i < n; i++) lines += g_text[i] == L'\n';
    if (n >= (size_t)(g_row == ROW_NAME ? NAME_MAX : HELP_MAX) || (c == L'\n' && (g_row == ROW_NAME || lines == 2))) { snd_no(); return; }
    g_text[n] = c; g_text[n + 1] = 0;
    snd_move();
}
static void erase() {
    size_t n = wcslen(g_text);
    if (!n) { snd_no(); return; }
    g_text[n - 1] = 0;
    if (n > 1 && g_text[n - 2] >= 0xd800 && g_text[n - 2] < 0xdc00) g_text[n - 2] = 0; // half of a pair from the file
    snd_move();
}
static void save();
static void text_done() {
    wchar_t *s = g_text;
    while (*s == L' ' || *s == L'\n') s++;
    for (size_t n = wcslen(s); n && (s[n - 1] == L' ' || s[n - 1] == L'\n'); n--) s[n - 1] = 0;
    if (g_row == ROW_NAME) {
        if (*s) wcscpy(cur().name, wcslen(s) < PROFILE_NAME_LEN ? s : L"Custom");
        else swprintf(cur().name, PROFILE_NAME_LEN, L"Custom %d", g_sel + 1);
    } else wcscpy(cur().help, s);
    save(); snd_ok(); go(EDIT);
}
static void press_key() {
    if (g_kr < 4) { type(KEYS[g_upper][g_kr][g_kc]); return; }
    switch (g_kc) {
    case K_SHIFT: g_upper = !g_upper; snd_move(); break;
    case K_SPACE: type(L' '); break;
    case K_LINE: type(L'\n'); break;
    case K_DELETE: erase(); break;
    case K_DONE: text_done(); break;
    }
}

// --- changes -----------------------------------------------------------------------------------------
static int *row_ints() { return (int *)(*(uint8_t **)((uint8_t *)g_tab + 0x20) + 0x10); } // the tab's own {min, max, value}
static void save() {
    g_write_failed = !profiles_commit(&g_set);
    g_touched = true;
    if (!g_tab) return;
    int *r = row_ints();
    r[1] = ROW_BASE + FIRST_CUSTOM - 1 + g_set.count;
    if (r[2] > r[1]) r[2] = ROW_BASE;
}
// Presets are remembered by position: when they move, let the player's choice follow. to[i] = new place, -1 = gone.
static void moved(const int *to) {
    int was = g_tab ? row_ints()[2] - ROW_BASE : 0; // before save() lowers the row's end and may cut it
    save();
    if (!g_tab) return;
    auto follow = [&](int preset) { int i = preset - FIRST_CUSTOM; return i < 0 || i >= MAX_PROFILES ? preset : to[i] < 0 ? 0 : FIRST_CUSTOM + to[i]; };
    int *r = row_ints(), saved = *(uint32_t *)RVA(RVA_SAVED_PRESET) >> 13 & 15, shown = follow(was);
    if (follow(saved) != saved) {
        r[2] = ROW_BASE + follow(saved);
        ((void (*)(void *))RVA(RVA_KEYCONFIG_SAVE))(g_tab);
    }
    r[2] = ROW_BASE + shown;
}
static void add(bool copy) {
    if (g_set.count >= MAX_PROFILES) { snd_no(); return; }
    Profile n;
    if (copy) {
        n = cur();
        if (wcslen(n.name) + 5 < PROFILE_NAME_LEN) wcscat(n.name, L" Copy");
    } else {
        wchar_t name[32];
        swprintf(name, 32, L"Custom %d", g_set.count + 1);
        profile_init_normal(&n, name);
    }
    g_sel = g_set.count++;
    cur() = n;
    save(); snd_ok();
    g_before = n; g_row = copy ? (int)ROW_NAME : (int)ROW_ACTION; g_slot = 0;
    go(EDIT);
}
static void remove_selected() {
    int to[MAX_PROFILES];
    for (int i = 0; i < MAX_PROFILES; i++) to[i] = i < g_sel ? i : i == g_sel ? -1 : i - 1;
    for (int i = g_sel; i + 1 < g_set.count; i++) g_set.p[i] = g_set.p[i + 1];
    g_set.count--;
    if (g_sel == g_set.count && g_sel) g_sel--; // not on "Add New Preset"
    moved(to);
}
static void shift(int d) {
    int j = g_sel + d, to[MAX_PROFILES];
    if (g_sel >= g_set.count || j < 0 || j >= g_set.count) { snd_no(); return; }
    for (int i = 0; i < MAX_PROFILES; i++) to[i] = i;
    to[g_sel] = j; to[j] = g_sel;
    Profile t = cur(); cur() = g_set.p[j]; g_set.p[j] = t;
    g_sel = j;
    moved(to); snd_move();
}
static void assign(uint32_t bit) { // keeps the first place filled and never the same button twice
    uint32_t *b = cur().bind[g_row - ROW_ACTION];
    if (bit && b[1 - g_slot] == bit) b[1 - g_slot] = b[g_slot];
    b[g_slot] = bit;
    if (!b[0]) { b[0] = b[1]; b[1] = 0; }
    save();
}

static void open() {
    profiles_current(&g_set);
    int i = row_ints()[2] - ROW_BASE - FIRST_CUSTOM;
    g_sel = i >= 0 && i < g_set.count ? i : 0;
    g_row = ROW_ACTION; g_slot = 0; g_touched = g_write_failed = false; g_keys = 0; g_mx = -1;
    snd_ok(); go(LIST);
}
static void close() {
    if (g_tab) {
        // Offer the one just made. Not from the tab's header: there the game drops a change without asking.
        if (g_touched && g_hint_in && g_sel < g_set.count) {
            int v = FIRST_CUSTOM + g_sel;
            row_ints()[2] = ROW_BASE + v;
            // "something was changed": without it, Confirm has nothing to save
            if (v != (int)(*(uint32_t *)RVA(RVA_SAVED_PRESET) >> 13 & 15)) (*(uint8_t **)((uint8_t *)g_tab + 0x10))[0x527] = 1;
        }
        ((void (*)(void *))RVA(RVA_KEYCONFIG_REFRESH))(g_tab);
    }
    g_release = true;
    go(CLOSED);
}

// --- input -------------------------------------------------------------------------------------------
enum { NAV_DIRS = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT };
static int wrap(int v, int n) { return (v + n) % n; }

static void on_list(uint32_t k) {
    int rows = g_set.count + (g_set.count < MAX_PROFILES); // the last one adds a preset
    bool on_preset = g_sel < g_set.count;
    if (k & BTN_UP) { g_sel = wrap(g_sel - 1, rows); snd_move(); }
    else if (k & BTN_DOWN) { g_sel = wrap(g_sel + 1, rows); snd_move(); }
    else if (k & (BTN_A | BTN_RIGHT)) {
        if (on_preset) { g_before = cur(); g_row = ROW_NAME; g_slot = 0; snd_ok(); go(EDIT); }
        else if (k & BTN_A) add(false);
    } else if (k & (BTN_B | NAV_START)) { snd_back(); close(); }
    else if (k & BTN_X && on_preset) { g_yes = 0; snd_ok(); go(ASK); }
    else if (k & BTN_Y && on_preset) add(true);
    else if (k & BTN_LB) shift(-1);
    else if (k & BTN_RB) shift(1);
}
static void on_edit(uint32_t k) {
    bool action = g_row >= ROW_ACTION;
    if (k & BTN_UP) { g_row = wrap(g_row - 1, ROWS); snd_move(); }
    else if (k & BTN_DOWN) { g_row = wrap(g_row + 1, ROWS); snd_move(); }
    else if (k & (BTN_LEFT | BTN_RIGHT)) {
        int to = k & BTN_RIGHT ? 1 : 0;
        if (action && g_slot != to) { g_slot = to; snd_move(); }
    } else if (k & BTN_A) {
        snd_ok();
        if (action) {
            uint32_t b = cur().bind[g_row - ROW_ACTION][g_slot];
            g_pick = BUTTON_COUNT;
            for (int i = 0; i < BUTTON_COUNT; i++) if (BUTTONS[i].bit == b) g_pick = i;
            go(PICK);
        } else {
            wcscpy(g_text, g_row == ROW_NAME ? cur().name : cur().help);
            g_upper = !g_text[0]; g_kr = 1; g_kc = 0;
            go(TEXT);
        }
    } else if (k & (BTN_B | NAV_START)) { snd_back(); go(LIST); }
    else if (k & BTN_X) {
        if (action && cur().bind[g_row - ROW_ACTION][g_slot]) { assign(0); snd_back(); } else snd_no();
    } else if (k & BTN_Y) {
        if (memcmp(&g_before, &cur(), sizeof g_before)) { cur() = g_before; save(); snd_back(); } else snd_no();
    }
}
static void on_pick(uint32_t k, uint32_t pad) { // pad: buttons newly pressed on a pad, which are the answer itself
    if (pad & (NAV_START | NAV_VIEW)) { snd_back(); go(EDIT); return; }
    for (int i = 0; i < BUTTON_COUNT; i++) if (pad & BUTTONS[i].bit) { assign(BUTTONS[i].bit); snd_ok(); go(EDIT); return; }
    int c = g_pick % 4, r = g_pick / 4;
    if (k & BTN_UP) g_pick = r ? (r == 3 ? 9 : g_pick - 4) : BUTTON_COUNT;
    else if (k & BTN_DOWN) g_pick = r < 2 ? g_pick + 4 : r == 2 ? (int)BUTTON_COUNT : 1;
    else if (k & (BTN_LEFT | BTN_RIGHT) && r < 3) g_pick = r * 4 + wrap(c + (k & BTN_LEFT ? -1 : 1), 4);
    if (k & NAV_DIRS) snd_move();
    else if (k & BTN_A) { assign(g_pick < BUTTON_COUNT ? BUTTONS[g_pick].bit : 0); snd_ok(); go(EDIT); }
    else if (k & (BTN_B | NAV_START)) { snd_back(); go(EDIT); }
}
static void on_text(uint32_t k) {
    static const int BELOW[12] = {0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 4, 4}, ABOVE[K_COUNT] = {0, 3, 6, 8, 11};
    if (k & (BTN_UP | BTN_DOWN)) {
        int to = wrap(g_kr + (k & BTN_UP ? -1 : 1), 5);
        if (to == 4) g_kc = BELOW[g_kc]; else if (g_kr == 4) g_kc = ABOVE[g_kc];
        g_kr = to;
        if (g_kr == 4 && !k_usable(g_kc)) g_kc--;
        snd_move();
    } else if (k & (BTN_LEFT | BTN_RIGHT)) {
        do g_kc = wrap(g_kc + (k & BTN_LEFT ? -1 : 1), g_kr < 4 ? 12 : (int)K_COUNT); while (g_kr == 4 && !k_usable(g_kc));
        snd_move();
    } else if (k & BTN_A) press_key();
    else if (k & BTN_B) { snd_back(); go(EDIT); }
    else if (k & BTN_X) erase();
    else if (k & BTN_Y) type(L' ');
    else if (k & BTN_LB) { g_upper = !g_upper; snd_move(); }
    else if (k & NAV_START) text_done();
}
static void on_ask(uint32_t k) {
    if (k & (BTN_LEFT | BTN_RIGHT)) { g_yes = !g_yes; snd_move(); }
    else if (k & BTN_B || (k & BTN_A && !g_yes)) { snd_back(); go(LIST); }
    else if (k & BTN_A) { remove_selected(); snd_ok(); go(LIST); }
}

static bool tick(uint8_t *options) { // true: the Options screen runs its own update, too
    Lock l;
    g_seen = GetTickCount();
    uint8_t *tab = *(uint8_t **)(options + 0x510);
    bool ours = tab && *(uint8_t **)tab == RVA(RVA_KEYCONFIG_VTABLE);
    g_tab = ours ? tab : nullptr;
    if (!overlay_ok() || !ours) {
        if (g_mode) close();
        g_hint = g_release = false; g_keys = 0;
        return true;
    }
    uint32_t stick, raw = input_pads(&stick), nav = raw | stick;
    uint32_t press = nav & ~g_prev, pad = raw & ~g_prev_raw;
    DWORD now = GetTickCount();
    if (press & NAV_DIRS) g_repeat_at = now + 380;
    else if (nav & NAV_DIRS && (int)(now - g_repeat_at) >= 0) { press |= nav & NAV_DIRS; g_repeat_at = now + 90; }
    g_prev = nav; g_prev_raw = raw;
    if (g_deaf) { if (nav) press = pad = 0; else g_deaf = false; }
    uint32_t keys = g_keys;
    g_keys = 0;
    static bool named;
    if (named != input_is_pad()) { named = !named; g_dirty = true; }

    if (g_release) { if (!input_idle()) return false; g_release = false; }
    if (g_mode == CLOSED) {
        bool on = !options[0x526], in = tab[0x136]; // in: the cursor is in the tab, where the game itself offers Y: Reset
        if (on != g_hint || in != g_hint_in) { g_hint = on; g_hint_in = in; g_dirty = true; }
        if (!on || !((press | keys) & BTN_X)) return true;
        g_hint = false;
        open();
        return false;
    }
    if (g_mode == TEXT) {
        for (int i = 0; i < g_typed_n && g_mode == TEXT; i++) {
            wchar_t c = g_typed[i];
            if (c == L'\b') erase(); else if (c == L'\r') { text_done(); return false; } else type(c);
            g_dirty = true;
        }
        g_typed_n = 0;
    }
    if (g_mode == PICK) { if (keys | pad | (stick & press)) { on_pick(keys, pad); g_dirty = true; } return false; }
    if (uint32_t k = press | keys) {
        g_dirty = true;
        switch (g_mode) {
        case LIST: on_list(k); break;
        case EDIT: on_edit(k); break;
        case TEXT: on_text(k); break;
        case ASK: on_ask(k); break;
        default: break;
        }
    }
    return false;
}

void menu_key(int vk, wchar_t ch, bool repeat) { // window thread
    Lock l;
    uint32_t b = 0;
    switch (vk) {
    case VK_UP: b = BTN_UP; break; case VK_DOWN: b = BTN_DOWN; break; case VK_LEFT: b = BTN_LEFT; break; case VK_RIGHT: b = BTN_RIGHT; break;
    }
    if (g_mode == TEXT && !b) {
        if (vk == VK_ESCAPE) { if (!repeat) g_keys |= BTN_B; return; }
        wchar_t c = vk == VK_BACK ? L'\b' : vk == VK_RETURN ? (repeat ? 0 : L'\r') : ch;
        if (c && g_typed_n < 32) g_typed[g_typed_n++] = c;
        return;
    }
    if (!b && repeat) return;
    if (g_mode == CLOSED) { if (g_hint && vk == 'E') g_keys |= BTN_X; return; }
    switch (vk) {
    case VK_RETURN: case VK_SPACE: b = BTN_A; break;
    case VK_ESCAPE: case VK_BACK: b = BTN_B; break;
    case VK_DELETE: b = BTN_X; break;
    case 'C': if (g_mode == LIST) b = BTN_Y; break;
    case 'R': if (g_mode == EDIT) b = BTN_Y; break;
    case 'Q': b = BTN_LB; break;
    case 'E': b = BTN_RB; break;
    }
    g_keys |= b;
}

struct Hot { Box b; uint32_t k; };
static Hot g_hot[8]; // button names on the screen can be clicked
static int g_hot_n;

void menu_mouse(float x, float y, MouseEvent what) { // window thread
    Lock l;
    g_mx = x; g_my = y;
    bool down = what == MOUSE_DOWN;
    if (g_mode) g_dirty = true; // the pointer moves
    if (down) for (int i = 0; i < g_hot_n; i++) if (g_hot[i].b.has(x, y)) { g_keys |= g_hot[i].k; return; }
    if (g_mode == CLOSED) return;
    if (what == MOUSE_RIGHT) { g_keys |= BTN_B; return; }
    if (g_mode == LIST || g_mode == EDIT) {
        int rows = g_set.count + (g_set.count < MAX_PROFILES);
        for (int i = 0; i < rows; i++) if (list_box(i).has(x, y) && (g_mode == LIST || down)) {
            bool again = g_mode == LIST;
            if (!again) go(LIST);
            g_sel = i;
            if (down && again) g_keys |= BTN_A;
        }
        if (g_sel < g_set.count && (g_mode == EDIT || down)) for (int r = 0; r < ROWS; r++) {
            Box b = r < ROW_ACTION ? field_box(r) : action_box(r - ROW_ACTION);
            if (!b.has(x, y)) continue;
            if (g_mode == LIST) { g_before = cur(); go(EDIT); }
            g_row = r;
            if (r >= ROW_ACTION) {
                int k = bind_box(r - ROW_ACTION, 0).has(x, y) ? 0 : bind_box(r - ROW_ACTION, 1).has(x, y) ? 1 : -1;
                if (k < 0) continue; // on the action's name
                g_slot = k;
            }
            if (down) g_keys |= BTN_A;
        }
    } else if (g_mode == PICK) {
        for (int i = 0; i <= BUTTON_COUNT; i++) if (pick_box(i).has(x, y)) { g_pick = i; if (down) g_keys |= BTN_A; }
    } else if (g_mode == TEXT) {
        for (int r = 0; r < 5; r++) for (int c = 0; c < (r < 4 ? 12 : (int)K_COUNT); c++)
            if (key_box(r, c).has(x, y) && (r < 4 || k_usable(c))) { g_kr = r; g_kc = c; if (down) g_keys |= BTN_A; }
    } else if (g_mode == ASK) {
        for (int i = 0; i < 2; i++) if (answer_box(i).has(x, y)) { g_yes = i; if (down) g_keys |= BTN_A; }
    }
}

static bool alive() { return GetTickCount() - g_seen < 1000; } // the Options screen still exists
bool menu_blocks_input() { return (g_mode != CLOSED || g_release) && alive(); }
bool menu_visible() { return (g_mode != CLOSED || g_hint) && alive(); }
bool menu_take_dirty() { Lock l; bool d = g_dirty; g_dirty = false; return d; }

// --- look --------------------------------------------------------------------------------------------
// Measured in the Options screen, which is purple where the Multiplayer menu is pink.
enum : uint32_t {
    WHITE = 0xffffffff, YELLOW = 0xffffff00,
    INK = 0xff5520a0,                                  // outline of captions
    FRAME = 0xff582e99,                                // outline of panels and windows
    HEAD_EDGE = 0xff512f75, HEAD_TOP = 0xff9d77f6, HEAD_BOTTOM = 0xff7542c0,
    PAPER = 0xffe0bffb, PAPER_DOT = 0xa0a090b4,        // left panel
    BAND = 0xffbc63ff, CELL = 0xffb377dd,              // option row; list cell
    ON_TOP = 0xffffc551, ON_BOTTOM = 0xfffb6e14,       // the chosen value
    WINDOW_TOP = 0xffcb7efc, WINDOW_BOTTOM = 0xffb566ee, WINDOW_DOT = 0xd07636b7,
    DARK = 0xff8147b5, CLOUD_EDGE = 0xff6a2c91,
    NOTE = 0xff3c3c3c, PROMPT_INK = 0xff666666, SHADOW = 0x60301050,
};
static void caption(const wchar_t *s, const Box &b, float size, uint32_t c = WHITE, Align al = CENTER) {
    cv_text(s, b.x, b.y, b.w, b.h, size, c, al, INK, size * 0.17f + 3);
}
static void dots(const Box &b, uint32_t c, bool up) { // the game's halftone: a diagonal grid, growing downwards or upwards
    for (int j = 0; j * 11 < b.h - 6; j++) {
        float t = (j * 11 + 5) / b.h, r = 7.f * ((up ? 1 - t : t) - 0.1f) / 0.9f;
        if (r < 0.6f) continue;
        for (float x = b.x + (j % 2 ? 17 : 6); x < b.x + b.w - 5; x += 22) cv_ellipse(x, b.y + j * 11 + 5, r, r, c);
    }
}
static Box inset(const Box &b, float d) { return {b.x + d, b.y + d, b.w - 2 * d, b.h - 2 * d}; }
static void window(const Box &b) {
    cv_rect(b.x + 4, b.y + 6, b.w, b.h, SHADOW);
    cv_rect(b.x, b.y, b.w, b.h, WHITE);
    Box f = inset(b, 12), in = inset(b, 19);
    cv_rect(f.x, f.y, f.w, f.h, FRAME);
    cv_grad(in.x, in.y, in.w, in.h, WINDOW_TOP, WINDOW_BOTTOM);
    dots(in, WINDOW_DOT, false);
}
static void chosen(const Box &b) { // like the value next to "Type"
    cv_rect(b.x + 5, b.y + 5, b.w, b.h, SHADOW);
    cv_rect(b.x, b.y, b.w, b.h, INK);
    cv_grad(b.x + 4, b.y + 4, b.w - 8, b.h - 8, ON_TOP, ON_BOTTOM);
}
static void plate(const Box &b) { // like "Gamepad Controls"
    cv_rect(b.x, b.y, b.w, b.h, HEAD_EDGE);
    cv_grad(b.x + 5, b.y + 5, b.w - 10, b.h - 10, HEAD_TOP, HEAD_BOTTOM);
}
static void button(const Box &b, const wchar_t *s, bool on, float size) {
    if (on) chosen(b); else plate(b);
    caption(s, b, size, on ? YELLOW : WHITE);
}

static bool face(uint32_t bit) { return bit & (BTN_A | BTN_B | BTN_X | BTN_Y); }
static void icon(uint32_t bit, float cx, float cy, float r, uint32_t ring) { // as in the game's button list
    if (face(bit)) {
        uint32_t c = bit == BTN_A ? 0xff56bb46 : bit == BTN_B ? 0xffe5352b : bit == BTN_X ? 0xff1b8fc8 : 0xfff2cb08;
        cv_ellipse(cx, cy, r + 3, r + 3, ring);
        cv_ellipse(cx, cy, r, r, WHITE);
        cv_text(button_by_bit(bit)->label, cx - r, cy - r, 2 * r, 2 * r, r * 1.6f, c, CENTER);
    } else if (button_dir(bit)) {
        float a = r * 0.36f;
        cv_rect(cx - r - 3, cy - a - 3, 2 * r + 6, 2 * a + 6, ring, 3); cv_rect(cx - a - 3, cy - r - 3, 2 * a + 6, 2 * r + 6, ring, 3);
        cv_rect(cx - r, cy - a, 2 * r, 2 * a, WHITE, 2); cv_rect(cx - a, cy - r, 2 * a, 2 * r, WHITE, 2);
        float dx = bit == BTN_LEFT ? -1 : bit == BTN_RIGHT ? 1 : 0, dy = bit == BTN_UP ? -1 : bit == BTN_DOWN ? 1 : 0, m = (r + a) / 2, l = r - a;
        float w = dx ? l : 2 * a, h = dy ? l : 2 * a;
        cv_rect(cx + dx * m - w / 2, cy + dy * m - h / 2, w, h, 0xffff9a00, 2);
    } else if (const ButtonInfo *b = button_by_bit(bit)) {
        cv_rect(cx - r * 1.6f - 3, cy - r * 0.85f - 3, r * 3.2f + 6, r * 1.7f + 6, ring, 11);
        cv_rect(cx - r * 1.6f, cy - r * 0.85f, r * 3.2f, r * 1.7f, WHITE, 9);
        cv_text(b->label, cx - r * 1.6f, cy - r * 0.85f, r * 3.2f, r * 1.7f, r * 1.25f, 0xff4a4a4a, CENTER);
    }
}

// "(A) OK": pad button, or key when the keyboard or mouse was used last, and what it does. Returns the width.
struct Prompt { uint32_t bit; const wchar_t *pad, *key, *what; };
static float prompt(const Prompt &p, float x, float y, bool draw) {
    bool pad = input_is_pad(), round = pad && face(p.bit);
    const wchar_t *k = pad ? p.pad : p.key;
    float cap = round ? 50 : cv_text_width(k, 28) + 28, tw = cv_text_width(p.what, 36);
    if (cap < 50) cap = 50;
    if (draw) {
        if (round) icon(p.bit, x + 25, y, 20, PROMPT_INK);
        else {
            cv_rect(x, y - 24, cap, 48, PROMPT_INK, 12); cv_rect(x + 5, y - 19, cap - 10, 38, WHITE, 8);
            cv_text(k, x, y - 24, cap, 48, 28, PROMPT_INK, CENTER);
        }
        cv_text(p.what, x + cap + 10, y - 24, tw + 24, 48, 36, WHITE, LEFT, PROMPT_INK, 10);
        if (g_hot_n < 8) g_hot[g_hot_n++] = {{x, y - 30, cap + 10 + tw, 60}, p.bit};
    }
    return cap + 10 + tw;
}
static void prompts(const Prompt *p, int n, float cx, float y) {
    float w = (n - 1) * 34.f;
    for (int i = 0; i < n; i++) w += prompt(p[i], 0, 0, false);
    float x = cx - w / 2;
    for (int i = 0; i < n; i++) x += prompt(p[i], x, y, true) + 34;
}
static void strip(const Prompt *p, int n) { // over the game's own button names
    cv_rect(-20, 986, 1960, 80, 0xfffffdff); cv_frame(-20, 993, 1960, 66, 0xffa89cb4, 0, 4, true);
    prompts(p, n, 960, 1026);
}

// Text on white, broken at spaces and at line ends, around the middle of the box
static void note(const wchar_t *s, const Box &b, float size) {
    wchar_t line[4][PROFILE_HELP_LEN];
    int n = 0;
    while (*s && n < 4) {
        size_t end = 0, fit = 0;
        for (size_t i = 1;; i++) {
            if (s[i - 1] == L'\n') { fit = i - 1; end = i; break; }
            if (s[i] && s[i] != L' ' && s[i] != L'\n') continue;
            wcsncpy(line[n], s, i); line[n][i] = 0;
            if (cv_text_width(line[n], size) > b.w && fit) break;
            fit = i; end = i + (s[i] != 0);
            if (!s[i] || s[i] == L'\n') break;
        }
        wcsncpy(line[n], s, fit); line[n][fit] = 0;
        n++; s += end;
    }
    float h = size * 1.24f, y = b.y + (b.h - n * h) / 2;
    for (int i = 0; i < n; i++) cv_text(line[i], b.x, y + i * h, b.w, h, size, NOTE, CENTER);
}
static void flat(const wchar_t *s, wchar_t *out) { // one line
    for (; (*out = *s == L'\n' ? L' ' : *s); s++, out++) {}
}

static void left_panel() {
    const Box &b = LEFT_PANEL;
    cv_rect(b.x, b.y, b.w, b.h, FRAME);
    Box in = inset(b, 7);
    cv_rect(in.x, in.y, in.w, in.h, PAPER);
    dots({in.x, in.y, in.w, 300}, PAPER_DOT, true);
    plate(HEAD);
    caption(L"Custom Presets", HEAD, 54);
    for (int i = 0; i < g_set.count + (g_set.count < MAX_PROFILES); i++) {
        Box r = list_box(i);
        bool on = i == g_sel, add_row = i == g_set.count;
        if (on && g_mode != EDIT && g_mode != PICK && g_mode != TEXT) chosen(r);
        else {
            cv_rect(r.x, r.y, r.w, r.h, on ? INK : add_row ? DARK : BAND, 10);
            if (on) cv_rect(r.x + 4, r.y + 4, r.w - 8, r.h - 8, BAND, 7);
        }
        uint32_t c = on ? YELLOW : WHITE;
        wchar_t t[8];
        if (add_row) wcscpy(t, L"+"); else swprintf(t, 8, L"%d", i + 1);
        caption(t, {r.x + 14, r.y, 50, r.h}, add_row ? 46 : 36, c);
        caption(add_row ? L"Add New Preset" : g_set.p[i].name, {r.x + 82, r.y, r.w - 110, r.h}, 38, c, LEFT);
    }
    wchar_t t[48];
    swprintf(t, 48, L"%d of %d presets", g_set.count, (int)MAX_PROFILES);
    cv_text(t, b.x, 914, b.w, 50, 32, INK, CENTER);
}

static void describe(wchar_t *out, size_t cap) { // what the white cloud says
    if (g_write_failed) { swprintf(out, cap, L"The presets could not be saved.\nIs the game folder write-protected?"); return; }
    if (g_mode == LIST || g_mode == ASK) {
        if (g_sel >= g_set.count) wcscpy(out, L"Make a preset of your own!\nIt starts out like Normal.");
        else wcscpy(out, cur().help[0] ? cur().help : L"Custom controls.");
        return;
    }
    if (g_row == ROW_NAME) { wcscpy(out, L"The name in the Type list\nand on character select."); return; }
    if (g_row == ROW_HELP) { wcscpy(out, L"The explanation shown here\nwhen the preset is chosen."); return; }
    const Profile &p = cur();
    uint32_t b = p.bind[g_row - ROW_ACTION][g_slot];
    if (b) for (int a = 0; a < ACTION_COUNT; a++) if (a != g_row - ROW_ACTION && (p.bind[a][0] == b || p.bind[a][1] == b)) {
        swprintf(out, cap, L"%ls is also used for\n%ls.", button_by_bit(b)->label, ACTIONS[a].label);
        return;
    }
    if (g_row - ROW_ACTION <= ACT_MOVE_RIGHT && !p.bind[g_row - ROW_ACTION][0]) { wcscpy(out, L"Without a button for this,\nyou cannot move that way!"); return; }
    if (b && button_dir(b)) { wcscpy(out, L"D-Pad directions also work\nwith the left stick."); return; }
    wcscpy(out, L"Each action can have\nup to two buttons.");
}

static void right_panel() {
    window(RIGHT_PANEL);
    Box in = inset(RIGHT_PANEL, 19);
    static const char CLOUD[] = "M955 846 C1040 792 1250 780 1318 826 C1420 768 1740 752 1859 850 L1859 949 L955 949 Z";
    cv_path(CLOUD, 0, 0, 1, WHITE, WHITE, CLOUD_EDGE, 13);
    cv_frame(in.x - 3.5f, in.y - 3.5f, in.w + 7, in.h + 7, FRAME, 0, 7);
    wchar_t t[PROFILE_HELP_LEN + 64];
    describe(t, sizeof t / sizeof t[0]);
    bool preset = g_sel < g_set.count;
    note(t, {1000, 832, 814, 112}, 38);
    if (!preset) {
        cv_ellipse(1407, 400, 150, 150, WHITE); cv_ellipse(1407, 400, 138, 138, FRAME); cv_ellipse(1407, 400, 130, 130, BAND);
        cv_rect(1387, 315, 40, 170, WHITE, 8); cv_rect(1322, 380, 170, 40, WHITE, 8);
        caption(L"Add New Preset", {974, 580, 866, 90}, 64);
        return;
    }
    const Profile &p = cur();
    bool edit = g_mode == EDIT || g_mode == PICK || g_mode == TEXT;
    static const wchar_t *const FIELD[2] = {L"Name", L"Description"};
    for (int r = 0; r < 2; r++) {
        Box b = field_box(r), v = {b.x + 270, b.y, b.w - 270, b.h};
        bool on = edit && g_row == r;
        cv_rect(b.x, b.y, b.w, b.h, DARK, 8);
        caption(FIELD[r], {b.x + 22, b.y, 240, b.h}, 34, on ? YELLOW : WHITE, LEFT);
        if (on) chosen(v); else cv_rect(v.x, v.y + 4, v.w - 4, v.h - 8, CELL, 6);
        flat(r ? p.help : p.name, t);
        if (r && wcslen(t) > 44) wcscpy(t + 42, L"...");
        caption(t, {v.x + 16, v.y, v.w - 32, v.h}, 34, on ? YELLOW : WHITE);
    }
    for (int a = 0; a < ACTION_COUNT; a++) {
        Box b = action_box(a);
        bool on = edit && g_row == ROW_ACTION + a;
        cv_rect(b.x, b.y, b.w, b.h, DARK, 8);
        caption(ACTIONS[a].label, {b.x + 22, b.y, 370, b.h}, 34, on ? YELLOW : WHITE, LEFT);
        for (int k = 0; k < BINDS_PER_ACTION; k++) {
            Box q = bind_box(a, k);
            bool hot = on && g_slot == k;
            if (hot) chosen(q); else cv_rect(q.x, q.y + 4, q.w - 4, q.h - 8, CELL, 6);
            if (p.bind[a][k]) icon(p.bind[a][k], q.x + q.w / 2, q.y + q.h / 2, 18, INK);
            else caption(k && !hot ? L"-" : L"None", q, 30, hot ? YELLOW : 0xffeadcf8);
        }
    }
}

static void draw_pick() {
    cv_rect(0, 0, 1920, 1080, 0x90180830);
    window(PICK_WIN);
    caption(ACTIONS[g_row - ROW_ACTION].label, {PICK_WIN.x, PICK_WIN.y + 36, PICK_WIN.w, 80}, 62);
    caption(input_is_pad() ? L"Press the button to use!" : L"Choose a button, or press it on the gamepad!", {PICK_WIN.x + 40, PICK_WIN.y + 120, PICK_WIN.w - 80, 56}, 38);
    for (int i = 0; i <= BUTTON_COUNT; i++) {
        Box b = pick_box(i);
        bool on = i == g_pick && !input_is_pad(); // on a pad the button itself is the answer
        if (i == BUTTON_COUNT) { if (!input_is_pad()) button(b, L"None", on, 42); continue; }
        if (on) chosen(b); else { cv_rect(b.x, b.y, b.w, b.h, FRAME, 10); cv_rect(b.x + 4, b.y + 4, b.w - 8, b.h - 8, DARK, 7); }
        icon(BUTTONS[i].bit, b.x + b.w / 2, b.y + b.h / 2, 28, INK);
    }
}
static void draw_text_entry() {
    cv_rect(0, 0, 1920, 1080, 0x90180830);
    window(TEXT_WIN);
    caption(g_row == ROW_NAME ? L"Preset Name" : L"Description", {TEXT_WIN.x, TEXT_WIN.y + 28, TEXT_WIN.w, 76}, 58);
    Box f = {TEXT_WIN.x + 48, TEXT_WIN.y + 116, 1158, 126};
    cv_rect(f.x, f.y, f.w, f.h, INK); cv_rect(f.x + 5, f.y + 5, f.w - 10, f.h - 10, WHITE);
    // one or two lines, each with room for the cursor; it stands after the last letter
    const wchar_t *nl = wcschr(g_text, L'\n');
    int lines = nl ? 2 : 1;
    for (int i = 0; i < lines; i++) {
        wchar_t t[PROFILE_HELP_LEN];
        if (i) flat(nl + 1, t);
        else { size_t n = nl ? (size_t)(nl - g_text) : wcslen(g_text); wmemcpy(t, g_text, n); t[n] = 0; }
        float size = lines == 2 ? 40 : 54, w = cv_text_width(t, size), room = f.w - 60;
        if (w > room) { size *= room / w; w = room; }
        float y = f.y + (lines == 2 ? 10 + i * 53.f : 10), h = lines == 2 ? 53 : 106, x = f.x + (f.w - w) / 2;
        cv_text(t, x, y, w + 8, h, size, NOTE, LEFT);
        if (i == lines - 1) cv_rect(x + w + 5, y + h / 2 - size * 0.45f, 5, size * 0.9f, ON_BOTTOM);
    }
    for (int r = 0; r < 5; r++) for (int c = 0; c < (r < 4 ? 12 : (int)K_COUNT); c++) {
        Box b = key_box(r, c);
        bool on = r == g_kr && c == g_kc, usable = r < 4 || k_usable(c);
        if (on) chosen(b);
        else { cv_rect(b.x, b.y, b.w, b.h, FRAME, 8); cv_rect(b.x + 4, b.y + 4, b.w - 8, b.h - 8, !usable ? 0xffa58fbc : r == 4 && c == K_SHIFT && g_upper ? BAND : DARK, 5); }
        wchar_t t[2] = {r < 4 ? KEYS[g_upper][r][c] : L' ', 0};
        caption(r < 4 ? t : K_NAME[c], b, r < 4 ? 46 : 34, on ? YELLOW : usable ? WHITE : 0xffd8cce4);
    }
}
static void draw_ask() {
    cv_rect(0, 0, 1920, 1080, 0x90180830);
    window(ASK_WIN);
    caption(L"Delete this preset?", {ASK_WIN.x, ASK_WIN.y + 40, ASK_WIN.w, 80}, 60);
    Box b = {ASK_WIN.x + 80, ASK_WIN.y + 140, ASK_WIN.w - 160, 76};
    cv_rect(b.x, b.y, b.w, b.h, DARK, 8);
    caption(cur().name, inset(b, 8), 44);
    button(answer_box(1), L"Yes", g_yes, 50);
    button(answer_box(0), L"No", !g_yes, 50);
}
static void pointer() { // the game's own is underneath
    if (g_mx < 0 || input_is_pad()) return;
    cv_path("M10 4 C14 0 19 2 21 6 L33 27 C36 21 43 21 45 26 C48 21 55 22 56 28 C60 25 66 27 66 33 L68 50 C69 62 62 71 50 71 C40 71 34 67 28 60 L12 44 C8 39 14 32 20 36 L25 40 L9 12 C7 9 8 6 10 4 Z",
            g_mx - 8, g_my - 4, 0.8f, WHITE, WHITE, 0xff3c3440, 5);
}

void menu_draw() {
    Lock l;
    cv_clear(0);
    g_hot_n = 0;
    if (g_mode == CLOSED) {
        static const Prompt P = {BTN_X, L"X", L"E", L"Edit Presets"};
        if (g_hint) prompt(P, (g_hint_in ? 1404 : 1572) - prompt(P, 0, 0, false), 1023, true);
        return;
    }
    left_panel();
    right_panel();
    static const Prompt BACK = {BTN_B, L"B", L"Esc", L"Back"};
    switch (g_mode) {
    case LIST: {
        static const Prompt P[] = {{BTN_A, L"A", L"Enter", L"Edit"}, {BTN_Y, L"Y", L"C", L"Copy"}, {BTN_X, L"X", L"Del", L"Delete"},
            {BTN_LB, L"LB", L"Q", L"Move Up"}, {BTN_RB, L"RB", L"E", L"Move Down"}, BACK};
        static const Prompt N[] = {{BTN_A, L"A", L"Enter", L"Add"}, BACK};
        if (g_sel < g_set.count) strip(P, 6); else strip(N, 2);
        break;
    }
    case EDIT: {
        static const Prompt P[] = {{BTN_A, L"A", L"Enter", L"Change"}, {BTN_Y, L"Y", L"R", L"Undo Changes"}, {BTN_X, L"X", L"Del", L"Clear"}, BACK};
        static const Prompt F[] = {P[0], P[1], BACK};
        if (g_row >= ROW_ACTION) strip(P, 4); else strip(F, 3);
        break;
    }
    case PICK: {
        draw_pick();
        static const Prompt P[] = {{NAV_START, L"Start", L"Esc", L"Cancel"}, {BTN_A, L"A", L"Enter", L"OK"}};
        strip(P, input_is_pad() ? 1 : 2);
        break;
    }
    case TEXT: {
        draw_text_entry();
        static const Prompt P[] = {{BTN_A, L"A", L"", L"Type"}, {BTN_X, L"X", L"", L"Delete"}, {BTN_Y, L"Y", L"", L"Space"}, {BTN_LB, L"LB", L"", L"Shift"},
            {NAV_START, L"Start", L"Enter", L"Done"}, {BTN_B, L"B", L"Esc", L"Cancel"}};
        if (input_is_pad()) strip(P, 6); else strip(P + 4, 2);
        break;
    }
    case ASK: {
        draw_ask();
        static const Prompt P[] = {{BTN_A, L"A", L"Enter", L"OK"}, BACK};
        strip(P, 2);
        break;
    }
    default: break;
    }
    pointer();
}

// --- set-up ------------------------------------------------------------------------------------------
static void (*orig_update)(void *, float);
static void hk_update(void *options, float dt) { if (tick((uint8_t *)options)) orig_update(options, dt); }

bool menu_install() {
    InitializeCriticalSection(&g_cs);
    void **slot = (void **)RVA(RVA_OPTIONS_UPDATE_SLOT);
    if (*slot != RVA(RVA_OPTIONS_UPDATE)) { logf("the Options screen is not the one this mod knows"); return false; }
    if (!overlay_install()) return false;
    orig_update = (decltype(orig_update))*slot;
    DWORD old;
    VirtualProtect(slot, 8, PAGE_READWRITE, &old);
    InterlockedExchangePointer(slot, (void *)hk_update);
    VirtualProtect(slot, 8, old, &old);
    logf("preset menu installed");
    return true;
}

#ifdef MENU_TEST // tests/menu_test.cpp looks at the screens and drives the menu without the game
void menu_test_init() { InitializeCriticalSection(&g_cs); }
bool menu_test_tick(uint8_t *options) { return tick(options); }
int menu_test_mode() { return g_mode; }
const ProfileSet *menu_test_set() { return &g_set; }
#endif
