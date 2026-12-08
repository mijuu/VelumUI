/* On-screen Android harness for the previewer.
 *
 * NativeActivity + a real Vulkan swapchain: the menu is rendered by the Vulkan backend straight
 * into an acquired swapchain image and presented, exactly as a shipping host does. This is a
 * host, not part of the library: input goes through the public pointer API, so the library's own
 * hit zones, outside-tap close and scroll drags are what the device exercises.
 *
 * Controls: tap a row/control to operate it; tap outside the panel to close; with the menu closed,
 * a tap cycles to the next theme and opens again; Back exits. */
#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android/keycodes.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "velum.h"
#include "../scenarios.h"
#include "../frame.h"
#include "velum_android_window.h"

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
static aw_host *g_vk;
static int g_w, g_h;
static int g_theme;
static int g_pressed;

static void on_closed(void *user);

static int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

static void teardown(void) {
    if (g_ui) { g_api->destroy(g_ui); g_ui = NULL; }
    if (g_vk) { aw_host_destroy(g_vk); g_vk = NULL; }
}

static int setup(int w, int h) {
    teardown();
    if (w <= 0 || h <= 0) return 0;
    g_w = w; g_h = h;

    const int gw = 1280, gh = 720;
    uint8_t *game = (uint8_t *)malloc((size_t)gw * gh * 4);
    if (!game) return 0;
    velum_preview_frame(game, gw, gh, VELUM_PREVIEW_SCENE_DEFAULT);
    g_vk = aw_host_create(g_app->window, w, h, game, gw, gh);
    free(game);
    if (!g_vk) { LOGI("aw_host_create failed at %dx%d", w, h); return 0; }

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_VULKAN;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = k_themes[g_theme];
    cfg.on_closed = on_closed;
    cfg.locale = "zh-Hans";
    cfg.user_scale = 0.0f;
    VELUM_INIT_STRUCT(&cfg.strings);
    aw_host_fill_config(g_vk, &cfg);

    g_api = velum_get_api(VELUM_API_VERSION);
    g_ui = g_api->create(&cfg);
    if (!g_ui) { LOGI("create failed"); teardown(); return 0; }
    g_api->set_schema(g_ui, &velum_scenario_schema);
    g_api->open(g_ui, now_ns());
    aw_host_size(g_vk, &g_w, &g_h);
    g_pressed = 0;
    LOGI("setup %dx%d theme=%s", g_w, g_h, k_names[g_theme]);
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
    if (!aw_host_begin_frame(g_vk, &f)) return;
    g_api->render(g_ui, now, &f);
    (void)aw_host_end_frame(g_vk);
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

/* Leave the way back on screen after the menu closes. A native Toast is used instead of the
 * library's toast channel: the closed menu presents no backdrop, and a newly acquired swapchain
 * image has no guaranteed game frame to load, so an in-frame toast would sit on stale pixels. */
static void on_closed(void *user) {
    (void)user;
    if (!g_app || !g_app->activity || !g_app->activity->vm || !g_app->activity->clazz) return;
    JavaVM *vm = g_app->activity->vm;
    JNIEnv *env = NULL;
    int attached = 0;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) return;
        attached = 1;
    }
    jclass cls = (*env)->FindClass(env, "android/widget/Toast");
    if (cls) {
        jmethodID make = (*env)->GetStaticMethodID(env, cls, "makeText",
            "(Landroid/content/Context;Ljava/lang/CharSequence;I)Landroid/widget/Toast;");
        jmethodID show = (*env)->GetMethodID(env, cls, "show", "()V");
        jstring msg = (*env)->NewStringUTF(env, "轻触屏幕打开菜单");
        if (make && show && msg) {
            jobject toast = (*env)->CallStaticObjectMethod(env, cls, make,
                g_app->activity->clazz, msg, 1);   /* Toast.LENGTH_LONG */
            if (toast) {
                (*env)->CallVoidMethod(env, toast, show);
                (*env)->DeleteLocalRef(env, toast);
            }
        }
        if (msg) (*env)->DeleteLocalRef(env, msg);
        (*env)->DeleteLocalRef(env, cls);
    }
    if (attached) (*vm)->DetachCurrentThread(vm);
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

    int64_t next = now_ns();
    while (!app->destroyRequested) {
        velum_lifecycle_t st = g_ui ? g_api->lifecycle(g_ui) : VELUM_STATE_CLOSED;
        int timeout;
        if (st == VELUM_STATE_CLOSED) {
            timeout = -1;                         /* last frame stays; wait for input */
        } else {
            int64_t remain = next - now_ns();
            timeout = remain <= 0 ? 0 : (int)(remain / 1000000ll) + 1;
        }
        int events;
        struct android_poll_source *source;
        int r = ALooper_pollOnce(timeout, NULL, &events, (void **)&source);
        if (r >= 0 && source) source->process(app, source);
        if (!g_ui) continue;

        st = g_api->lifecycle(g_ui);
        int64_t now = now_ns();
        if (st == VELUM_STATE_CLOSED) continue;   /* the last frame is the closed look */
        if (now >= next) {
            if (g_api->want_frame(g_ui, now)) draw(now);
            next = now + 16666666ll;              /* 60 Hz cadence */
        }
    }
    teardown();
}
