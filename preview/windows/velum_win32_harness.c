/* On-screen Win32 harness for the previewer.
 *
 * The Windows counterpart of preview/android/velum_android_harness.c: a real Vulkan swapchain
 * through preview/vk_window_host.c, the same scenario tree, the same six themes and the same
 * shared host demo (preview/demo_host.c). It is a host, not the library: mouse events go through
 * the public pointer API and XInput through the public gamepad API, so the library's hit zones,
 * truth table and focus ownership are what the window exercises.
 *
 * Controls: click a row/control; click outside the panel to close; with the menu closed a click
 * cycles to the next theme and opens again; Esc closes the menu; XInput pad 0 maps by position
 * (A confirm, B back, X reset, Y details, LB/RB category, LT/RT page, Start menu, D-pad/left
 * stick navigation). The window close button quits.
 *
 * Building needs the Vulkan SDK headers (set VULKAN_SDK); the library DLL itself does not.
 *   python tools\build_windows.py --harness --freetype C:\deps\freetype
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velum.h"
#include "scenarios.h"
#include "demo_host.h"
#include "frame.h"
#include "vk_window_host.h"

#define WIN_W 1600
#define WIN_H 900
#define TAG "velumharness"

static const velum_theme_preset_t k_themes[6] = {
    VELUM_THEME_CONSOLE_OBSIDIAN, VELUM_THEME_HORIZON_SLATE, VELUM_THEME_PARCHMENT,
    VELUM_THEME_BLACKOUT, VELUM_THEME_GUNMETAL, VELUM_THEME_PHOSPHOR
};
static const char *const k_names[6] = {
    "obsidian", "slate", "parchment", "blackout", "gunmetal", "phosphor"
};

static const velum_api_t *g_api;
static velum_context_t *g_ui;
static vwh_host *g_vk;
static velum_demo_t g_demo;
static HWND g_hwnd;
static int g_w, g_h;
static int g_theme;
static int g_pressed;          /* a pointer press is open */
static uint8_t *g_game;        /* the frozen game frame, uploaded by the swapchain host */

static int64_t now_ns(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&c);
    return (int64_t)((double)c.QuadPart * 1e9 / (double)freq.QuadPart);
}

static void sleep_ms(int ms) { Sleep((DWORD)ms); }

/* ---------------------------------------------------------------------------------------------
 * Library plumbing
 * ------------------------------------------------------------------------------------------- */

static void demo_on_action(void *user, const char *item_id) {
    /* The controller test is host chrome, not part of the cheat model. */
    if (item_id && !strcmp(item_id, "pad_test")) {
        if (g_ui) g_api->open_gamepad_test(g_ui, now_ns());
        return;
    }
    velum_demo_on_action(user, item_id);
}

static void demo_on_change(void *user, const char *item_id, velum_value_t value) {
    velum_demo_on_change(user, item_id, value);
}

static void teardown(void) {
    if (g_ui) { g_api->destroy(g_ui); g_ui = NULL; }
    g_demo.api = NULL;
    g_demo.ctx = NULL;
    if (g_vk) { vwh_destroy(g_vk); g_vk = NULL; }
}

static void send_pointer(velum_pointer_kind_t kind, float x, float y, float dy) {
    if (!g_ui) return;
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    p.kind = kind;
    p.x = x;
    p.y = y;
    p.scroll_dy = dy;
    g_api->submit_pointer(g_ui, &p, now_ns());
}

/* The menu opens from a pointer or from the pad's Menu key: announce a pointer so the gamepad's
 * focus cursor is not drawn before the first real input. A move with no press is inert. */
static void note_pointer_input(void) {
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    p.kind = VELUM_POINTER_MOVE;
    p.x = 0.0f;
    p.y = 0.0f;
    g_api->submit_pointer(g_ui, &p, now_ns());
}

static void cycle_theme(void) {
    if (!g_ui) return;
    g_theme = (g_theme + 1) % 6;
    velum_theme_t t;
    g_api->theme_preset(&t, k_themes[g_theme]);
    g_api->set_theme(g_ui, &t);
    printf("%s: theme=%s\n", TAG, k_names[g_theme]);
    fflush(stdout);
}

static int setup(int w, int h) {
    teardown();
    if (w <= 0 || h <= 0) return 0;
    g_w = w; g_h = h;

    const int gw = 1280, gh = 720;
    if (!g_game) {
        g_game = (uint8_t *)malloc((size_t)gw * gh * 4);
        if (!g_game) return 0;
        velum_preview_frame(g_game, gw, gh, VELUM_PREVIEW_SCENE_DEFAULT);
    }

    vwh_native native;
    native.window = (void *)g_hwnd;
    native.instance = (void *)GetModuleHandleA(NULL);
    g_vk = vwh_create(&native, w, h, g_game, gw, gh);
    if (!g_vk) { fprintf(stderr, "%s: swapchain host creation failed at %dx%d\n", TAG, w, h); return 0; }

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_VULKAN;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = k_themes[g_theme];
    cfg.on_action = demo_on_action;
    cfg.on_change = demo_on_change;
    cfg.user = &g_demo;
    cfg.locale = "zh-Hans";
    cfg.user_scale = 0.0f;
    vwh_fill_config(g_vk, &cfg);

    g_api = velum_get_api(VELUM_API_VERSION);
    g_ui = g_api->create(&cfg);
    if (!g_ui) { fprintf(stderr, "%s: context creation failed\n", TAG); teardown(); return 0; }
    g_demo.api = g_api;
    g_demo.ctx = g_ui;
    g_api->set_schema(g_ui, &velum_scenario_schema);
    g_api->open(g_ui, now_ns());
    note_pointer_input();
    vwh_size(g_vk, &g_w, &g_h);
    g_pressed = 0;
    printf("%s: setup %dx%d theme=%s\n", TAG, g_w, g_h, k_names[g_theme]);
    fflush(stdout);
    return 1;
}

static void draw(int64_t now) {
    if (!g_vk || !g_ui) return;
    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width = (uint32_t)g_w;
    f.height = (uint32_t)g_h;
    /* 320 = 2x, the same density the macOS and Android harnesses use, so the menu reads like
     * the tablet layouts regardless of the monitor's DPI. */
    f.dpi = 320.0f;
    f.target_is_srgb = 1;
    f.backdrop_uv_rect[0] = 0.0f; f.backdrop_uv_rect[1] = 0.0f;
    f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
    f.backdrop_revision = 1;
    if (!vwh_begin_frame(g_vk, &f)) return;
    g_api->render(g_ui, now, &f);
    (void)vwh_end_frame(g_vk);
}

/* ---------------------------------------------------------------------------------------------
 * XInput: the same position mapping the Android harness uses for its key codes.
 * ------------------------------------------------------------------------------------------- */

static uint32_t pad_buttons(WORD w, BYTE lt, BYTE rt) {
    uint32_t b = 0;
    if (w & XINPUT_GAMEPAD_DPAD_UP) b |= VELUM_BTN_UP;
    if (w & XINPUT_GAMEPAD_DPAD_DOWN) b |= VELUM_BTN_DOWN;
    if (w & XINPUT_GAMEPAD_DPAD_LEFT) b |= VELUM_BTN_LEFT;
    if (w & XINPUT_GAMEPAD_DPAD_RIGHT) b |= VELUM_BTN_RIGHT;
    if (w & XINPUT_GAMEPAD_A) b |= VELUM_BTN_A;
    if (w & XINPUT_GAMEPAD_B) b |= VELUM_BTN_B;
    if (w & XINPUT_GAMEPAD_X) b |= VELUM_BTN_X;
    if (w & XINPUT_GAMEPAD_Y) b |= VELUM_BTN_Y;
    if (w & XINPUT_GAMEPAD_LEFT_SHOULDER) b |= VELUM_BTN_L1;
    if (w & XINPUT_GAMEPAD_RIGHT_SHOULDER) b |= VELUM_BTN_R1;
    if (w & XINPUT_GAMEPAD_LEFT_THUMB) b |= VELUM_BTN_L3;
    if (w & XINPUT_GAMEPAD_RIGHT_THUMB) b |= VELUM_BTN_R3;
    if (w & XINPUT_GAMEPAD_START) b |= VELUM_BTN_MENU;
    if (w & XINPUT_GAMEPAD_BACK) b |= VELUM_BTN_SELECT;
    if (lt > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) b |= VELUM_BTN_L2;
    if (rt > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) b |= VELUM_BTN_R2;
    return b;
}

static float axis_short(SHORT v) {
    float f = (float)v / 32767.0f;
    if (f < -1.0f) f = -1.0f;
    if (f > 1.0f) f = 1.0f;
    return f;
}

static void poll_pad(void) {
    if (!g_ui) return;
    XINPUT_STATE xs;
    memset(&xs, 0, sizeof xs);
    if (XInputGetState(0, &xs) != ERROR_SUCCESS) return;
    const XINPUT_GAMEPAD *g = &xs.Gamepad;
    velum_gamepad_t gp;
    VELUM_INIT_STRUCT(&gp);
    gp.buttons = pad_buttons(g->wButtons, g->bLeftTrigger, g->bRightTrigger);
    gp.lx = axis_short(g->sThumbLX);
    gp.ly = -axis_short(g->sThumbLY);          /* the API's y is down positive */
    gp.rx = axis_short(g->sThumbRX);
    gp.ry = -axis_short(g->sThumbRY);
    gp.lt = (float)g->bLeftTrigger / 255.0f;
    gp.rt = (float)g->bRightTrigger / 255.0f;
    g_api->submit_gamepad(g_ui, &gp, now_ns());
}

/* ---------------------------------------------------------------------------------------------
 * Window
 * ------------------------------------------------------------------------------------------- */

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED && g_ui && LOWORD(lp) > 0 && HIWORD(lp) > 0 &&
                (LOWORD(lp) != g_w || HIWORD(lp) != g_h))
                setup(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_LBUTTONDOWN:
            if (g_ui && g_api->lifecycle(g_ui) == VELUM_STATE_CLOSED) return 0;
            send_pointer(VELUM_POINTER_DOWN, (float)(short)LOWORD(lp), (float)(short)HIWORD(lp), 0.0f);
            g_pressed = 1;
            SetCapture(hwnd);
            return 0;
        case WM_MOUSEMOVE:
            if (g_pressed)
                send_pointer(VELUM_POINTER_MOVE, (float)(short)LOWORD(lp),
                             (float)(short)HIWORD(lp), 0.0f);
            return 0;
        case WM_LBUTTONUP: {
            float x = (float)(short)LOWORD(lp), y = (float)(short)HIWORD(lp);
            if (g_pressed) {
                send_pointer(VELUM_POINTER_UP, x, y, 0.0f);
                g_pressed = 0;
                ReleaseCapture();
            } else if (g_ui && g_api->lifecycle(g_ui) == VELUM_STATE_CLOSED) {
                cycle_theme();
                g_api->open(g_ui, now_ns());
                note_pointer_input();
            }
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (g_ui) {
                /* A notch is 48 dp: about one row. Windows' positive delta is away from the
                 * user, which is content up, while the API's positive dy is content down. */
                float dy = -(float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA * 48.0f;
                send_pointer(VELUM_POINTER_SCROLL, 0.0f, 0.0f, dy);
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE && g_ui) {
                if (g_api->lifecycle(g_ui) == VELUM_STATE_CLOSED) PostQuitMessage(0);
                else g_api->request_close(g_ui, now_ns());
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

int main(void) {
    SetProcessDPIAware();
    velum_scenario_zh = 1;
    velum_scenario_build();
    g_api = velum_get_api(VELUM_API_VERSION);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = (HINSTANCE)GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "VelumHarness";
    if (!RegisterClassA(&wc)) return 1;

    RECT r = { 0, 0, WIN_W, WIN_H };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = CreateWindowExA(0, "VelumHarness", "VelumUI harness", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, wc.hInstance, NULL);
    if (!g_hwnd) return 1;
    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);

    RECT cr;
    GetClientRect(g_hwnd, &cr);
    setup(cr.right - cr.left, cr.bottom - cr.top);

    int64_t next = now_ns();
    int running = 1;
    while (running) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { running = 0; break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!running) break;
        if (!g_ui) { sleep_ms(16); continue; }

        int64_t now = now_ns();
        if (now < next) {
            sleep_ms((int)((next - now) / 1000000ll) + 1);
            continue;
        }
        next = now + 16666666ll;
        poll_pad();
        if (g_api->lifecycle(g_ui) == VELUM_STATE_CLOSED) {
            /* The last frame is the closed look. Keep draining input so a pad Menu press or a
             * click reopens the menu; do not present over it. */
            (void)g_api->want_frame(g_ui, now);
            continue;
        }
        if (g_api->want_frame(g_ui, now)) draw(now);
    }
    teardown();
    free(g_game);
    return 0;
}