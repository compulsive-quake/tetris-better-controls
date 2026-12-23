// Loads the built controls.dll the way the mod loader does, with a block of memory standing in for the game.
// module_test.exe DLL [refused]
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../src/tetris_better.h"

static uint8_t *g_mem;
static wchar_t g_dir[MAX_PATH], g_mod[MAX_PATH];
static int g_hooks, g_patches, g_failed;
#define CHECK(x) do { if (!(x)) { g_failed++; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

static void say(const TbApi *, const char *t) { printf("  log: %s\n", t); }
static int original(uint32_t a, const void *b, int n) { return !memcmp(g_mem + a, b, n); }
static int hook(uint32_t, int steal, void *detour, void **next) { CHECK(steal >= 5 && steal <= 32 && detour && next); g_hooks++; *next = detour; return 1; }
static void patch(uint32_t a, const void *b, int n) { g_patches++; memcpy(g_mem + a, b, n); }
static uint8_t *near_alloc(size_t) { return nullptr; }
static uint32_t buttons() { return 0; }
static int pad() { return 1; }

// the game's code, patch 1.34
static const struct { uint32_t at; const char *b; int n; } CODE[] = {
#define C(s) s, sizeof s - 1
    {0x0b8850, C("\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x48")}, {0x424180, C("\x48\x8b\xc1\x48\x8b\x0d\x46\x39\xab\x01\x48\x85\xc9\x74\x0b\x44")},
    {0x1e93a0, C("\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18\x57\x48\x83\xec\x50\x48\x8b\xd9\x48\x8b")}, {0x1e9230, C("\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x48\x89\x7c\x24\x20")},
    {0x1eaf00, C("\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x57\x48\x81\xec\xc0")}, {0x1ead90, C("\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48\x81\xec\xc0\x00\x00\x00\x48\x8b")},
    {0x1e89a0, C("\x8b\x02\x83\xc0\xf7\x83\xf8\x08\x77\x43\x48\x8d\x15\x4f\x76\xe1")}, {0x05e960, C("\x83\xf9\x09\x7d\x27\x8d\x42\xf9\x83\xf8\x01\x48\x63\xc1\x48\x8d")},
    {0x2e24f1, C("\xb0\x08\xeb\x0b\x33\xc9\x0f\xb6\xc2\x83\xfa\x08")}, {0x2b0b80, C("\x80\xb9\xe4\x02\x00\x00\x00\x4c\x8b\xc9")},
    {0x1e0940, C("\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48\x81\xec\x80\x00\x00\x00\x8b\x81\xcc\x01\x00\x00")},
};
static void put(const wchar_t *dir, const wchar_t *name, const char *text) {
    wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls%ls", dir, name);
    if (!text) { DeleteFileW(p); return; }
    if (FILE *f = _wfopen(p, L"wb")) { fputs(text, f); fclose(f); }
}
static int size_of(const wchar_t *dir, const wchar_t *name) {
    wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls%ls", dir, name);
    WIN32_FILE_ATTRIBUTE_DATA d; return GetFileAttributesExW(p, GetFileExInfoStandard, &d) ? (int)d.nFileSizeLow : -1;
}
int wmain(int n, wchar_t **a) {
    if (n < 2) return 2;
    bool refused = n > 2; // a second process for this: the mod is only ever started once
    HMODULE m = LoadLibraryW(a[1]);
    TbModInit init = m ? (TbModInit)(void *)GetProcAddress(m, "tb_mod_init") : nullptr;
    if (!init) { puts("FAILED: no tb_mod_init"); return 1; }
    GetCurrentDirectoryW(MAX_PATH - 20, g_dir); wcscat(g_dir, L"\\game\\"); CreateDirectoryW(g_dir, nullptr);
    wcscpy(g_mod, g_dir); wcscat(g_mod, L"mod\\"); CreateDirectoryW(g_mod, nullptr);
    static const char OLD[] = "[profile]\nname=One\nhard_drop=X\n[profile]\nname=Two\n";
    put(g_dir, L"tetris_better_profiles.ini", OLD); put(g_mod, L"controls.ini", nullptr);
    g_mem = (uint8_t *)VirtualAlloc(nullptr, 0x2057000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    for (auto &c : CODE) memcpy(g_mem + c.at, c.b, c.n);
    int32_t *row = (int32_t *)(g_mem + 0x1d2e9c0);
    row[0] = 9; row[1] = 17; row[2] = 9;
    *(void **)(g_mem + 0x782a60) = *(void **)(g_mem + 0x7827a0) = (void *)&pad;
    TbApi api = {sizeof api, TB_API_VERSION, g_mem, g_dir, g_mod, say, original, hook, patch, near_alloc, buttons, pad};
    TbMod mod = {}; mod.size = sizeof mod;
    if (refused) {
        g_mem[0x1e9232] ^= 1; // another game version
        const char *e = init(&api, &mod);
        printf("  refused: %s\n", e ? e : "no");
        CHECK(e); CHECK(!g_hooks && !g_patches && row[1] == 17 && !mod.present); CHECK(size_of(g_mod, L"controls.ini") == -1);
    } else {
        const char *e = init(&api, &mod);
        CHECK(!e); if (e) puts(e);
        CHECK(g_hooks == 9); CHECK(mod.present != nullptr);
        CHECK(size_of(g_mod, L"controls.ini") == (int)sizeof OLD - 1); CHECK(size_of(g_dir, L"tetris_better_profiles.ini") > 0); // taken over, the old one is kept
        CHECK(row[1] == 9 + 10); CHECK(g_mem[0x2e24f2] == 10 && g_mem[0x2e24fc] == 10); // two presets
        CHECK(*(void **)(g_mem + 0x782a60) != (void *)&pad); CHECK(*(void **)(g_mem + 0x7827a0) != (void *)&pad);
        Sleep(50); put(g_mod, L"controls.ini", "[profile]\nname=Edited by hand\n"); Sleep(1500);
        CHECK(row[1] == 9 + 9); CHECK(g_mem[0x2e24fc] == 9);
    }
    puts(g_failed ? "FAILED" : refused ? "module refuses: passed" : "module loads: passed");
    fflush(stdout);
    ExitProcess(g_failed != 0);
}
