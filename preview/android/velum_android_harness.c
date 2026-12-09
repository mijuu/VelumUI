/* On-screen Android harness for the previewer.
 *
 * NativeActivity + a real Vulkan swapchain: the menu is rendered by the Vulkan backend straight
 * into an acquired swapchain image and presented, exactly as a shipping host does. This is a
 * host, not part of the library: input goes through the public pointer/gamepad API, so the
 * library's own hit zones, outside-tap close, scroll drags and pad truth table are what the
 * device exercises. The cheat-file demo is host-side too (preview/demo_host.c, shared with the
 * macOS previewer): importing swaps the page, and every change keeps the file's badge honest.
 *
 * Controls: tap a row/control to operate it; tap outside the panel to close; with the menu closed,
 * a tap cycles to the next theme and opens again; Back exits. A gamepad maps by position (A =
 * confirm, B = back, X = reset, Y = details, L1/R1 = category, L2/R2 = page, Start = menu,
 * D-pad/left stick = navigation). */
#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android/keycodes.h>
#include <android/input.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "velum.h"
#include "../scenarios.h"
#include "../demo_host.h"
#include "../frame.h"
#include "../vk_window_host.h"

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
static vwh_host *g_vk;
static int g_w, g_h;
static int g_theme;
static int g_pressed;
static velum_demo_t g_demo;         /* the shared host model: cheat actions and change reporting */

/* The pad is a snapshot, not an event stream: hold the whole state and submit it on every input. */
static uint32_t g_pad_buttons;      /* VELUM_BTN_* bits from key events */
static float g_hat_x, g_hat_y;      /* D-pad reported as a hat axis */
static float g_lx, g_ly, g_rx, g_ry, g_lt, g_rt;

static void on_closed(void *user);
static void note_pointer_input(void);

static int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

static void teardown(void) {
    if (g_ui) { g_api->destroy(g_ui); g_ui = NULL; }
    g_demo.api = NULL;
    g_demo.ctx = NULL;
    if (g_vk) { vwh_destroy(g_vk); g_vk = NULL; }
}

static void demo_on_action(void *user, const char *item_id) {
    /* The controller test is host chrome, not part of the cheat model: the row's action opens
     * the read-only surface. */
    if (item_id && !strcmp(item_id, "pad_test")) {
        if (g_ui) g_api->open_gamepad_test(g_ui, now_ns());
        return;
    }
    velum_demo_on_action(user, item_id);
}

static void demo_on_change(void *user, const char *item_id, velum_value_t value) {
    velum_demo_on_change(user, item_id, value);
}

static int setup(int w, int h) {
    teardown();
    if (w <= 0 || h <= 0) return 0;
    g_w = w; g_h = h;

    const int gw = 1280, gh = 720;
    uint8_t *game = (uint8_t *)malloc((size_t)gw * gh * 4);
    if (!game) return 0;
    velum_preview_frame(game, gw, gh, VELUM_PREVIEW_SCENE_DEFAULT);
    vwh_native native = { g_app->window, NULL };
    g_vk = vwh_create(&native, w, h, game, gw, gh);
    free(game);
    if (!g_vk) { LOGI("vwh_create failed at %dx%d", w, h); return 0; }

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_VULKAN;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = k_themes[g_theme];
    cfg.on_closed = on_closed;
    cfg.on_action = demo_on_action;
    cfg.on_change = demo_on_change;
    cfg.user = &g_demo;
    cfg.locale = "zh-Hans";
    cfg.user_scale = 0.0f;
    vwh_fill_config(g_vk, &cfg);

    g_api = velum_get_api(VELUM_API_VERSION);
    g_ui = g_api->create(&cfg);
    if (!g_ui) { LOGI("create failed"); teardown(); return 0; }
    g_demo.api = g_api;
    g_demo.ctx = g_ui;
    g_api->set_schema(g_ui, &velum_scenario_schema);
    g_api->open(g_ui, now_ns());
    note_pointer_input();
    vwh_size(g_vk, &g_w, &g_h);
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
    if (!vwh_begin_frame(g_vk, &f)) return;
    g_api->render(g_ui, now, &f);
    (void)vwh_end_frame(g_vk);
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

/* The menu opens from a pointer here (or from the pad's Menu key): announce that a pointer drove
 * it, so the gamepad's focus cursor is not drawn before the first real input. A MOVE with no press
 * held is inert beyond carrying the input source; the point itself does not matter. Any gamepad
 * press takes the cursor back on its own. */
static void note_pointer_input(void) {
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    p.kind = VELUM_POINTER_MOVE;
    p.x = 0.0f;
    p.y = 0.0f;
    g_api->submit_pointer(g_ui, &p, now_ns());
}

/* One button bit for a gamepad key; 0 for anything else. Android reports labelled A/B/X/Y, so a
 * pad laid out like an Xbox pad maps by position directly: A is confirm (bottom), B back (right),
 * X reset (left), Y details (top). */
static uint32_t key_button(int32_t code) {
    switch (code) {
        case AKEYCODE_BUTTON_A:       return VELUM_BTN_A;
        case AKEYCODE_BUTTON_B:       return VELUM_BTN_B;
        case AKEYCODE_BUTTON_X:       return VELUM_BTN_X;
        case AKEYCODE_BUTTON_Y:       return VELUM_BTN_Y;
        case AKEYCODE_BUTTON_L1:      return VELUM_BTN_L1;
        case AKEYCODE_BUTTON_R1:      return VELUM_BTN_R1;
        case AKEYCODE_BUTTON_L2:      return VELUM_BTN_L2;
        case AKEYCODE_BUTTON_R2:      return VELUM_BTN_R2;
        case AKEYCODE_BUTTON_THUMBL:  return VELUM_BTN_L3;
        case AKEYCODE_BUTTON_THUMBR:  return VELUM_BTN_R3;
        case AKEYCODE_BUTTON_START:   return VELUM_BTN_MENU;
        case AKEYCODE_MENU:           return VELUM_BTN_MENU;
        case AKEYCODE_BUTTON_SELECT:  return VELUM_BTN_SELECT;
        case AKEYCODE_DPAD_UP:        return VELUM_BTN_UP;
        case AKEYCODE_DPAD_DOWN:      return VELUM_BTN_DOWN;
        case AKEYCODE_DPAD_LEFT:      return VELUM_BTN_LEFT;
        case AKEYCODE_DPAD_RIGHT:     return VELUM_BTN_RIGHT;
        default:                      return 0;
    }
}

/* Submit the whole pad state. The library folds the left stick into the same direction bits a
 * D-pad press produces, with its own deadzone, so the host passes raw axes. */
static void submit_pad(void) {
    if (!g_ui) return;
    uint32_t buttons = g_pad_buttons;
    if (g_hat_y < -0.5f) buttons |= VELUM_BTN_UP;
    else if (g_hat_y > 0.5f) buttons |= VELUM_BTN_DOWN;
    if (g_hat_x < -0.5f) buttons |= VELUM_BTN_LEFT;
    else if (g_hat_x > 0.5f) buttons |= VELUM_BTN_RIGHT;
    if (g_lt > 0.5f) buttons |= VELUM_BTN_L2;
    if (g_rt > 0.5f) buttons |= VELUM_BTN_R2;
    velum_gamepad_t gp;
    VELUM_INIT_STRUCT(&gp);
    gp.buttons = buttons;
    gp.lx = g_lx;
    gp.ly = g_ly;
    gp.rx = g_rx;
    gp.ry = g_ry;
    gp.lt = g_lt;
    gp.rt = g_rt;
    g_api->submit_gamepad(g_ui, &gp, now_ns());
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
        int32_t code = AKeyEvent_getKeyCode(e);
        int32_t act = AKeyEvent_getAction(e);
        if (code == AKEYCODE_BACK && act == AKEY_EVENT_ACTION_UP) {
            ANativeActivity_finish(app->activity);
            return 1;
        }
        if (!g_ui) return 1;
        uint32_t bit = key_button(code);
        if (bit) {
            if (act == AKEY_EVENT_ACTION_DOWN) g_pad_buttons |= bit;
            else if (act == AKEY_EVENT_ACTION_UP) g_pad_buttons &= ~bit;
            else return 1;
            submit_pad();
        }
        return 1;
    }
    if (type != AINPUT_EVENT_TYPE_MOTION || !g_ui) return 1;

    /* A gamepad's sticks, triggers and D-pad hat arrive as joystick motion, not touch. */
    if (AInputEvent_getSource(e) & AINPUT_SOURCE_CLASS_JOYSTICK) {
        g_lx = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_X, 0);
        g_ly = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_Y, 0);
        g_rx = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_Z, 0);
        g_ry = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_RZ, 0);
        g_lt = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_LTRIGGER, 0);
        g_rt = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_RTRIGGER, 0);
        g_hat_x = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HAT_X, 0);
        g_hat_y = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HAT_Y, 0);
        submit_pad();
        return 1;
    }

    int32_t action = AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK;
    float x = AMotionEvent_getX(e, 0);
    float y = AMotionEvent_getY(e, 0);
    velum_lifecycle_t st = g_api->lifecycle(g_ui);

    if (st == VELUM_STATE_CLOSED) {
        if (action == AMOTION_EVENT_ACTION_UP) {
            cycle_theme();
            g_api->open(g_ui, now_ns());
            note_pointer_input();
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
        if (st == VELUM_STATE_CLOSED) {
            /* A closed menu still drains its queue: the pad's Menu key opens it again. Do not
             * draw - the last frame is the closed look. */
            (void)g_api->want_frame(g_ui, now);
            continue;
        }
        if (now >= next) {
            if (g_api->want_frame(g_ui, now)) draw(now);
            next = now + 16666666ll;              /* 60 Hz cadence */
        }
    }
    teardown();
}
