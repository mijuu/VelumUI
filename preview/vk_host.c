/* A minimal Vulkan host for the headless previewer. See vk_host.h for why this exists.
 *
 * Nothing here is part of the library: it is the "host adapter" the architecture doc describes,
 * written once for the harness. It resolves Vulkan through dlopen + vkGetInstanceProcAddr for the
 * same reason the backend does, and it never includes <vulkan/vulkan.h>.
 */
#include "vk_host.h"

#include "../src/vk/velum_vk_abi.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The loaders this harness will try, in order. VELUM_VULKAN_LIB wins so a test can point at a
 * specific MoltenVK build without editing anything.
 *
 * Installed locations come first. A copy sitting in ~/Downloads still carries the
 * com.apple.quarantine attribute, and dyld's Gatekeeper check can block inside dlopen for minutes
 * on it — which looks exactly like a hang in the renderer. `brew install molten-vk` puts an
 * unquarantined build at /opt/homebrew/lib, and that is what this order prefers. On Android the
 * platform loader is the only choice. */
#if defined(__ANDROID__)
static const char *const k_loader_paths[] = { "libvulkan.so" };
#else
static const char *const k_loader_paths[] = {
    "/opt/homebrew/lib/libMoltenVK.dylib",
    "/usr/local/lib/libMoltenVK.dylib",
    "libvulkan.1.dylib",
    "libvulkan.dylib",
    "/Users/raymond/Downloads/MoltenVK/MoltenVK/dylib/macOS/libMoltenVK.dylib",
};
#endif

struct vk_host {
    void *lib;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t queue_family;
    int32_t has_dynamic_rendering;

    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;

    VkImage game_img;
    VkDeviceMemory game_mem;
    VkImageView game_view;

    VkImage target_img;
    VkDeviceMemory target_mem;
    VkImageView target_view;
    uint32_t target_format;
    int32_t target_layout;

    VkBuffer read_buf;
    VkDeviceMemory read_mem;
    void *read_map;
    int32_t read_coherent;
    VkDeviceSize read_size;

    int32_t w, h;
    int32_t in_frame;

    /* Resolved entry points. */
    PFN_vkDestroyInstance DestroyInstance;
    PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties;
    PFN_vkCreateDevice CreateDevice;
    PFN_vkDestroyDevice DestroyDevice;
    PFN_vkGetDeviceQueue GetDeviceQueue;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkResetCommandPool ResetCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkQueueSubmit QueueSubmit;
    PFN_vkDeviceWaitIdle DeviceWaitIdle;
    PFN_vkCreateFence CreateFence;
    PFN_vkDestroyFence DestroyFence;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkResetFences ResetFences;
    PFN_vkCreateBuffer CreateBuffer;
    PFN_vkDestroyBuffer DestroyBuffer;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkCreateImage CreateImage;
    PFN_vkDestroyImage DestroyImage;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
    PFN_vkBindImageMemory BindImageMemory;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkMapMemory MapMemory;
    PFN_vkUnmapMemory UnmapMemory;
    PFN_vkInvalidateMappedMemoryRanges InvalidateMappedMemoryRanges;
    PFN_vkCreateImageView CreateImageView;
    PFN_vkDestroyImageView DestroyImageView;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage;
    PFN_vkCmdCopyImageToBuffer CmdCopyImageToBuffer;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
};

#define LOAD_DEV(vh, name)                                                        \
    do {                                                                          \
        (vh)->name = (PFN_vk##name)(vh)->gdpa((vh)->dev, "vk" #name);              \
        if (!(vh)->name) {                                                        \
            fprintf(stderr, "vk_host: missing vk%s\n", #name);                    \
            return 0;                                                             \
        }                                                                         \
    } while (0)

static int has_ext(const VkExtensionProperties *e, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; ++i)
        if (strcmp(e[i].extensionName, name) == 0) return 1;
    return 0;
}

static int32_t mem_type_for(const vk_host *vh, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vh->GetPhysicalDeviceMemoryProperties(vh->phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if (!(bits & (1u << i))) continue;
        if ((mp.memoryTypes[i].propertyFlags & want) == want) return (int32_t)i;
    }
    return -1;
}

static int bind_image(vk_host *vh, VkImage img, VkDeviceMemory *mem, VkMemoryPropertyFlags props) {
    VkMemoryRequirements req;
    vh->GetImageMemoryRequirements(vh->dev, img, &req);
    int32_t t = mem_type_for(vh, req.memoryTypeBits, props);
    if (t < 0) t = mem_type_for(vh, req.memoryTypeBits, 0);
    if (t < 0) return 0;
    VkMemoryAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)t;
    if (vh->AllocateMemory(vh->dev, &ai, NULL, mem) != VK_SUCCESS) return 0;
    return vh->BindImageMemory(vh->dev, img, *mem, 0) == VK_SUCCESS;
}

static VkImage make_image(vk_host *vh, uint32_t w, uint32_t h, VkFormat fmt,
                          VkImageUsageFlags usage) {
    VkImageCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent.width = w;
    ci.extent.height = h;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage img = VK_NULL_HANDLE;
    if (vh->CreateImage(vh->dev, &ci, NULL, &img) != VK_SUCCESS) return VK_NULL_HANDLE;
    return img;
}

static VkImageView make_view(vk_host *vh, VkImage img, VkFormat fmt) {
    VkImageViewCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    VkImageView v = VK_NULL_HANDLE;
    if (vh->CreateImageView(vh->dev, &vi, NULL, &v) != VK_SUCCESS) return VK_NULL_HANDLE;
    return v;
}

static void image_barrier(vk_host *vh, VkImage img, VkImageLayout from, VkImageLayout to,
                          VkPipelineStageFlags src_stage, VkAccessFlags src_access,
                          VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b;
    memset(&b, 0, sizeof b);
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    vh->CmdPipelineBarrier(vh->cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

/* One-shot submit for setup work, before any menu frame is recorded. */
static int submit_now(vk_host *vh) {
    if (vh->EndCommandBuffer(vh->cmd) != VK_SUCCESS) return 0;
    VkSubmitInfo si;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &vh->cmd;
    vh->ResetFences(vh->dev, 1, &vh->fence);
    if (vh->QueueSubmit(vh->queue, 1, &si, vh->fence) != VK_SUCCESS) return 0;
    return vh->WaitForFences(vh->dev, 1, &vh->fence, VK_TRUE, 1000000000ull) == VK_SUCCESS;
}

static int begin_now(vk_host *vh) {
    vh->ResetCommandPool(vh->dev, vh->pool, 0);
    VkCommandBufferBeginInfo bi;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return vh->BeginCommandBuffer(vh->cmd, &bi) == VK_SUCCESS;
}

/* ---------------------------------------------------------------------------------------------
 * Creation
 * ------------------------------------------------------------------------------------------- */

vk_host *vk_host_create(int w, int h, int srgb, int want_dynamic,
                        const uint8_t *game_rgba, int gw, int gh) {
    vk_host *vh = (vk_host *)calloc(1, sizeof *vh);
    if (!vh) return NULL;
    vh->w = w;
    vh->h = h;
    vh->target_layout = VK_IMAGE_LAYOUT_UNDEFINED;

    const char *env = getenv("VELUM_VULKAN_LIB");
    if (env && *env) vh->lib = dlopen(env, RTLD_NOW | RTLD_LOCAL);
    for (size_t i = 0; !vh->lib && i < sizeof k_loader_paths / sizeof k_loader_paths[0]; ++i)
        vh->lib = dlopen(k_loader_paths[i], RTLD_NOW | RTLD_LOCAL);
    if (!vh->lib) {
        fprintf(stderr, "vk_host: no Vulkan loader (%s)\n", dlerror());
        free(vh);
        return NULL;
    }

    vh->gipa = (PFN_vkGetInstanceProcAddr)dlsym(vh->lib, "vkGetInstanceProcAddr");
    if (!vh->gipa) {
        fprintf(stderr, "vk_host: the loader has no vkGetInstanceProcAddr\n");
        goto fail;
    }
    PFN_vkCreateInstance create_instance =
        (PFN_vkCreateInstance)vh->gipa(VK_NULL_HANDLE, "vkCreateInstance");
    PFN_vkEnumerateInstanceExtensionProperties enum_inst_ext =
        (PFN_vkEnumerateInstanceExtensionProperties)vh->gipa(VK_NULL_HANDLE,
                                                            "vkEnumerateInstanceExtensionProperties");
    if (!create_instance || !enum_inst_ext) {
        fprintf(stderr, "vk_host: the loader cannot create an instance\n");
        goto fail;
    }

    /* MoltenVK only exposes its device through the portability path on macOS. */
    VkExtensionProperties inst_ext[64];
    uint32_t inst_ext_n = 0;
    enum_inst_ext(NULL, &inst_ext_n, NULL);
    if (inst_ext_n > 64) inst_ext_n = 64;
    enum_inst_ext(NULL, &inst_ext_n, inst_ext);

    const char *want_inst_ext[1];
    uint32_t want_inst_n = 0;
    VkInstanceCreateFlags inst_flags = 0;
    if (has_ext(inst_ext, inst_ext_n, "VK_KHR_portability_enumeration")) {
        want_inst_ext[want_inst_n++] = "VK_KHR_portability_enumeration";
        inst_flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }

    VkApplicationInfo app;
    memset(&app, 0, sizeof app);
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "velum preview";
    app.applicationVersion = 1;
    app.pEngineName = "velum";
    app.engineVersion = 1;
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ici;
    memset(&ici, 0, sizeof ici);
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.flags = inst_flags;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = want_inst_n;
    ici.ppEnabledExtensionNames = want_inst_n ? want_inst_ext : NULL;
    if (create_instance(&ici, NULL, &vh->inst) != VK_SUCCESS) {
        fprintf(stderr, "vk_host: vkCreateInstance failed\n");
        goto fail;
    }

    vh->DestroyInstance = (PFN_vkDestroyInstance)vh->gipa(vh->inst, "vkDestroyInstance");
    vh->EnumeratePhysicalDevices =
        (PFN_vkEnumeratePhysicalDevices)vh->gipa(vh->inst, "vkEnumeratePhysicalDevices");
    vh->GetPhysicalDeviceQueueFamilyProperties =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)vh->gipa(
            vh->inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    vh->GetPhysicalDeviceMemoryProperties =
        (PFN_vkGetPhysicalDeviceMemoryProperties)vh->gipa(
            vh->inst, "vkGetPhysicalDeviceMemoryProperties");
    if (!vh->EnumeratePhysicalDevices || !vh->GetPhysicalDeviceQueueFamilyProperties ||
        !vh->GetPhysicalDeviceMemoryProperties) {
        fprintf(stderr, "vk_host: the instance cannot enumerate devices\n");
        goto fail;
    }

    uint32_t phys_n = 0;
    vh->EnumeratePhysicalDevices(vh->inst, &phys_n, NULL);
    if (phys_n == 0) {
        fprintf(stderr, "vk_host: no physical devices\n");
        goto fail;
    }
    VkPhysicalDevice phys[8];
    if (phys_n > 8) phys_n = 8;
    vh->EnumeratePhysicalDevices(vh->inst, &phys_n, phys);

    int32_t chosen_family = -1;
    for (uint32_t p = 0; p < phys_n && chosen_family < 0; ++p) {
        uint32_t fam_n = 0;
        vh->GetPhysicalDeviceQueueFamilyProperties(phys[p], &fam_n, NULL);
        if (!fam_n) continue;
        VkQueueFamilyProperties fam[32];
        if (fam_n > 32) fam_n = 32;
        vh->GetPhysicalDeviceQueueFamilyProperties(phys[p], &fam_n, fam);
        for (uint32_t f = 0; f < fam_n; ++f) {
            if ((fam[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) && fam[f].queueCount > 0) {
                vh->phys = phys[p];
                chosen_family = (int32_t)f;
                break;
            }
        }
    }
    if (!vh->phys || chosen_family < 0) {
        fprintf(stderr, "vk_host: no graphics queue family\n");
        goto fail;
    }
    vh->queue_family = (uint32_t)chosen_family;

    /* Device extensions: portability_subset is mandatory where advertised, and dynamic
     * rendering is only enabled when the caller asked and the driver lists it. */
    VkExtensionProperties dev_ext[128];
    uint32_t dev_ext_n = 0;
    {
        PFN_vkEnumerateDeviceExtensionProperties e =
            (PFN_vkEnumerateDeviceExtensionProperties)vh->gipa(
                vh->inst, "vkEnumerateDeviceExtensionProperties");
        if (!e) {
            fprintf(stderr, "vk_host: no vkEnumerateDeviceExtensionProperties\n");
            goto fail;
        }
        vh->EnumerateDeviceExtensionProperties = e;
        e(vh->phys, NULL, &dev_ext_n, NULL);
        if (dev_ext_n > 128) dev_ext_n = 128;
        if (dev_ext_n) e(vh->phys, NULL, &dev_ext_n, dev_ext);
    }

    const char *want_dev_ext[2];
    uint32_t want_dev_n = 0;
    if (has_ext(dev_ext, dev_ext_n, "VK_KHR_portability_subset"))
        want_dev_ext[want_dev_n++] = "VK_KHR_portability_subset";
    int32_t dynamic_ok = 0;
    if (want_dynamic && has_ext(dev_ext, dev_ext_n, "VK_KHR_dynamic_rendering")) {
        want_dev_ext[want_dev_n++] = "VK_KHR_dynamic_rendering";
        dynamic_ok = 1;
    } else if (want_dynamic) {
        fprintf(stderr, "vk_host: VK_KHR_dynamic_rendering not advertised; "
                        "using the render-pass path\n");
    }

    VkPhysicalDeviceDynamicRenderingFeatures dyn;
    memset(&dyn, 0, sizeof dyn);
    dyn.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dyn.dynamicRendering = VK_TRUE;

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci;
    memset(&qci, 0, sizeof qci);
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = vh->queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    VkDeviceCreateInfo dci;
    memset(&dci, 0, sizeof dci);
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = want_dev_n;
    dci.ppEnabledExtensionNames = want_dev_n ? want_dev_ext : NULL;
    if (dynamic_ok) dci.pNext = &dyn;

    vh->CreateDevice = (PFN_vkCreateDevice)vh->gipa(vh->inst, "vkCreateDevice");
    vh->DestroyDevice = (PFN_vkDestroyDevice)vh->gipa(vh->inst, "vkDestroyDevice");
    vh->GetDeviceQueue = (PFN_vkGetDeviceQueue)vh->gipa(vh->inst, "vkGetDeviceQueue");
    if (!vh->CreateDevice || !vh->DestroyDevice || !vh->GetDeviceQueue) {
        fprintf(stderr, "vk_host: the instance cannot create a device\n");
        goto fail;
    }
    if (vh->CreateDevice(vh->phys, &dci, NULL, &vh->dev) != VK_SUCCESS) {
        fprintf(stderr, "vk_host: vkCreateDevice failed\n");
        goto fail;
    }
    vh->GetDeviceQueue(vh->dev, vh->queue_family, 0, &vh->queue);

    vh->gdpa = (PFN_vkGetDeviceProcAddr)vh->gipa(vh->inst, "vkGetDeviceProcAddr");
    if (!vh->gdpa) {
        fprintf(stderr, "vk_host: no vkGetDeviceProcAddr\n");
        goto fail;
    }

    LOAD_DEV(vh, CreateCommandPool);
    LOAD_DEV(vh, DestroyCommandPool);
    LOAD_DEV(vh, ResetCommandPool);
    LOAD_DEV(vh, AllocateCommandBuffers);
    LOAD_DEV(vh, BeginCommandBuffer);
    LOAD_DEV(vh, EndCommandBuffer);
    LOAD_DEV(vh, QueueSubmit);
    LOAD_DEV(vh, DeviceWaitIdle);
    LOAD_DEV(vh, CreateFence);
    LOAD_DEV(vh, DestroyFence);
    LOAD_DEV(vh, WaitForFences);
    LOAD_DEV(vh, ResetFences);
    LOAD_DEV(vh, CreateBuffer);
    LOAD_DEV(vh, DestroyBuffer);
    LOAD_DEV(vh, GetBufferMemoryRequirements);
    LOAD_DEV(vh, BindBufferMemory);
    LOAD_DEV(vh, CreateImage);
    LOAD_DEV(vh, DestroyImage);
    LOAD_DEV(vh, GetImageMemoryRequirements);
    LOAD_DEV(vh, BindImageMemory);
    LOAD_DEV(vh, AllocateMemory);
    LOAD_DEV(vh, FreeMemory);
    LOAD_DEV(vh, MapMemory);
    LOAD_DEV(vh, UnmapMemory);
    LOAD_DEV(vh, InvalidateMappedMemoryRanges);
    LOAD_DEV(vh, CreateImageView);
    LOAD_DEV(vh, DestroyImageView);
    LOAD_DEV(vh, CmdPipelineBarrier);
    LOAD_DEV(vh, CmdCopyBufferToImage);
    LOAD_DEV(vh, CmdCopyImageToBuffer);

    vh->has_dynamic_rendering = dynamic_ok;

    {
        VkCommandPoolCreateInfo pci;
        memset(&pci, 0, sizeof pci);
        pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = vh->queue_family;
        if (vh->CreateCommandPool(vh->dev, &pci, NULL, &vh->pool) != VK_SUCCESS) goto fail;

        VkCommandBufferAllocateInfo cbi;
        memset(&cbi, 0, sizeof cbi);
        cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbi.commandPool = vh->pool;
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbi.commandBufferCount = 1;
        if (vh->AllocateCommandBuffers(vh->dev, &cbi, &vh->cmd) != VK_SUCCESS) goto fail;

        VkFenceCreateInfo fci;
        memset(&fci, 0, sizeof fci);
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (vh->CreateFence(vh->dev, &fci, NULL, &vh->fence) != VK_SUCCESS) goto fail;
    }

    /* ---- The game frame, as an sRGB texture: Metal uses RGBA8Unorm_sRGB, so this must be
     * R8G8B8A8_SRGB or the two backends would sample different linear values. ---- */
    {
        uint32_t gwi = (uint32_t)(gw > 0 ? gw : 1);
        uint32_t ghi = (uint32_t)(gh > 0 ? gh : 1);
        VkDeviceSize bytes = (VkDeviceSize)gwi * ghi * 4u;

        VkBuffer staging;
        VkDeviceMemory staging_mem;
        void *staging_map = NULL;
        VkBufferCreateInfo bi;
        memset(&bi, 0, sizeof bi);
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = bytes;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vh->CreateBuffer(vh->dev, &bi, NULL, &staging) != VK_SUCCESS) goto fail;

        VkMemoryRequirements req;
        vh->GetBufferMemoryRequirements(vh->dev, staging, &req);
        int32_t t = mem_type_for(vh, req.memoryTypeBits,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (t < 0) goto fail;
        VkMemoryAllocateInfo mai;
        memset(&mai, 0, sizeof mai);
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = (uint32_t)t;
        if (vh->AllocateMemory(vh->dev, &mai, NULL, &staging_mem) != VK_SUCCESS) goto fail;
        if (vh->BindBufferMemory(vh->dev, staging, staging_mem, 0) != VK_SUCCESS) goto fail;
        if (vh->MapMemory(vh->dev, staging_mem, 0, VK_WHOLE_SIZE, 0, &staging_map) != VK_SUCCESS)
            goto fail;
        memcpy(staging_map, game_rgba, (size_t)bytes);

        vh->game_img = make_image(vh, gwi, ghi, VK_FORMAT_R8G8B8A8_SRGB,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        if (!vh->game_img) goto fail;
        if (!bind_image(vh, vh->game_img, &vh->game_mem,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            goto fail;
        vh->game_view = make_view(vh, vh->game_img, VK_FORMAT_R8G8B8A8_SRGB);
        if (!vh->game_view) goto fail;

        if (!begin_now(vh)) goto fail;
        image_barrier(vh, vh->game_img, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy c;
        memset(&c, 0, sizeof c);
        c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        c.imageSubresource.layerCount = 1;
        c.imageExtent.width = gwi;
        c.imageExtent.height = ghi;
        c.imageExtent.depth = 1;
        vh->CmdCopyBufferToImage(vh->cmd, staging, vh->game_img,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        image_barrier(vh, vh->game_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_SHADER_READ_BIT);
        if (!submit_now(vh)) goto fail;

        vh->UnmapMemory(vh->dev, staging_mem);
        vh->DestroyBuffer(vh->dev, staging, NULL);
        vh->FreeMemory(vh->dev, staging_mem, NULL);
    }

    /* ---- The target the menu records into, and the buffer it is read back through. ---- */
    vh->target_format = srgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
    vh->target_img = make_image(vh, (uint32_t)w, (uint32_t)h, (VkFormat)vh->target_format,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    if (!vh->target_img) goto fail;
    if (!bind_image(vh, vh->target_img, &vh->target_mem, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
        goto fail;
    vh->target_view = make_view(vh, vh->target_img, (VkFormat)vh->target_format);
    if (!vh->target_view) goto fail;

    vh->read_size = (VkDeviceSize)w * (VkDeviceSize)h * 4u;
    {
        VkBufferCreateInfo bi;
        memset(&bi, 0, sizeof bi);
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = vh->read_size;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vh->CreateBuffer(vh->dev, &bi, NULL, &vh->read_buf) != VK_SUCCESS) goto fail;

        VkMemoryRequirements req;
        vh->GetBufferMemoryRequirements(vh->dev, vh->read_buf, &req);
        VkMemoryPropertyFlags want =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        int32_t t = mem_type_for(vh, req.memoryTypeBits, want);
        if (t < 0) {
            want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            t = mem_type_for(vh, req.memoryTypeBits, want);
        }
        if (t < 0) goto fail;

        VkPhysicalDeviceMemoryProperties mp;
        vh->GetPhysicalDeviceMemoryProperties(vh->phys, &mp);
        vh->read_coherent = (mp.memoryTypes[t].propertyFlags &
                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;

        VkMemoryAllocateInfo mai;
        memset(&mai, 0, sizeof mai);
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = (uint32_t)t;
        if (vh->AllocateMemory(vh->dev, &mai, NULL, &vh->read_mem) != VK_SUCCESS) goto fail;
        if (vh->BindBufferMemory(vh->dev, vh->read_buf, vh->read_mem, 0) != VK_SUCCESS) goto fail;
        if (vh->MapMemory(vh->dev, vh->read_mem, 0, VK_WHOLE_SIZE, 0, &vh->read_map) !=
            VK_SUCCESS)
            goto fail;
    }

    return vh;

fail:
    vk_host_destroy(vh);
    return NULL;
}

void vk_host_fill_config(vk_host *vh, velum_config_t *cfg) {
    if (!vh || !cfg) return;
    cfg->backend = VELUM_BACKEND_VULKAN;
    cfg->be.vk.instance = (void *)vh->inst;
    cfg->be.vk.physical_device = (void *)vh->phys;
    cfg->be.vk.device = (void *)vh->dev;
    cfg->be.vk.queue = (void *)vh->queue;
    cfg->be.vk.queue_family = vh->queue_family;
    cfg->be.vk.get_instance_proc_addr = (void *)vh->gipa;
    cfg->be.vk.get_device_proc_addr = (void *)vh->gdpa;
    cfg->be.vk.has_dynamic_rendering = vh->has_dynamic_rendering;
}

int vk_host_has_dynamic_rendering(const vk_host *vh) {
    return vh ? vh->has_dynamic_rendering : 0;
}

int vk_host_begin_frame(vk_host *vh, velum_frame_t *f) {
    if (!vh || !f) return 0;
    if (!begin_now(vh)) return 0;
    vh->in_frame = 1;

    f->be.vk.cmd_buffer = (void *)vh->cmd;
    f->be.vk.target_image = (uint64_t)vh->target_img;
    f->be.vk.target_view = (uint64_t)vh->target_view;
    f->be.vk.target_format = vh->target_format;
    f->be.vk.target_current_layout = (uint32_t)vh->target_layout;
    /* The readback copies out of TRANSFER_SRC_OPTIMAL, so that is the layout to hand back. */
    f->be.vk.target_final_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    f->be.vk.backdrop_image = (uint64_t)vh->game_img;
    f->be.vk.backdrop_view = (uint64_t)vh->game_view;
    return 1;
}

int vk_host_end_frame(vk_host *vh, uint8_t *out_bgra) {
    if (!vh || !vh->in_frame) return 0;
    vh->in_frame = 0;

    if (out_bgra) {
        VkBufferImageCopy c;
        memset(&c, 0, sizeof c);
        c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        c.imageSubresource.layerCount = 1;
        c.imageExtent.width = (uint32_t)vh->w;
        c.imageExtent.height = (uint32_t)vh->h;
        c.imageExtent.depth = 1;
        vh->CmdCopyImageToBuffer(vh->cmd, vh->target_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 vh->read_buf, 1, &c);
    }

    if (!submit_now(vh)) return 0;
    /* The backend leaves the target in target_final_layout, which begin_frame asked for. */
    vh->target_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    if (out_bgra) {
        if (!vh->read_coherent && vh->InvalidateMappedMemoryRanges) {
            VkMappedMemoryRange r;
            memset(&r, 0, sizeof r);
            r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
            r.memory = vh->read_mem;
            r.offset = 0;
            r.size = vh->read_size;
            vh->InvalidateMappedMemoryRanges(vh->dev, 1, &r);
        }
        memcpy(out_bgra, vh->read_map, (size_t)vh->read_size);
    }
    return 1;
}

void vk_host_destroy(vk_host *vh) {
    if (!vh) return;
    if (vh->dev) {
        if (vh->DeviceWaitIdle) vh->DeviceWaitIdle(vh->dev);
        if (vh->read_map && vh->UnmapMemory) vh->UnmapMemory(vh->dev, vh->read_mem);
        if (vh->read_buf && vh->DestroyBuffer) vh->DestroyBuffer(vh->dev, vh->read_buf, NULL);
        if (vh->read_mem && vh->FreeMemory) vh->FreeMemory(vh->dev, vh->read_mem, NULL);
        if (vh->target_view && vh->DestroyImageView)
            vh->DestroyImageView(vh->dev, vh->target_view, NULL);
        if (vh->target_img && vh->DestroyImage) vh->DestroyImage(vh->dev, vh->target_img, NULL);
        if (vh->target_mem && vh->FreeMemory) vh->FreeMemory(vh->dev, vh->target_mem, NULL);
        if (vh->game_view && vh->DestroyImageView)
            vh->DestroyImageView(vh->dev, vh->game_view, NULL);
        if (vh->game_img && vh->DestroyImage) vh->DestroyImage(vh->dev, vh->game_img, NULL);
        if (vh->game_mem && vh->FreeMemory) vh->FreeMemory(vh->dev, vh->game_mem, NULL);
        if (vh->fence && vh->DestroyFence) vh->DestroyFence(vh->dev, vh->fence, NULL);
        if (vh->pool && vh->DestroyCommandPool)
            vh->DestroyCommandPool(vh->dev, vh->pool, NULL);
        if (vh->DestroyDevice) vh->DestroyDevice(vh->dev, NULL);
    }
    if (vh->inst && vh->DestroyInstance) vh->DestroyInstance(vh->inst, NULL);
    if (vh->lib) dlclose(vh->lib);
    free(vh);
}