#version 450
// Premultiplied coverage quads, one per glyph. Positions arrive already in display pixels, so
// emit_text's ellipsis, alignment and affine scale logic is shared with the Metal path.
//
// One vertex buffer holds every glyph quad of the frame: a flush draws a contiguous range with
// firstVertex = base, which is why vertex_index is used directly as the buffer index.

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aCol;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vCol;

#include "velum_common.glsl"

void main() {
    // Vulkan NDC is Y-down for a positive-height viewport: y grows downward in both spaces,
    // so the mapping is a plain scale, not a flip.
    gl_Position = vec4(aPos.x / U.size.x * 2.0 - 1.0,
                       aPos.y / U.size.y * 2.0 - 1.0,
                       0.0, 1.0);
    vUV = aUV;
    vCol = aCol;
}