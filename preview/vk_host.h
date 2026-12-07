/* A minimal Vulkan host for the headless previewer.
 *
 * This is *not* part of the library. It exists so `make snapshot-vk` can drive the real Vulkan
 * backend through MoltenVK on a development Mac and write the same PNGs the Metal backend writes,
 * which is the whole point of the exercise: two backends, one image.
 *
 * It is therefore allowed to be the one place in this repository that owns a swapchain-less
 * device, a target image and a readback buffer. It still resolves every Vulkan entry point through
 * vkGetInstanceProcAddr out of a dlopen'd loader, because src/vk/velum_vk_abi.h is the only Vulkan
 * header here and nothing may link libvulkan.
 *
 * Strict C11; compiled into build/velum_preview only.
 */
#ifndef VELUM_PREVIEW_VK_HOST_H
#define VELUM_PREVIEW_VK_HOST_H

#include <stdint.h>

#include "../include/velum.h"

typedef struct vk_host vk_host;

/* Creates the instance, device, queue, uploads `game_rgba` (gw x gh, tightly packed RGBA8,
 * top-down) as an sRGB texture, and allocates a w x h target plus a readback buffer.
 * `srgb` selects B8G8R8A8_SRGB vs _UNORM. `want_dynamic` asks for VK_KHR_dynamic_rendering.
 * Returns NULL and prints the reason on failure. */
vk_host *vk_host_create(int w, int h, int srgb, int want_dynamic,
                        const uint8_t *game_rgba, int gw, int gh);

/* Fills cfg->backend and cfg->be.vk. Call before velum_get_api()->create(). */
void vk_host_fill_config(vk_host *vh, velum_config_t *cfg);

/* Resets the command buffer, begins it, and points the frame at this host's resources.
 * `f` must already carry width/height/dpi/safe_insets/target_is_srgb/backdrop_uv_rect. */
int vk_host_begin_frame(vk_host *vh, velum_frame_t *f);

/* Ends the command buffer, submits it, waits for the fence, and — when `out_bgra` is not NULL —
 * copies the target back into it as B8G8R8A8, ready for write_png_bgra(). */
int vk_host_end_frame(vk_host *vh, uint8_t *out_bgra);

/* 1 when the extension was enabled and the backend will therefore use vkCmdBeginRendering. */
int vk_host_has_dynamic_rendering(const vk_host *vh);

void vk_host_destroy(vk_host *vh);

#endif /* VELUM_PREVIEW_VK_HOST_H */