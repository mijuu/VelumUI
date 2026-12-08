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
 */#include "velum_vk_internal.h"
#include "velum_vk_spv.h"

#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * Text
 * ------------------------------------------------------------------------------------------- */

static float vk_measure(void *impl, const char *s, int32_t tier, float size_px) {
    vk_impl *m = (vk_impl *)impl;
    if (!m) return velum_text_estimate(s, size_px);
    return velum_atlas_measure(&m->glyph_atlas, m->ctx, s, tier, size_px);
}

/* A runtime locale change: reopen the face chain and drop the cached glyphs. The Vulkan staging
 * ring is untouched, because the next frame's warm pass is what uploads the new rows. */
static void vk_set_locale(void *impl, const char *locale, const char *font_path) {
    vk_impl *m = (vk_impl *)impl;
    if (!m) return;
    velum_atlas_set_locale(&m->glyph_atlas, locale, font_path);
}

/* The shared atlas hands over display pixels; Vulkan's text.vert converts them, so the geometry
 * here is the same as Metal's before its own vertex shader runs. */
static void vk_push_quad(void *user, float x0, float y0, float x1, float y1,
                         float u0, float v0, float u1, float v1, velum_color_t col) {
    vk_impl *m = (vk_impl *)user;
    if (m->tv_base + m->n_tv + 6 > VK_MAX_TV) return;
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

static int vk_render(void *impl, velum_context_t *c, const velum_frame_t *f) {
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
     * the complete set of new rows and no pass ever needs a mid-frame copy. A crowded atlas is
     * reset and re-warmed here; the result says the texture changed and needs one more frame. */
    if (velum_atlas_warm_cmds(&m->glyph_atlas, c, c->cmds, c->cmd_n)) c->chrome_dirty = 1;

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
    if (!m->dummy_ready) { vk_dummy_prepare(m, cmd); m->dummy_ready = 1; }
    vk_atlas_flush(m, cmd);

    VkImageView game_view = (VkImageView)f->be.vk.backdrop_view;
    int32_t have_backdrop = game_view != VK_NULL_HANDLE;

    /* A frame with no backdrop command is a toast-only frame over a closed menu: the player is
     * looking at a live game frame, so nothing is blurred and the target keeps its contents. */
    int32_t has_backdrop_cmd = 0;
    for (int32_t i = 0; i < c->cmd_n; ++i)
        if (c->cmds[i].kind == VELUM_CMD_BACKDROP) { has_backdrop_cmd = 1; break; }

    if (have_backdrop && has_backdrop_cmd && vk_blur_resize(m, W, H)) {
        if (!m->blur_valid || m->blur_rev != f->backdrop_revision) {
            vk_write_tex1(m, m->ds_blur[m->ring][0], m->half.view);
            vk_write_tex1(m, m->ds_blur[m->ring][1], m->quarter.view);
            vk_write_tex1(m, m->ds_blur[m->ring][2], m->eighth.view);
            vk_write_tex1(m, m->ds_blur[m->ring][3], m->quarter.view);
            vk_write_tex1(m, m->ds_game[m->ring], game_view);
            vk_blur_pass(m, cmd, &u, m->p_capture, m->ds_game[m->ring], &m->half);
            vk_blur_pass(m, cmd, &u, m->p_down, m->ds_blur[m->ring][0], &m->quarter);
            vk_blur_pass(m, cmd, &u, m->p_down, m->ds_blur[m->ring][1], &m->eighth);
            vk_blur_pass(m, cmd, &u, m->p_up, m->ds_blur[m->ring][2], &m->quarter);
            vk_blur_pass(m, cmd, &u, m->p_up, m->ds_blur[m->ring][3], &m->half);
            m->blur_rev = f->backdrop_revision;
            m->blur_valid = 1;
        }
    }

    vk_write_tex2(m, m->ds_backdrop[m->ring],
               have_backdrop ? game_view : m->dummy.view,
               (have_backdrop && has_backdrop_cmd && m->blur_valid) ? m->half.view
                                                                   : (have_backdrop ? game_view
                                                                                    : m->dummy.view));
    /* A host that forgets to set the format gets the one a swapchain of this class would use,
     * rather than VK_FORMAT_UNDEFINED, which no pipeline can be built for. */
    VkFormat fmt = (VkFormat)f->be.vk.target_format;
    if (fmt == VK_FORMAT_UNDEFINED)
        fmt = f->target_is_srgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
    vk_fmt_pipe *pipes = vk_fmt_pipe_get(m, fmt);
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
        VkFramebuffer fb = vk_fb_for(m, active_rp, target_view, W, H);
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
                velum_color_t t0 = velum_premul_linear(k->fill), t1 = velum_premul_linear(k->fill2);
                r->f0.v[0] = t0.r; r->f0.v[1] = t0.g; r->f0.v[2] = t0.b; r->f0.v[3] = t0.a;
                r->f1.v[0] = t1.r; r->f1.v[1] = t1.g; r->f1.v[2] = t1.b; r->f1.v[3] = t1.a;
                r->p.v[0] = k->radius;
                r->p.v[1] = k->border_w;
                r->p.v[2] = k->shadow_blur;
                r->p.v[3] = k->shadow_off;
                velum_color_t sc = velum_color_linear(&k->shadow);
                r->sh.v[0] = sc.r; r->sh.v[1] = sc.g; r->sh.v[2] = sc.b;
                r->sh.v[3] = k->shadow_alpha;
                velum_color_t bc = velum_premul_linear(k->border);
                r->bd.v[0] = bc.r; r->bd.v[1] = bc.g; r->bd.v[2] = bc.b; r->bd.v[3] = bc.a;
                r->g.v[0] = k->effect[0];
                r->g.v[1] = k->effect[1];
                r->g.v[2] = k->effect[2];
                r->g.v[3] = k->effect[3];
                break;
            }
            case VELUM_CMD_TEXT:
                flush_rects(m, cmd, &u, pipes);
                velum_atlas_emit_text(&m->glyph_atlas, c, k, vk_push_quad, m);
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

/* ---------------------------------------------------------------------------------------------
 * Attach / destroy
 * ------------------------------------------------------------------------------------------- */

/* Loads m-><name> from the device, where <name> is the entry point without its "vk" prefix
 * (CreateBuffer -> vkCreateBuffer). The prefix is re-added for the symbol string, and the
 * PFN_vk<name> type already carries it, so the cast stays honest. */
#define VK_LOAD_DEV(name) \
    do { \
        m->name = (PFN_vk##name)m->GetDeviceProcAddr(m->dev, "vk" #name); \
        if (!m->name) { \
            velum_log(c, VELUM_LOG_ERROR, "missing entry point vk%s", #name); \
            goto fail; \
        } \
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
        velum_log(c, VELUM_LOG_ERROR,
                  "the Vulkan backend needs instance, physical_device, device and "
                  "get_instance_proc_addr");
        return -1;
    }
    if (!gdpa) gdpa = (PFN_vkGetDeviceProcAddr)gipa((VkInstance)inst, "vkGetDeviceProcAddr");
    if (!gdpa) {
        velum_log(c, VELUM_LOG_ERROR, "the host did not provide vkGetDeviceProcAddr");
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
        velum_log(c, VELUM_LOG_ERROR,
                  "the host's vkGetInstanceProcAddr cannot resolve device queries");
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
            velum_log(c, VELUM_LOG_WARN,
                      "dynamic rendering was declared but is not resolvable; falling back to a "
                      "render pass");
            m->has_dynamic_rendering = 0;
        }
    }

    m->rects = (vk_rect *)calloc(VK_MAX_RECTS, sizeof(vk_rect));
    m->tvs = (vk_tvert *)calloc(VK_MAX_TV, sizeof(vk_tvert));
    m->pending_cap = VK_STAGING_BYTES;
    m->pending_px = (uint8_t *)malloc(m->pending_cap);
    if (!m->rects || !m->tvs || !m->pending_px) goto fail;

    /* Shader modules. */
    m->m_full_vert = vk_make_module(m, k_spv_full_vert, K_SPV_FULL_VERT_WORDS);
    m->m_capture = vk_make_module(m, k_spv_capture_frag, K_SPV_CAPTURE_FRAG_WORDS);
    m->m_down = vk_make_module(m, k_spv_down_frag, K_SPV_DOWN_FRAG_WORDS);
    m->m_up = vk_make_module(m, k_spv_up_frag, K_SPV_UP_FRAG_WORDS);
    m->m_backdrop_frag = vk_make_module(m, k_spv_backdrop_frag, K_SPV_BACKDROP_FRAG_WORDS);
    m->m_rect_vert = vk_make_module(m, k_spv_rect_vert, K_SPV_RECT_VERT_WORDS);
    m->m_rect_frag = vk_make_module(m, k_spv_rect_frag, K_SPV_RECT_FRAG_WORDS);
    m->m_text_vert = vk_make_module(m, k_spv_text_vert, K_SPV_TEXT_VERT_WORDS);
    m->m_text_frag = vk_make_module(m, k_spv_text_frag, K_SPV_TEXT_FRAG_WORDS);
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
        m->dsl_tex1 = vk_make_dsl(m, &b, 1);

        VkDescriptorSetLayoutBinding b2[2];
        memset(b2, 0, sizeof b2);
        b2[0] = b;
        b2[1] = b;
        b2[1].binding = 1;
        m->dsl_tex2 = vk_make_dsl(m, b2, 2);

        VkDescriptorSetLayoutBinding br;
        br.binding = 0;
        br.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        br.descriptorCount = 1;
        br.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        br.pImmutableSamplers = NULL;
        m->dsl_rect = vk_make_dsl(m, &br, 1);
    }
    if (!m->dsl_tex1 || !m->dsl_tex2 || !m->dsl_rect) goto fail;

    m->pl_tex1 = vk_make_pl(m, m->dsl_tex1);
    m->pl_tex2 = vk_make_pl(m, m->dsl_tex2);
    m->pl_rect = vk_make_pl(m, m->dsl_rect);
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
        vk_write_rect_buf(m, m->ds_rect[r], m->rect_buf[r]);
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
        ci.extent.width = VELUM_ATLAS_W;
        ci.extent.height = VELUM_ATLAS_H;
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
    }
    vk_write_tex1(m, m->ds_text, m->atlas_view);

    /* A 1x1 stand-in for "the host has no backdrop this frame": Vulkan has no nil texture, and
     * binding nothing to a declared sampler is illegal. */
    if (vk_tex_make(m, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1,
                    &m->dummy) != VK_SUCCESS)
        goto fail;
    m->dummy_ready = 0;

    /* The blur pass target format is fixed, so its pipelines and pass are built once. */
    if (!m->has_dynamic_rendering) {
        m->blur_rp = vk_make_rp(m, VK_FORMAT_R16G16B16A16_SFLOAT, VK_ATTACHMENT_LOAD_OP_CLEAR);
        if (!m->blur_rp) goto fail;
    }
    m->p_capture = vk_make_pipe_full(m, m->m_full_vert, m->m_capture, m->pl_tex1,
                                  VK_FORMAT_R16G16B16A16_SFLOAT, m->blur_rp, 0);
    m->p_down = vk_make_pipe_full(m, m->m_full_vert, m->m_down, m->pl_tex1,
                               VK_FORMAT_R16G16B16A16_SFLOAT, m->blur_rp, 0);
    m->p_up = vk_make_pipe_full(m, m->m_full_vert, m->m_up, m->pl_tex1,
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
            velum_log(c, VELUM_LOG_ERROR,
                      "the device cannot render to RGBA16F; the backdrop blur needs it");
            goto fail;
        }
    }

    m->ctx = c;
    /* The atlas image exists by now, so the upload callback can record rows into this frame's
     * staging ring from the first warmed glyph. */
    if (!velum_atlas_init(&m->glyph_atlas, c->cfg.locale, c->cfg.font_path, vk_atlas_upload, m))
        goto fail;
    if (!m->glyph_atlas.font)
        velum_log(c, VELUM_LOG_WARN,
                  "no glyph rasterizer available; text will be measured only");

    c->be.impl = m;
    c->be.render = vk_render;
    c->be.measure = vk_measure;
    c->be.set_locale = vk_set_locale;
    c->be.destroy = vk_destroy;
    return 0;

fail:
    vk_impl_destroy(m);
    return -1;
}

static void vk_impl_destroy(vk_impl *m) {
    if (!m) return;
    if (m->dev) {
        velum_atlas_destroy(&m->glyph_atlas);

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
    free(m->pending_px);
    free(m);
}