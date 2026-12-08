/* Shared state for the Vulkan backend, split across three translation units.
 *
 *   velum_vk_res.c    device resources: memory types, buffers, textures, barriers, deferred
 *                     destruction, the atlas upload callback and the per-frame atlas drain
 *   velum_vk_pipe.c   the static object graph: modules, descriptor set layouts, pipeline layouts,
 *                     render passes, pipelines, framebuffers, descriptor writes, the blur chain
 *   velum_vk.c        the frame: the command walk, batching, clipping, the clip stack, attach and
 *                     destroy
 *
 * Nothing here is public. Every Vulkan entry point is still a resolved pointer on vk_impl: this
 * backend never links libvulkan, so a ported game behind AdrenoTools or Turnip keeps working.
 */
#ifndef VELUM_VK_INTERNAL_H
#define VELUM_VK_INTERNAL_H

#include "velum_vk_abi.h"

#include "../velum_atlas.h"
#include "../velum_internal.h"

/* ---------------------------------------------------------------------------------------------
 * Capacity and constants
 * ------------------------------------------------------------------------------------------- */

#define VK_MAX_RECTS       4096
#define VK_MAX_TV          65536
#define VK_FRAMES          3
#define VK_STAGING_BYTES   (2u << 20)     /* 2 MiB per ring: a 4K frame's glyphs at 39 px */
#define VK_PENDING_REGIONS 384
#define VK_MAX_FORMATS     4
#define VK_MAX_FB          16
#define VK_RETIRE_SLOTS    (VK_FRAMES + 1)
#define VK_CLIP_STACK_MAX  8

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

/* A pending glyph row, copied into the ring's staging buffer before the frame's passes begin. */
typedef struct {
    uint32_t x, y, w, h, off;
} vk_region;

/* Pipelines for one attachment format. Built lazily on first use of that format, because a
 * pipeline's colour format is baked in at creation. */
typedef struct {
    VkFormat     fmt;
    VkRenderPass rp;                /* legacy path only; VK_NULL_HANDLE for dynamic rendering */
    VkRenderPass rp_load;           /* same, with LOAD_OP_LOAD: a toast-only frame */
    VkPipeline   backdrop, rect, text;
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

    /* Glyph atlas: the image the rows land in, plus the shared cache/emitter that fills it. */
    VkImage atlas_img;
    VkImageView atlas_view;
    VkDeviceMemory atlas_mem;
    int32_t atlas_layout;      /* VkImageLayout, tracked so barriers start from the truth */
    int32_t atlas_cleared;     /* the whole atlas has been cleared at least once */
    velum_atlas_t glyph_atlas;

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

    /* The context owns the theme; the atlas reads font_style per tier. */
    const velum_context_t *ctx;
    float W, H;
    int32_t encode_srgb;
    int32_t ring;

    VkFence fence;             /* kept only so a caller can probe; never waited on in a frame */
} vk_impl;

/* ---------------------------------------------------------------------------------------------
 * velum_vk_res.c
 * ------------------------------------------------------------------------------------------- */

int32_t vk_mem_type(const vk_impl *m, uint32_t bits, VkMemoryPropertyFlags want);
VkResult vk_buf_alloc(vk_impl *m, VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags props, VkBuffer *buf, VkDeviceMemory *mem,
                      void **mapped, int32_t *coherent);
void vk_flush(vk_impl *m, VkDeviceMemory mem, VkDeviceSize size, int32_t coherent);
VkResult vk_tex_make(vk_impl *m, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                     int32_t device_local, vk_tex *out);

void vk_free_view(vk_impl *m, VkImageView h);
void vk_free_img(vk_impl *m, VkImage h);
void vk_free_mem(vk_impl *m, VkDeviceMemory h);
void vk_free_buf(vk_impl *m, VkBuffer h);
void vk_free_fb(vk_impl *m, VkFramebuffer h);
void vk_free_pipe(vk_impl *m, VkPipeline h);
void vk_free_rp(vk_impl *m, VkRenderPass h);
void vk_free_mod(vk_impl *m, VkShaderModule h);
void vk_free_dsl(vk_impl *m, VkDescriptorSetLayout h);
void vk_free_pl(vk_impl *m, VkPipelineLayout h);
void vk_free_pool(vk_impl *m, VkDescriptorPool h);
void vk_free_sampler(vk_impl *m, VkSampler h);
void vk_tex_destroy_now(vk_impl *m, vk_tex *t);

void vk_retire(vk_impl *m, VkImage img, VkDeviceMemory mem, VkImageView view, VkFramebuffer fb);
void vk_retire_drain(vk_impl *m);
void vk_barrier(vk_impl *m, VkCommandBuffer cmd, VkImage img, int32_t *layout,
                VkImageLayout next, VkPipelineStageFlags src_stage, VkAccessFlags src_access,
                VkPipelineStageFlags dst_stage, VkAccessFlags dst_access);

/* The atlas upload callback: parks the row in the pending queue for this frame's drain. */
int  vk_atlas_upload(void *user, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     const uint8_t *pixels);
/* Drains the pending rows into the atlas image. Must run outside any render pass. */
void vk_atlas_flush(vk_impl *m, VkCommandBuffer cmd);
void vk_dummy_prepare(vk_impl *m, VkCommandBuffer cmd);

/* ---------------------------------------------------------------------------------------------
 * velum_vk_pipe.c
 * ------------------------------------------------------------------------------------------- */

VkShaderModule vk_make_module(vk_impl *m, const uint32_t *code, size_t words);
VkDescriptorSetLayout vk_make_dsl(vk_impl *m, const VkDescriptorSetLayoutBinding *b, uint32_t n);
VkPipelineLayout vk_make_pl(vk_impl *m, VkDescriptorSetLayout dsl);
VkRenderPass vk_make_rp(vk_impl *m, VkFormat fmt, VkAttachmentLoadOp load_op);
VkPipeline vk_make_pipe_full(vk_impl *m, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout pl,
                            VkFormat fmt, VkRenderPass rp, int32_t blend);
VkPipeline vk_make_pipe_text(vk_impl *m, VkPipelineLayout pl, VkFormat fmt, VkRenderPass rp);
VkPipeline vk_make_pipe_rect(vk_impl *m, VkFormat fmt, VkRenderPass rp);
vk_fmt_pipe *vk_fmt_pipe_get(vk_impl *m, VkFormat fmt);
VkFramebuffer vk_fb_for(vk_impl *m, VkRenderPass rp, VkImageView view, uint32_t w, uint32_t h);

void vk_write_tex1(vk_impl *m, VkDescriptorSet set, VkImageView view);
void vk_write_tex2(vk_impl *m, VkDescriptorSet set, VkImageView a, VkImageView b);
void vk_write_rect_buf(vk_impl *m, VkDescriptorSet set, VkBuffer buf);

/* Resizes (or creates) the three blur targets; old ones are retired, never waited on. */
int  vk_blur_resize(vk_impl *m, uint32_t w, uint32_t h);
/* One off-screen pass: render the fullscreen triangle into `dst`, reading `set`'s texture. */
void vk_blur_pass(vk_impl *m, VkCommandBuffer cmd, const vk_frame_u *u, VkPipeline pipe,
                  VkDescriptorSet set, vk_tex *dst);

#endif /* VELUM_VK_INTERNAL_H */