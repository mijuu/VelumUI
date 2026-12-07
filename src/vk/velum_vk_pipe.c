/* Vulkan static object graph: shader modules, descriptor set layouts, pipeline layouts, render
 * passes, the three graphics pipelines, the framebuffer cache, descriptor writes, and the cached
 * backdrop blur chain.
 *
 * Everything here is created once (or lazily per attachment format) and lives until the backend
 * is destroyed. Two rules are load-bearing:
 *
 *   * a pipeline's colour format is baked in at creation, so one set is built per format the host
 *     actually hands over, and the legacy render passes are only created when the host has no
 *     VK_KHR_dynamic_rendering;
 *   * nothing here waits on the device. A resized blur target is retired for three frames instead,
 *     because vkDeviceWaitIdle would stall the game behind the menu.
 */
#include "velum_vk_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * Shader and pipeline construction
 * ------------------------------------------------------------------------------------------- */

VkShaderModule vk_make_module(vk_impl *m, const uint32_t *code, size_t words) {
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

VkDescriptorSetLayout vk_make_dsl(vk_impl *m, const VkDescriptorSetLayoutBinding *b,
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

VkPipelineLayout vk_make_pl(vk_impl *m, VkDescriptorSetLayout dsl) {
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
VkRenderPass vk_make_rp(vk_impl *m, VkFormat fmt, VkAttachmentLoadOp load_op) {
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
VkPipeline vk_make_pipe_full(vk_impl *m, VkShaderModule vs, VkShaderModule fs,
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
VkPipeline vk_make_pipe_text(vk_impl *m, VkPipelineLayout pl, VkFormat fmt,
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
VkPipeline vk_make_pipe_rect(vk_impl *m, VkFormat fmt, VkRenderPass rp) {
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

vk_fmt_pipe *vk_fmt_pipe_get(vk_impl *m, VkFormat fmt) {
    for (int32_t i = 0; i < m->fmt_n; ++i)
        if (m->fmts[i].fmt == fmt) return &m->fmts[i];
    if (m->fmt_n >= VK_MAX_FORMATS) return NULL;

    vk_fmt_pipe *p = &m->fmts[m->fmt_n++];
    memset(p, 0, sizeof *p);
    p->fmt = fmt;
    if (!m->has_dynamic_rendering) {
        p->rp = vk_make_rp(m, fmt, VK_ATTACHMENT_LOAD_OP_CLEAR);
        if (!p->rp) { --m->fmt_n; return NULL; }
        p->rp_load = vk_make_rp(m, fmt, VK_ATTACHMENT_LOAD_OP_LOAD);
        if (!p->rp_load) {
            vk_free_rp(m, p->rp);
            memset(p, 0, sizeof *p);
            --m->fmt_n;
            return NULL;
        }
    }
    p->backdrop = vk_make_pipe_full(m, m->m_full_vert, m->m_backdrop_frag, m->pl_tex2, fmt, p->rp, 0);
    p->rect = vk_make_pipe_rect(m, fmt, p->rp);
    p->text = vk_make_pipe_text(m, m->pl_tex1, fmt, p->rp);
    if (!p->backdrop || !p->rect || !p->text) {
        --m->fmt_n;
        return NULL;
    }
    return p;
}

VkFramebuffer vk_fb_for(vk_impl *m, VkRenderPass rp, VkImageView view,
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

void vk_write_tex1(vk_impl *m, VkDescriptorSet set, VkImageView view) {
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

void vk_write_tex2(vk_impl *m, VkDescriptorSet set, VkImageView a, VkImageView b) {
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

void vk_write_rect_buf(vk_impl *m, VkDescriptorSet set, VkBuffer buf) {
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
 * Backdrop blur
 * ------------------------------------------------------------------------------------------- */

/* Resizes (or creates) the three blur targets. Old ones are retired, never waited on. */
int vk_blur_resize(vk_impl *m, uint32_t w, uint32_t h) {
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
void vk_blur_pass(vk_impl *m, VkCommandBuffer cmd, const vk_frame_u *u, VkPipeline pipe,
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
        VkFramebuffer fb = vk_fb_for(m, m->blur_rp, dst->view, dst->w, dst->h);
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