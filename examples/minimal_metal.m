/* A minimal Metal host: an offscreen texture, one frame, nothing else.
 *
 * This is the shortest program that proves the render contract, and it is deliberately not a
 * game: there is no window, no AppKit and no display link. The library asks for a frame, the host
 * hands it a command buffer **outside any render pass**, the library encodes itself and commits,
 * and the host waits. In a real game the same call sits in the frame you already have, between
 * the game's own passes.
 *
 *   cc -fobjc-arc -Wall -Wextra -Werror -Iinclude examples/minimal_metal.m \
 *      -Lbuild -lvelum -Wl,-rpath,@loader_path \
 *      -framework Metal -framework Foundation -framework CoreGraphics -framework CoreText \
 *      -o minimal_metal
 *   ./minimal_metal
 *
 * The library must be reachable at build/ (or wherever -L points). Objective-C appears here only
 * because Metal is an Objective-C API: this file is a host, not part of the library.
 */

#import <Metal/Metal.h>
#import <Foundation/Foundation.h>

#include "velum_helpers.h"

#include <stdio.h>

static const char *const k_modes[] = { "720p", "1080p", "1440p" };

static const velum_item_t k_items[] = {
    VELUM_SECTION("h.video", "Video"),
    VELUM_SEGMENTED("mode", "Graphics Mode", k_modes, VELUM_ARRAY_COUNT(k_modes), 1),
    VELUM_SWITCH("sr", "Super Resolution", 1),
    VELUM_SLIDER("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f),
    VELUM_NOTE("h.note", "Tip", "The panel is drawn over the frozen game frame."),
};

static const velum_page_t k_pages[] = {
    VELUM_PAGE("graphics", "Graphics", "G", k_items, VELUM_ARRAY_COUNT(k_items)),
};

static const velum_schema_t k_schema =
    VELUM_SCHEMA("Aetherfall", "Metal - offscreen", k_pages, VELUM_ARRAY_COUNT(k_pages));

static void on_action(void *user, const char *id) {
    (void)user;
    printf("  action: %s\n", id ? id : "(null)");
}

static void on_log(void *user, velum_log_level_t level, const char *message) {
    static const char *const k_name[] = { "error", "warn", "info" };
    (void)user;
    printf("  [%s] %s\n", k_name[level], message);
}

/* One frame, encoded exactly as a game would: the command buffer is created fresh (or reused from
 * a pool), the target is in a layout the library may write, and nothing is inside a render pass
 * when `render` is called. `backdrop_revision` is constant here because the "game frame" never
 * changes; a real host bumps it only when the game actually redraws. */
static void render_one_frame(const velum_api_t *api, velum_context_t *ui,
                             id<MTLCommandQueue> queue, id<MTLTexture> target,
                             id<MTLTexture> backdrop, int64_t now) {
    id<MTLCommandBuffer> cb = [queue commandBuffer];

    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width  = (uint32_t)target.width;
    f.height = (uint32_t)target.height;
    f.dpi    = 96.0f;                     /* a windowed host; a phone would report its own */
    f.target_is_srgb    = 1;              /* BGRA8Unorm_sRGB encodes the linear values */
    f.backdrop_revision = 1;
    f.backdrop_uv_rect[2] = 1.0f;
    f.backdrop_uv_rect[3] = 1.0f;
    f.be.mtl.cmd_buffer       = (__bridge void *)cb;
    f.be.mtl.target_texture   = (__bridge void *)target;
    f.be.mtl.backdrop_texture = (__bridge void *)backdrop;

    api->render(ui, now, &f);

    [cb commit];
    [cb waitUntilCompleted];
}

int main(void) {
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) {
            /* A headless machine with no Metal device is a legitimate outcome: say so and leave. */
            fprintf(stderr, "no Metal device on this machine\n");
            return 1;
        }
        id<MTLCommandQueue> queue = [device newCommandQueue];
        if (!queue) {
            fprintf(stderr, "cannot create a Metal command queue\n");
            return 1;
        }

        /* The target and the "game frame" are plain textures. A real host hands the library the
         * swapchain image and the last presented game frame instead. */
        MTLTextureDescriptor *td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB
                                         width:1920 height:1080 mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> target = [device newTextureWithDescriptor:td];

        MTLTextureDescriptor *bd = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                         width:1920 height:1080 mipmapped:NO];
        bd.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> backdrop = [device newTextureWithDescriptor:bd];

        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend       = VELUM_BACKEND_METAL;
        cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
        cfg.theme_preset  = VELUM_THEME_CONSOLE_OBSIDIAN;
        cfg.on_action     = on_action;
        cfg.on_log        = on_log;
        cfg.be.mtl.device = (__bridge void *)device;

        const velum_api_t *api = velum_get_api(VELUM_API_VERSION);
        if (!api) {
            fprintf(stderr, "the library does not answer version %d\n", VELUM_API_VERSION);
            return 1;
        }
        velum_context_t *ui = api->create(&cfg);
        if (!ui) {
            fprintf(stderr, "create() failed: the Metal backend could not attach\n");
            return 1;
        }
        api->set_schema(ui, &k_schema);

        int64_t now = 1000000000ll;
        api->open(ui, now);

        /* Drive frames until nothing wants one: that is the whole loop. A game inlines this into
         * the frame it was going to render anyway and skips presenting when it returns 0. */
        int painted = 0;
        for (int i = 0; i < 60; ++i) {
            now += 16000000ll;
            if (!api->want_frame(ui, now)) {
                if (api->lifecycle(ui) == VELUM_STATE_OPEN) break;
                continue;
            }
            render_one_frame(api, ui, queue, target, backdrop, now);
            ++painted;
        }
        printf("painted %d frame(s)\n", painted);

        /* One input round trip, so the example also shows the pad snapshot the library expects. */
        velum_gamepad_t pad;
        VELUM_INIT_STRUCT(&pad);
        pad.buttons = VELUM_BTN_DOWN;
        now += 16000000ll;
        api->submit_gamepad(ui, &pad, now);
        if (api->want_frame(ui, now)) render_one_frame(api, ui, queue, target, backdrop, now);

        api->request_close(ui, now);
        for (int i = 0; i < 40; ++i) {
            now += 16000000ll;
            if (api->want_frame(ui, now)) render_one_frame(api, ui, queue, target, backdrop, now);
        }
        printf("closed: %d\n", api->lifecycle(ui) == VELUM_STATE_CLOSED);

        api->destroy(ui);
    }
    return 0;
}