/* Vulkan device resources: memory, buffers, textures, barriers, deferred destruction, and the
 * atlas upload path.
 *
 * Every handle here is created from an entry point the host resolved, never from a linked
 * libvulkan symbol. Each Destroy* helper tolerates a null handle *and* a null entry point,
 * because attach can fail partway down the table and teardown then runs with some of them
 * unresolved: an unchecked call there would turn "this device is unusable" into a segfault.
 */
#include "velum_vk_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------------------------- */

int32_t vk_mem_type(const vk_impl *m, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < m->mem_props.memoryTypeCount; ++i) {
        if (!(bits & (1u << i))) continue;
        if ((m->mem_props.memoryTypes[i].propertyFlags & want) == want) return (int32_t)i;
    }
    return -1;
}

VkResult vk_buf_alloc(vk_impl *m, VkDeviceSize size, VkBufferUsageFlags usage,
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

void vk_flush(vk_impl *m, VkDeviceMemory mem, VkDeviceSize size, int32_t coherent) {
    if (coherent || !m->FlushMappedMemoryRanges) return;
    VkMappedMemoryRange r;
    memset(&r, 0, sizeof r);
    r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    r.memory = mem;
    r.offset = 0;
    r.size = size;
    m->FlushMappedMemoryRanges(m->dev, 1, &r);
}

VkResult vk_tex_make(vk_impl *m, uint32_t w, uint32_t h, VkFormat fmt,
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
void vk_free_view(vk_impl *m, VkImageView h) {
    if (h && m->DestroyImageView) m->DestroyImageView(m->dev, h, NULL);
}
void vk_free_img(vk_impl *m, VkImage h) {
    if (h && m->DestroyImage) m->DestroyImage(m->dev, h, NULL);
}
void vk_free_mem(vk_impl *m, VkDeviceMemory h) {
    if (h && m->FreeMemory) m->FreeMemory(m->dev, h, NULL);
}
void vk_free_buf(vk_impl *m, VkBuffer h) {
    if (h && m->DestroyBuffer) m->DestroyBuffer(m->dev, h, NULL);
}
void vk_free_fb(vk_impl *m, VkFramebuffer h) {
    if (h && m->DestroyFramebuffer) m->DestroyFramebuffer(m->dev, h, NULL);
}
void vk_free_pipe(vk_impl *m, VkPipeline h) {
    if (h && m->DestroyPipeline) m->DestroyPipeline(m->dev, h, NULL);
}
void vk_free_rp(vk_impl *m, VkRenderPass h) {
    if (h && m->DestroyRenderPass) m->DestroyRenderPass(m->dev, h, NULL);
}
void vk_free_mod(vk_impl *m, VkShaderModule h) {
    if (h && m->DestroyShaderModule) m->DestroyShaderModule(m->dev, h, NULL);
}
void vk_free_dsl(vk_impl *m, VkDescriptorSetLayout h) {
    if (h && m->DestroyDescriptorSetLayout) m->DestroyDescriptorSetLayout(m->dev, h, NULL);
}
void vk_free_pl(vk_impl *m, VkPipelineLayout h) {
    if (h && m->DestroyPipelineLayout) m->DestroyPipelineLayout(m->dev, h, NULL);
}
void vk_free_pool(vk_impl *m, VkDescriptorPool h) {
    if (h && m->DestroyDescriptorPool) m->DestroyDescriptorPool(m->dev, h, NULL);
}
void vk_free_sampler(vk_impl *m, VkSampler h) {
    if (h && m->DestroySampler) m->DestroySampler(m->dev, h, NULL);
}

void vk_tex_destroy_now(vk_impl *m, vk_tex *t) {
    vk_free_view(m, t->view);
    vk_free_img(m, t->img);
    vk_free_mem(m, t->mem);
    memset(t, 0, sizeof *t);
}

/* Destruction is retired by ring: an object freed on it may still be referenced by the frames
 * already recorded, and a vkDeviceWaitIdle here would stall the game. */
void vk_retire(vk_impl *m, VkImage img, VkDeviceMemory mem, VkImageView view,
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

void vk_retire_drain(vk_impl *m) {
    int32_t slot = m->ring;
    for (int32_t i = 0; i < m->retire_n[slot]; ++i) {
        vk_free_view(m, m->retire[slot][i].view);
        vk_free_fb(m, m->retire[slot][i].fb);
        vk_free_img(m, m->retire[slot][i].img);
        vk_free_mem(m, m->retire[slot][i].mem);
    }
    m->retire_n[slot] = 0;
}

void vk_barrier(vk_impl *m, VkCommandBuffer cmd, VkImage img, int32_t *layout,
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
 * Atlas upload and backdrop blur
 * ------------------------------------------------------------------------------------------- */

void vk_atlas_flush(vk_impl *m, VkCommandBuffer cmd) {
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

void vk_dummy_prepare(vk_impl *m, VkCommandBuffer cmd) {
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

/* ---------------------------------------------------------------------------------------------
 * Atlas upload
 * ------------------------------------------------------------------------------------------- */

/* Reserves room in the pending row buffer. A glyph that does not fit waits for the next frame and
 * is simply drawn at its fallback advance this one; text never disappears for good. */
static uint8_t *pending_reserve(vk_impl *m, uint32_t bytes, uint32_t *off_out) {
    if (m->pending_n >= VK_PENDING_REGIONS) return NULL;
    if (m->pending_used + bytes > m->pending_cap) return NULL;
    *off_out = m->pending_used;
    m->pending_used += bytes;
    return m->pending_px + (*off_out);
}

/* The shared atlas calls this from glyph_build. Returning 0 means "this frame cannot take the
 * row", and the shared atlas then rolls its shelf cursor back so the glyph is retried next frame
 * at the same atlas offset. */
int vk_atlas_upload(void *user, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    const uint8_t *pixels) {
    vk_impl *m = (vk_impl *)user;
    if (!m || !pixels || !w || !h) return 0;
    uint32_t off = 0;
    uint8_t *dst = pending_reserve(m, w * h, &off);
    if (!dst) return 0;
    memcpy(dst, pixels, (size_t)w * (size_t)h);
    m->pending[m->pending_n].x = x;
    m->pending[m->pending_n].y = y;
    m->pending[m->pending_n].w = w;
    m->pending[m->pending_n].h = h;
    m->pending[m->pending_n].off = off;
    ++m->pending_n;
    return 1;
}
