#version 450
// One instanced quad per rounded rect. Mirrors vs_rect: the quad is expanded by the shadow's
// reach plus a 2 px anti-aliasing margin, and the fragment shader rebuilds the SDF from the
// local position, so the expansion is never visible.
//
// The instance buffer is `readonly`: with a writeable SSBO the device would have to advertise
// vertexPipelineStoresAndAtomics / fragmentStoresAndAtomics, which many mobile drivers do not.

layout(location = 0) out vec2 vLP;
layout(location = 1) flat out uint vIID;

const float kBlurScale = 2.4;   // must match fs shader

struct RectInst {
    // a   = centre.xy, half-extent.zw
    // f0  = top fill (premultiplied linear)
    // f1  = bottom fill (premultiplied linear)
    // p   = radius, border_w, shadow_blur, shadow_off_y
    // sh  = shadow rgb (linear), a = shadow alpha
    // bd  = border (premultiplied linear)
    // g   = reserved
    vec4 a;
    vec4 f0;
    vec4 f1;
    vec4 p;
    vec4 sh;
    vec4 bd;
    vec4 g;
};

layout(std430, set = 0, binding = 0) readonly buffer RectBuf {
    RectInst R[];
};

#include "velum_common.glsl"

void main() {
    vec2 corner = vec2(float(gl_VertexIndex & 1) * 2.0 - 1.0,
                       float(gl_VertexIndex >> 1) * 2.0 - 1.0);
    uint idx = uint(U.pad0.x + 0.5) + uint(gl_InstanceIndex);

    vec4 a = R[idx].a;
    vec4 p = R[idx].p;
    float pad = p.z * kBlurScale + abs(p.w) + abs(p.y) + 2.0;
    vec2 ext = a.zw + vec2(pad);
    vec2 px = a.xy + corner * ext;

    // Vulkan NDC is Y-down for a positive-height viewport, so no flip is applied here.
    gl_Position = vec4(px.x / U.size.x * 2.0 - 1.0,
                       px.y / U.size.y * 2.0 - 1.0,
                       0.0, 1.0);
    vLP = corner * ext;
    vIID = idx;
}