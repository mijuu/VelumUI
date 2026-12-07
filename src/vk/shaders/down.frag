#version 450
// Dual-Kawase downsample by two: half -> quarter -> eighth. Mirrors fs_down.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSrc;

#include "velum_common.glsl"

void main() {
    vec2 t = 1.0 / max(vec2(textureSize(uSrc, 0)), vec2(1.0));

    // Same taps and weights as Metal's fs_down: this stage deliberately does NOT take the
    // upscale spread (only fs_up reads U.flags.x).
    vec4 c = texture(uSrc, vUV) * 0.25;
    vec4 n = texture(uSrc, vUV + vec2( 0.0, -t.y) * 2.0) +
             texture(uSrc, vUV + vec2(-t.x,  0.0) * 2.0) +
             texture(uSrc, vUV + vec2( t.x,  0.0) * 2.0) +
             texture(uSrc, vUV + vec2( 0.0,  t.y) * 2.0);
    vec4 d = texture(uSrc, vUV + vec2(-t.x, -t.y) * 1.5) +
             texture(uSrc, vUV + vec2( t.x, -t.y) * 1.5) +
             texture(uSrc, vUV + vec2(-t.x,  t.y) * 1.5) +
             texture(uSrc, vUV + vec2( t.x,  t.y) * 1.5);
    oColor = c + n * 0.125 + d * 0.0625;
}