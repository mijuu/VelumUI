/* Android window host: a real swapchain for the preview harness.
 *
 * Unlike preview/vk_host.c (which owns an offscreen target and reads it back for snapshots),
 * this host owns a VkSurfaceKHR from the NativeActivity's ANativeWindow and presents straight
 * to the swapchain. That is the path a real host uses, and it is what makes the menu run at
 * display rate on a device: the library's frame costs well under a millisecond, while a
 * readback + window copy costs 20 ms at tablet resolution.
 *
 * The Vulkan loader is dlopen'd; this host never links libvulkan. */
#ifndef VELUM_ANDROID_WINDOW_H
#define VELUM_ANDROID_WINDOW_H

#include <stdint.h>
#include <android/native_window.h>

#include "../../include/velum.h"

typedef struct aw_host aw_host;

/* Creates the instance, surface, device and swapchain for `window`, and uploads `game_rgba`
 * (gw x gh, RGBA8, top-down) as the frozen frame. The window must stay alive. */
aw_host *aw_host_create(ANativeWindow *window, int w, int h,
                        const uint8_t *game_rgba, int gw, int gh);

/* Fills cfg->backend and cfg->be.vk. Call before velum_create(). */
void aw_host_fill_config(aw_host *h, velum_config_t *cfg);

/* The swapchain extent can be clamped by the driver; the frame must use this size. */
void aw_host_size(const aw_host *h, int *w, int *height);

/* Acquires an image, begins a command buffer and points `f` at the swapchain image. */
int aw_host_begin_frame(aw_host *h, velum_frame_t *f);

/* Ends and submits the command buffer, then presents. */
int aw_host_end_frame(aw_host *h);

void aw_host_destroy(aw_host *h);

#endif /* VELUM_ANDROID_WINDOW_H */
