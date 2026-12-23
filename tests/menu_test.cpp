// Drives the preset menu without the game: a block of memory stands in for the game, pads and keys are simulated.
// Checks what the menu does to the presets and writes a picture of every screen. See tests/run.sh.
#include "../src/mod.h"
#include "../src/canvas.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void menu_test_init(); bool menu_test_tick(uint8_t *options); int menu_test_mode(); const ProfileSet *menu_test_set();
enum { CLOSED, LIST, EDIT, PICK, TEXT, ASK };

uint8_t *g_base;
wchar_t g_dir[MAX_PATH];
void logf(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }

static ProfileSet g_file; // what the mod would have written
static int g_commits;
void profiles_current(ProfileSet *o) { *o = g_file; }
int profiles_commit(const ProfileSet *s) { g_file = *s; g_commits++; return 1; }
static uint32_t g_pads, g_stick;
static bool g_is_pad = true, g_ok = true;
uint32_t input_pads(uint32_t *s) { *s = g_stick; return g_pads; }
bool input_idle() { return !g_pads && !g_stick; }
bool input_is_pad() { return g_is_pad; }
bool overlay_ok() { return g_ok; }
bool overlay_install() { return true; }
bool code_is(uint32_t, const void *, int) { return true; }
bool hook(uint32_t, int, void *, void **) { return true; }

static uint8_t g_options[0x600], g_tab[0x158];
static int g_rows[8] = {0, 0, 0, 0, 9, 18, 9, 0};
static int g_failed;
#define CHECK(x) do { if (!(x)) { g_failed++; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

static bool tick() { return menu_test_tick(g_options); }
static void tap(uint32_t b) { tick(); g_pads = b; tick(); g_pads = 0; tick(); }
static void key(int vk, wchar_t c = 0) { menu_key(vk, c, false); tick(); }
static void shot(const char *name) {
    canvas_size(1920, 1080); canvas_draw(menu_draw, 1920, 1080);
    char p[64]; snprintf(p, 64, "%s.raw", name);
    if (FILE *f = fopen(p, "wb")) { fwrite(g_px, 4, 1920 * 1080, f); fclose(f); }
}
static int saved() { return *(uint32_t *)RVA(0x1d81b70) >> 13 & 15; }
static void set_saved(int v) { *(uint32_t *)RVA(0x1d81b70) = (uint32_t)v << 13 | 5; }
static void fake_save(void *tab) { set_saved((*(int **)((uint8_t *)tab + 0x20))[6] - 9); }
static void put_jump(uint32_t rva, void *f) { uint8_t *p = RVA(rva); p[0] = 0x48; p[1] = 0xb8; memcpy(p + 2, &f, 8); p[10] = 0xff; p[11] = 0xe0; }
static int g_refreshed;
static void fake_refresh(void *) { g_refreshed++; }

static DWORD WINAPI watchdog(void *) { Sleep(40000); puts("FAILED: stuck"); fflush(stdout); ExitProcess(3); }

int wmain(int n, wchar_t **a) {
    CloseHandle(CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr));
    if (n < 2) return 2;
    wcsncpy(g_dir, a[1], MAX_PATH - 1);
    if (!canvas_init()) { puts("no canvas"); return 1; }
    g_base = (uint8_t *)VirtualAlloc(nullptr, 0x2057000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    put_jump(0x1e90f0, (void *)fake_save); put_jump(0x1ead90, (void *)fake_refresh);
    *(void **)g_tab = RVA(0x816b00); *(void **)(g_tab + 0x20) = g_rows; *(void **)(g_tab + 0x10) = g_options;
    *(void **)(g_options + 0x510) = g_tab;
    menu_test_init();
    const ProfileSet &s = *menu_test_set();
    g_file.count = 3;
    profile_init_x_hard_drop(&g_file.p[0]); profile_init_normal(&g_file.p[1], L"Second"); profile_init_normal(&g_file.p[2], L"Third");

    // another tab is open: the game runs as usual, and X does nothing
    *(void **)g_tab = RVA(0x816b08);
    CHECK(tick()); CHECK(!menu_visible());
    tap(BTN_X); CHECK(menu_test_mode() == CLOSED);
    *(void **)g_tab = RVA(0x816b00);
    CHECK(tick()); CHECK(menu_visible()); CHECK(!menu_blocks_input());
    shot("0-hint-header");
    g_tab[0x136] = 1; CHECK(tick()); CHECK(menu_visible()); // now the game shows Reset, too
    shot("0-hint");
    tap(BTN_Y); CHECK(menu_test_mode() == CLOSED); // and Y is Reset
    g_options[0x526] = 1; CHECK(tick()); CHECK(!menu_visible()); g_options[0x526] = 0; CHECK(tick());
    g_rows[6] = 9 + 11; set_saved(11); // "Third" is chosen and saved
    g_pads = BTN_X; CHECK(!tick()); CHECK(menu_test_mode() == LIST); CHECK(menu_blocks_input());
    g_pads = 0; tick();
    shot("1-list");
    // move Third up: the saved choice follows
    tap(BTN_LB); CHECK(!wcscmp(g_file.p[1].name, L"Third")); CHECK(saved() == 10); CHECK(g_rows[6] == 19);
    tap(BTN_UP); // X Hard Drop
    // delete it, after "No" once
    tap(BTN_X); CHECK(menu_test_mode() == ASK); shot("2-delete");
    tap(BTN_A); CHECK(menu_test_mode() == LIST); CHECK(s.count == 3);
    tap(BTN_X); tap(BTN_LEFT); tap(BTN_A); CHECK(s.count == 2); CHECK(saved() == 9); CHECK(g_rows[5] == 19);
    // delete the one that is saved: falls back to Normal
    CHECK(!wcscmp(s.p[0].name, L"Third")); tap(BTN_X); tap(BTN_RIGHT); tap(BTN_A); CHECK(s.count == 1); CHECK(saved() == 0);
    // copy; then edit bindings
    tap(BTN_Y); CHECK(menu_test_mode() == EDIT); CHECK(s.count == 2); CHECK(!wcscmp(s.p[1].name, L"Second Copy"));
    for (int i = 0; i < 4; i++) tap(BTN_DOWN); // Quick/Hard Drop
    shot("3-edit");
    tap(BTN_A); CHECK(menu_test_mode() == PICK); shot("4-pick-pad");
    int commits = g_commits;
    g_pads = BTN_B; tick(); // B is an answer here, and still held afterwards: must not leave the edit screen
    CHECK(menu_test_mode() == EDIT); CHECK(g_file.p[1].bind[ACT_HARD_DROP][0] == BTN_B); CHECK(g_commits == commits + 1);
    tick(); tick(); g_pads = 0; tick(); CHECK(menu_test_mode() == EDIT);
    shot("5-warning");
    tap(BTN_RIGHT); tap(BTN_A); tap(BTN_DOWN); // the D-pad is an answer, too, and does not move the cursor
    CHECK(s.p[1].bind[ACT_HARD_DROP][1] == BTN_DOWN);
    tap(BTN_A); tap(BTN_B); // same button in both places: they trade
    CHECK(s.p[1].bind[ACT_HARD_DROP][0] == BTN_DOWN); CHECK(s.p[1].bind[ACT_HARD_DROP][1] == BTN_B);
    tap(BTN_LEFT); tap(BTN_X); // clearing the first moves the second up
    CHECK(s.p[1].bind[ACT_HARD_DROP][0] == BTN_B); CHECK(!s.p[1].bind[ACT_HARD_DROP][1]);
    tap(BTN_A); tap(NAV_START); CHECK(menu_test_mode() == EDIT); CHECK(s.p[1].bind[ACT_HARD_DROP][0] == BTN_B); // cancel
    tap(BTN_Y); CHECK(s.p[1].bind[ACT_HARD_DROP][0] == BTN_UP); // undo
    // keyboard: name
    g_is_pad = false;
    key(VK_UP); key(VK_UP); key(VK_UP); key(VK_UP); key(VK_RETURN); CHECK(menu_test_mode() == TEXT);
    for (int i = 0; i < 11; i++) key(VK_BACK);
    for (const wchar_t *c = L" xCs "; *c; c++) key(*c == L' ' ? VK_SPACE : *c & ~32, *c); // letters that are shortcuts elsewhere
    shot("6-name-keys");
    key(VK_RETURN); CHECK(menu_test_mode() == EDIT); CHECK(!wcscmp(g_file.p[1].name, L"xCs"));
    key(VK_RETURN); for (int i = 0; i < 40; i++) key('W', L'w'); key(VK_RETURN); CHECK(wcslen(g_file.p[1].name) == 24);
    key(VK_RETURN); for (int i = 0; i < 30; i++) key(VK_BACK); key(VK_RETURN); CHECK(!wcscmp(g_file.p[1].name, L"Custom 2"));
    key(VK_RETURN); key('Q', L'q'); key(VK_ESCAPE); CHECK(!wcscmp(g_file.p[1].name, L"Custom 2")); CHECK(menu_test_mode() == EDIT);
    // pad: description, every key reachable, two lines
    g_is_pad = true;
    tap(BTN_DOWN); tap(BTN_A); CHECK(menu_test_mode() == TEXT);
    for (int i = 0; i < 20; i++) tap(BTN_X);
    tap(BTN_DOWN); tap(BTN_DOWN); tap(BTN_DOWN); tap(BTN_LEFT); // bottom row, wraps to Done
    for (int i = 0; i < 5; i++) tap(BTN_RIGHT);
    tap(NAV_START); CHECK(g_file.p[1].help[0] == 0);
    tap(BTN_A); key('A', L'a'); tap(BTN_DOWN); tap(BTN_DOWN); tap(BTN_DOWN); tap(BTN_RIGHT); tap(BTN_RIGHT); tap(BTN_A); key('B', L'b');
    shot("7-description-pad");
    tap(NAV_START); CHECK(!wcscmp(g_file.p[1].help, L"a\nb"));
    // fill all seven places
    tap(BTN_B); CHECK(menu_test_mode() == LIST);
    while (s.count < MAX_PROFILES && !g_failed) { // from the last preset down to "Add New Preset"
        int c = s.count;
        tap(BTN_DOWN); tap(BTN_A); CHECK(menu_test_mode() == EDIT); CHECK(s.count == c + 1); tap(BTN_B);
    }
    CHECK(s.count == MAX_PROFILES); CHECK(g_rows[5] == 9 + 15);
    tap(BTN_Y); CHECK(s.count == MAX_PROFILES); CHECK(menu_test_mode() == LIST);
    shot("8-full");
    // mouse: a row, then an action's second button, then a button in the window
    g_is_pad = false;
    menu_mouse(400, 380, MOUSE_MOVE); tick(); menu_mouse(1500, 350, MOUSE_DOWN); tick(); CHECK(menu_test_mode() == PICK);
    shot("9-pick-mouse");
    menu_mouse(620, 450, MOUSE_DOWN); tick(); CHECK(menu_test_mode() == EDIT); CHECK(s.p[0].bind[ACT_HARD_DROP][0] == BTN_UP);
    shot("10-edit-mouse");
    menu_mouse(1000, 600, MOUSE_RIGHT); tick(); CHECK(menu_test_mode() == LIST);
    // delete everything; the menu still works
    g_is_pad = true;
    for (int c = s.count; c; c--) { tap(BTN_X); CHECK(menu_test_mode() == ASK); tap(BTN_LEFT); tap(BTN_A); CHECK(s.count == c - 1); }
    CHECK(g_rows[5] == 17); shot("11-empty");
    tap(BTN_X); tap(BTN_Y); tap(BTN_LB); tap(BTN_RB); tap(BTN_RIGHT); CHECK(menu_test_mode() == LIST); CHECK(s.count == 0);
    tap(BTN_A); CHECK(s.count == 1); CHECK(menu_test_mode() == EDIT); tap(BTN_B);
    // closing: the game stays blocked until the button is up, then shows the preset just made
    g_pads = BTN_B; CHECK(!tick()); CHECK(menu_test_mode() == CLOSED); CHECK(menu_blocks_input()); CHECK(!tick());
    g_pads = 0; CHECK(tick()); CHECK(!menu_blocks_input()); CHECK(g_rows[6] == 18); CHECK(g_refreshed == 1); CHECK(g_options[0x527] == 1); // and Confirm will save it
    // opened from the tab's header: Type stays as it is
    g_tab[0x136] = 0; g_options[0x527] = 0; g_rows[6] = 9; set_saved(0); tick();
    tap(BTN_X); tap(BTN_Y); CHECK(s.count == 2); tap(BTN_B); tap(BTN_B); CHECK(menu_test_mode() == CLOSED);
    CHECK(g_rows[6] == 9); CHECK(!g_options[0x527]); g_tab[0x136] = 1; tick();
    // the last preset is in use and one before it is deleted: the choice and the Type row follow
    g_rows[6] = 9 + 10; set_saved(10); tick(); tap(BTN_X); tap(BTN_UP); tap(BTN_X); tap(BTN_LEFT); tap(BTN_A);
    CHECK(s.count == 1); CHECK(saved() == 9); CHECK(g_rows[6] == 9 + 9); tap(BTN_B);
    // the overlay fails while the menu is open: give the game back
    tap(BTN_X); CHECK(menu_test_mode() == LIST); g_ok = false; CHECK(tick()); CHECK(menu_test_mode() == CLOSED); CHECK(!menu_blocks_input());
    g_ok = true; tick(); tap(BTN_X); CHECK(menu_test_mode() == LIST);
    *(void **)(g_options + 0x510) = nullptr; CHECK(tick()); CHECK(menu_test_mode() == CLOSED); CHECK(!menu_visible());

    // the file: what is written is read back
    ProfileSet w = {}, r;
    w.count = 2; profile_init_x_hard_drop(&w.p[0]); profile_init_normal(&w.p[1], L"\x00e9 \\ ;[x]=\x3042"); wcscpy(w.p[1].help, L"a\\n\nb");
    CHECK(profiles_save_file(L"test.ini", &w)); CHECK(profiles_load_file(L"test.ini", &r) == 1); CHECK(r.count == 2);
    for (int i = 0; i < 2; i++) CHECK(!wcscmp(w.p[i].name, r.p[i].name) && !wcscmp(w.p[i].help, r.p[i].help) && !memcmp(w.p[i].bind, r.p[i].bind, sizeof w.p[i].bind));
    w.count = 0; CHECK(profiles_save_file(L"test.ini", &w)); CHECK(profiles_load_file(L"test.ini", &r) == 1); CHECK(r.count == 0);
    DeleteFileW(L"test.ini");
    puts(g_failed ? "FAILED" : "all checks passed");
    return g_failed != 0;
}
