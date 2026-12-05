/* Vulkan backend skeleton.
 *
 * Every entry point is resolved from the host's vkGetInstanceProcAddr / vkGetDeviceProcAddr.
 * This file must never include <vulkan/vulkan.h>, never link -lvulkan, and never call a vk*
 * symbol directly: custom drivers (AdrenoTools, Turnip) live in another linker namespace and a
 * direct dependency would bind to the system loader instead.
 *
 * M0 keeps this a skeleton on purpose. The full pass arrives with the first Android host. */
#include "../velum_internal.h"

#include <stdio.h>
#include <stdlib.h>

int velum_vk_attach(velum_context_t *c) {
    if (!c) return -1;
    if (!c->cfg.be.vk.device || !c->cfg.be.vk.get_device_proc_addr) {
        fprintf(stderr, "velum: the Vulkan backend needs a device and get_device_proc_addr\n");
        return -1;
    }
    fprintf(stderr, "velum: the Vulkan backend is an M0 skeleton; "
                    "use VELUM_BACKEND_METAL or VELUM_BACKEND_NULL for now.\n");
    return -1;
}