/* A minimal Vulkan host adapter, and a compile-checked statement of the contract.
 *
 * The library includes no Vulkan headers and links no loader: every entry point arrives through
 * the two function pointers the host passes, and every object arrives as a plain uint64_t handle.
 * That is what keeps AdrenoTools, Turnip and other custom driver namespaces working, and it means
 * this file can be dropped into an engine's own Vulkan translation unit without dragging the
 * Vulkan SDK into the build.
 *
 * It therefore declares the four Vulkan types and the one prototype it needs itself, rather than
 * including <vulkan/vulkan.h>. In a real host those declarations come from the SDK and this file
 * is a template for the three functions below; here they make the example compile with no SDK at
 * all, which is also how it is checked in CI:
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Iinclude -c examples/minimal_vk.c -o /tmp/minimal_vk.o
 *
 * What it shows, in the order a host does it:
 *   1. create the context with the device handles and both proc-addr functions,
 *   2. per frame, hand over the command buffer, the target image/view/format and the layouts,
 *   3. let the library record; it never begins or ends a render pass itself,
 *   4. read `backdrop_revision` so the blur re-runs only when the game frame changed.
 */

#include "velum_helpers.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * The only Vulkan surface this file needs. `VkInstance`/`VkDevice` are opaque handles, so an
 * engine that already includes <vulkan/vulkan.h> will see these as duplicates of the same types
 * and should delete this block.
 * ------------------------------------------------------------------------------------------- */

typedef struct VkInstance_T *VkInstance;
typedef struct VkPhysicalDevice_T *VkPhysicalDevice;
typedef struct VkDevice_T *VkDevice;
typedef struct VkQueue_T *VkQueue;
typedef struct VkCommandBuffer_T *VkCommandBuffer;
typedef void (*PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction (*PFN_vkGetInstanceProcAddr)(VkInstance, const char *);
typedef PFN_vkVoidFunction (*PFN_vkGetDeviceProcAddr)(VkDevice, const char *);

/* The two image layouts this adapter uses, spelled out because the SDK enum is not included. */
#define VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL 1000010000u
#define VK_IMAGE_LAYOUT_PRESENT_SRC_KHR          1000001002u
/* VK_FORMAT_B8G8R8A8_SRGB, the usual swapchain format on Android and desktop. */
#define VK_FORMAT_B8G8R8A8_SRGB                  50u

/* ---------------------------------------------------------------------------------------------
 * The adapter. A real host fills this from its own device; the fields are exactly the ones
 * velum_config_t and velum_frame_t ask for, so the mapping stays visible in one place.
 * ------------------------------------------------------------------------------------------- */

typedef struct vk_adapter_t {
    VkInstance instance;
    VkPhysicalDevice physical_device;
    VkDevice device;
    VkQueue queue;
    uint32_t queue_family;
    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
    PFN_vkGetDeviceProcAddr get_device_proc_addr;
    int32_t has_dynamic_rendering;

    /* Per-frame. A real host rewrites these when the swapchain image changes. */
    VkCommandBuffer cmd;
    uint64_t target_image;
    uint64_t target_view;
    uint64_t backdrop_image;
    uint64_t backdrop_view;
    uint32_t target_format;
    uint32_t target_layout;          /* what the image is in when the library is called */
    uint32_t backdrop_revision;
} vk_adapter_t;

/* ---------------------------------------------------------------------------------------------
 * The menu, as data.
 * ------------------------------------------------------------------------------------------- */

static const char *const k_modes[] = { "720p", "1080p", "1440p" };

static const velum_item_t k_items[] = {
    VELUM_SECTION("h.video", "Video"),
    VELUM_SEGMENTED("mode", "Graphics Mode", k_modes, VELUM_ARRAY_COUNT(k_modes), 1),
    VELUM_SWITCH("sr", "Super Resolution", 1),
    VELUM_SLIDER("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f),
};

static const velum_page_t k_pages[] = {
    VELUM_PAGE("graphics", "Graphics", "G", k_items, VELUM_ARRAY_COUNT(k_items)),
};

static const velum_schema_t k_schema =
    VELUM_SCHEMA("Aetherfall", "Vulkan", k_pages, VELUM_ARRAY_COUNT(k_pages));

/* ---------------------------------------------------------------------------------------------
 * 1. Create. The four handles and the two proc-addr functions are the whole backend contract;
 *    `has_dynamic_rendering` only decides which of the two internal paths the library uses, and
 *    both draw the same pixels.
 * ------------------------------------------------------------------------------------------- */

static velum_context_t *vk_adapter_create(const velum_api_t *api, const vk_adapter_t *a) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend       = VELUM_BACKEND_VULKAN;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset  = VELUM_THEME_CONSOLE_OBSIDIAN;

    cfg.be.vk.instance             = (void *)a->instance;
    cfg.be.vk.physical_device      = (void *)a->physical_device;
    cfg.be.vk.device               = (void *)a->device;
    cfg.be.vk.queue                = (void *)a->queue;
    cfg.be.vk.queue_family         = a->queue_family;
    cfg.be.vk.get_instance_proc_addr = (void *)a->get_instance_proc_addr;
    cfg.be.vk.get_device_proc_addr   = (void *)a->get_device_proc_addr;
    cfg.be.vk.has_dynamic_rendering  = a->has_dynamic_rendering;

    return api->create(&cfg);
}

/* ---------------------------------------------------------------------------------------------
 * 2. One frame. `target_layout` must be the image's real layout: the library transitions from it
 *    and leaves the image in `target_final_layout`, so a wrong value is a validation error rather
 *    than a silent corruption.
 * ------------------------------------------------------------------------------------------- */

static void vk_adapter_render(const velum_api_t *api, velum_context_t *ui, vk_adapter_t *a,
                              int64_t now) {
    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width  = 1920;
    f.height = 1080;
    f.dpi    = 96.0f;
    f.target_is_srgb    = 1;         /* the format encodes sRGB, so linear values are written */
    f.backdrop_revision = a->backdrop_revision;

    /* The game frame may be bottom-up (GLES-style). A flipped V axis is expressed here, once,
     * instead of in a shader: v0 > v1 means bottom-up. */
    f.backdrop_uv_rect[0] = 0.0f;
    f.backdrop_uv_rect[1] = 0.0f;
    f.backdrop_uv_rect[2] = 1.0f;
    f.backdrop_uv_rect[3] = 1.0f;

    f.be.vk.cmd_buffer             = (void *)a->cmd;
    f.be.vk.target_image           = a->target_image;
    f.be.vk.target_view            = a->target_view;
    f.be.vk.target_format          = a->target_format;
    f.be.vk.target_current_layout  = a->target_layout;
    f.be.vk.target_final_layout    = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    f.be.vk.backdrop_image         = a->backdrop_image;
    f.be.vk.backdrop_view          = a->backdrop_view;

    /* Nothing is inside vkCmdBeginRenderPass / vkCmdBeginRendering at this point: the library
     * opens and closes its own scope. */
    api->render(ui, now, &f);

    /* The image is now in the final layout the host asked for; record that so the next frame's
     * `target_current_layout` is honest. */
    a->target_layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
}

/* A host that freezes the game frame bumps this only when the frame actually changed; the
 * backdrop blur is cached per revision, so a static frame is blurred once. */
static void vk_adapter_set_backdrop(vk_adapter_t *a, uint64_t image, uint64_t view) {
    if (a->backdrop_image == image) return;
    a->backdrop_image = image;
    a->backdrop_view = view;
    a->backdrop_revision += 1;
}

int main(void) {
    const velum_api_t *api = velum_get_api(VELUM_API_VERSION);
    if (!api) {
        fprintf(stderr, "the library does not answer version %d\n", VELUM_API_VERSION);
        return 1;
    }

    /* A real host fills this from vkCreateInstance / vkCreateDevice, and leaves the image handles
     * to the swapchain. They are zero here because nothing is executed: this file is the adapter
     * template, and the compile check above is what CI runs. */
    vk_adapter_t adapter;
    memset(&adapter, 0, sizeof adapter);
    adapter.target_format = VK_FORMAT_B8G8R8A8_SRGB;
    adapter.target_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    velum_context_t *ui = vk_adapter_create(api, &adapter);
    if (!ui) {
        fprintf(stderr, "create() failed: the Vulkan backend could not attach "
                        "(handles nil, or a proc-addr function missing)\n");
        return 1;
    }
    api->set_schema(ui, &k_schema);

    /* The frame loop, reduced to its skeleton: the game calls this only on the frames it was
     * going to render anyway. */
    int64_t now = 1000000000ll;
    api->open(ui, now);
    for (int i = 0; i < 60; ++i) {
        now += 16000000ll;
        if (!api->want_frame(ui, now)) break;
        vk_adapter_render(api, ui, &adapter, now);
    }

    vk_adapter_set_backdrop(&adapter, 0, 0);
    api->request_close(ui, now);
    for (int i = 0; i < 40; ++i) {
        now += 16000000ll;
        if (!api->want_frame(ui, now)) continue;
        vk_adapter_render(api, ui, &adapter, now);
    }

    printf("lifecycle: %d\n", (int)api->lifecycle(ui));
    api->destroy(ui);
    return 0;
}