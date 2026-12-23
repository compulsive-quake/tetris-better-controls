// Custom gamepad presets for Puyo Puyo Tetris 2 (Steam, patch 1.34), a mod for the Tetris Better mod loader.
//
// Up to 7 custom presets are kept in controls.ini in the mod's folder. They appear after "One-Hand" in
// Options > Gamepad Controls and in the per-player Controls setting on character select.
// The menu in Options (menu.cpp) edits them; the file is also re-read whenever it changes.
// Without a file, a single built-in preset "X Hard Drop" is provided.
// See NOTES.md for how each address was found.
#include "mod.h"
#include "tetris_better.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static const TbApi *g_tb;
uint8_t *g_base;
wchar_t g_dir[MAX_PATH];
static wchar_t g_ini[MAX_PATH + 32];

void logf(const char *fmt, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    g_tb->log(g_tb, b);
}
bool code_is(uint32_t rva, const void *bytes, int n) { return g_tb->original(rva, bytes, n); }
bool hook(uint32_t rva, int steal, void *detour, void **next) { return g_tb->hook(rva, steal, detour, next); }

// ---------------------------------------------------------------------------------------------
// Game addresses (RVAs into PuyoPuyoTetris2.exe, Steam build "patch1_34")
// ---------------------------------------------------------------------------------------------

enum {
    RVA_GET_KEY_MASK      = 0x0b8850, // u32 (this, preset, action, dirmask): reads rfl key_config
    RVA_TEXT_LOOKUP       = 0x424180, // entry* (key, lang): global UI text lookup
    RVA_TEXT_LOOKUP_IMPL  = 0x422930, // entry* (db, key, lang)
    RVA_TEXT_DB           = 0x1ed7ad0, // text database pointer
    RVA_KC_DIAGRAM        = 0x1e93a0, // KeyConfigTab: controller diagram + action labels
    RVA_KC_ANIM           = 0x1e9230, // KeyConfigTab: play per-preset layout animation
    RVA_KC_NAME           = 0x1eaf00, // KeyConfigTab: preset name panel
    RVA_KC_HELP           = 0x1ead90, // KeyConfigTab: preset help message
    RVA_KC_ANIM_INDEX     = 0x1e89a0, // int (this, int* value): cursor value -> animation index
    RVA_SKILL_GLYPHS      = 0x05e960, // const u32[3]* (preset, device): skill button glyphs
    RVA_GLYPHS_TABLE      = 0x7ba8b0, // u32[9][3]
    RVA_GLYPHS_TABLE_ALT  = 0x7ba920, // u32[9][3] (devices 7/8)
    RVA_PRESET_ROW        = 0x1d2e9b0, // static option-row descriptor {.., min=9, max=17, cur=9}
    RVA_SCENE_CONTROL     = 0x1d2f2e0, // char* "control"
    RVA_SCENE_CONTROL_LST = 0x1d2f2f0, // char* "control_list"
    RVA_PLAYER_PICKER     = 0x2e24f1, // character select: per-player control type, wraps 0..8
    RVA_GET_UI_OWNER      = 0x180d10, // obj* (obj*): owner that holds the UI layer at +0x50
    RVA_GET_SCENE_NAME    = 0x6c8a50, // const char* (obj*)
    RVA_SET_TEXT          = 0x387bb0, // void (layer, scene, cast, text_key)
};

#define PRESET_COUNT_ORIG 9         // custom profile i is preset 9 + i (save data: 4 bits)
#define ROW_FIRST_VALUE   9         // option-row value for preset 0
#define LAYOUT_ROW_VALUE  15        // "Expert" preset: its layout labels every button

// ---------------------------------------------------------------------------------------------
// Profiles (immutable once published; replaced as a whole when the file changes)
// ---------------------------------------------------------------------------------------------

typedef struct {
    uint8_t raw[0x40];
} TextEntry;

typedef struct {
    ProfileSet set;
    uint32_t glyphs[MAX_PROFILES][3];
    TextEntry *text[MAX_PROFILES][2][64]; // lazily built [profile][name/help][lang + 1]
} Profiles;

static Profiles *volatile g_profiles; // never freed: old sets may still be in use by the game
static CRITICAL_SECTION g_text_cs;
static CRITICAL_SECTION g_load_cs;          // the file and what is published from it
static FILETIME g_stamp;                    // of the file as last read or written

static const Profile *profile_for_preset(const Profiles *ps, int preset) {
    int i = preset - PRESET_COUNT_ORIG;
    return (ps && i >= 0 && i < ps->set.count) ? &ps->set.p[i] : NULL;
}

// Skill HUD glyph id for a button bit
static uint32_t glyph_for(uint32_t bit, uint32_t fallback) {
    switch (bit) {
    case BTN_LEFT: return 0;
    case BTN_RIGHT: return 1;
    case BTN_DOWN: return 2;
    case BTN_UP: return 3;
    case BTN_B: return 4;
    case BTN_A: return 5;
    case BTN_X: return 6;
    case BTN_Y: return 7;
    case BTN_LB: return 8;
    case BTN_RB: return 9;
    case BTN_LT: return 10;
    case BTN_RT: return 11;
    default: return fallback;
    }
}

static Profiles *build_profiles(const ProfileSet *set) {
    Profiles *ps = (Profiles *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *ps);
    if (!ps) return NULL;
    ps->set = *set;
    static const uint32_t normal_glyphs[3] = {6, 7, 11};
    for (int i = 0; i < set->count; i++)
        for (int s = 0; s < 3; s++)
            ps->glyphs[i][s] = glyph_for(set->p[i].bind[ACT_SKILL1 + s][0], normal_glyphs[s]);
    return ps;
}

// ---------------------------------------------------------------------------------------------
// Game function types
// ---------------------------------------------------------------------------------------------

typedef uint32_t (*GetKeyMask_t)(void *self, int preset, int action, uint32_t dirmask);
typedef void *(*TextLookupImpl_t)(void *db, const char *key, int lang);
typedef void (*ThisFn_t)(void *self);
typedef void *(*GetUiOwner_t)(void *obj);
typedef const char *(*GetSceneName_t)(void *obj);
typedef void (*SetText_t)(void *layer, const char *scene, const char *cast, const char *key);

static GetKeyMask_t orig_GetKeyMask;
static ThisFn_t orig_KcDiagram, orig_KcAnim, orig_KcName, orig_KcHelp;

static int *row_value(void *tab) {
    uint8_t *rows = *(uint8_t **)((uint8_t *)tab + 0x20);
    return (int *)(rows + 0x18);
}

static void *ui_layer(void *tab) {
    void *owner = ((GetUiOwner_t)RVA(RVA_GET_UI_OWNER))(*(void **)((uint8_t *)tab + 0x10));
    return *(void **)((uint8_t *)owner + 0x50);
}

static void set_text(void *layer, const char *scene, const char *cast, const char *key) {
    ((SetText_t)RVA(RVA_SET_TEXT))(layer, scene, cast, key);
}

// Option-row value of the Controls tab -> preset index
static int tab_preset(void *tab) { return *row_value(tab) - ROW_FIRST_VALUE; }

// ---------------------------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------------------------

// Gameplay: buttons bound to `action` in `preset`. Same evaluation as the original.
static uint32_t hk_GetKeyMask(void *self, int preset, int action, uint32_t dirmask) {
    if (preset < PRESET_COUNT_ORIG) return orig_GetKeyMask(self, preset, action, dirmask);
    const Profile *p = profile_for_preset(g_profiles, preset);
    if (!p) return orig_GetKeyMask(self, 0, action, dirmask); // stale choice: behave like Normal
    if ((unsigned)action >= ACTION_COUNT) return 0;
    uint32_t mask = 0;
    for (int i = 0; i < BINDS_PER_ACTION; i++) {
        uint32_t key = p->bind[action][i], dir = button_dir(key);
        if (!key) continue;
        if (dir != 0 && (dirmask & dir) == 0) continue;
        if (dir != 0 && !(dir & 4)) mask |= key;
        else mask |= (dirmask & 4) ? (key << 16) : key;
    }
    return mask;
}

// Text: "mydata_keyconfig_textNN" / "mydata_keyconfig_helpNN" for NN >= 09.
static void *make_entry(Profiles *ps, int idx, int which, int lang) {
    int slot = lang + 1; // lang is -1 ("current language") for UI text casts
    if (slot < 0 || slot >= 64) return NULL;
    const Profile *p = &ps->set.p[idx];
    EnterCriticalSection(&g_text_cs);
    TextEntry *e = ps->text[idx][which][slot];
    if (!e) {
        void *db = *(void **)RVA(RVA_TEXT_DB);
        const char *tmpl_key = which ? "mydata_keyconfig_help00" : "mydata_keyconfig_text00";
        uint8_t *tmpl = db ? (uint8_t *)((TextLookupImpl_t)RVA(RVA_TEXT_LOOKUP_IMPL))(db, tmpl_key, lang) : NULL;
        if (tmpl) {
            e = (TextEntry *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *e);
            if (e) {
                memcpy(e->raw, tmpl, 0x28);
                const wchar_t *text = which ? p->help : p->name;
                if (!text[0]) text = which ? L"Custom controls." : L"Custom";
                const wchar_t *tmpl_text = *(const wchar_t **)(tmpl + 0x18);
                int tmpl_len = *(int *)(tmpl + 0x20);
                int tmpl_wlen = tmpl_text ? (int)wcslen(tmpl_text) : -1;
                int len = (int)wcslen(text) + (tmpl_len == tmpl_wlen + 1 ? 1 : 0);
                *(const wchar_t **)(e->raw + 0x18) = text;
                *(int *)(e->raw + 0x20) = len;
                ps->text[idx][which][slot] = e;
            }
        } else {
            logf("no template text entry for lang %d", lang);
        }
    }
    LeaveCriticalSection(&g_text_cs);
    return e;
}

static void *hk_TextLookup(const char *key, int lang) {
    void *db = *(void **)RVA(RVA_TEXT_DB);
    if (!db) return NULL;
    if (key && key[0] == 'm' && strncmp(key, "mydata_keyconfig_", 17) == 0) {
        const char *rest = key + 17;
        int which = -1;
        if (strncmp(rest, "text", 4) == 0) which = 0;
        else if (strncmp(rest, "help", 4) == 0) which = 1;
        const char *d = rest + 4;
        if (which >= 0 && d[0] >= '0' && d[0] <= '9' && d[1] >= '0' && d[1] <= '9' && d[2] == 0) {
            int preset = (d[0] - '0') * 10 + (d[1] - '0');
            Profiles *ps = g_profiles;
            if (profile_for_preset(ps, preset)) return make_entry(ps, preset - PRESET_COUNT_ORIG, which, lang);
        }
    }
    return ((TextLookupImpl_t)RVA(RVA_TEXT_LOOKUP_IMPL))(db, key, lang);
}

// Expert layout slots: (button, picture label, list row)
static const struct { uint32_t bit; const char *pic, *row; } SLOTS[] = {
    {BTN_UP, "sysf_btn_l_base_drop02", "sysf_list01"},
    {BTN_LEFT, "sysf_btn_l_base_move02", "sysf_list02"},
    {BTN_RIGHT, "sysf_btn_l_base_move01", "sysf_list03"},
    {BTN_DOWN, "sysf_btn_l_base_drop03", "sysf_list04"},
    {BTN_LB, "sysf_btn_LR_base_hold01", "sysf_list05"},
    {BTN_LT, "sysf_btn_LR_base_skill02", "sysf_list06"},
    {BTN_X, "sysf_btn_r_base_turn_01", "sysf_list07"},
    {BTN_Y, "sysf_btn_r_base_drop01", "sysf_list08"},
    {BTN_B, "sysf_btn_r_base_turn_02", "sysf_list09"},
    {BTN_A, "sysf_btn_r_base_drop02", "sysf_list10"},
    {BTN_RB, "sysf_btn_LR_base_drop01", "sysf_list11"},
    {BTN_RT, "sysf_btn_LR_base_skill01", NULL},
};

static const char *const ACTION_TEXT_KEYS[ACTION_COUNT] = {
    "mydata_keyconfig_moveleft", "mydata_keyconfig_moveright", "keyconfig_harddrop",
    "keyconfig_softdrop", "keyconfig_turnleft", "keyconfig_turnright", "keyconfig_hold",
    "keyconfig_skill_1", "keyconfig_skill_2", "keyconfig_skill_3",
};

static const char *label_for(const Profile *p, uint32_t bit) {
    for (int a = 0; a < ACTION_COUNT; a++)
        for (int k = 0; k < BINDS_PER_ACTION; k++)
            if (p->bind[a][k] == bit) return ACTION_TEXT_KEYS[a];
    return "keyconfig_null";
}

// Options > Gamepad Controls: draw the Expert layout, then relabel it from the profile.
static void hk_KcDiagram(void *tab) {
    int preset = tab_preset(tab);
    if (preset < PRESET_COUNT_ORIG) {
        // The game leaves this label alone for Normal and others, where it is always Hold; a custom preset may have changed it.
        set_text(ui_layer(tab), *(const char **)RVA(RVA_SCENE_CONTROL), "sysf_btn_LR_base_hold01", "keyconfig_hold");
        orig_KcDiagram(tab);
        return;
    }
    const Profile *p = profile_for_preset(g_profiles, preset);
    int *v = row_value(tab), saved = *v;
    *v = p ? LAYOUT_ROW_VALUE : ROW_FIRST_VALUE;
    orig_KcDiagram(tab);
    *v = saved;
    if (!p) return;

    void *layer = ui_layer(tab);
    const char *ctl = *(const char **)RVA(RVA_SCENE_CONTROL);
    const char *lst = *(const char **)RVA(RVA_SCENE_CONTROL_LST);
    for (size_t i = 0; i < sizeof SLOTS / sizeof SLOTS[0]; i++) {
        const char *key = label_for(p, SLOTS[i].bit);
        set_text(layer, ctl, SLOTS[i].pic, key);
        if (SLOTS[i].row) set_text(layer, lst, SLOTS[i].row, key);
    }
}

static void hk_KcAnim(void *tab) {
    if (tab_preset(tab) < PRESET_COUNT_ORIG) { orig_KcAnim(tab); return; }
    int *v = row_value(tab), saved = *v;
    *v = LAYOUT_ROW_VALUE;
    orig_KcAnim(tab);
    *v = saved;
}

static void key_for(char *buf, size_t n, const char *kind, int preset) {
    snprintf(buf, n, "mydata_keyconfig_%s%02d", kind, preset);
}

static void hk_KcName(void *tab) {
    orig_KcName(tab);
    int preset = tab_preset(tab);
    if (preset < PRESET_COUNT_ORIG) return;
    char key[40];
    key_for(key, sizeof key, "text", preset);
    void *layer = ui_layer(tab);
    void *holder = **(void ***)((uint8_t *)tab + 0x48);
    const char *scene = ((GetSceneName_t)RVA(RVA_GET_SCENE_NAME))((uint8_t *)holder + 0x30);
    set_text(layer, scene, "sysf_panel_deco", key);
    scene = ((GetSceneName_t)RVA(RVA_GET_SCENE_NAME))((uint8_t *)holder + 0x30);
    set_text(layer, scene, "sysf_panel_base", key);
}

static void hk_KcHelp(void *tab) {
    orig_KcHelp(tab);
    int preset = tab_preset(tab);
    if (preset < PRESET_COUNT_ORIG) return;
    char key[40];
    key_for(key, sizeof key, "help", preset);
    set_text(ui_layer(tab), "message_window", "sysf_mess", key);
}

// Replaces a small leaf function: option-row value -> layout animation index.
static int hk_KcAnimIndex(void *tab, const int *value) {
    (void)tab;
    int v = *value;
    if (v >= ROW_FIRST_VALUE + PRESET_COUNT_ORIG) v = LAYOUT_ROW_VALUE;
    if (v >= ROW_FIRST_VALUE && v < ROW_FIRST_VALUE + PRESET_COUNT_ORIG) return v - ROW_FIRST_VALUE + 3;
    return 3;
}

// Replaces a small leaf function: skill glyphs for the HUD.
static const uint32_t *hk_SkillGlyphs(int preset, int device) {
    int alt = (unsigned)(device - 7) <= 1;
    if (preset >= PRESET_COUNT_ORIG) {
        Profiles *ps = g_profiles;
        if (!alt && profile_for_preset(ps, preset)) return ps->glyphs[preset - PRESET_COUNT_ORIG];
        preset = alt ? 6 : 0;
    }
    return (const uint32_t *)RVA(alt ? RVA_GLYPHS_TABLE_ALT : RVA_GLYPHS_TABLE) + (intptr_t)preset * 3;
}

// ---------------------------------------------------------------------------------------------
// Set-up
// ---------------------------------------------------------------------------------------------

// `steal`: see tetris_better.h. The three without `next` are replaced: their moved code holds rip-relative addresses
// or jumps, so it must never run.
static void *g_replaced;
static const struct { uint32_t rva; int steal; const char *code; int n; void *detour, **next; } HOOKS[] = {
#define CODE(s) s, sizeof s - 1
    {RVA_GET_KEY_MASK, 15, CODE("\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x48"), (void *)hk_GetKeyMask, (void **)&orig_GetKeyMask},
    {RVA_KC_DIAGRAM, 15, CODE("\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18\x57\x48\x83\xec\x50\x48\x8b\xd9\x48\x8b"), (void *)hk_KcDiagram, (void **)&orig_KcDiagram},
    {RVA_KC_ANIM, 15, CODE("\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x48\x89\x7c\x24\x20"), (void *)hk_KcAnim, (void **)&orig_KcAnim},
    {RVA_KC_NAME, 15, CODE("\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x57\x48\x81\xec\xc0"), (void *)hk_KcName, (void **)&orig_KcName},
    {RVA_KC_HELP, 18, CODE("\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48\x81\xec\xc0\x00\x00\x00\x48\x8b"), (void *)hk_KcHelp, (void **)&orig_KcHelp},
    {RVA_TEXT_LOOKUP, 10, CODE("\x48\x8b\xc1\x48\x8b\x0d\x46\x39\xab\x01\x48\x85\xc9\x74\x0b\x44"), (void *)hk_TextLookup, &g_replaced},
    {RVA_KC_ANIM_INDEX, 5, CODE("\x8b\x02\x83\xc0\xf7\x83\xf8\x08\x77\x43\x48\x8d\x15\x4f\x76\xe1"), (void *)hk_KcAnimIndex, &g_replaced},
    {RVA_SKILL_GLYPHS, 5, CODE("\x83\xf9\x09\x7d\x27\x8d\x42\xf9\x83\xf8\x01\x48\x63\xc1\x48\x8d"), (void *)hk_SkillGlyphs, &g_replaced},
};

// Character select's per-player "Controls" picker (used by every player in local multiplayer):
//   2e24f1: b0 08        mov al, 8      (below 0 -> last preset)
//   2e24fa: 83 fa 08     cmp edx, 8     (above last preset -> 0)
// Both numbers are set to the last preset index (8 + number of custom presets).
static const char PICKER[] = "\xb0\x08\xeb\x0b\x33\xc9\x0f\xb6\xc2\x83\xfa\x08";

static bool known_game() {
    for (auto &h : HOOKS) if (!code_is(h.rva, h.code, h.n)) { logf("unexpected code at %x", h.rva); return false; }
    if (!code_is(RVA_PLAYER_PICKER, PICKER, sizeof PICKER - 1)) { logf("unexpected code at %x", RVA_PLAYER_PICKER); return false; }
    const int32_t *row = (const int32_t *)RVA(RVA_PRESET_ROW + 0x10); // {min, max, cur}
    return row[0] == ROW_FIRST_VALUE && row[1] == ROW_FIRST_VALUE + PRESET_COUNT_ORIG - 1;
}

// Makes the Options selector and the character-select picker cover `count` custom presets.
static void apply_preset_count(int count) {
    uint8_t last = (uint8_t)(PRESET_COUNT_ORIG - 1 + count);
    ((int32_t *)RVA(RVA_PRESET_ROW + 0x10))[1] = ROW_FIRST_VALUE + last; // row max
    g_tb->patch(RVA_PLAYER_PICKER + 1, &last, 1);
    g_tb->patch(RVA_PLAYER_PICKER + 11, &last, 1);
}

static int publish(const ProfileSet *set) {
    Profiles *ps = build_profiles(set);
    if (!ps) return 0;
    g_profiles = ps;
    apply_preset_count(set->count);
    return 1;
}

static void file_stamp(FILETIME *ft) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    memset(ft, 0, sizeof *ft);
    if (GetFileAttributesExW(g_ini, GetFileExInfoStandard, &d)) *ft = d.ftLastWriteTime;
}

// Reads the profiles file (or the built-in default) and publishes it.
static void load_profiles(void) {
    ProfileSet set;
    int r = profiles_load_file(g_ini, &set);
    if (r == 0) {
        memset(&set, 0, sizeof set);
        set.count = 1;
        profile_init_x_hard_drop(&set.p[0]);
        logf("no controls.ini: using built-in \"X Hard Drop\"");
    } else if (r < 0) {
        logf("could not read controls.ini; keeping current presets");
        return;
    } else {
        logf("%d custom preset(s)", set.count);
    }
    publish(&set);
}

void profiles_current(ProfileSet *out) {
    EnterCriticalSection(&g_load_cs);
    if (g_profiles) *out = g_profiles->set;
    else memset(out, 0, sizeof *out);
    LeaveCriticalSection(&g_load_cs);
}

int profiles_commit(const ProfileSet *set) {
    EnterCriticalSection(&g_load_cs);
    int ok = profiles_save_file(g_ini, set);
    if (ok) file_stamp(&g_stamp); // our own change: nothing to re-read
    else logf("could not write controls.ini (error %lu)", GetLastError());
    publish(set);
    LeaveCriticalSection(&g_load_cs);
    return ok;
}

// Picks up edits made to the file by hand while the game runs.
static DWORD WINAPI watch_file(void *) {
    for (;;) {
        Sleep(1000);
        FILETIME now;
        EnterCriticalSection(&g_load_cs);
        file_stamp(&now);
        if (CompareFileTime(&now, &g_stamp) != 0) {
            g_stamp = now;
            Sleep(100); // let the writer finish
            load_profiles();
        }
        LeaveCriticalSection(&g_load_cs);
    }
}

static bool old_version_there() { // up to 1.x this mod was a dinput8.dll next to the game, which changes the same places
    wchar_t p[MAX_PATH + 16];
    swprintf(p, MAX_PATH + 16, L"%lsdinput8.dll", g_dir);
    return GetModuleHandleW(p) != nullptr;
}

TB_EXPORT const char *tb_mod_init(const TbApi *tb, TbMod *mod) {
    if (wcslen(tb->game_dir) >= MAX_PATH || wcslen(tb->mod_dir) >= MAX_PATH - 16) return "The path of the game folder is too long.";
    g_tb = tb;
    g_base = tb->base;
    wcscpy(g_dir, tb->game_dir);
    if (!known_game())
        return old_version_there() ? "The old version is still there: delete dinput8.dll from the game folder." : "This version of the game is not supported.";
    InitializeCriticalSection(&g_text_cs);
    InitializeCriticalSection(&g_load_cs);
    swprintf(g_ini, MAX_PATH + 32, L"%lscontrols.ini", tb->mod_dir);
    wchar_t was[MAX_PATH + 32];
    swprintf(was, MAX_PATH + 32, L"%lstetris_better_profiles.ini", g_dir); // where 1.x kept them
    if (CopyFileW(was, g_ini, TRUE)) logf("took over the presets of the old version");
    file_stamp(&g_stamp);
    load_profiles();
    for (auto &h : HOOKS) if (!hook(h.rva, h.steal, h.detour, h.next)) return "Another mod changes the same part of the game.";
    if (menu_install()) mod->present = overlay_present;
    else logf("the preset menu is not available; the presets themselves work");
    if (HANDLE t = CreateThread(nullptr, 0, watch_file, nullptr, 0, nullptr)) CloseHandle(t);
    return nullptr;
}
