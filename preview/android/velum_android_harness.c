/* On-screen Android harness for the previewer.
 *
 * NativeActivity + the shared Vulkan host: the menu is rendered by the real Vulkan backend into
 * an offscreen target, read back, and presented through ANativeWindow. This is a host, not part
 * of the library: input goes through the public pointer API, so the library's own hit zones,
 * outside-tap close and scroll drags are what the device exercises.
 *
 * Controls: tap a row/control to operate it; tap outside the panel to close; with the menu closed,
 * a tap cycles to the next theme and opens again; Back exits. */
#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android/keycodes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "velum.h"
#include "../scenarios.h"
#include "../vk_host.h"

#define TAG "velumharness"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)

static const velum_theme_preset_t k_themes[6] = {
    VELUM_THEME_CONSOLE_OBSIDIAN, VELUM_THEME_HORIZON_SLATE, VELUM_THEME_PARCHMENT,
    VELUM_THEME_BLACKOUT, VELUM_THEME_GUNMETAL, VELUM_THEME_PHOSPHOR
};
static const char *const k_names[6] = {
    "obsidian", "slate", "parchment", "blackout", "gunmetal", "phosphor"
};

static struct android_app *g_app;
static const velum_api_t *g_api;
static velum_context_t *g_ui;
static vk_host *g_vk;
static uint8_t *g_frame;      /* readback, B8G8R8A8 */
static uint8_t *g_closed;     /* the frozen frame shown while the menu is closed */
static int g_w, g_h;
static int g_theme;
static int g_pressed;
static int g_closed_shown;

static int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

static void make_game_frame(uint8_t *px, int w, int h) {
    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);
            float sky = powf(v, 1.35f);
            float r = 14.0f + 150.0f * sky * sky;
            float g = 26.0f + 96.0f * sky * sky;
            float b = 46.0f + 40.0f * (1.0f - sky);
            float dx = (u - 0.68f) * 1.7f, dy = (v - 0.52f) * 1.1f;
            float d = sqrtf(dx * dx + dy * dy);
            float glow = expf(-d * d * 26.0f);
            r += 210.0f * glow; g += 150.0f * glow; b += 70.0f * glow;
            float ridge = 0.50f + 0.055f * sinf(u * 9.0f + 0.7f) + 0.028f * sinf(u * 23.0f + 2.1f);
            if (v > ridge) {
                float depth = (v - ridge) * 3.4f;
                float shade = 0.42f + 0.30f * depth;
                r = 10.0f + 26.0f * shade; g = 18.0f + 34.0f * shade; b = 30.0f + 46.0f * shade;
            }
            float ridge2 = 0.62f + 0.045f * sinf(u * 6.0f + 3.4f);
            if (v > ridge2) {
                float depth = (v - ridge2) * 4.0f;
                r = 8.0f + 12.0f * depth; g = 13.0f + 15.0f * depth; b = 22.0f + 18.0f * depth;
            }
            if (v > 0.70f) {
                float fy = (v - 0.70f) / 0.30f;
                float z = 1.0f / (fy + 0.06f);
                float gx = fabsf(fmodf(u * 26.0f * z, 1.0f) - 0.5f);
                float gz = fabsf(fmodf(z * 6.0f, 1.0f) - 0.5f);
                float line = fminf(gx, gz);
                float lum = 1.0f - fminf(line / 0.045f, 1.0f);
                r += 90.0f * lum * (0.3f + 0.7f * (1.0f - fy));
                g += 190.0f * lum * (0.3f + 0.7f * (1.0f - fy));
                b += 210.0f * lum * (0.3f + 0.7f * (1.0f - fy));
            }
            for (int k = 0; k < 2; ++k) {
                float bx = k ? 0.80f : 0.20f, by = k ? 0.60f : 0.44f;
                if (fabsf(u - bx) < 0.085f && fabsf(v - by) < 0.16f) {
                    float t = (v - (by - 0.16f)) / 0.32f;
                    r = k ? 200.0f - 90.0f * t : 40.0f + 40.0f * t;
                    g = k ? 90.0f + 40.0f * t : 180.0f - 60.0f * t;
                    b = k ? 60.0f + 30.0f * t : 210.0f - 40.0f * t;
                }
            }
            uint8_t *p = px + ((size_t)y * w + x) * 4;
            p[0] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
            p[1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            p[2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
            p[3] = 255;
        }
    }
}

/* Fill the window with the frozen frame, aspect-cover, so a closed menu shows a plausible game
 * frame instead of the last menu pixels. */
static void build_closed_frame(const uint8_t *game, int gw, int gh) {
    if (g_closed) free(g_closed);
    g_closed = (uint8_t *)malloc((size_t)g_w * g_h * 4);
    if (!g_closed) return;
    float sx = (float)g_w / (float)gw, sy = (float)g_h / (float)gh;
    float s = sx > sy ? sx : sy;
    for (int y = 0; y < g_h; ++y) {
        int gy = (int)((y - (g_h - gh * s) * 0.5f) / s);
        if (gy < 0) gy = 0;
        if (gy >= gh) gy = gh - 1;
        const uint8_t *row = game + (size_t)gy * gw * 4;
        uint8_t *d = g_closed + (size_t)y * g_w * 4;
        for (int x = 0; x < g_w; ++x) {
            int gx = (int)((x - (g_w - gw * s) * 0.5f) / s);
            if (gx < 0) gx = 0;
            if (gx >= gw) gx = gw - 1;
            const uint8_t *p = row + gx * 4;
            d[x * 4 + 0] = p[2];   /* RGBA source -> BGRA target */
            d[x * 4 + 1] = p[1];
            d[x * 4 + 2] = p[0];
            d[x * 4 + 3] = 255;
        }
    }
}

static void present(const uint8_t *bgra) {
    if (!g_app || !g_app->window || !bgra) return;
    ANativeWindow_setBuffersGeometry(g_app->window, g_w, g_h, WINDOW_FORMAT_RGBA_8888);
    ANativeWindow_Buffer buf;
    if (ANativeWindow_lock(g_app->window, &buf, NULL) != 0) return;
    int w = buf.width < g_w ? buf.width : g_w;
    int h = buf.height < g_h ? buf.height : g_h;
    for (int y = 0; y < h; ++y) {
        const uint8_t *s = bgra + (size_t)y * (size_t)g_w * 4;
        uint8_t *d = (uint8_t *)buf.bits + (size_t)y * (size_t)buf.stride * 4;
        for (int x = 0; x < w; ++x) {
            d[x * 4 + 0] = s[x * 4 + 2];
            d[x * 4 + 1] = s[x * 4 + 1];
            d[x * 4 + 2] = s[x * 4 + 0];
            d[x * 4 + 3] = 255;
        }
    }
    ANativeWindow_unlockAndPost(g_app->window);
}

static void teardown(void) {
    if (g_ui) { g_api->destroy(g_ui); g_ui = NULL; }
    if (g_vk) { vk_host_destroy(g_vk); g_vk = NULL; }
    free(g_frame); g_frame = NULL;
    free(g_closed); g_closed = NULL;
}

static int setup(int w, int h) {
    teardown();
    if (w <= 0 || h <= 0) return 0;
    g_w = w; g_h = h;

    const int gw = 1280, gh = 720;
    uint8_t *game = (uint8_t *)malloc((size_t)gw * gh * 4);
    if (!game) return 0;
    make_game_frame(game, gw, gh);
    build_closed_frame(game, gw, gh);
    g_vk = vk_host_create(w, h, 1, 1, game, gw, gh);
    free(game);
    if (!g_vk) { LOGI("vk_host_create failed at %dx%d", w, h); return 0; }

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_VULKAN;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = k_themes[g_theme];
    cfg.locale = "zh-Hans";
    cfg.user_scale = 0.0f;
    VELUM_INIT_STRUCT(&cfg.strings);
    vk_host_fill_config(g_vk, &cfg);

    g_api = velum_get_api(VELUM_API_VERSION);
    g_ui = g_api->create(&cfg);
    if (!g_ui) { LOGI("create failed"); teardown(); return 0; }
    g_api->set_schema(g_ui, &velum_scenario_schema);
    g_api->open(g_ui, now_ns());
    g_frame = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    if (!g_frame) { teardown(); return 0; }
    g_pressed = 0;
    g_closed_shown = 0;
    LOGI("setup %dx%d theme=%s", w, h, k_names[g_theme]);
    return 1;
}

static void draw(int64_t now) {
    if (!g_vk || !g_ui) return;
    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width = (uint32_t)g_w;
    f.height = (uint32_t)g_h;
    f.dpi = 320.0f;
    f.target_is_srgb = 1;
    f.backdrop_uv_rect[0] = 0.0f; f.backdrop_uv_rect[1] = 0.0f;
    f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
    f.backdrop_revision = 1;
    if (!vk_host_begin_frame(g_vk, &f)) return;
    g_api->render(g_ui, now, &f);
    if (!vk_host_end_frame(g_vk, g_frame)) return;
    present(g_frame);
}

static void cycle_theme(void) {
    g_theme = (g_theme + 1) % 6;
    velum_theme_t t;
    g_api->theme_preset(&t, k_themes[g_theme]);
    g_api->set_theme(g_ui, &t);
    LOGI("theme=%s", k_names[g_theme]);
}

static void send_pointer(velum_pointer_kind_t kind, float x, float y) {
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    p.kind = kind;
    p.x = x;
    p.y = y;
    g_api->submit_pointer(g_ui, &p, now_ns());
}

static void on_cmd(struct android_app *app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window) {
                ANativeActivity_setWindowFlags(app->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
                setup(ANativeWindow_getWidth(app->window), ANativeWindow_getHeight(app->window));
            }
            break;
        case APP_CMD_TERM_WINDOW:
            teardown();
            break;
        case APP_CMD_WINDOW_RESIZED:
            if (app->window)
                setup(ANativeWindow_getWidth(app->window), ANativeWindow_getHeight(app->window));
            break;
        default:
            break;
    }
}

static int32_t on_input(struct android_app *app, AInputEvent *e) {
    int32_t type = AInputEvent_getType(e);
    if (type == AINPUT_EVENT_TYPE_KEY) {
        if (AKeyEvent_getAction(e) == AKEY_EVENT_ACTION_UP &&
            AKeyEvent_getKeyCode(e) == AKEYCODE_BACK)
            ANativeActivity_finish(app->activity);
        return 1;
    }
    if (type != AINPUT_EVENT_TYPE_MOTION || !g_ui) return 1;

    int32_t action = AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK;
    float x = AMotionEvent_getX(e, 0);
    float y = AMotionEvent_getY(e, 0);
    velum_lifecycle_t st = g_api->lifecycle(g_ui);

    if (st == VELUM_STATE_CLOSED) {
        if (action == AMOTION_EVENT_ACTION_UP) {
            cycle_theme();
            g_api->open(g_ui, now_ns());
        }
        return 1;
    }
    if (st == VELUM_STATE_CLOSING_WAIT_RELEASE) return 1;

    switch (action) {
        case AMOTION_EVENT_ACTION_DOWN:
            send_pointer(VELUM_POINTER_DOWN, x, y);
            g_pressed = 1;
            break;
        case AMOTION_EVENT_ACTION_MOVE:
            if (g_pressed) send_pointer(VELUM_POINTER_MOVE, x, y);
            break;
        case AMOTION_EVENT_ACTION_UP:
            if (g_pressed) send_pointer(VELUM_POINTER_UP, x, y);
            g_pressed = 0;
            break;
        case AMOTION_EVENT_ACTION_CANCEL:
            if (g_pressed) send_pointer(VELUM_POINTER_UP, -1000.0f, -1000.0f);
            g_pressed = 0;
            break;
        default:
            break;
    }
    return 1;
}

void android_main(struct android_app *app) {
    g_app = app;
    velum_scenario_zh = 1;
    velum_scenario_build();
    app->onAppCmd = on_cmd;
    app->onInputEvent = on_input;
    LOGI("android harness start");

    while (!app->destroyRequested) {
        velum_lifecycle_t st = g_ui ? g_api->lifecycle(g_ui) : VELUM_STATE_CLOSED;
        int timeout = (st == VELUM_STATE_CLOSED) ? -1 : 16;
        int events;
        struct android_poll_source *source;
        int r = ALooper_pollOnce(timeout, NULL, &events, (void **)&source);
        if (r >= 0 && source) source->process(app, source);
        if (!g_ui) continue;

        st = g_api->lifecycle(g_ui);
        int64_t now = now_ns();
        if (st == VELUM_STATE_CLOSED) {
            if (!g_closed_shown) { present(g_closed); g_closed_shown = 1; }
            continue;
        }
        g_closed_shown = 0;
        if (g_api->want_frame(g_ui, now)) draw(now);
    }
    teardown();
}
