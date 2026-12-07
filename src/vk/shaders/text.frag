#version 450
// Glyph quads: an R8 coverage atlas sampled once, premultiplied by the run's colour. Mirrors
// fs_text. `saturate` is Metal's; GLSL has none, so clamp() is used explicitly.

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vCol;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uAtlas;

#include "velum_common.glsl"

void main() {
    float cov = texture(uAtlas, vUV).r;
    float a = vCol.a * cov;
    vec3 c = vCol.rgb * cov;
    if (U.flags.w > 0.5) c = velum_encode_premul(c, a);
    oColor = vec4(c, a);
}