/* Built-in Vulkan backend: the same draw list, the same pixels, no loader dependency.
 *
 * DESIGN NOTES THAT MATTER
 *
 * 1. No <vulkan/vulkan.h> and no -lvulkan. Every entry point comes from the host's
 *    vkGetInstanceProcAddr / vkGetDeviceProcAddr, because a ported game may run behind
 *    AdrenoTools or Turnip where libvulkan.so is not the loader that served the instance. The
 *    struct shapes live in velum_vk_abi.h and are proven against the real headers by
 *    tools/check_vk_abi.py.
 *
 * 2. The host owns the command buffer and the swapchain. velum_frame_t::be.vk.cmd_buffer arrives
 *    already begun and *outside* any render pass, because this backend must do three things that
 *    are illegal inside one: transition and clear the glyph atlas, copy new glyph rows into it,
 *    and run the cached backdrop blur into its own off-screen targets. Everything is recorded
 *    here, in frame_begin, and frame_begin returns 1 so core skips draw/frame_end -- the same
 *    shape velum_metal.m uses.
 *
 * 3. Three frames in flight. Vertex/instance/staging buffers are ringed by frame index, and a
 *    deleted image (on resize) is retired for three frames before being destroyed, so no path
 *    ever calls vkDeviceWaitIdle -- a stall there would freeze the game behind the menu.
 *
 * 4. The shaders are ports of the MSL in src/metal/velum_metal.m, so a panel, its shadow, its
 *    blur and its glyphs must land on the same pixels in both backends. tools/compile_vk_shaders.py
 *    embeds the SPIR-V, so neither build needs shaderc.
 */
#include "../velum_internal.h"

#include "velum_vk_abi.h"
#include "velum_vk_font.h"
#include "velum_vk_spv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * Capacity and constants
 * ------------------------------------------------------------------------------------------- */

#define VK_MAX_RECTS      4096
#define VK_MAX_TV         65536
#define VK_ATLAS_W        2048
#define VK_ATLAS_H        2048
#define VK_GLYPH_SLOTS    8192
#define VK_FRAMES         3
#define VK_STAGING_BYTES  (1u << 20)     /* 1 MiB per ring: ~1000 glyphs at 32 px */
#define VK_PENDING_REGIONS 384
#define VK_MAX_FORMATS    4
#define VK_MAX_FB         16
#define VK_RETIRE_SLOTS   (VK_FRAMES + 1)
#define VK_CLIP_STACK_MAX 8

/* One entry of the clip stack: a clamped integer rect in target pixels. Metal keeps the same
 * 8-deep intersection stack, so a nested clip composes identically in both backends. */
typedef struct { int32_t x0, y0, x1, y1; } clip_rect_t;

/* The push-constant block, byte-identical to Metal's FrameU and to velum_common.glsl. 112 bytes,
 * under Vulkan's guaranteed 128-byte minimum, so no uniform buffer is needed anywhere. */
typedef struct { float v[4]; } vk_f4;

typedef struct {
    float size[2], pad0[2];
    float dim[4], uv0[4], uv1[4], cover[4], vign[4], flags[4];
} vk_frame_u;

/* rect buffer instance: 7 x vec4, matching RectInst in rect.vert/frag. */
typedef struct { vk_f4 a, f0, f1, p, sh, bd, g; } vk_rect;

/* text vertex: position in display pixels (the shader converts), uv, premultiplied colour. */
typedef struct { float x, y, u, v, r, g, b, a; } vk_tvert;

typedef struct {
    VkImage        img;
    VkImageView    view;
    VkDeviceMemory mem;
    uint32_t       w, h;
    int32_t        layout;          /* VkImageLayout, tracked so barriers use the truth */
} vk_tex;

typedef struct {
    uint32_t cp;
    float    size;
    float    u0, v0, u1, v1;
    float    ox, oy, w, h, advance;
    int32_t  used;
    /* 0 sans, 1 serif regular, 2 serif bold: part of the cache key, exactly as in the Metal
     * backend, so a live theme swap cannot hand back the other family's glyph. */
    uint8_t  style;
} vk_glyph;

/* A pending glyph row, copied into the ring's staging buffer before the frame's passes begin. */
typedef struct {
    uint32_t x, y, w, h, off;
} vk_region;

/* Pipelines for one attachment format. Built lazily on first use of that format, because a
 * pipeline's colour format is baked in at creation. */
typedef struct {
    VkFormat    fmt;
    VkRenderPass rp;                /* legacy path only; VK_NULL_HANDLE for dynamic rendering */
    VkRenderPass rp_load;           /* same, with LOAD_OP_LOAD: a toast-only frame */
    VkPipeline  backdrop, rect, text;
} vk_fmt_pipe;

typedef struct {
    VkRenderPass rp;
    uint32_t     w, h;
    VkFramebuffer fb;
    VkImageView  view;
} vk_fb_entry;

typedef struct {
    VkDevice dev;
    VkPhysicalDevice phys;
    VkQueue queue;
    VkPhysicalDeviceMemoryProperties mem_props;
    int32_t has_dynamic_rendering;

    /* Resolved entry points. */
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkCreateFence CreateFence;
    PFN_vkDestroyFence DestroyFence;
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
    PFN_vkFlushMappedMemoryRanges FlushMappedMemoryRanges;
    PFN_vkCreateImageView CreateImageView;
    PFN_vkDestroyImageView DestroyImageView;
    PFN_vkCreateSampler CreateSampler;
    PFN_vkDestroySampler DestroySampler;
    PFN_vkCreateShaderModule CreateShaderModule;
    PFN_vkDestroyShaderModule DestroyShaderModule;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout;
    PFN_vkCreatePipelineLayout CreatePipelineLayout;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
    PFN_vkCreateDescriptorPool CreateDescriptorPool;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    PFN_vkCreateRenderPass CreateRenderPass;
    PFN_vkDestroyRenderPass DestroyRenderPass;
    PFN_vkCreateFramebuffer CreateFramebuffer;
    PFN_vkDestroyFramebuffer DestroyFramebuffer;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines;
    PFN_vkDestroyPipeline DestroyPipeline;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage;
    PFN_vkCmdClearColorImage CmdClearColorImage;
    PFN_vkCmdBeginRenderPass CmdBeginRenderPass;
    PFN_vkCmdEndRenderPass CmdEndRenderPass;
    PFN_vkCmdSetViewport CmdSetViewport;
    PFN_vkCmdSetScissor CmdSetScissor;
    PFN_vkCmdBindPipeline CmdBindPipeline;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets;
    PFN_vkCmdBindVertexBuffers CmdBindVertexBuffers;
    PFN_vkCmdPushConstants CmdPushConstants;
    PFN_vkCmdDraw CmdDraw;
    PFN_vkCmdBeginRendering CmdBeginRendering;
    PFN_vkCmdEndRendering CmdEndRendering;
    PFN_vkGetPhysicalDeviceFormatProperties GetFormatProperties;

    /* Shader modules and the three layouts. */
    VkShaderModule m_full_vert, m_capture, m_down, m_up, m_backdrop_frag;
    VkShaderModule m_rect_vert, m_rect_frag, m_text_vert, m_text_frag;

    VkDescriptorSetLayout dsl_tex1, dsl_tex2, dsl_rect;
    VkPipelineLayout pl_tex1, pl_tex2, pl_rect;
    VkDescriptorPool pool;
    VkSampler sampler;

    /* Static descriptors: the atlas, and the five off-screen passes' sources. */
    VkDescriptorSet ds_text;
    VkDescriptorSet ds_blur[VK_FRAMES][4];   /* down1, down2, up1, up2 */

    /* Per-ring descriptors that name a frame's own textures. */
    VkDescriptorSet ds_game[VK_FRAMES];
    VkDescriptorSet ds_backdrop[VK_FRAMES];
    VkDescriptorSet ds_rect[VK_FRAMES];

    /* Per-ring host-visible buffers. */
    VkBuffer rect_buf[VK_FRAMES];
    VkDeviceMemory rect_mem[VK_FRAMES];
    void *rect_map[VK_FRAMES];
    VkBuffer tv_buf[VK_FRAMES];
    VkDeviceMemory tv_mem[VK_FRAMES];
    void *tv_map[VK_FRAMES];
    VkBuffer stg_buf[VK_FRAMES];
    VkDeviceMemory stg_mem[VK_FRAMES];
    void *stg_map[VK_FRAMES];

    /* Whether each ring's memory needs an explicit flush before the GPU reads it. */
    int32_t rect_coh[VK_FRAMES], tv_coh[VK_FRAMES], stg_coh[VK_FRAMES];

    /* Blur targets, all RGBA16F. */
    vk_tex half, quarter, eighth;
    uint32_t tex_w, tex_h;
    uint32_t blur_rev;
    int32_t blur_valid;
    VkRenderPass blur_rp;
    VkPipeline p_capture, p_down, p_up;   /* all RGBA16F, no blend */

    /* Glyph atlas. */
    VkImage atlas_img;
    VkImageView atlas_view;
    VkDeviceMemory atlas_mem;
    int32_t atlas_layout;      /* VkImageLayout, tracked so barriers start from the truth */
    int32_t atlas_cleared;     /* the whole atlas has been cleared at least once */
    vk_glyph *glyphs;
    uint32_t shelf_x, shelf_y, shelf_h;

    /* Pending atlas rows, drained at the start of the next frame. */
    uint8_t *pending_px;
    uint32_t pending_cap, pending_used;
    vk_region pending[VK_PENDING_REGIONS];
    int32_t pending_n;

    vk_tex dummy;              /* 1x1 opaque black, bound when the host has no backdrop */
    int32_t dummy_ready;

    vk_fmt_pipe fmts[VK_MAX_FORMATS];
    int32_t fmt_n;
    vk_fb_entry fbs[VK_MAX_FB];
    int32_t fb_n;

    /* Deferred destruction, keyed by the ring that must be finished with the object. */
    struct { VkImage img; VkDeviceMemory mem; VkImageView view; VkFramebuffer fb; } retire[VK_RETIRE_SLOTS][8];
    int32_t retire_n[VK_RETIRE_SLOTS];

    vk_rect *rects;
    vk_tvert *tvs;
    int32_t rect_base, n_rect, tv_base, n_tv;

    velum_vk_font_t *font;
    /* The context owns the theme; the glyph path reads font_style per tier. */
    const velum_context_t *ctx;
    float W, H;
    int32_t encode_srgb;
    int32_t ring;

    VkFence fence;             /* kept only so a caller can probe; never waited on in a frame */
} vk_impl;

/* ---------------------------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------------------------- */

static int32_t vk_mem_type(const vk_impl *m, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < m->mem_props.memoryTypeCount; ++i) {
        if (!(bits & (1u << i))) continue;
        if ((m->mem_props.memoryTypes[i].propertyFlags & want) == want) return (int32_t)i;
    }
    return -1;
}

static VkResult vk_buf_alloc(vk_impl *m, VkDeviceSize size, VkBufferUsageFlags usage,
                             VkMemoryPropertyFlags props, VkBuffer *buf,
                             VkDeviceMemory *mem, void **mapped, int32_t *coherent) {
    VkBufferCreateInfo bi;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (m->CreateBuffer(m->dev, &bi, NULL, buf) != VK_SUCCESS) return VK_ERROR_INITIALIZATION_FAILED;

    VkMemoryRequirements req;
    m->GetBufferMemoryRequirements(m->dev, *buf, &req);
    /* A host-visible buffer wants coherent memory too: it removes the flush, and every driver
     * that offers HOST_VISIBLE on a writeable type offers HOST_COHERENT alongside it. Falls back
     * to plain visible when it does not, with the flush performed per frame. */
    VkMemoryPropertyFlags want = props;
    if ((props & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
        !(props & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
        want |= VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    int32_t t = vk_mem_type(m, req.memoryTypeBits, want);
    if (t < 0) t = vk_mem_type(m, req.memoryTypeBits, props);
    if (t < 0) return VK_ERROR_FEATURE_NOT_PRESENT;

    VkMemoryAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)t;
    if (m->AllocateMemory(m->dev, &ai, NULL, mem) != VK_SUCCESS) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if (m->BindBufferMemory(m->dev, *buf, *mem, 0) != VK_SUCCESS) return VK_ERROR_INITIALIZATION_FAILED;

    if (mapped) {
        if (m->MapMemory(m->dev, *mem, 0, VK_WHOLE_SIZE, 0, mapped) != VK_SUCCESS) return VK_ERROR_MEMORY_MAP_FAILED;
    }
    if (coherent) {
        *coherent = (m->mem_props.memoryTypes[t].propertyFlags &
                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    }
    return VK_SUCCESS;
}

static void vk_flush(vk_impl *m, VkDeviceMemory mem, VkDeviceSize size, int32_t coherent) {
    if (coherent || !m->FlushMappedMemoryRanges) return;
    VkMappedMemoryRange r;
    memset(&r, 0, sizeof r);
    r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    r.memory = mem;
    r.offset = 0;
    r.size = size;
    m->FlushMappedMemoryRanges(m->dev, 1, &r);
}

static VkResult vk_tex_make(vk_impl *m, uint32_t w, uint32_t h, VkFormat fmt,
                            VkImageUsageFlags usage, int32_t device_local, vk_tex *out) {
    memset(out, 0, sizeof *out);
    VkImageCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent.width = w ? w : 1u;
    ci.extent.height = h ? h : 1u;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (m->CreateImage(m->dev, &ci, NULL, &out->img) != VK_SUCCESS)
        return VK_ERROR_INITIALIZATION_FAILED;

    VkMemoryRequirements req;
    m->GetImageMemoryRequirements(m->dev, out->img, &req);
    VkMemoryPropertyFlags props = device_local ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
                                               : (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    int32_t t = vk_mem_type(m, req.memoryTypeBits, props);
    if (t < 0) t = vk_mem_type(m, req.memoryTypeBits, 0);
    if (t < 0) return VK_ERROR_FEATURE_NOT_PRESENT;

    VkMemoryAllocateInfo ai;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)t;
    if (m->AllocateMemory(m->dev, &ai, NULL, &out->mem) != VK_SUCCESS)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if (m->BindImageMemory(m->dev, out->img, out->mem, 0) != VK_SUCCESS)
        return VK_ERROR_INITIALIZATION_FAILED;

    VkImageViewCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = out->img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (m->CreateImageView(m->dev, &vi, NULL, &out->view) != VK_SUCCESS)
        return VK_ERROR_INITIALIZATION_FAILED;

    out->w = w;
    out->h = h;
    out->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return VK_SUCCESS;
}

/* Destruction helpers.
 *
 * Every one tolerates a null handle *and* a null entry point, because attach can fail partway
 * down the entry-point table and the cleanup path then runs with some Destroy* unresolved. An
 * unchecked call there would turn "this device is unusable" into a segfault during teardown. */
static void vk_free_view(vk_impl *m, VkImageView h) {
    if (h && m->DestroyImageView) m->DestroyImageView(m->dev, h, NULL);
}
static void vk_free_img(vk_impl *m, VkImage h) {
    if (h && m->DestroyImage) m->DestroyImage(m->dev, h, NULL);
}
static void vk_free_mem(vk_impl *m, VkDeviceMemory h) {
    if (h && m->FreeMemory) m->FreeMemory(m->dev, h, NULL);
}
static void vk_free_buf(vk_impl *m, VkBuffer h) {
    if (h && m->DestroyBuffer) m->DestroyBuffer(m->dev, h, NULL);
}
static void vk_free_fb(vk_impl *m, VkFramebuffer h) {
    if (h && m->DestroyFramebuffer) m->DestroyFramebuffer(m->dev, h, NULL);
}
static void vk_free_pipe(vk_impl *m, VkPipeline h) {
    if (h && m->DestroyPipeline) m->DestroyPipeline(m->dev, h, NULL);
}
static void vk_free_rp(vk_impl *m, VkRenderPass h) {
    if (h && m->DestroyRenderPass) m->DestroyRenderPass(m->dev, h, NULL);
}
static void vk_free_mod(vk_impl *m, VkShaderModule h) {
    if (h && m->DestroyShaderModule) m->DestroyShaderModule(m->dev, h, NULL);
}
static void vk_free_dsl(vk_impl *m, VkDescriptorSetLayout h) {
    if (h && m->DestroyDescriptorSetLayout) m->DestroyDescriptorSetLayout(m->dev, h, NULL);
}
static void vk_free_pl(vk_impl *m, VkPipelineLayout h) {
    if (h && m->DestroyPipelineLayout) m->DestroyPipelineLayout(m->dev, h, NULL);
}
static void vk_free_pool(vk_impl *m, VkDescriptorPool h) {
    if (h && m->DestroyDescriptorPool) m->DestroyDescriptorPool(m->dev, h, NULL);
}
static void vk_free_sampler(vk_impl *m, VkSampler h) {
    if (h && m->DestroySampler) m->DestroySampler(m->dev, h, NULL);
}

static void vk_tex_destroy_now(vk_impl *m, vk_tex *t) {
    vk_free_view(m, t->view);
    vk_free_img(m, t->img);
    vk_free_mem(m, t->mem);
    memset(t, 0, sizeof *t);
}

/* Destruction is retired by ring: an object freed on it may still be referenced by the frames
 * already recorded, and a vkDeviceWaitIdle here would stall the game. */
static void vk_retire(vk_impl *m, VkImage img, VkDeviceMemory mem, VkImageView view,
                      VkFramebuffer fb) {
    int32_t slot = (m->ring + 1) % VK_RETIRE_SLOTS;
    if (m->retire_n[slot] >= 8) {
        /* Overflow: fall back to destroying the oldest entry outright. Losing one resize is far
         * better than a leak, and 8 objects per frame is well above what this backend creates. */
        slot = m->ring;
    }
    int32_t *n = &m->retire_n[slot];
    if (*n >= 8) *n = 7;
    m->retire[slot][*n].img = img;
    m->retire[slot][*n].mem = mem;
    m->retire[slot][*n].view = view;
    m->retire[slot][*n].fb = fb;
    ++*n;
}

static void vk_retire_drain(vk_impl *m) {
    int32_t slot = m->ring;
    for (int32_t i = 0; i < m->retire_n[slot]; ++i) {
        vk_free_view(m, m->retire[slot][i].view);
        vk_free_fb(m, m->retire[slot][i].fb);
        vk_free_img(m, m->retire[slot][i].img);
        vk_free_mem(m, m->retire[slot][i].mem);
    }
    m->retire_n[slot] = 0;
}

static void vk_barrier(vk_impl *m, VkCommandBuffer cmd, VkImage img, int32_t *layout,
                       VkImageLayout next, VkPipelineStageFlags src_stage,
                       VkAccessFlags src_access, VkPipelineStageFlags dst_stage,
                       VkAccessFlags dst_access) {
    if (*layout == next) {
        /* Same layout still needs a visibility barrier when the producer and consumer differ. */
        if (src_access == 0) return;
    }
    VkImageMemoryBarrier b;
    memset(&b, 0, sizeof b);
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = *layout;
    b.newLayout = next;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    m->CmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
    *layout = next;
}

/* ---------------------------------------------------------------------------------------------
 * Glyph cache
 * ------------------------------------------------------------------------------------------- */

static uint32_t glyph_lookup(vk_glyph *g, uint32_t cp, float size, uint8_t style) {
    uint32_t h = (cp * 2654435761u) ^ ((uint32_t)(size * 4.0f) * 40503u) ^ (uint32_t)style * 92345u;
    for (uint32_t i = 0; i < VK_GLYPH_SLOTS; ++i) {
        uint32_t k = (h + i) % VK_GLYPH_SLOTS;
        if (!g[k].used) return k;
        if (g[k].cp == cp && g[k].style == style && fabsf(g[k].size - size) < 0.02f) return k;
    }
    return VK_GLYPH_SLOTS;
}

static int atlas_alloc(vk_impl *m, int32_t w, int32_t h, float *u0, float *v0) {
    if (w <= 0 || h <= 0) return 0;
    if (m->shelf_x + (uint32_t)w + 1u > VK_ATLAS_W) {
        m->shelf_x = 1;
        m->shelf_y += m->shelf_h + 1;
        m->shelf_h = 0;
    }
    if (m->shelf_y + (uint32_t)h + 1u > VK_ATLAS_H) return 0;
    *u0 = (float)m->shelf_x / VK_ATLAS_W;
    *v0 = (float)m->shelf_y / VK_ATLAS_H;
    m->shelf_x += (uint32_t)w + 1;
    if ((uint32_t)h > m->shelf_h) m->shelf_h = (uint32_t)h;
    return 1;
}

/* Reserves room in the pending row buffer. A glyph that does not fit waits for the next frame
 * and is simply drawn at its fallback advance this one; text never disappears for good. */
static uint8_t *pending_reserve(vk_impl *m, uint32_t bytes, uint32_t *off_out) {
    if (m->pending_n >= VK_PENDING_REGIONS) return NULL;
    if (m->pending_used + bytes > m->pending_cap) return NULL;
    *off_out = m->pending_used;
    m->pending_used += bytes;
    return m->pending_px + (*off_out);
}

static int glyph_build(vk_impl *m, vk_glyph *g, uint32_t cp, float size, uint8_t style) {
    velum_glyph_bmp_t bmp;
    if (!velum_vk_font_rasterize(m->font, cp, size, (int32_t)style, &bmp)) return 0;

    g->cp = cp;
    g->size = size;
    g->style = style;
    g->advance = bmp.advance;

    if (!bmp.pixels || bmp.w <= 2 || bmp.h <= 2) {
        g->u0 = g->v0 = g->u1 = g->v1 = 0.0f;
        g->ox = g->oy = 0.0f;
        g->w = g->h = 0.0f;
        g->used = 1;
        free(bmp.pixels);
        return 1;
    }

    float u0 = 0.0f, v0 = 0.0f;
    if (!atlas_alloc(m, bmp.w, bmp.h, &u0, &v0)) {
        free(bmp.pixels);
        return 0;   /* atlas full: retry next frame rather than draw garbage */
    }

    uint32_t off = 0;
    uint8_t *dst = pending_reserve(m, (uint32_t)bmp.w * (uint32_t)bmp.h, &off);
    if (!dst) {
        free(bmp.pixels);
        return 0;   /* staging full this frame: retry next frame */
    }
    memcpy(dst, bmp.pixels, (size_t)bmp.w * (size_t)bmp.h);

    m->pending[m->pending_n].x = (uint32_t)(u0 * VK_ATLAS_W);
    m->pending[m->pending_n].y = (uint32_t)(v0 * VK_ATLAS_H);
    m->pending[m->pending_n].w = (uint32_t)bmp.w;
    m->pending[m->pending_n].h = (uint32_t)bmp.h;
    m->pending[m->pending_n].off = off;
    ++m->pending_n;

    g->ox = bmp.ox;
    g->oy = bmp.oy;
    g->w = (float)bmp.w;
    g->h = (float)bmp.h;
    g->u0 = u0;
    g->v0 = v0;
    g->u1 = u0 + (float)bmp.w / VK_ATLAS_W;
    g->v1 = v0 + (float)bmp.h / VK_ATLAS_H;
    g->used = 1;
    free(bmp.pixels);
    return 1;
}

/* The face family a text tier draws in: 0 sans, 1 serif, 2 serif bold. A title takes the bold
 * serif so a heading reads as a heading. Mirrors mtl_style_key in src/metal/velum_metal.m. */
static uint8_t vk_style_key(const vk_impl *m, int32_t tier) {
    if (!m || !m->ctx || m->ctx->theme.font_style != VELUM_FONT_SERIF) return 0;
    return (tier == 0) ? 2 : 1;
}

static const vk_glyph *glyph_get(vk_impl *m, uint32_t cp, float size, uint8_t style,
                                 float *advance) {
    uint32_t k = glyph_lookup(m->glyphs, cp, size, style);
    if (k >= VK_GLYPH_SLOTS) { *advance = size * 0.55f; return NULL; }
    if (!m->glyphs[k].used && !glyph_build(m, &m->glyphs[k], cp, size, style)) {
        *advance = size * 0.55f;
        return NULL;
    }
    *advance = m->glyphs[k].advance;
    return &m->glyphs[k];
}

/* ---------------------------------------------------------------------------------------------
 * UTF-8 and measurement
 * ------------------------------------------------------------------------------------------- */

static uint32_t utf8_next(const unsigned char **pp) {
    const unsigned char *p = *pp;
    uint32_t cp;
    if (p[0] < 0x80u) { cp = p[0]; *pp = p + 1; }
    else if ((p[0] & 0xE0u) == 0xC0u) {
        cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu); *pp = p + 2;
    } else if ((p[0] & 0xF0u) == 0xE0u) {
        cp = ((uint32_t)(p[0] & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) |
             (uint32_t)(p[2] & 0x3Fu); *pp = p + 3;
    } else {
        cp = ((uint32_t)(p[0] & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12) |
             ((uint32_t)(p[2] & 0x3Fu) << 6) | (uint32_t)(p[3] & 0x3Fu); *pp = p + 4;
    }
    return cp;
}

static float vk_measure(void *impl, const char *s, int32_t tier, float size_px) {
    if (!s || !*s) return 0.0f;
    vk_impl *m = (vk_impl *)impl;
    if (!m || !m->glyphs || !m->font) return velum_text_estimate(s, size_px);
    uint8_t style = vk_style_key(m, tier);

    float w = 0.0f;
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        uint32_t cp = utf8_next(&p);
        float adv = 0.0f;
        if (!glyph_get(m, cp, size_px, style, &adv)) adv = size_px * 0.55f;
        w += adv;
    }
    return w;
}

static velum_color_t premul(velum_color_t straight) {
    velum_color_t l = velum_color_linear(&straight);
    l.r *= l.a; l.g *= l.a; l.b *= l.a;
    return l;
}

/* ---------------------------------------------------------------------------------------------
 * Shader and pipeline construction
 * ------------------------------------------------------------------------------------------- */

static VkShaderModule make_module(vk_impl *m, const uint32_t *code, size_t words) {
    VkShaderModuleCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = words * 4u;
    ci.pCode = code;
    VkShaderModule mod = VK_NULL_HANDLE;
    if (m->CreateShaderModule(m->dev, &ci, NULL, &mod) != VK_SUCCESS) {
        fprintf(stderr, "velum vk: shader module creation failed\n");
        return VK_NULL_HANDLE;
    }
    return mod;
}

static VkDescriptorSetLayout make_dsl(vk_impl *m, const VkDescriptorSetLayoutBinding *b,
                                      uint32_t n) {
    VkDescriptorSetLayoutCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.bindingCount = n;
    ci.pBindings = b;
    VkDescriptorSetLayout d = VK_NULL_HANDLE;
    if (m->CreateDescriptorSetLayout(m->dev, &ci, NULL, &d) != VK_SUCCESS) return VK_NULL_HANDLE;
    return d;
}

static VkPipelineLayout make_pl(vk_impl *m, VkDescriptorSetLayout dsl) {
    VkPushConstantRange pc;
    pc.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = (uint32_t)sizeof(vk_frame_u);

    VkPipelineLayoutCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = 1;
    ci.pSetLayouts = &dsl;
    ci.pushConstantRangeCount = 1;
    ci.pPushConstantRanges = &pc;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    if (m->CreatePipelineLayout(m->dev, &ci, NULL, &pl) != VK_SUCCESS) return VK_NULL_HANDLE;
    return pl;
}

/* Two passes per format: one that clears the target (the whole-menu frame) and one that loads it
 * (a toast-only frame over a closed menu, where the host's own render is what the pills sit on).
 * `load_op` is the only difference, so the two cannot drift. */
static VkRenderPass make_rp(vk_impl *m, VkFormat fmt, VkAttachmentLoadOp load_op) {
    VkAttachmentDescription a;
    memset(&a, 0, sizeof a);
    a.format = fmt;
    a.samples = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp = load_op;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference ref;
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription sp;
    memset(&sp, 0, sizeof sp);
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &ref;

    VkRenderPassCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = 1;
    ci.pAttachments = &a;
    ci.subpassCount = 1;
    ci.pSubpasses = &sp;
    VkRenderPass rp = VK_NULL_HANDLE;
    if (m->CreateRenderPass(m->dev, &ci, NULL, &rp) != VK_SUCCESS) return VK_NULL_HANDLE;
    return rp;
}

/* A no-blend pass: the backdrop composite and the five blur stages write their result wholesale. */
static VkPipeline make_pipe_full(vk_impl *m, VkShaderModule vs, VkShaderModule fs,
                                 VkPipelineLayout pl, VkFormat fmt, VkRenderPass rp,
                                 int32_t blend) {
    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof stages);
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo ia;
    memset(&ia, 0, sizeof ia);
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp;
    memset(&vp, 0, sizeof vp);
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs;
    memset(&rs, 0, sizeof rs);
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms;
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState ba;
    memset(&ba, 0, sizeof ba);
    ba.blendEnable = blend ? VK_TRUE : VK_FALSE;
    if (blend) {
        /* Premultiplied, exactly like the Metal pipeline: the shader already multiplied by
         * alpha, so the source factor is ONE and must not be SRC_ALPHA. */
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ba.colorBlendOp = VK_BLEND_OP_ADD;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ba.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb;
    memset(&cb, 0, sizeof cb);
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;

    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &ds;
    ci.layout = pl;

    VkPipelineRenderingCreateInfo prc;
    if (m->has_dynamic_rendering) {
        memset(&prc, 0, sizeof prc);
        prc.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        prc.colorAttachmentCount = 1;
        prc.pColorAttachmentFormats = &fmt;
        ci.pNext = &prc;
        ci.renderPass = VK_NULL_HANDLE;
    } else {
        ci.renderPass = rp;
    }

    VkPipeline p = VK_NULL_HANDLE;
    if (m->CreateGraphicsPipelines(m->dev, VK_NULL_HANDLE, 1, &ci, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "velum vk: pipeline creation failed (format %d)\n", (int)fmt);
        return VK_NULL_HANDLE;
    }
    return p;
}

/* The text pipeline is the only one with vertex attributes: pos, uv, colour. */
static VkPipeline make_pipe_text(vk_impl *m, VkPipelineLayout pl, VkFormat fmt,
                                 VkRenderPass rp) {
    VkVertexInputBindingDescription bind;
    bind.binding = 0;
    bind.stride = (uint32_t)sizeof(vk_tvert);
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[3];
    memset(attrs, 0, sizeof attrs);
    attrs[0].location = 0; attrs[0].binding = 0; attrs[0].format = VK_FORMAT_R32G32_SFLOAT;
    attrs[0].offset = (uint32_t)offsetof(vk_tvert, x);
    attrs[1].location = 1; attrs[1].binding = 0; attrs[1].format = VK_FORMAT_R32G32_SFLOAT;
    attrs[1].offset = (uint32_t)offsetof(vk_tvert, u);
    attrs[2].location = 2; attrs[2].binding = 0; attrs[2].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[2].offset = (uint32_t)offsetof(vk_tvert, r);

    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof stages);
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m->m_text_vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m->m_text_frag;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia;
    memset(&ia, 0, sizeof ia);
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp;
    memset(&vp, 0, sizeof vp);
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs;
    memset(&rs, 0, sizeof rs);
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms;
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState ba;
    memset(&ba, 0, sizeof ba);
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb;
    memset(&cb, 0, sizeof cb);
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;

    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &ds;
    ci.layout = pl;

    VkPipelineRenderingCreateInfo prc;
    if (m->has_dynamic_rendering) {
        memset(&prc, 0, sizeof prc);
        prc.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        prc.colorAttachmentCount = 1;
        prc.pColorAttachmentFormats = &fmt;
        ci.pNext = &prc;
        ci.renderPass = VK_NULL_HANDLE;
    } else {
        ci.renderPass = rp;
    }

    VkPipeline p = VK_NULL_HANDLE;
    if (m->CreateGraphicsPipelines(m->dev, VK_NULL_HANDLE, 1, &ci, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "velum vk: text pipeline creation failed (format %d)\n", (int)fmt);
        return VK_NULL_HANDLE;
    }
    return p;
}

/* The instance-quad pipeline. Its vertex shader pulls from the rect SSBO, so it declares no
 * vertex input at all -- which is also why a host with a compact vertex format is not needed. */
static VkPipeline make_pipe_rect(vk_impl *m, VkFormat fmt, VkRenderPass rp) {
    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof stages);
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m->m_rect_vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m->m_rect_frag;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo ia;
    memset(&ia, 0, sizeof ia);
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;

    VkPipelineViewportStateCreateInfo vp;
    memset(&vp, 0, sizeof vp);
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs;
    memset(&rs, 0, sizeof rs);
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms;
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState ba;
    memset(&ba, 0, sizeof ba);
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb;
    memset(&cb, 0, sizeof cb);
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;

    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &ds;
    ci.layout = m->pl_rect;

    VkPipelineRenderingCreateInfo prc;
    if (m->has_dynamic_rendering) {
        memset(&prc, 0, sizeof prc);
        prc.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        prc.colorAttachmentCount = 1;
        prc.pColorAttachmentFormats = &fmt;
        ci.pNext = &prc;
        ci.renderPass = VK_NULL_HANDLE;
    } else {
        ci.renderPass = rp;
    }

    VkPipeline p = VK_NULL_HANDLE;
    if (m->CreateGraphicsPipelines(m->dev, VK_NULL_HANDLE, 1, &ci, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "velum vk: rect pipeline creation failed (format %d)\n", (int)fmt);
        return VK_NULL_HANDLE;
    }
    return p;
}

static vk_fmt_pipe *fmt_pipe(vk_impl *m, VkFormat fmt) {
    for (int32_t i = 0; i < m->fmt_n; ++i)
        if (m->fmts[i].fmt == fmt) return &m->fmts[i];
    if (m->fmt_n >= VK_MAX_FORMATS) return NULL;

    vk_fmt_pipe *p = &m->fmts[m->fmt_n++];
    memset(p, 0, sizeof *p);
    p->fmt = fmt;
    if (!m->has_dynamic_rendering) {
        p->rp = make_rp(m, fmt, VK_ATTACHMENT_LOAD_OP_CLEAR);
        if (!p->rp) { --m->fmt_n; return NULL; }
        p->rp_load = make_rp(m, fmt, VK_ATTACHMENT_LOAD_OP_LOAD);
        if (!p->rp_load) {
            vk_free_rp(m, p->rp);
            memset(p, 0, sizeof *p);
            --m->fmt_n;
            return NULL;
        }
    }
    p->backdrop = make_pipe_full(m, m->m_full_vert, m->m_backdrop_frag, m->pl_tex2, fmt, p->rp, 0);
    p->rect = make_pipe_rect(m, fmt, p->rp);
    p->text = make_pipe_text(m, m->pl_tex1, fmt, p->rp);
    if (!p->backdrop || !p->rect || !p->text) {
        --m->fmt_n;
        return NULL;
    }
    return p;
}

static VkFramebuffer fb_for(vk_impl *m, VkRenderPass rp, VkImageView view,
                            uint32_t w, uint32_t h) {
    for (int32_t i = 0; i < m->fb_n; ++i) {
        if (m->fbs[i].rp == rp && m->fbs[i].view == view &&
            m->fbs[i].w == w && m->fbs[i].h == h)
            return m->fbs[i].fb;
    }
    if (m->fb_n >= VK_MAX_FB) {
        /* Evict the oldest. It may still be referenced by a recorded frame, so it is retired for
         * VK_FRAMES frames rather than destroyed outright. */
        if (m->fbs[0].fb) vk_retire(m, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, m->fbs[0].fb);
        memmove(&m->fbs[0], &m->fbs[1], sizeof m->fbs[0] * (size_t)(VK_MAX_FB - 1));
        --m->fb_n;
    }
    VkFramebufferCreateInfo ci;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    ci.renderPass = rp;
    ci.attachmentCount = 1;
    ci.pAttachments = &view;
    ci.width = w;
    ci.height = h;
    ci.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    if (m->CreateFramebuffer(m->dev, &ci, NULL, &fb) != VK_SUCCESS) return VK_NULL_HANDLE;
    m->fbs[m->fb_n].rp = rp;
    m->fbs[m->fb_n].view = view;
    m->fbs[m->fb_n].w = w;
    m->fbs[m->fb_n].h = h;
    m->fbs[m->fb_n].fb = fb;
    ++m->fb_n;
    return fb;
}

/* ---------------------------------------------------------------------------------------------
 * Descriptor writes
 * ------------------------------------------------------------------------------------------- */

static void write_tex1(vk_impl *m, VkDescriptorSet set, VkImageView view) {
    VkDescriptorImageInfo ii;
    ii.sampler = m->sampler;
    ii.imageView = view;
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet w;
    memset(&w, 0, sizeof w);
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    m->UpdateDescriptorSets(m->dev, 1, &w, 0, NULL);
}

static void write_tex2(vk_impl *m, VkDescriptorSet set, VkImageView a, VkImageView b) {
    VkDescriptorImageInfo ii[2];
    memset(ii, 0, sizeof ii);
    ii[0].sampler = m->sampler;
    ii[0].imageView = a;
    ii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    ii[1] = ii[0];
    ii[1].imageView = b;

    VkWriteDescriptorSet w;
    memset(&w, 0, sizeof w);
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = 0;
    w.descriptorCount = 2;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = ii;
    m->UpdateDescriptorSets(m->dev, 1, &w, 0, NULL);
}

static void write_rect_buf(vk_impl *m, VkDescriptorSet set, VkBuffer buf) {
    VkDescriptorBufferInfo bi;
    bi.buffer = buf;
    bi.offset = 0;
    bi.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet w;
    memset(&w, 0, sizeof w);
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &bi;
    m->UpdateDescriptorSets(m->dev, 1, &w, 0, NULL);
}

/* ---------------------------------------------------------------------------------------------
 * Atlas upload and backdrop blur
 * ------------------------------------------------------------------------------------------- */

static void atlas_upload(vk_impl *m, VkCommandBuffer cmd) {
    /* Nothing new to upload and the atlas is already readable: no barrier, no copy, no cost. */
    if (m->atlas_cleared && m->pending_n == 0) return;

    int32_t need_clear = !m->atlas_cleared;

    vk_barrier(m, cmd, m->atlas_img, &m->atlas_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

    if (need_clear) {
        VkClearColorValue clear;
        memset(&clear, 0, sizeof clear);
        VkImageSubresourceRange r;
        r.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.baseMipLevel = 0;
        r.levelCount = 1;
        r.baseArrayLayer = 0;
        r.layerCount = 1;
        m->CmdClearColorImage(cmd, m->atlas_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              &clear, 1, &r);

        /* The clear and the row copies are both transfer writes on the same image, so without
         * this second dependency the copies are unordered against the clear. */
        if (m->pending_n > 0)
            vk_barrier(m, cmd, m->atlas_img, &m->atlas_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    }

    if (m->pending_n > 0) {
        memcpy(m->stg_map[m->ring], m->pending_px, m->pending_used);
        vk_flush(m, m->stg_mem[m->ring], m->pending_used, m->stg_coh[m->ring]);

        for (int32_t i = 0; i < m->pending_n; ++i) {
            const vk_region *r = &m->pending[i];
            VkBufferImageCopy c;
            memset(&c, 0, sizeof c);
            c.bufferOffset = r->off;
            c.bufferRowLength = r->w;
            c.bufferImageHeight = r->h;
            c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            c.imageSubresource.layerCount = 1;
            c.imageOffset.x = (int32_t)r->x;
            c.imageOffset.y = (int32_t)r->y;
            c.imageExtent.width = r->w;
            c.imageExtent.height = r->h;
            c.imageExtent.depth = 1;
            m->CmdCopyBufferToImage(cmd, m->stg_buf[m->ring], m->atlas_img,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }
    }

    vk_barrier(m, cmd, m->atlas_img, &m->atlas_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

    m->atlas_cleared = 1;
    m->pending_n = 0;
    m->pending_used = 0;
}

static void dummy_prepare(vk_impl *m, VkCommandBuffer cmd) {
    vk_barrier(m, cmd, m->dummy.img, &m->dummy.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue clear;
    memset(&clear, 0, sizeof clear);
    clear.float32[3] = 1.0f;
    VkImageSubresourceRange r;
    r.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.baseMipLevel = 0;
    r.levelCount = 1;
    r.baseArrayLayer = 0;
    r.layerCount = 1;
    m->CmdClearColorImage(cmd, m->dummy.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &r);
    vk_barrier(m, cmd, m->dummy.img, &m->dummy.layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

/* Resizes (or creates) the three blur targets. Old ones are retired, never waited on. */
static int blur_resize(vk_impl *m, uint32_t w, uint32_t h) {
    if (m->tex_w == w && m->tex_h == h && m->half.img) return 1;

    /* A framebuffer keys on the view it was built for. Once that view is gone the cached
     * framebuffer is a dangling handle, so drop those first, before the images are retired. */
    {
        int32_t keep = 0;
        for (int32_t i = 0; i < m->fb_n; ++i) {
            VkImageView v = m->fbs[i].view;
            if (v == m->half.view || v == m->quarter.view || v == m->eighth.view) {
                if (m->fbs[i].fb)
                    vk_retire(m, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, m->fbs[i].fb);
                continue;
            }
            m->fbs[keep++] = m->fbs[i];
        }
        m->fb_n = keep;
    }

    if (m->half.img) vk_retire(m, m->half.img, m->half.mem, m->half.view, 0);
    if (m->quarter.img) vk_retire(m, m->quarter.img, m->quarter.mem, m->quarter.view, 0);
    if (m->eighth.img) vk_retire(m, m->eighth.img, m->eighth.mem, m->eighth.view, 0);
    memset(&m->half, 0, sizeof m->half);
    memset(&m->quarter, 0, sizeof m->quarter);
    memset(&m->eighth, 0, sizeof m->eighth);

    uint32_t hw = w / 2 ? w / 2 : 1, hh = h / 2 ? h / 2 : 1;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (vk_tex_make(m, hw, hh, VK_FORMAT_R16G16B16A16_SFLOAT, usage, 1, &m->half) != VK_SUCCESS)
        return 0;
    if (vk_tex_make(m, hw / 2 ? hw / 2 : 1, hh / 2 ? hh / 2 : 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                    usage, 1, &m->quarter) != VK_SUCCESS)
        return 0;
    if (vk_tex_make(m, hw / 4 ? hw / 4 : 1, hh / 4 ? hh / 4 : 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                    usage, 1, &m->eighth) != VK_SUCCESS)
        return 0;

    /* The blur descriptors are NOT written here: sets belonging to the other rings may still be
     * referenced by frames already recorded. Each ring's four sets are written in frame_begin,
     * for that ring only, immediately before the passes that use them. */

    m->tex_w = w;
    m->tex_h = h;
    m->blur_valid = 0;
    return 1;
}

/* One off-screen pass: render the fullscreen triangle into `dst`, reading `set`'s texture. */
static void blur_pass(vk_impl *m, VkCommandBuffer cmd, const vk_frame_u *u, VkPipeline pipe,
                      VkDescriptorSet set, vk_tex *dst) {
    vk_barrier(m, cmd, dst->img, &dst->layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    VkClearValue clear;
    memset(&clear, 0, sizeof clear);

    VkRenderingAttachmentInfo att;
    VkRenderingInfo ri;
    VkRenderPassBeginInfo rpbi;
    VkViewport vp;
    VkRect2D sc;

    vp.x = 0.0f; vp.y = 0.0f;
    vp.width = (float)dst->w; vp.height = (float)dst->h;
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    sc.offset.x = 0; sc.offset.y = 0;
    sc.extent.width = dst->w; sc.extent.height = dst->h;

    if (m->has_dynamic_rendering) {
        memset(&att, 0, sizeof att);
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = dst->view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

        memset(&ri, 0, sizeof ri);
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = sc;
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &att;
        m->CmdBeginRendering(cmd, &ri);
    } else {
        VkFramebuffer fb = fb_for(m, m->blur_rp, dst->view, dst->w, dst->h);
        if (!fb) return;
        memset(&rpbi, 0, sizeof rpbi);
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = m->blur_rp;
        rpbi.framebuffer = fb;
        rpbi.renderArea = sc;
        rpbi.clearValueCount = 1;
        rpbi.pClearValues = &clear;
        m->CmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    }

    m->CmdSetViewport(cmd, 0, 1, &vp);
    m->CmdSetScissor(cmd, 0, 1, &sc);
    m->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    m->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pl_tex1, 0, 1, &set, 0, NULL);
    m->CmdPushConstants(cmd, m->pl_tex1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                        0, (uint32_t)sizeof *u, u);
    m->CmdDraw(cmd, 3, 1, 0, 0);

    if (m->has_dynamic_rendering) m->CmdEndRendering(cmd);
    else m->CmdEndRenderPass(cmd);

    /* Leave it readable: the next stage samples it, and the composite samples half res. */
    vk_barrier(m, cmd, dst->img, &dst->layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

/* ---------------------------------------------------------------------------------------------
 * Text emission
 * ------------------------------------------------------------------------------------------- */

static void push_glyph_quad(vk_impl *m, float x0, float y0, float x1, float y1,
                            float u0, float v0, float u1, float v1, velum_color_t col) {
    if (m->tv_base + m->n_tv + 6 > VK_MAX_TV) return;
    /* Display pixels, not NDC: text.vert does the conversion, so the geometry here is the same
     * as Metal's before its vertex shader. */
    vk_tvert q[6] = {
        { x0, y0, u0, v0, col.r, col.g, col.b, col.a },
        { x1, y0, u1, v0, col.r, col.g, col.b, col.a },
        { x0, y1, u0, v1, col.r, col.g, col.b, col.a },
        { x1, y0, u1, v0, col.r, col.g, col.b, col.a },
        { x1, y1, u1, v1, col.r, col.g, col.b, col.a },
        { x0, y1, u0, v1, col.r, col.g, col.b, col.a },
    };
    memcpy(&m->tvs[m->tv_base + m->n_tv], q, sizeof q);
    m->n_tv += 6;
}

static float emit_run(vk_impl *m, const char *s, const char *end, float pen, float base_y,
                      float size, velum_color_t col, float sc, uint8_t style) {
    const unsigned char *p = (const unsigned char *)s;
    const unsigned char *stop = (const unsigned char *)end;
    while (*p && p < stop) {
        uint32_t cp = utf8_next(&p);
        float adv = 0.0f;
        const vk_glyph *g = glyph_get(m, cp, size, style, &adv);
        if (g && g->u1 > g->u0)
            push_glyph_quad(m, pen + g->ox * sc, base_y - (g->oy + g->h) * sc,
                            pen + (g->ox + g->w) * sc, base_y - g->oy * sc,
                            g->u0, g->v0, g->u1, g->v1, col);
        pen += adv * sc;
    }
    return pen;
}

static void emit_text(vk_impl *m, const velum_cmd_t *k) {
    if (!m->font) return;
    float size = k->size > 0.0f ? k->size : 16.0f;
    const char *text = k->text;
    if (!text) return;
    const char *end = text + strlen(text);
    const char *ell = "\u2026";
    uint8_t style = vk_style_key(m, k->tier);
    float ell_w = 0.0f;
    float w = vk_measure(m, text, k->tier, size);

    /* A label wider than its column is cut at a codepoint boundary and closed with an ellipsis,
     * so a long German or Russian string never bleeds into the widget column beside it. */
    if (k->max_w > 0.0f && w > k->max_w) {
        ell_w = vk_measure(m, ell, k->tier, size);
        float budget = k->max_w - ell_w;
        if (budget < 0.0f) budget = 0.0f;
        const unsigned char *p = (const unsigned char *)text;
        const unsigned char *cut = p;
        float acc = 0.0f;
        while (*p) {
            uint32_t cp = utf8_next(&p);
            float adv = 0.0f;
            (void)glyph_get(m, cp, size, style, &adv);
            if (acc + adv > budget) break;
            acc += adv;
            cut = p;
        }
        end = (const char *)cut;
        w = acc + ell_w;
    }

    float x = k->x;
    float off_x = 0.0f;
    if (k->align == 1) off_x = (k->max_w - w) * 0.5f;
    else if (k->align == 2) off_x = k->max_w - w;

    velum_color_t col = premul(k->fill);
    float sc = k->scale > 0.0f ? k->scale : 1.0f;
    x += off_x * sc;
    float base_y = k->y + size * 0.86f * sc;
    float pen = emit_run(m, text, end, x, base_y, size, col, sc, style);
    if (ell_w > 0.0f)
        (void)emit_run(m, ell, ell + strlen(ell), pen, base_y, size, col, sc, style);
}

/* ---------------------------------------------------------------------------------------------
 * Batching
 * ------------------------------------------------------------------------------------------- */

static void flush_rects(vk_impl *m, VkCommandBuffer cmd, vk_frame_u *u,
                        const vk_fmt_pipe *p) {
    if (!m->n_rect) return;
    memcpy((vk_rect *)m->rect_map[m->ring] + m->rect_base, &m->rects[m->rect_base],
           sizeof(vk_rect) * (size_t)m->n_rect);
    vk_flush(m, m->rect_mem[m->ring],
             sizeof(vk_rect) * (VkDeviceSize)(m->rect_base + m->n_rect), m->rect_coh[m->ring]);

    u->pad0[0] = (float)m->rect_base;
    m->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->rect);
    m->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pl_rect, 0, 1,
                             &m->ds_rect[m->ring], 0, NULL);
    m->CmdPushConstants(cmd, m->pl_rect, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                        0, (uint32_t)sizeof *u, u);
    m->CmdDraw(cmd, 4, (uint32_t)m->n_rect, 0, 0);
    m->rect_base += m->n_rect;
    m->n_rect = 0;
}

static void flush_text(vk_impl *m, VkCommandBuffer cmd, vk_frame_u *u,
                       const vk_fmt_pipe *p) {
    if (!m->n_tv) return;
    memcpy((vk_tvert *)m->tv_map[m->ring] + m->tv_base, &m->tvs[m->tv_base],
           sizeof(vk_tvert) * (size_t)m->n_tv);
    vk_flush(m, m->tv_mem[m->ring],
             sizeof(vk_tvert) * (VkDeviceSize)(m->tv_base + m->n_tv), m->tv_coh[m->ring]);

    VkDeviceSize off = 0;
    m->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->text);
    m->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pl_tex1, 0, 1,
                             &m->ds_text, 0, NULL);
    m->CmdBindVertexBuffers(cmd, 0, 1, &m->tv_buf[m->ring], &off);
    m->CmdPushConstants(cmd, m->pl_tex1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                        0, (uint32_t)sizeof *u, u);
    m->CmdDraw(cmd, (uint32_t)m->n_tv, 1, (uint32_t)m->tv_base, 0);
    m->tv_base += m->n_tv;
    m->n_tv = 0;
}

/* Applies one clip-stack entry as the current scissor. An empty intersection is a legal
 * {0,0,0,0} rect, which every validation layer accepts and which draws nothing. */
static void vk_clip_apply(vk_impl *m, VkCommandBuffer cmd, const clip_rect_t *r) {
    VkRect2D sc;
    if (r->x1 <= r->x0 || r->y1 <= r->y0) {
        /* An empty intersection still needs a legal rect: {0,0,0,0} draws nothing and is inside
         * every target. Metal's clip_apply() does exactly the same. */
        sc.offset.x = 0;
        sc.offset.y = 0;
        sc.extent.width = 0u;
        sc.extent.height = 0u;
    } else {
        sc.offset.x = r->x0;
        sc.offset.y = r->y0;
        sc.extent.width = (uint32_t)(r->x1 - r->x0);
        sc.extent.height = (uint32_t)(r->y1 - r->y0);
    }
    m->CmdSetScissor(cmd, 0, 1, &sc);
}

/* ---------------------------------------------------------------------------------------------
 * Frame
 * ------------------------------------------------------------------------------------------- */

static int vk_frame_begin(void *impl, velum_context_t *c, const velum_frame_t *f) {
    vk_impl *m = (vk_impl *)impl;
    if (!m || !f) return 0;
    VkCommandBuffer cmd = (VkCommandBuffer)f->be.vk.cmd_buffer;
    if (!cmd) return 0;

    uint32_t W = f->width, H = f->height;
    if (!W || !H) return 0;
    m->W = (float)W;
    m->H = (float)H;
    m->encode_srgb = f->target_is_srgb ? 0 : 1;

    m->ring = (m->ring + 1) % VK_FRAMES;
    vk_retire_drain(m);
    m->rect_base = 0;
    m->n_rect = 0;
    m->tv_base = 0;
    m->n_tv = 0;

    /* Warm every glyph the frame will draw before any pass opens, so the atlas upload below has
     * the complete set of new rows and no pass ever needs a mid-frame copy. */
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || !k->text) continue;
        float size = k->size > 0.0f ? k->size : 16.0f;
        uint8_t style = vk_style_key(m, k->tier);
        for (const unsigned char *p = (const unsigned char *)k->text; *p; ) {
            uint32_t cp = utf8_next(&p);
            float adv = 0.0f;
            (void)glyph_get(m, cp, size, style, &adv);
        }
        float adv = 0.0f;
        (void)glyph_get(m, 0x2026u, size, style, &adv);   /* the ellipsis emit_text may append */
    }

    vk_frame_u u;
    memset(&u, 0, sizeof u);
    u.size[0] = m->W;
    u.size[1] = m->H;
    u.uv0[0] = f->backdrop_uv_rect[0]; u.uv0[1] = f->backdrop_uv_rect[1];
    u.uv1[0] = f->backdrop_uv_rect[2]; u.uv1[1] = f->backdrop_uv_rect[3];
    if (u.uv1[0] == 0.0f && u.uv1[1] == 0.0f) { u.uv1[0] = 1.0f; u.uv1[1] = 1.0f; }
    u.flags[0] = 1.15f;
    u.flags[1] = 1.0f;
    u.flags[2] = 1.0f;
    u.flags[3] = (float)m->encode_srgb;

    /* ---- Outside any render pass: dummy, atlas, blur, target transitions. ---- */
    if (!m->dummy_ready) { dummy_prepare(m, cmd); m->dummy_ready = 1; }
    atlas_upload(m, cmd);

    VkImageView game_view = (VkImageView)f->be.vk.backdrop_view;
    int32_t have_backdrop = game_view != VK_NULL_HANDLE;

    /* A frame with no backdrop command is a toast-only frame over a closed menu: the player is
     * looking at a live game frame, so nothing is blurred and the target keeps its contents. */
    int32_t has_backdrop_cmd = 0;
    for (int32_t i = 0; i < c->cmd_n; ++i)
        if (c->cmds[i].kind == VELUM_CMD_BACKDROP) { has_backdrop_cmd = 1; break; }

    if (have_backdrop && has_backdrop_cmd && blur_resize(m, W, H)) {
        if (!m->blur_valid || m->blur_rev != f->backdrop_revision) {
            write_tex1(m, m->ds_blur[m->ring][0], m->half.view);
            write_tex1(m, m->ds_blur[m->ring][1], m->quarter.view);
            write_tex1(m, m->ds_blur[m->ring][2], m->eighth.view);
            write_tex1(m, m->ds_blur[m->ring][3], m->quarter.view);
            write_tex1(m, m->ds_game[m->ring], game_view);
            blur_pass(m, cmd, &u, m->p_capture, m->ds_game[m->ring], &m->half);
            blur_pass(m, cmd, &u, m->p_down, m->ds_blur[m->ring][0], &m->quarter);
            blur_pass(m, cmd, &u, m->p_down, m->ds_blur[m->ring][1], &m->eighth);
            blur_pass(m, cmd, &u, m->p_up, m->ds_blur[m->ring][2], &m->quarter);
            blur_pass(m, cmd, &u, m->p_up, m->ds_blur[m->ring][3], &m->half);
            m->blur_rev = f->backdrop_revision;
            m->blur_valid = 1;
        }
    }

    write_tex2(m, m->ds_backdrop[m->ring],
               have_backdrop ? game_view : m->dummy.view,
               (have_backdrop && has_backdrop_cmd && m->blur_valid) ? m->half.view
                                                                   : (have_backdrop ? game_view
                                                                                    : m->dummy.view));
    /* A host that forgets to set the format gets the one a swapchain of this class would use,
     * rather than VK_FORMAT_UNDEFINED, which no pipeline can be built for. */
    VkFormat fmt = (VkFormat)f->be.vk.target_format;
    if (fmt == VK_FORMAT_UNDEFINED)
        fmt = f->target_is_srgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
    vk_fmt_pipe *pipes = fmt_pipe(m, fmt);
    if (!pipes) return 0;

    VkImageView target_view = (VkImageView)f->be.vk.target_view;
    if (!target_view) return 0;

    int32_t target_layout = (int32_t)f->be.vk.target_current_layout;
    /* The host's render is already in the target and is what the toasts must sit on. An
     * UNDEFINED layout means there are no defined contents to preserve. */
    int32_t load_target = (!has_backdrop_cmd && !have_backdrop &&
                           target_layout != VK_IMAGE_LAYOUT_UNDEFINED);
    VkPipelineStageFlags src_stage = target_layout == VK_IMAGE_LAYOUT_UNDEFINED
                                         ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                         : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkAccessFlags src_access = target_layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0
                                                                          : VK_ACCESS_MEMORY_WRITE_BIT;
    vk_barrier(m, cmd, (VkImage)f->be.vk.target_image, &target_layout,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, src_stage, src_access,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    /* ---- The menu itself. ---- */
    VkViewport vp;
    vp.x = 0.0f; vp.y = 0.0f;
    vp.width = m->W; vp.height = m->H;
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;

    VkRect2D full;
    full.offset.x = 0; full.offset.y = 0;
    full.extent.width = W; full.extent.height = H;

    VkClearValue clear;
    memset(&clear, 0, sizeof clear);
    /* Matches the Metal pass's clear colour: the panel's own dark base, visible for the one frame
     * before the backdrop composite covers it. */
    clear.color.float32[0] = 0.02f;
    clear.color.float32[1] = 0.025f;
    clear.color.float32[2] = 0.035f;
    clear.color.float32[3] = 1.0f;

    if (m->has_dynamic_rendering) {
        VkRenderingAttachmentInfo att;
        memset(&att, 0, sizeof att);
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = target_view;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = load_target ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.clearValue = clear;

        VkRenderingInfo ri;
        memset(&ri, 0, sizeof ri);
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = full;
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &att;
        m->CmdBeginRendering(cmd, &ri);
    } else {
        VkRenderPass active_rp = load_target ? pipes->rp_load : pipes->rp;
        VkFramebuffer fb = fb_for(m, active_rp, target_view, W, H);
        if (!fb) return 0;
        VkRenderPassBeginInfo rpbi;
        memset(&rpbi, 0, sizeof rpbi);
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = active_rp;
        rpbi.framebuffer = fb;
        rpbi.renderArea = full;
        rpbi.clearValueCount = load_target ? 0u : 1u;
        rpbi.pClearValues = load_target ? NULL : &clear;
        m->CmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    }

    m->CmdSetViewport(cmd, 0, 1, &vp);
    /* The clip stack: entry 0 is the whole target, and a push intersects with the current top.
     * Metal keeps the same 8-deep stack so the two backends emit identical pixels. */
    clip_rect_t clip_st[VK_CLIP_STACK_MAX];
    int32_t clip_depth = 1, clip_overflow = 0;
    clip_st[0].x0 = 0; clip_st[0].y0 = 0;
    clip_st[0].x1 = (int32_t)W; clip_st[0].y1 = (int32_t)H;
    vk_clip_apply(m, cmd, &clip_st[0]);

    /* A standalone previewer hands over a game texture instead of a pre-rendered target: draw it
     * sharp and un-dimmed, because there is no menu and therefore no scrim to apply. */
    if (!has_backdrop_cmd && have_backdrop) {
        u.dim[0] = 0.0f; u.dim[1] = 0.0f; u.dim[2] = 0.0f; u.dim[3] = 0.0f;
        u.vign[0] = 0.0f; u.vign[1] = 0.0f; u.vign[2] = 0.0f; u.vign[3] = 0.0f;
        u.flags[2] = 0.0f;
        m->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes->backdrop);
        m->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pl_tex2, 0, 1,
                                 &m->ds_backdrop[m->ring], 0, NULL);
        m->CmdPushConstants(cmd, m->pl_tex2,
                            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                            0, (uint32_t)sizeof u, &u);
        m->CmdDraw(cmd, 3, 1, 0, 0);
        u.flags[2] = 1.0f;
    }

    /* The walk below is deliberately the same shape as velum_metal.m's: a rect that follows text
     * is above it, so pending glyphs are flushed first, and a clip flushes both batches because a
     * scissor change applies to whatever is recorded after it. */
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        switch (k->kind) {
            case VELUM_CMD_BACKDROP: {
                flush_rects(m, cmd, &u, pipes);
                flush_text(m, cmd, &u, pipes);
                velum_color_t d = velum_color_linear(&k->fill);
                u.dim[0] = d.r; u.dim[1] = d.g; u.dim[2] = d.b; u.dim[3] = k->fill.a;
                velum_color_t v = velum_color_linear(&k->border);
                u.vign[0] = v.r; u.vign[1] = v.g; u.vign[2] = v.b; u.vign[3] = k->border.a;
                u.flags[2] = velum_clampf(k->glass, 0.0f, 1.0f);
                m->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes->backdrop);
                m->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m->pl_tex2, 0, 1,
                                         &m->ds_backdrop[m->ring], 0, NULL);
                m->CmdPushConstants(cmd, m->pl_tex2,
                                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                    0, (uint32_t)sizeof u, &u);
                m->CmdDraw(cmd, 3, 1, 0, 0);
                break;
            }
            case VELUM_CMD_RECT: {
                flush_text(m, cmd, &u, pipes);
                if (m->rect_base + m->n_rect >= VK_MAX_RECTS) flush_rects(m, cmd, &u, pipes);
                if (m->rect_base + m->n_rect >= VK_MAX_RECTS) break;
                vk_rect *r = &m->rects[m->rect_base + m->n_rect++];
                memset(r, 0, sizeof *r);
                r->a.v[0] = k->x + k->w * 0.5f;
                r->a.v[1] = k->y + k->h * 0.5f;
                r->a.v[2] = k->w * 0.5f;
                r->a.v[3] = k->h * 0.5f;
                velum_color_t t0 = premul(k->fill), t1 = premul(k->fill2);
                r->f0.v[0] = t0.r; r->f0.v[1] = t0.g; r->f0.v[2] = t0.b; r->f0.v[3] = t0.a;
                r->f1.v[0] = t1.r; r->f1.v[1] = t1.g; r->f1.v[2] = t1.b; r->f1.v[3] = t1.a;
                r->p.v[0] = k->radius;
                r->p.v[1] = k->border_w;
                r->p.v[2] = k->shadow_blur;
                r->p.v[3] = k->shadow_off;
                velum_color_t sc = velum_color_linear(&k->shadow);
                r->sh.v[0] = sc.r; r->sh.v[1] = sc.g; r->sh.v[2] = sc.b;
                r->sh.v[3] = k->shadow_alpha;
                velum_color_t bc = premul(k->border);
                r->bd.v[0] = bc.r; r->bd.v[1] = bc.g; r->bd.v[2] = bc.b; r->bd.v[3] = bc.a;
                r->g.v[0] = k->effect[0];
                r->g.v[1] = k->effect[1];
                r->g.v[2] = k->effect[2];
                r->g.v[3] = k->effect[3];
                break;
            }
            case VELUM_CMD_TEXT:
                flush_rects(m, cmd, &u, pipes);
                emit_text(m, k);
                break;
            case VELUM_CMD_CLIP: {
                flush_rects(m, cmd, &u, pipes);
                flush_text(m, cmd, &u, pipes);
                if (k->h < 0.0f) {
                    /* Pop: the previous intersection comes back. A pop past the cap is
                     * swallowed, so a balanced pair never underflows the stack. */
                    if (clip_overflow > 0) --clip_overflow;
                    else if (clip_depth > 1) --clip_depth;
                } else if (clip_depth < VK_CLIP_STACK_MAX) {
                    const clip_rect_t *top = &clip_st[clip_depth - 1];
                    clip_rect_t r;
                    float fx0 = fmaxf(k->x, 0.0f), fy0 = fmaxf(k->y, 0.0f);
                    float fx1 = fminf(k->x + k->w, m->W), fy1 = fminf(k->y + k->h, m->H);
                    r.x0 = (int32_t)fx0; r.y0 = (int32_t)fy0;
                    r.x1 = (int32_t)fx1; r.y1 = (int32_t)fy1;
                    if (r.x0 < top->x0) r.x0 = top->x0;
                    if (r.y0 < top->y0) r.y0 = top->y0;
                    if (r.x1 > top->x1) r.x1 = top->x1;
                    if (r.y1 > top->y1) r.y1 = top->y1;
                    clip_st[clip_depth++] = r;
                } else {
                    ++clip_overflow;
                }
                vk_clip_apply(m, cmd, &clip_st[clip_depth - 1]);
                break;
            }
            default:
                break;
        }
    }
    flush_rects(m, cmd, &u, pipes);
    flush_text(m, cmd, &u, pipes);

    if (m->has_dynamic_rendering) m->CmdEndRendering(cmd);
    else m->CmdEndRenderPass(cmd);

    /* ---- Hand the image on in the layout the host asked for. ---- */
    int32_t final_layout = (int32_t)f->be.vk.target_final_layout;
    if (final_layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
        VkPipelineStageFlags dst_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkAccessFlags dst_access = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        if (final_layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
            dst_stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
            dst_access = 0;
        } else if (final_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
            dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            dst_access = VK_ACCESS_TRANSFER_READ_BIT;
        } else if (final_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            dst_stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            dst_access = VK_ACCESS_SHADER_READ_BIT;
        }
        int32_t cur = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        vk_barrier(m, cmd, (VkImage)f->be.vk.target_image, &cur, (VkImageLayout)final_layout,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, dst_stage, dst_access);
    }
    return 1;
}

static int vk_draw(void *impl, const velum_cmd_t *cmds, int32_t n) {
    (void)impl; (void)cmds; (void)n;
    return 0;   /* everything is recorded in frame_begin */
}

static void vk_frame_end(void *impl) { (void)impl; }

/* ---------------------------------------------------------------------------------------------
 * Attach / destroy
 * ------------------------------------------------------------------------------------------- */

/* Loads m-><name> from the device, where <name> is the entry point without its "vk" prefix
 * (CreateBuffer -> vkCreateBuffer). The prefix is re-added for the symbol string, and the
 * PFN_vk<name> type already carries it, so the cast stays honest. */
#define VK_LOAD_DEV(name) \
    do { \
        m->name = (PFN_vk##name)m->GetDeviceProcAddr(m->dev, "vk" #name); \
        if (!m->name) { fprintf(stderr, "velum vk: missing entry point vk%s\n", #name); goto fail; } \
    } while (0)

static void vk_impl_destroy(vk_impl *m);

static void vk_destroy(void *impl) { vk_impl_destroy((vk_impl *)impl); }

int velum_vk_attach(velum_context_t *c) {
    if (!c) return -1;

    const void *inst = c->cfg.be.vk.instance;
    const void *phys = c->cfg.be.vk.physical_device;
    const void *dev = c->cfg.be.vk.device;
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)c->cfg.be.vk.get_instance_proc_addr;
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)c->cfg.be.vk.get_device_proc_addr;

    if (!dev || !phys || !inst || !gipa) {
        fprintf(stderr, "velum vk: the Vulkan backend needs instance, physical_device, device "
                        "and get_instance_proc_addr\n");
        return -1;
    }
    if (!gdpa) gdpa = (PFN_vkGetDeviceProcAddr)gipa((VkInstance)inst, "vkGetDeviceProcAddr");
    if (!gdpa) {
        fprintf(stderr, "velum vk: the host did not provide vkGetDeviceProcAddr\n");
        return -1;
    }

    vk_impl *m = (vk_impl *)calloc(1, sizeof *m);
    if (!m) return -1;

    m->dev = (VkDevice)dev;
    m->phys = (VkPhysicalDevice)phys;
    m->GetDeviceProcAddr = gdpa;
    m->has_dynamic_rendering = c->cfg.be.vk.has_dynamic_rendering ? 1 : 0;

    PFN_vkGetPhysicalDeviceMemoryProperties gpdmp =
        (PFN_vkGetPhysicalDeviceMemoryProperties)gipa((VkInstance)inst,
                                                      "vkGetPhysicalDeviceMemoryProperties");
    m->GetFormatProperties =
        (PFN_vkGetPhysicalDeviceFormatProperties)gipa((VkInstance)inst,
                                                      "vkGetPhysicalDeviceFormatProperties");
    if (!gpdmp || !m->GetFormatProperties) {
        fprintf(stderr, "velum vk: the host's vkGetInstanceProcAddr cannot resolve device queries\n");
        free(m);
        return -1;
    }
    gpdmp(m->phys, &m->mem_props);

    VK_LOAD_DEV(CreateBuffer);
    VK_LOAD_DEV(DestroyBuffer);
    VK_LOAD_DEV(GetBufferMemoryRequirements);
    VK_LOAD_DEV(BindBufferMemory);
    VK_LOAD_DEV(CreateImage);
    VK_LOAD_DEV(DestroyImage);
    VK_LOAD_DEV(GetImageMemoryRequirements);
    VK_LOAD_DEV(BindImageMemory);
    VK_LOAD_DEV(AllocateMemory);
    VK_LOAD_DEV(FreeMemory);
    VK_LOAD_DEV(MapMemory);
    VK_LOAD_DEV(UnmapMemory);
    VK_LOAD_DEV(FlushMappedMemoryRanges);
    VK_LOAD_DEV(CreateImageView);
    VK_LOAD_DEV(DestroyImageView);
    VK_LOAD_DEV(CreateSampler);
    VK_LOAD_DEV(DestroySampler);
    VK_LOAD_DEV(CreateShaderModule);
    VK_LOAD_DEV(DestroyShaderModule);
    VK_LOAD_DEV(CreateDescriptorSetLayout);
    VK_LOAD_DEV(DestroyDescriptorSetLayout);
    VK_LOAD_DEV(CreatePipelineLayout);
    VK_LOAD_DEV(DestroyPipelineLayout);
    VK_LOAD_DEV(CreateDescriptorPool);
    VK_LOAD_DEV(DestroyDescriptorPool);
    VK_LOAD_DEV(AllocateDescriptorSets);
    VK_LOAD_DEV(UpdateDescriptorSets);
    VK_LOAD_DEV(CreateRenderPass);
    VK_LOAD_DEV(DestroyRenderPass);
    VK_LOAD_DEV(CreateFramebuffer);
    VK_LOAD_DEV(DestroyFramebuffer);
    VK_LOAD_DEV(CreateGraphicsPipelines);
    VK_LOAD_DEV(DestroyPipeline);
    VK_LOAD_DEV(CmdPipelineBarrier);
    VK_LOAD_DEV(CmdCopyBufferToImage);
    VK_LOAD_DEV(CmdClearColorImage);
    VK_LOAD_DEV(CmdBeginRenderPass);
    VK_LOAD_DEV(CmdEndRenderPass);
    VK_LOAD_DEV(CmdSetViewport);
    VK_LOAD_DEV(CmdSetScissor);
    VK_LOAD_DEV(CmdBindPipeline);
    VK_LOAD_DEV(CmdBindDescriptorSets);
    VK_LOAD_DEV(CmdBindVertexBuffers);
    VK_LOAD_DEV(CmdPushConstants);
    VK_LOAD_DEV(CmdDraw);

    /* Dynamic rendering is only used when the host says the extension is on *and* the entry
     * points are actually resolvable; otherwise the render-pass path is the honest one. */
    if (m->has_dynamic_rendering) {
        m->CmdBeginRendering = (PFN_vkCmdBeginRendering)gdpa(m->dev, "vkCmdBeginRendering");
        if (!m->CmdBeginRendering)
            m->CmdBeginRendering = (PFN_vkCmdBeginRendering)gdpa(m->dev, "vkCmdBeginRenderingKHR");
        m->CmdEndRendering = (PFN_vkCmdEndRendering)gdpa(m->dev, "vkCmdEndRendering");
        if (!m->CmdEndRendering)
            m->CmdEndRendering = (PFN_vkCmdEndRendering)gdpa(m->dev, "vkCmdEndRenderingKHR");
        if (!m->CmdBeginRendering || !m->CmdEndRendering) {
            fprintf(stderr, "velum vk: dynamic rendering was declared but is not resolvable; "
                            "falling back to a render pass\n");
            m->has_dynamic_rendering = 0;
        }
    }

    m->rects = (vk_rect *)calloc(VK_MAX_RECTS, sizeof(vk_rect));
    m->tvs = (vk_tvert *)calloc(VK_MAX_TV, sizeof(vk_tvert));
    m->glyphs = (vk_glyph *)calloc(VK_GLYPH_SLOTS, sizeof(vk_glyph));
    m->pending_cap = VK_STAGING_BYTES;
    m->pending_px = (uint8_t *)malloc(m->pending_cap);
    if (!m->rects || !m->tvs || !m->glyphs || !m->pending_px) goto fail;

    /* Shader modules. */
    m->m_full_vert = make_module(m, k_spv_full_vert, K_SPV_FULL_VERT_WORDS);
    m->m_capture = make_module(m, k_spv_capture_frag, K_SPV_CAPTURE_FRAG_WORDS);
    m->m_down = make_module(m, k_spv_down_frag, K_SPV_DOWN_FRAG_WORDS);
    m->m_up = make_module(m, k_spv_up_frag, K_SPV_UP_FRAG_WORDS);
    m->m_backdrop_frag = make_module(m, k_spv_backdrop_frag, K_SPV_BACKDROP_FRAG_WORDS);
    m->m_rect_vert = make_module(m, k_spv_rect_vert, K_SPV_RECT_VERT_WORDS);
    m->m_rect_frag = make_module(m, k_spv_rect_frag, K_SPV_RECT_FRAG_WORDS);
    m->m_text_vert = make_module(m, k_spv_text_vert, K_SPV_TEXT_VERT_WORDS);
    m->m_text_frag = make_module(m, k_spv_text_frag, K_SPV_TEXT_FRAG_WORDS);
    if (!m->m_full_vert || !m->m_capture || !m->m_down || !m->m_up || !m->m_backdrop_frag ||
        !m->m_rect_vert || !m->m_rect_frag || !m->m_text_vert || !m->m_text_frag)
        goto fail;

    /* Descriptor set layouts: one texture, two textures, one storage buffer. */
    {
        VkDescriptorSetLayoutBinding b;
        b.binding = 0;
        b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        b.pImmutableSamplers = NULL;
        m->dsl_tex1 = make_dsl(m, &b, 1);

        VkDescriptorSetLayoutBinding b2[2];
        memset(b2, 0, sizeof b2);
        b2[0] = b;
        b2[1] = b;
        b2[1].binding = 1;
        m->dsl_tex2 = make_dsl(m, b2, 2);

        VkDescriptorSetLayoutBinding br;
        br.binding = 0;
        br.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        br.descriptorCount = 1;
        br.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        br.pImmutableSamplers = NULL;
        m->dsl_rect = make_dsl(m, &br, 1);
    }
    if (!m->dsl_tex1 || !m->dsl_tex2 || !m->dsl_rect) goto fail;

    m->pl_tex1 = make_pl(m, m->dsl_tex1);
    m->pl_tex2 = make_pl(m, m->dsl_tex2);
    m->pl_rect = make_pl(m, m->dsl_rect);
    if (!m->pl_tex1 || !m->pl_tex2 || !m->pl_rect) goto fail;

    /* Sampler: linear, clamp to edge, like Metal's. */
    {
        VkSamplerCreateInfo si;
        memset(&si, 0, sizeof si);
        si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter = VK_FILTER_LINEAR;
        si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = 0.0f;
        if (m->CreateSampler(m->dev, &si, NULL, &m->sampler) != VK_SUCCESS) goto fail;
    }

    /* Descriptor pool: every set this backend ever binds, allocated once up front. */
    {
        uint32_t sets = (uint32_t)(1 + VK_FRAMES * 4 + VK_FRAMES * 3);
        VkDescriptorPoolSize sizes[2];
        sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        sizes[0].descriptorCount = sets * 2u;
        sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        sizes[1].descriptorCount = sets;
        VkDescriptorPoolCreateInfo pi;
        memset(&pi, 0, sizeof pi);
        pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pi.maxSets = sets;
        pi.poolSizeCount = 2;
        pi.pPoolSizes = sizes;
        if (m->CreateDescriptorPool(m->dev, &pi, NULL, &m->pool) != VK_SUCCESS) goto fail;
    }

    {
        VkDescriptorSetLayout layouts[1 + VK_FRAMES * 7];
        uint32_t n = 0;
        for (uint32_t i = 0; i < 1u + VK_FRAMES * 7u; ++i) layouts[i] = VK_NULL_HANDLE;

        layouts[n++] = m->dsl_tex1;                       /* atlas */
        for (int32_t r = 0; r < VK_FRAMES; ++r) layouts[n++] = m->dsl_tex1;  /* game */
        for (int32_t r = 0; r < VK_FRAMES; ++r) layouts[n++] = m->dsl_tex2;  /* backdrop */
        for (int32_t r = 0; r < VK_FRAMES; ++r) layouts[n++] = m->dsl_rect;  /* rect */
        for (int32_t r = 0; r < VK_FRAMES; ++r)
            for (int32_t k = 0; k < 4; ++k) layouts[n++] = m->dsl_tex1;      /* blur */

        VkDescriptorSetAllocateInfo ai;
        memset(&ai, 0, sizeof ai);
        ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = m->pool;
        ai.descriptorSetCount = n;
        ai.pSetLayouts = layouts;

        VkDescriptorSet sets_buf[1 + VK_FRAMES * 7];
        if (m->AllocateDescriptorSets(m->dev, &ai, sets_buf) != VK_SUCCESS) goto fail;

        uint32_t i = 0;
        m->ds_text = sets_buf[i++];
        for (int32_t r = 0; r < VK_FRAMES; ++r) m->ds_game[r] = sets_buf[i++];
        for (int32_t r = 0; r < VK_FRAMES; ++r) m->ds_backdrop[r] = sets_buf[i++];
        for (int32_t r = 0; r < VK_FRAMES; ++r) m->ds_rect[r] = sets_buf[i++];
        for (int32_t r = 0; r < VK_FRAMES; ++r)
            for (int32_t k = 0; k < 4; ++k) m->ds_blur[r][k] = sets_buf[i++];
    }

    /* Ring buffers, all host visible so a frame never waits for a transfer. */
    for (int32_t r = 0; r < VK_FRAMES; ++r) {
        if (vk_buf_alloc(m, sizeof(vk_rect) * VK_MAX_RECTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, &m->rect_buf[r], &m->rect_mem[r],
                         &m->rect_map[r], &m->rect_coh[r]) != VK_SUCCESS)
            goto fail;
        /* The rect instances are bound once, here, because each ring owns its own buffer. */
        write_rect_buf(m, m->ds_rect[r], m->rect_buf[r]);
        if (vk_buf_alloc(m, sizeof(vk_tvert) * VK_MAX_TV, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, &m->tv_buf[r], &m->tv_mem[r],
                         &m->tv_map[r], &m->tv_coh[r]) != VK_SUCCESS)
            goto fail;
        if (vk_buf_alloc(m, VK_STAGING_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, &m->stg_buf[r], &m->stg_mem[r],
                         &m->stg_map[r], &m->stg_coh[r]) != VK_SUCCESS)
            goto fail;
    }

    /* Glyph atlas: R8, sampled, uploaded into. Cleared on first use. */
    {
        VkImageCreateInfo ci;
        memset(&ci, 0, sizeof ci);
        ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_R8_UNORM;
        ci.extent.width = VK_ATLAS_W;
        ci.extent.height = VK_ATLAS_H;
        ci.extent.depth = 1;
        ci.mipLevels = 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (m->CreateImage(m->dev, &ci, NULL, &m->atlas_img) != VK_SUCCESS) goto fail;

        VkMemoryRequirements req;
        m->GetImageMemoryRequirements(m->dev, m->atlas_img, &req);
        int32_t t = vk_mem_type(m, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (t < 0) goto fail;
        VkMemoryAllocateInfo ai;
        memset(&ai, 0, sizeof ai);
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = (uint32_t)t;
        if (m->AllocateMemory(m->dev, &ai, NULL, &m->atlas_mem) != VK_SUCCESS) goto fail;
        if (m->BindImageMemory(m->dev, m->atlas_img, m->atlas_mem, 0) != VK_SUCCESS) goto fail;

        VkImageViewCreateInfo vi;
        memset(&vi, 0, sizeof vi);
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = m->atlas_img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R8_UNORM;
        vi.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
        vi.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
        vi.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
        vi.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.layerCount = 1;
        if (m->CreateImageView(m->dev, &vi, NULL, &m->atlas_view) != VK_SUCCESS) goto fail;
        m->atlas_layout = 0;
        m->shelf_x = 1;
        m->shelf_y = 1;
        m->shelf_h = 0;
    }
    write_tex1(m, m->ds_text, m->atlas_view);

    /* A 1x1 stand-in for "the host has no backdrop this frame": Vulkan has no nil texture, and
     * binding nothing to a declared sampler is illegal. */
    if (vk_tex_make(m, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1,
                    &m->dummy) != VK_SUCCESS)
        goto fail;
    m->dummy_ready = 0;

    /* The blur pass target format is fixed, so its pipelines and pass are built once. */
    if (!m->has_dynamic_rendering) {
        m->blur_rp = make_rp(m, VK_FORMAT_R16G16B16A16_SFLOAT, VK_ATTACHMENT_LOAD_OP_CLEAR);
        if (!m->blur_rp) goto fail;
    }
    m->p_capture = make_pipe_full(m, m->m_full_vert, m->m_capture, m->pl_tex1,
                                  VK_FORMAT_R16G16B16A16_SFLOAT, m->blur_rp, 0);
    m->p_down = make_pipe_full(m, m->m_full_vert, m->m_down, m->pl_tex1,
                               VK_FORMAT_R16G16B16A16_SFLOAT, m->blur_rp, 0);
    m->p_up = make_pipe_full(m, m->m_full_vert, m->m_up, m->pl_tex1,
                             VK_FORMAT_R16G16B16A16_SFLOAT, m->blur_rp, 0);
    if (!m->p_capture || !m->p_down || !m->p_up) goto fail;

    /* Verify the two off-screen formats a driver could plausibly refuse before committing. */
    {
        VkFormatProperties fp;
        memset(&fp, 0, sizeof fp);
        m->GetFormatProperties(m->phys, VK_FORMAT_R16G16B16A16_SFLOAT, &fp);
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                                    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if ((fp.optimalTilingFeatures & need) != need) {
            fprintf(stderr, "velum vk: the device cannot render to RGBA16F; "
                            "the backdrop blur needs it\n");
            goto fail;
        }
    }

    m->ctx = c;
    m->font = velum_vk_font_create(c->cfg.locale, c->cfg.font_path);
    if (!m->font)
        fprintf(stderr, "velum vk: no glyph rasterizer available; text will be measured only\n");

    c->be.impl = m;
    c->be.frame_begin = vk_frame_begin;
    c->be.draw = vk_draw;
    c->be.frame_end = vk_frame_end;
    c->be.measure = vk_measure;
    c->be.destroy = vk_destroy;
    return 0;

fail:
    vk_impl_destroy(m);
    return -1;
}

static void vk_impl_destroy(vk_impl *m) {
    if (!m) return;
    if (m->dev) {
        velum_vk_font_destroy(m->font);

        for (int32_t s = 0; s < VK_RETIRE_SLOTS; ++s) {
            for (int32_t i = 0; i < m->retire_n[s]; ++i) {
                vk_free_view(m, m->retire[s][i].view);
                vk_free_fb(m, m->retire[s][i].fb);
                vk_free_img(m, m->retire[s][i].img);
                vk_free_mem(m, m->retire[s][i].mem);
            }
        }

        for (int32_t i = 0; i < m->fb_n; ++i)
            vk_free_fb(m, m->fbs[i].fb);

        for (int32_t i = 0; i < m->fmt_n; ++i) {
            vk_free_pipe(m, m->fmts[i].backdrop);
            vk_free_pipe(m, m->fmts[i].rect);
            vk_free_pipe(m, m->fmts[i].text);
            vk_free_rp(m, m->fmts[i].rp);
            vk_free_rp(m, m->fmts[i].rp_load);
        }
        vk_free_pipe(m, m->p_capture);
        vk_free_pipe(m, m->p_down);
        vk_free_pipe(m, m->p_up);
        vk_free_rp(m, m->blur_rp);

        vk_tex_destroy_now(m, &m->half);
        vk_tex_destroy_now(m, &m->quarter);
        vk_tex_destroy_now(m, &m->eighth);
        vk_tex_destroy_now(m, &m->dummy);

        vk_free_view(m, m->atlas_view);
        vk_free_img(m, m->atlas_img);
        vk_free_mem(m, m->atlas_mem);

        for (int32_t r = 0; r < VK_FRAMES; ++r) {
            if (m->UnmapMemory) {
                if (m->rect_map[r]) m->UnmapMemory(m->dev, m->rect_mem[r]);
                if (m->tv_map[r]) m->UnmapMemory(m->dev, m->tv_mem[r]);
                if (m->stg_map[r]) m->UnmapMemory(m->dev, m->stg_mem[r]);
            }
            vk_free_buf(m, m->rect_buf[r]);
            vk_free_buf(m, m->tv_buf[r]);
            vk_free_buf(m, m->stg_buf[r]);
            vk_free_mem(m, m->rect_mem[r]);
            vk_free_mem(m, m->tv_mem[r]);
            vk_free_mem(m, m->stg_mem[r]);
        }

        vk_free_pool(m, m->pool);
        vk_free_sampler(m, m->sampler);
        vk_free_pl(m, m->pl_rect);
        vk_free_pl(m, m->pl_tex2);
        vk_free_pl(m, m->pl_tex1);
        vk_free_dsl(m, m->dsl_rect);
        vk_free_dsl(m, m->dsl_tex2);
        vk_free_dsl(m, m->dsl_tex1);

        vk_free_mod(m, m->m_full_vert);
        vk_free_mod(m, m->m_capture);
        vk_free_mod(m, m->m_down);
        vk_free_mod(m, m->m_up);
        vk_free_mod(m, m->m_backdrop_frag);
        vk_free_mod(m, m->m_rect_vert);
        vk_free_mod(m, m->m_rect_frag);
        vk_free_mod(m, m->m_text_vert);
        vk_free_mod(m, m->m_text_frag);
    }

    free(m->rects);
    free(m->tvs);
    free(m->glyphs);
    free(m->pending_px);
    free(m);
}