#version 450
// Dual-Kawase upsample by two, one level. Pure blur: no unblurred base is mixed back in.
// Mirrors fs_up, including its use of U.flags.x as the tap spread.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSrc;

#include "velum_common.glsl"

void main() {
    vec2 t = 1.0 / max(vec2(textureSize(uSrc, 0)), vec2(1.0)) * U.flags.x;

    vec4 c = texture(uSrc, vUV) * 0.25;
    c += (texture(uSrc, vUV + vec2(-t.x, 0.0) * 2.0) +
          texture(uSrc, vUV + vec2( t.x, 0.0) * 2.0) +
          texture(uSrc, vUV + vec2(0.0, -t.y) * 2.0) +
          texture(uSrc, vUV + vec2(0.0,  t.y) * 2.0)) * 0.125;
    c += (texture(uSrc, vUV + vec2(-t.x, -t.y) * 1.5) +
          texture(uSrc, vUV + vec2( t.x, -t.y) * 1.5) +
          texture(uSrc, vUV + vec2(-t.x,  t.y) * 1.5) +
          texture(uSrc, vUV + vec2( t.x,  t.y) * 1.5)) * 0.0625;
    oColor = c;
}