/* On-screen Vulkan window host, shared by the Android harness and the Windows harness.
 *
 * Unlike preview/vk_host.c (which owns an offscreen target and reads it back for snapshots),
 * this host owns a VkSurfaceKHR from the platform window and presents straight to the swapchain.
 * That is the path a real host uses, and it is what makes the menu run at display rate: the
 * library's frame costs well under a millisecond, while a readback + copy costs 20 ms at tablet
 * resolution.
 *
 * The Vulkan loader is opened at runtime; this host never links libvulkan / vulkan-1.lib. It does
 * include <vulkan/vulkan.h> for the surface and swapchain types, so a Windows build of the
 * harness needs the Vulkan SDK headers (VULKAN_SDK); the library itself never does. */
#ifndef VELUM_VK_WINDOW_HOST_H
#define VELUM_VK_WINDOW_HOST_H

#include <stdint.h>

#include "../include/velum.h"

typedef struct vwh_host vwh_host;

/* The platform window the surface is made from. */
typedef struct vwh_native {
    void *window;      /* ANativeWindow * on Android, HWND on Windows */
    void *instance;    /* HINSTANCE on Windows; unused on Android */
} vwh_native;

/* Creates the instance, surface, device and swapchain for `native`, and uploads `game_rgba`
 * (gw x gh, RGBA8, top-down) as the frozen frame. The window must stay alive. */
vwh_host *vwh_create(const vwh_native *native, int w, int h,
                     const uint8_t *game_rgba, int gw, int gh);

/* Fills cfg->backend and cfg->be.vk. Call before velum_create(). */
void vwh_fill_config(vwh_host *h, velum_config_t *cfg);

/* The swapchain extent can be clamped by the driver; the frame must use this size. */
void vwh_size(const vwh_host *h, int *w, int *height);

/* Acquires an image, begins a command buffer and points `f` at the swapchain image. */
int vwh_begin_frame(vwh_host *h, velum_frame_t *f);

/* Ends and submits the command buffer, then presents. */
int vwh_end_frame(vwh_host *h);

void vwh_destroy(vwh_host *h);

#endif /* VELUM_VK_WINDOW_HOST_H */