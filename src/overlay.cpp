// Shows the preset menu on top of the game (Direct3D 11, just before Present) and reads pads, keyboard and mouse where
// they enter the process, so that they can be withheld from the game while the menu is open.
// Made to run next to other mods that do the same, such as Championship: every replaced pointer calls the previous one.
#include "mod.h"
#include "canvas.h" // the canvas
#include <d3d11_1.h>
#include <xinput.h>
#include <string.h>

template <class T> static void drop(T *&p) { if (p) { p->Release(); p = nullptr; } }

// --- quad ----------------------------------------------------------------------------------------
static ID3D11Device *g_dev;
static ID3D11DeviceContext1 *g_cx;
static ID3DDeviceContextState *g_state; // everything we bind lives here; the game's own state is untouched
static ID3D11Texture2D *g_tex;
static ID3D11ShaderResourceView *g_srv;

static void gpu_drop() { drop(g_srv); drop(g_tex); drop(g_state); drop(g_cx); drop(g_dev); }

static bool shaders(ID3D11Device *dev, ID3D11VertexShader **vs, ID3D11PixelShader **ps) {
    static const char src[] =
        "Texture2D t:register(t0);SamplerState s:register(s0);"
        "struct V{float4 p:SV_Position;float2 u:TEXCOORD;};"
        "V vs(uint i:SV_VertexID){V o;o.u=float2(i&1,i>>1);o.p=float4(o.u.x*2-1,1-o.u.y*2,0,1);return o;}"
        "float4 ps(V v):SV_Target{return t.Sample(s,v.u);}";
    typedef HRESULT(WINAPI * Compile)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, ID3DBlob **, ID3DBlob **);
    HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
    Compile cc = m ? (Compile)(void *)GetProcAddress(m, "D3DCompile") : nullptr;
    ID3DBlob *vb = nullptr, *pb = nullptr;
    bool ok = cc && SUCCEEDED(cc(src, strlen(src), "", nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vb, nullptr)) &&
              SUCCEEDED(cc(src, strlen(src), "", nullptr, nullptr, "ps", "ps_4_0", 0, 0, &pb, nullptr)) &&
              SUCCEEDED(dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, vs)) &&
              SUCCEEDED(dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, ps));
    drop(vb); drop(pb);
    return ok;
}

static bool gpu_init(ID3D11Device *dev) {
    gpu_drop();
    ID3D11Device1 *d1 = nullptr;
    ID3D11DeviceContext *cx = nullptr;
    dev->GetImmediateContext(&cx);
    bool ok = SUCCEEDED(dev->QueryInterface(__uuidof(ID3D11Device1), (void **)&d1)) && SUCCEEDED(cx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void **)&g_cx));
    drop(cx);
    D3D_FEATURE_LEVEL fl = dev->GetFeatureLevel(), out;
    UINT fg = dev->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
    ok = ok && SUCCEEDED(d1->CreateDeviceContextState(fg, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1), &out, &g_state));
    drop(d1);
    ID3D11VertexShader *vs = nullptr; ID3D11PixelShader *ps = nullptr;
    ID3D11BlendState *bl = nullptr; ID3D11RasterizerState *rs = nullptr; ID3D11DepthStencilState *ds = nullptr;
    ok = ok && shaders(dev, &vs, &ps);
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = 15;
    D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC dd = {};
    ok = ok && SUCCEEDED(dev->CreateBlendState(&bd, &bl)) && SUCCEEDED(dev->CreateRasterizerState(&rd, &rs)) && SUCCEEDED(dev->CreateDepthStencilState(&dd, &ds));
    if (ok) {
        ID3DDeviceContextState *old = nullptr;
        g_cx->SwapDeviceContextState(g_state, &old);
        g_cx->VSSetShader(vs, nullptr, 0); g_cx->PSSetShader(ps, nullptr, 0);
        g_cx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        g_cx->OMSetBlendState(bl, nullptr, ~0u); g_cx->RSSetState(rs); g_cx->OMSetDepthStencilState(ds, 0);
        g_cx->SwapDeviceContextState(old, nullptr);
        drop(old);
    }
    drop(vs); drop(ps); drop(bl); drop(rs); drop(ds);
    if (ok) { g_dev = dev; dev->AddRef(); logf("menu overlay ready"); }
    else { gpu_drop(); logf("menu overlay: Direct3D set-up failed"); }
    return ok;
}

static volatile bool g_broken = true; // not installed yet, or drawing failed: the menu must not take input nobody can see the effect of
bool overlay_ok() { return !g_broken; }

static void present(IDXGISwapChain *sc) {
    if (g_broken || !menu_visible()) return;
    ID3D11Texture2D *bb = nullptr;
    ID3D11Device *dev = nullptr;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb))) return;
    bb->GetDevice(&dev);
    D3D11_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    if ((dev != g_dev && !gpu_init(dev)) || !canvas_init()) { g_broken = true; logf("menu overlay disabled"); drop(dev); drop(bb); return; }
    bool redraw = menu_take_dirty();
    if (!g_tex || g_w != (int)d.Width || g_h != (int)d.Height) {
        drop(g_srv); drop(g_tex);
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = d.Width; td.Height = d.Height; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (!canvas_size(d.Width, d.Height) || FAILED(dev->CreateTexture2D(&td, nullptr, &g_tex)) || FAILED(dev->CreateShaderResourceView(g_tex, nullptr, &g_srv))) {
            g_broken = true; logf("menu overlay: no texture");
            drop(g_tex); drop(dev); drop(bb); return;
        }
        redraw = true;
    }
    if (redraw) {
        canvas_draw(menu_draw, 1920, 1080);
        g_cx->UpdateSubresource(g_tex, 0, nullptr, g_px, g_w * 4, 0);
    }
    ID3D11RenderTargetView *rtv = nullptr;
    if (SUCCEEDED(dev->CreateRenderTargetView(bb, nullptr, &rtv))) {
        ID3DDeviceContextState *old = nullptr;
        g_cx->SwapDeviceContextState(g_state, &old);
        D3D11_VIEWPORT vp = {0, 0, (float)d.Width, (float)d.Height, 0, 1};
        g_cx->RSSetViewports(1, &vp);
        g_cx->OMSetRenderTargets(1, &rtv, nullptr);
        g_cx->PSSetShaderResources(0, 1, &g_srv);
        g_cx->Draw(4, 0);
        ID3D11RenderTargetView *none = nullptr;
        g_cx->OMSetRenderTargets(1, &none, nullptr); // the game may resize the swap chain
        g_cx->SwapDeviceContextState(old, nullptr);
        drop(old); drop(rtv);
    }
    drop(dev); drop(bb);
}

// --- input ---------------------------------------------------------------------------------------
static bool blocking() { return !g_broken && menu_blocks_input(); }

static volatile LONG g_pad[4], g_stick[4];
static volatile DWORD g_pad_at[4]; // when pad i last answered
static volatile bool g_pad_last;
static uint8_t g_down[256];        // keys, by virtual key code (window thread)
static volatile LONG g_down_count;
static volatile DWORD g_key_at;
bool input_is_pad() { return g_pad_last; }

static DWORD(WINAPI *orig_GetState)(DWORD, XINPUT_STATE *);
static DWORD WINAPI hk_GetState(DWORD i, XINPUT_STATE *s) {
    DWORD r = orig_GetState(i, s);
    if (i >= 4 || !s) return r;
    LONG b = 0, st = 0;
    if (!r) {
        static const uint32_t map[][2] = {{XINPUT_GAMEPAD_A, BTN_A}, {XINPUT_GAMEPAD_B, BTN_B}, {XINPUT_GAMEPAD_X, BTN_X}, {XINPUT_GAMEPAD_Y, BTN_Y},
            {XINPUT_GAMEPAD_DPAD_UP, BTN_UP}, {XINPUT_GAMEPAD_DPAD_DOWN, BTN_DOWN}, {XINPUT_GAMEPAD_DPAD_LEFT, BTN_LEFT}, {XINPUT_GAMEPAD_DPAD_RIGHT, BTN_RIGHT},
            {XINPUT_GAMEPAD_LEFT_SHOULDER, BTN_LB}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, BTN_RB}, {XINPUT_GAMEPAD_START, NAV_START}, {XINPUT_GAMEPAD_BACK, NAV_VIEW}};
        const XINPUT_GAMEPAD &g = s->Gamepad;
        for (auto &m : map) if (g.wButtons & m[0]) b |= m[1];
        if (g.bLeftTrigger > 100) b |= BTN_LT;
        if (g.bRightTrigger > 100) b |= BTN_RT;
        if (g.sThumbLY > 18000) st = BTN_UP; else if (g.sThumbLY < -18000) st = BTN_DOWN;
        else if (g.sThumbLX > 18000) st = BTN_RIGHT; else if (g.sThumbLX < -18000) st = BTN_LEFT;
        g_pad_at[i] = GetTickCount();
    }
    g_pad[i] = b; g_stick[i] = st;
    if (b | st) g_pad_last = true;
    if (!r && blocking()) memset(&s->Gamepad, 0, sizeof s->Gamepad);
    return r;
}

static bool g_can_read; // the game's own input function is where we expect it
uint32_t input_pads(uint32_t *sticks) { // game thread
    uint32_t b = 0, st = 0;
    bool any = false;
    for (int i = 0; i < 4; i++)
        if (GetTickCount() - g_pad_at[i] < 250) { b |= g_pad[i]; st |= g_stick[i]; any = true; }
    // Controllers that do not speak XInput: ask the game. Its answer includes the keyboard, so not while that is in use.
    void *self = *(void **)RVA(0x1ed6738);
    if (!any && g_can_read && self && !g_down_count && GetTickCount() - g_key_at > 150) {
        uint32_t out[21 + 11]; // the function fills 0x54 bytes
        for (int i = 0; i < 4; i++) {
            memset(out, 0, sizeof out);
            uint32_t v = *((uint32_t *(*)(void *, uint32_t *, uint32_t))RVA(0x2b0b80))(self, out, i);
            b |= v & (BTN_A | BTN_B | BTN_X | BTN_Y | BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_LB | BTN_RB | BTN_LT | BTN_RT);
            if (v & 8) b |= NAV_START;
            if (v & 4) b |= NAV_VIEW;
        }
        if (b) g_pad_last = true;
    }
    *sticks = st;
    return b;
}
bool input_idle() {
    uint32_t st;
    return !input_pads(&st) && !st && !g_down_count;
}

static SHORT(WINAPI *orig_KeyState)(int);
static SHORT WINAPI hk_KeyState(int k) { return blocking() ? 0 : orig_KeyState(k); }

static WNDPROC orig_WndProc;
static LRESULT CALLBACK hk_WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYUP || m == WM_SYSKEYUP) {
        if (g_down[w & 255]) { g_down[w & 255] = 0; InterlockedDecrement(&g_down_count); g_key_at = GetTickCount(); }
    } else if (m == WM_KILLFOCUS) {
        memset(g_down, 0, sizeof g_down);
        g_down_count = 0;
    } else if (m == WM_KEYDOWN) {
        if (!g_down[w & 255]) { g_down[w & 255] = 1; InterlockedIncrement(&g_down_count); }
        g_key_at = GetTickCount();
        g_pad_last = false;
        if (!g_broken && menu_visible()) {
            BYTE ks[256];
            wchar_t t[5] = {};
            // flag 4: look the character up without disturbing the keyboard's state (accents typed in two steps)
            int n = GetKeyboardState(ks) ? ToUnicode((UINT)w, (UINT)(l >> 16 & 0x1ff), ks, t, 4, 4) : 0;
            menu_key((int)w, n == 1 && t[0] >= 32 && t[0] != 127 ? t[0] : 0, l >> 30 & 1);
        }
    } else if (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) {
        static LPARAM at;
        bool moved = m != WM_MOUSEMOVE || l != at; // Windows repeats moves without movement
        at = l;
        RECT r;
        if (moved && !g_broken && menu_visible() && GetClientRect(h, &r) && r.right > 0 && r.bottom > 0) {
            g_pad_last = false;
            menu_mouse((short)LOWORD(l) * 1920.f / r.right, (short)HIWORD(l) * 1080.f / r.bottom,
                       m == WM_LBUTTONDOWN ? MOUSE_DOWN : m == WM_RBUTTONDOWN ? MOUSE_RIGHT : MOUSE_MOVE);
        }
    }
    if (blocking() && (m == WM_KEYDOWN || m == WM_CHAR || (m >= WM_LBUTTONDOWN && m <= WM_MOUSELAST))) return 0;
    return CallWindowProcW(orig_WndProc, h, m, w, l);
}

// The game's only call of Present is in a virtual function of its renderer. That one is replaced instead of Present itself:
// Steam's overlay and other mods all change Present, and one more in that chain made Steam's overlay call itself forever.
static bool (*orig_GamePresent)(uint8_t *, uint32_t);
static bool hk_GamePresent(uint8_t *self, uint32_t flags) {
    IDXGISwapChain *sc = *(IDXGISwapChain **)(self + 0x10);
    DXGI_SWAP_CHAIN_DESC d;
    if (sc && !orig_WndProc && SUCCEEDED(sc->GetDesc(&d)) && d.OutputWindow) {
        orig_WndProc = (WNDPROC)GetWindowLongPtrW(d.OutputWindow, GWLP_WNDPROC);
        SetWindowLongPtrW(d.OutputWindow, GWLP_WNDPROC, (LONG_PTR)hk_WndProc);
    }
    if (sc && !(flags & DXGI_PRESENT_TEST)) present(sc);
    return orig_GamePresent(self, flags);
}

// --- set-up --------------------------------------------------------------------------------------
static void swap_ptr(void **slot, void *v) {
    DWORD old;
    VirtualProtect(slot, 8, PAGE_READWRITE, &old);
    InterlockedExchangePointer(slot, v);
    VirtualProtect(slot, 8, old, &old);
}

static bool hook_present() {
    static const uint8_t code[] = {0x48, 0x8b, 0x4f, 0x10, 0x44, 0x8b, 0xc3, 0x8b, 0x57, 0x30, 0x48, 0x8b, 0x01, 0xff, 0x50, 0x40}; // Present([rdi+10h], [rdi+30h], ebx)
    void **slot = (void **)RVA(0x1c3fa68);
    if (*slot != (void *)RVA(0x6a1b80) || memcmp(RVA(0x6a1baf), code, sizeof code)) { logf("menu overlay: the game's Present call is not where it should be"); return false; }
    orig_GamePresent = (decltype(orig_GamePresent))*slot; // set first: another thread may call straight away
    swap_ptr(slot, (void *)hk_GamePresent);
    return true;
}

bool overlay_install() { // on the mod's own thread
    static const uint8_t rd[] = {0x80, 0xb9, 0xe4, 0x02, 0x00, 0x00, 0x00, 0x4c, 0x8b, 0xc9};
    // Championship checks the input function's original bytes and replaces the same import entries without looking
    // who is there, so it goes first. It is done once that function starts with its jump.
    wchar_t p[MAX_PATH] = L"";
    HMODULE other = GetModuleHandleW(L"xinput1_3.dll");
    if (other) GetModuleFileNameW(other, p, MAX_PATH);
    if (!_wcsnicmp(p, g_dir, wcslen(g_dir)))
        for (int i = 0; i < 1000 && *RVA(0x2b0b80) != 0xE9; i++) Sleep(10);
    Sleep(1000); // the DRM fills the import table about now, too
    g_can_read = *RVA(0x2b0b80) == 0xE9 || !memcmp(RVA(0x2b0b80), rd, sizeof rd);
    void **gs = (void **)RVA(0x782a60), **ks = (void **)RVA(0x7827a0);
    if (!*gs || !*ks) return false;
    orig_GetState = (decltype(orig_GetState))*gs;
    orig_KeyState = (decltype(orig_KeyState))*ks;
    if (!hook_present()) return false;
    swap_ptr(gs, (void *)hk_GetState);
    swap_ptr(ks, (void *)hk_KeyState);
    g_broken = false;
    return true;
}
