#include "vk_window_host.h"

#if defined(_WIN32)
#define VK_USE_PLATFORM_WIN32_KHR
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <vulkan/vulkan.h>
#if defined(_WIN32)
#include <vulkan/vulkan_win32.h>
#else
#include <vulkan/vulkan_android.h>
#include <android/log.h>
#include <dlfcn.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The platform loader shim. Windows links nothing: vulkan-1.dll is opened by name, exactly like
 * the backend resolves its entry points. Android's loader is the only choice there. */
#if defined(_WIN32)
#define VWH_LOG(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
typedef void (*vwh_loader_fn)(void);
static void *loader_open(void) { return (void *)LoadLibraryA("vulkan-1.dll"); }
static vwh_loader_fn loader_sym(void *lib, const char *name) {
    return (vwh_loader_fn)GetProcAddress((HMODULE)lib, name);
}
static void loader_close(void *lib) { if (lib) FreeLibrary((HMODULE)lib); }
#else
#define VWH_LOG(...) __android_log_print(ANDROID_LOG_ERROR, "velumharness", __VA_ARGS__)
typedef void (*vwh_loader_fn)(void);
static void *loader_open(void) { return dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL); }
static vwh_loader_fn loader_sym(void *lib, const char *name) {
    return (vwh_loader_fn)dlsym(lib, name);
}
static void loader_close(void *lib) { if (lib) dlclose(lib); }
#endif

struct vwh_host {
    void *lib;
    VkInstance inst;
    VkSurfaceKHR surface;
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue queue;
    uint32_t qfam;

    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore sem_avail;
    VkSemaphore *sem_render;

    VkSwapchainKHR sc;
    VkFormat format;
    VkExtent2D extent;
    uint32_t image_n;
    VkImage *images;
    VkImageView *views;
    VkImageLayout *layouts;

    VkImage game_img;
    VkDeviceMemory game_mem;
    VkImageView game_view;

    uint32_t idx;
    int in_frame;
    int pre_deg;

    PFN_vkDestroyInstance DestroyInstance;
    PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR GetPhysicalDeviceSurfaceSupportKHR;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetPhysicalDeviceSurfaceCapabilitiesKHR;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR GetPhysicalDeviceSurfaceFormatsKHR;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR GetPhysicalDeviceSurfacePresentModesKHR;
    PFN_vkDestroySurfaceKHR DestroySurfaceKHR;
    PFN_vkCreateDevice CreateDevice;
    PFN_vkDestroyDevice DestroyDevice;
    PFN_vkGetDeviceQueue GetDeviceQueue;
    PFN_vkCreateSwapchainKHR CreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR DestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR;
    PFN_vkAcquireNextImageKHR AcquireNextImageKHR;
    PFN_vkQueuePresentKHR QueuePresentKHR;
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
    PFN_vkResetFences ResetFences;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkCreateSemaphore CreateSemaphore;
    PFN_vkDestroySemaphore DestroySemaphore;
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
    PFN_vkCreateImageView CreateImageView;
    PFN_vkDestroyImageView DestroyImageView;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
};

#define LOAD_INST(h, name)                                                        \
    do {                                                                          \
        (h)->name = (PFN_vk##name)(h)->gipa((h)->inst, "vk" #name);                \
        if (!(h)->name) { VWH_LOG("vkhost: missing vk%s", #name); goto fail; } \
    } while (0)
#define LOAD_DEV(h, name)                                                         \
    do {                                                                          \
        (h)->name = (PFN_vk##name)(h)->gdpa((h)->dev, "vk" #name);                 \
        if (!(h)->name) { VWH_LOG("vkhost: missing vk%s", #name); return 0; } \
    } while (0)

static int32_t mem_type_for(const vwh_host *h, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    h->GetPhysicalDeviceMemoryProperties(h->phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if (!(bits & (1u << i))) continue;
        if ((mp.memoryTypes[i].propertyFlags & want) == want) return (int32_t)i;
    }
    return -1;
}

static int bind_image(vwh_host *h, VkImage img, VkDeviceMemory *mem) {
    VkMemoryRequirements req;
    h->GetImageMemoryRequirements(h->dev, img, &req);
    int32_t t = mem_type_for(h, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) t = mem_type_for(h, req.memoryTypeBits, 0);
    if (t < 0) return 0;
    VkMemoryAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)t;
    if (h->AllocateMemory(h->dev, &ai, NULL, mem) != VK_SUCCESS) return 0;
    return h->BindImageMemory(h->dev, img, *mem, 0) == VK_SUCCESS;
}

static VkImageView make_view(vwh_host *h, VkImage img, VkFormat fmt) {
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
    if (h->CreateImageView(h->dev, &vi, NULL, &v) != VK_SUCCESS) return VK_NULL_HANDLE;
    return v;
}

static int submit_now(vwh_host *h) {
    if (h->EndCommandBuffer(h->cmd) != VK_SUCCESS) return 0;
    VkSubmitInfo si;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &h->cmd;
    h->ResetFences(h->dev, 1, &h->fence);
    if (h->QueueSubmit(h->queue, 1, &si, h->fence) != VK_SUCCESS) return 0;
    return h->WaitForFences(h->dev, 1, &h->fence, VK_TRUE, 2000000000ull) == VK_SUCCESS;
}

static int begin_now(vwh_host *h) {
    h->ResetCommandPool(h->dev, h->pool, 0);
    VkCommandBufferBeginInfo bi;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return h->BeginCommandBuffer(h->cmd, &bi) == VK_SUCCESS;
}

static int create_swapchain(vwh_host *h, int w, int hgt) {
    VkSurfaceCapabilitiesKHR caps;
    if (h->GetPhysicalDeviceSurfaceCapabilitiesKHR(h->phys, h->surface, &caps) != VK_SUCCESS)
        return 0;

    VkSurfaceFormatKHR formats[64];
    uint32_t fn = 64;
    if (h->GetPhysicalDeviceSurfaceFormatsKHR(h->phys, h->surface, &fn, formats) != VK_SUCCESS ||
        fn == 0)
        return 0;
    VkSurfaceFormatKHR f = formats[0];
    for (uint32_t i = 0; i < fn; ++i) {
        if (formats[i].format == VK_FORMAT_B8G8R8A8_SRGB &&
            formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            f = formats[i];
            break;
        }
    }
    for (uint32_t i = 0; i < fn; ++i) {
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM &&
            formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            if (f.format != VK_FORMAT_B8G8R8A8_SRGB) f = formats[i];
            break;
        }
    }
    h->format = f.format;

    /* The compositor applies preTransform; render upright and present identity. Using the
     * surface's current transform would rotate the whole menu a second time. */
    VkSurfaceTransformFlagBitsKHR pre = caps.currentTransform;
    if (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
        pre = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    VkExtent2D ext;
    if (pre == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        ext.width = (uint32_t)w;
        ext.height = (uint32_t)hgt;
    } else {
        ext = caps.currentExtent;
        if (ext.width == UINT32_MAX) {
            ext.width = (uint32_t)w;
            ext.height = (uint32_t)hgt;
        }
    }
    if (ext.width < caps.minImageExtent.width) ext.width = caps.minImageExtent.width;
    if (ext.width > caps.maxImageExtent.width) ext.width = caps.maxImageExtent.width;
    if (ext.height < caps.minImageExtent.height) ext.height = caps.minImageExtent.height;
    if (ext.height > caps.maxImageExtent.height) ext.height = caps.maxImageExtent.height;
    h->extent = ext;

    uint32_t n = caps.minImageCount + 1;
    if (caps.maxImageCount && n > caps.maxImageCount) n = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = h->surface;
    ci.minImageCount = n;
    ci.imageFormat = h->format;
    ci.imageColorSpace = f.colorSpace;
    ci.imageExtent = ext;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = pre;
    switch (pre) {
        case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:  h->pre_deg = 90; break;
        case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: h->pre_deg = 180; break;
        case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: h->pre_deg = 270; break;
        default: h->pre_deg = 0; break;
    }
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    if (h->CreateSwapchainKHR(h->dev, &ci, NULL, &h->sc) != VK_SUCCESS) return 0;

    h->image_n = 0;
    if (h->GetSwapchainImagesKHR(h->dev, h->sc, &h->image_n, NULL) != VK_SUCCESS ||
        h->image_n == 0)
        return 0;
    h->images = (VkImage *)calloc(h->image_n, sizeof *h->images);
    h->views = (VkImageView *)calloc(h->image_n, sizeof *h->views);
    h->layouts = (VkImageLayout *)calloc(h->image_n, sizeof *h->layouts);
    h->sem_render = (VkSemaphore *)calloc(h->image_n, sizeof *h->sem_render);
    if (!h->images || !h->views || !h->layouts || !h->sem_render) return 0;
    if (h->GetSwapchainImagesKHR(h->dev, h->sc, &h->image_n, h->images) != VK_SUCCESS) return 0;
    for (uint32_t i = 0; i < h->image_n; ++i) {
        h->views[i] = make_view(h, h->images[i], h->format);
        if (!h->views[i]) return 0;
        h->layouts[i] = VK_IMAGE_LAYOUT_UNDEFINED;
        VkSemaphoreCreateInfo si;
        memset(&si, 0, sizeof si);
        si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (h->CreateSemaphore(h->dev, &si, NULL, &h->sem_render[i]) != VK_SUCCESS) return 0;
    }
    return 1;
}

vwh_host *vwh_create(const vwh_native *native, int w, int hgt,
                     const uint8_t *game_rgba, int gw, int gh) {
    vwh_host *h = (vwh_host *)calloc(1, sizeof *h);
    if (!h || !native || !native->window) { free(h); return NULL; }

#if defined(_WIN32)
    const char *surface_ext = VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
    HWND win = (HWND)native->window;
    HINSTANCE win_inst = (HINSTANCE)native->instance;
#else
    const char *surface_ext = VK_KHR_ANDROID_SURFACE_EXTENSION_NAME;
#endif

    h->lib = loader_open();
    if (!h->lib) { VWH_LOG("vkhost: no Vulkan loader"); goto fail; }
    h->gipa = (PFN_vkGetInstanceProcAddr)loader_sym(h->lib, "vkGetInstanceProcAddr");
    if (!h->gipa) goto fail;

    PFN_vkCreateInstance create_instance =
        (PFN_vkCreateInstance)h->gipa(VK_NULL_HANDLE, "vkCreateInstance");
    PFN_vkEnumerateInstanceExtensionProperties enum_ext =
        (PFN_vkEnumerateInstanceExtensionProperties)h->gipa(
            VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    if (!create_instance || !enum_ext) goto fail;

    uint32_t iext_n = 0;
    enum_ext(NULL, &iext_n, NULL);
    VkExtensionProperties *iext = (VkExtensionProperties *)calloc(iext_n, sizeof *iext);
    if (!iext) goto fail;
    enum_ext(NULL, &iext_n, iext);
    int have_surface = 0, have_platform = 0;
    for (uint32_t i = 0; i < iext_n; ++i) {
        if (!strcmp(iext[i].extensionName, VK_KHR_SURFACE_EXTENSION_NAME)) have_surface = 1;
        if (!strcmp(iext[i].extensionName, surface_ext)) have_platform = 1;
    }
    free(iext);
    if (!have_surface || !have_platform) {
        VWH_LOG("vkhost: surface extensions missing");
        goto fail;
    }
    const char *iexts[] = { VK_KHR_SURFACE_EXTENSION_NAME, surface_ext };

    VkApplicationInfo app;
    memset(&app, 0, sizeof app);
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "velum harness";
    app.apiVersion = VK_API_VERSION_1_1;

    VkInstanceCreateInfo ici;
    memset(&ici, 0, sizeof ici);
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = iexts;
    if (create_instance(&ici, NULL, &h->inst) != VK_SUCCESS) { VWH_LOG("instance failed"); goto fail; }

#if defined(_WIN32)
    PFN_vkCreateWin32SurfaceKHR create_surface =
        (PFN_vkCreateWin32SurfaceKHR)h->gipa(h->inst, "vkCreateWin32SurfaceKHR");
    if (!create_surface) goto fail;
    VkWin32SurfaceCreateInfoKHR sci;
    memset(&sci, 0, sizeof sci);
    sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = win_inst;
    sci.hwnd = win;
#else
    PFN_vkCreateAndroidSurfaceKHR create_surface =
        (PFN_vkCreateAndroidSurfaceKHR)h->gipa(h->inst, "vkCreateAndroidSurfaceKHR");
    if (!create_surface) goto fail;
    VkAndroidSurfaceCreateInfoKHR sci;
    memset(&sci, 0, sizeof sci);
    sci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    sci.window = native->window;
#endif
    if (create_surface(h->inst, &sci, NULL, &h->surface) != VK_SUCCESS) { VWH_LOG("surface failed"); goto fail; }

    LOAD_INST(h, DestroyInstance);
    LOAD_INST(h, EnumeratePhysicalDevices);
    LOAD_INST(h, GetPhysicalDeviceQueueFamilyProperties);
    LOAD_INST(h, GetPhysicalDeviceMemoryProperties);
    LOAD_INST(h, GetPhysicalDeviceSurfaceSupportKHR);
    LOAD_INST(h, GetPhysicalDeviceSurfaceCapabilitiesKHR);
    LOAD_INST(h, GetPhysicalDeviceSurfaceFormatsKHR);
    LOAD_INST(h, DestroySurfaceKHR);
    LOAD_INST(h, CreateDevice);
    LOAD_INST(h, DestroyDevice);
    LOAD_INST(h, GetDeviceQueue);
    h->CreateSwapchainKHR =
        (PFN_vkCreateSwapchainKHR)h->gipa(h->inst, "vkCreateSwapchainKHR");
    h->DestroySwapchainKHR =
        (PFN_vkDestroySwapchainKHR)h->gipa(h->inst, "vkDestroySwapchainKHR");
    h->GetSwapchainImagesKHR =
        (PFN_vkGetSwapchainImagesKHR)h->gipa(h->inst, "vkGetSwapchainImagesKHR");
    h->AcquireNextImageKHR =
        (PFN_vkAcquireNextImageKHR)h->gipa(h->inst, "vkAcquireNextImageKHR");
    h->QueuePresentKHR = (PFN_vkQueuePresentKHR)h->gipa(h->inst, "vkQueuePresentKHR");
    if (!h->CreateSwapchainKHR || !h->DestroySwapchainKHR || !h->GetSwapchainImagesKHR ||
        !h->AcquireNextImageKHR || !h->QueuePresentKHR)
        goto fail;

    uint32_t pn = 0;
    h->EnumeratePhysicalDevices(h->inst, &pn, NULL);
    if (!pn) goto fail;
    VkPhysicalDevice phys[8];
    if (pn > 8) pn = 8;
    h->EnumeratePhysicalDevices(h->inst, &pn, phys);

    int32_t fam = -1;
    for (uint32_t p = 0; p < pn && fam < 0; ++p) {
        uint32_t qn = 0;
        h->GetPhysicalDeviceQueueFamilyProperties(phys[p], &qn, NULL);
        VkQueueFamilyProperties qf[32];
        if (qn > 32) qn = 32;
        h->GetPhysicalDeviceQueueFamilyProperties(phys[p], &qn, qf);
        for (uint32_t q = 0; q < qn; ++q) {
            VkBool32 support = 0;
            if (!(qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) || qf[q].queueCount == 0) continue;
            if (h->GetPhysicalDeviceSurfaceSupportKHR(phys[p], q, h->surface, &support) ==
                    VK_SUCCESS && support) {
                h->phys = phys[p];
                fam = (int32_t)q;
                break;
            }
        }
    }
    if (!h->phys || fam < 0) {
        VWH_LOG("vkhost: no graphics+present queue");
        goto fail;
    }
    h->qfam = (uint32_t)fam;

    PFN_vkEnumerateDeviceExtensionProperties enum_dev =
        (PFN_vkEnumerateDeviceExtensionProperties)h->gipa(
            h->inst, "vkEnumerateDeviceExtensionProperties");
    if (!enum_dev) goto fail;
    uint32_t dn = 0;
    enum_dev(h->phys, NULL, &dn, NULL);
    VkExtensionProperties *dext = (VkExtensionProperties *)calloc(dn ? dn : 1, sizeof *dext);
    if (!dext) goto fail;
    enum_dev(h->phys, NULL, &dn, dext);
    int have_swap = 0;
    for (uint32_t i = 0; i < dn; ++i)
        if (!strcmp(dext[i].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) have_swap = 1;
    free(dext);
    if (!have_swap) {
        VWH_LOG("vkhost: VK_KHR_swapchain missing");
        goto fail;
    }
    const char *dexts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci;
    memset(&qci, 0, sizeof qci);
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = h->qfam;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci;
    memset(&dci, 0, sizeof dci);
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dexts;
    if (h->CreateDevice(h->phys, &dci, NULL, &h->dev) != VK_SUCCESS) { VWH_LOG("device failed"); goto fail; }
    h->GetDeviceQueue(h->dev, h->qfam, 0, &h->queue);
    h->gdpa = (PFN_vkGetDeviceProcAddr)h->gipa(h->inst, "vkGetDeviceProcAddr");
    if (!h->gdpa) goto fail;

    LOAD_DEV(h, CreateCommandPool);
    LOAD_DEV(h, DestroyCommandPool);
    LOAD_DEV(h, ResetCommandPool);
    LOAD_DEV(h, AllocateCommandBuffers);
    LOAD_DEV(h, BeginCommandBuffer);
    LOAD_DEV(h, EndCommandBuffer);
    LOAD_DEV(h, QueueSubmit);
    LOAD_DEV(h, DeviceWaitIdle);
    LOAD_DEV(h, CreateFence);
    LOAD_DEV(h, DestroyFence);
    LOAD_DEV(h, ResetFences);
    LOAD_DEV(h, WaitForFences);
    LOAD_DEV(h, CreateSemaphore);
    LOAD_DEV(h, DestroySemaphore);
    LOAD_DEV(h, CreateBuffer);
    LOAD_DEV(h, DestroyBuffer);
    LOAD_DEV(h, GetBufferMemoryRequirements);
    LOAD_DEV(h, BindBufferMemory);
    LOAD_DEV(h, CreateImage);
    LOAD_DEV(h, DestroyImage);
    LOAD_DEV(h, GetImageMemoryRequirements);
    LOAD_DEV(h, BindImageMemory);
    LOAD_DEV(h, AllocateMemory);
    LOAD_DEV(h, FreeMemory);
    LOAD_DEV(h, MapMemory);
    LOAD_DEV(h, UnmapMemory);
    LOAD_DEV(h, CreateImageView);
    LOAD_DEV(h, DestroyImageView);
    LOAD_DEV(h, CmdPipelineBarrier);
    LOAD_DEV(h, CmdCopyBufferToImage);

    VkCommandPoolCreateInfo pci;
    memset(&pci, 0, sizeof pci);
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = h->qfam;
    if (h->CreateCommandPool(h->dev, &pci, NULL, &h->pool) != VK_SUCCESS) goto fail;
    VkCommandBufferAllocateInfo cbi;
    memset(&cbi, 0, sizeof cbi);
    cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbi.commandPool = h->pool;
    cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbi.commandBufferCount = 1;
    if (h->AllocateCommandBuffers(h->dev, &cbi, &h->cmd) != VK_SUCCESS) goto fail;
    VkFenceCreateInfo fci;
    memset(&fci, 0, sizeof fci);
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (h->CreateFence(h->dev, &fci, NULL, &h->fence) != VK_SUCCESS) goto fail;
    VkSemaphoreCreateInfo smi;
    memset(&smi, 0, sizeof smi);
    smi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (h->CreateSemaphore(h->dev, &smi, NULL, &h->sem_avail) != VK_SUCCESS) goto fail;

    if (!create_swapchain(h, w, hgt)) {
        VWH_LOG("vkhost: swapchain creation failed");
        goto fail;
    }

    /* Frozen frame, uploaded once as an sRGB texture. */
    {
        uint32_t gwi = (uint32_t)(gw > 0 ? gw : 1);
        uint32_t ghi = (uint32_t)(gh > 0 ? gh : 1);
        VkDeviceSize bytes = (VkDeviceSize)gwi * ghi * 4u;
        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory smem = VK_NULL_HANDLE;
        void *smap = NULL;
        VkBufferCreateInfo bi;
        memset(&bi, 0, sizeof bi);
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = bytes;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (h->CreateBuffer(h->dev, &bi, NULL, &staging) != VK_SUCCESS) goto fail;
        VkMemoryRequirements req;
        h->GetBufferMemoryRequirements(h->dev, staging, &req);
        int32_t t = mem_type_for(h, req.memoryTypeBits,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (t < 0) goto fail;
        VkMemoryAllocateInfo mai;
        memset(&mai, 0, sizeof mai);
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = (uint32_t)t;
        if (h->AllocateMemory(h->dev, &mai, NULL, &smem) != VK_SUCCESS) goto fail;
        if (h->BindBufferMemory(h->dev, staging, smem, 0) != VK_SUCCESS) goto fail;
        if (h->MapMemory(h->dev, smem, 0, VK_WHOLE_SIZE, 0, &smap) != VK_SUCCESS) goto fail;
        memcpy(smap, game_rgba, (size_t)bytes);

        VkImageCreateInfo gi;
        memset(&gi, 0, sizeof gi);
        gi.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        gi.imageType = VK_IMAGE_TYPE_2D;
        gi.format = VK_FORMAT_R8G8B8A8_SRGB;
        gi.extent.width = gwi;
        gi.extent.height = ghi;
        gi.extent.depth = 1;
        gi.mipLevels = 1;
        gi.arrayLayers = 1;
        gi.samples = VK_SAMPLE_COUNT_1_BIT;
        gi.tiling = VK_IMAGE_TILING_OPTIMAL;
        gi.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        gi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        gi.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (h->CreateImage(h->dev, &gi, NULL, &h->game_img) != VK_SUCCESS) goto fail;
        if (!bind_image(h, h->game_img, &h->game_mem)) goto fail;
        h->game_view = make_view(h, h->game_img, VK_FORMAT_R8G8B8A8_SRGB);
        if (!h->game_view) goto fail;

        if (!begin_now(h)) goto fail;
        VkImageMemoryBarrier b;
        memset(&b, 0, sizeof b);
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = h->game_img;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        h->CmdPipelineBarrier(h->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkBufferImageCopy c;
        memset(&c, 0, sizeof c);
        c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        c.imageSubresource.layerCount = 1;
        c.imageExtent.width = gwi;
        c.imageExtent.height = ghi;
        c.imageExtent.depth = 1;
        h->CmdCopyBufferToImage(h->cmd, staging, h->game_img,
                                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        memset(&b, 0, sizeof b);
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = h->game_img;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        h->CmdPipelineBarrier(h->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        if (!submit_now(h)) goto fail;
        h->UnmapMemory(h->dev, smem);
        h->DestroyBuffer(h->dev, staging, NULL);
        h->FreeMemory(h->dev, smem, NULL);
    }
    return h;

fail:
    vwh_destroy(h);
    return NULL;
}

void vwh_fill_config(vwh_host *h, velum_config_t *cfg) {
    if (!h || !cfg) return;
    cfg->backend = VELUM_BACKEND_VULKAN;
    cfg->be.vk.instance = (void *)h->inst;
    cfg->be.vk.physical_device = (void *)h->phys;
    cfg->be.vk.device = (void *)h->dev;
    cfg->be.vk.queue = (void *)h->queue;
    cfg->be.vk.queue_family = h->qfam;
    cfg->be.vk.get_instance_proc_addr = (void *)h->gipa;
    cfg->be.vk.get_device_proc_addr = (void *)h->gdpa;
    cfg->be.vk.has_dynamic_rendering = 0;
}

void vwh_size(const vwh_host *h, int *w, int *height) {
    if (!h) return;
    if (w) *w = (int)h->extent.width;
    if (height) *height = (int)h->extent.height;
}

int vwh_begin_frame(vwh_host *h, velum_frame_t *f) {
    if (!h || !f) return 0;
    uint32_t idx = 0;
    VkResult r = h->AcquireNextImageKHR(h->dev, h->sc, UINT64_MAX, h->sem_avail,
                                        VK_NULL_HANDLE, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        VWH_LOG("vkhost: swapchain out of date");
        return 0;
    }
    if (r != VK_SUCCESS) return 0;
    h->idx = idx;

    h->ResetFences(h->dev, 1, &h->fence);
    if (!begin_now(h)) return 0;
    h->in_frame = 1;

    f->be.vk.cmd_buffer = (void *)h->cmd;
    f->be.vk.target_image = (uint64_t)h->images[idx];
    f->be.vk.target_view = (uint64_t)h->views[idx];
    f->be.vk.target_format = h->format;
    f->be.vk.target_current_layout = (uint32_t)h->layouts[idx];
    f->be.vk.target_final_layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    f->be.vk.backdrop_image = (uint64_t)h->game_img;
    f->be.vk.backdrop_view = (uint64_t)h->game_view;
    f->width = h->extent.width;
    f->height = h->extent.height;
    f->target_is_srgb = (h->format == VK_FORMAT_B8G8R8A8_SRGB) ? 1 : 0;
    f->pre_transform_deg = (uint32_t)h->pre_deg;
    return 1;
}

int vwh_end_frame(vwh_host *h) {
    if (!h || !h->in_frame) return 0;
    h->in_frame = 0;
    if (h->EndCommandBuffer(h->cmd) != VK_SUCCESS) return 0;

    VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &h->sem_avail;
    si.pWaitDstStageMask = &wait;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &h->cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &h->sem_render[h->idx];
    if (h->QueueSubmit(h->queue, 1, &si, h->fence) != VK_SUCCESS) return 0;

    VkPresentInfoKHR pi;
    memset(&pi, 0, sizeof pi);
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &h->sem_render[h->idx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &h->sc;
    pi.pImageIndices = &h->idx;
    (void)h->QueuePresentKHR(h->queue, &pi);
    if (h->WaitForFences(h->dev, 1, &h->fence, VK_TRUE, 2000000000ull) != VK_SUCCESS) return 0;
    h->layouts[h->idx] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    return 1;
}

void vwh_destroy(vwh_host *h) {
    if (!h) return;
    if (h->dev) {
        if (h->DeviceWaitIdle) h->DeviceWaitIdle(h->dev);
        if (h->sem_render) {
            for (uint32_t i = 0; i < h->image_n; ++i)
                if (h->sem_render[i] && h->DestroySemaphore)
                    h->DestroySemaphore(h->dev, h->sem_render[i], NULL);
            free(h->sem_render);
        }
        if (h->sem_avail && h->DestroySemaphore)
            h->DestroySemaphore(h->dev, h->sem_avail, NULL);
        if (h->views) {
            for (uint32_t i = 0; i < h->image_n; ++i)
                if (h->views[i] && h->DestroyImageView)
                    h->DestroyImageView(h->dev, h->views[i], NULL);
            free(h->views);
        }
        free(h->images);
        free(h->layouts);
        if (h->sc && h->DestroySwapchainKHR) h->DestroySwapchainKHR(h->dev, h->sc, NULL);
        if (h->game_view && h->DestroyImageView)
            h->DestroyImageView(h->dev, h->game_view, NULL);
        if (h->game_img && h->DestroyImage) h->DestroyImage(h->dev, h->game_img, NULL);
        if (h->game_mem && h->FreeMemory) h->FreeMemory(h->dev, h->game_mem, NULL);
        if (h->fence && h->DestroyFence) h->DestroyFence(h->dev, h->fence, NULL);
        if (h->pool && h->DestroyCommandPool) h->DestroyCommandPool(h->dev, h->pool, NULL);
        if (h->DestroyDevice) h->DestroyDevice(h->dev, NULL);
    }
    if (h->surface && h->DestroySurfaceKHR) h->DestroySurfaceKHR(h->inst, h->surface, NULL);
    if (h->inst && h->DestroyInstance) h->DestroyInstance(h->inst, NULL);
    loader_close(h->lib);
    free(h);
}
