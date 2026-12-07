#version 450
// Backdrop capture: an aspect-cover sample of the game frame, 5-tap prefiltered, into half res.
// Mirrors fs_capture in src/metal/velum_metal.m; the cover factor is derived from the game
// texture's own size here because velum_frame_t carries no backdrop dimensions.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uGame;

#include "velum_common.glsl"

void main() {
    ivec2 isz = textureSize(uGame, 0);
    vec2 gsz = max(vec2(isz), vec2(1.0));

    // The frame is sampled with aspect-cover so pillarbox/letterbox columns receive real blurred
    // colour instead of a black seam once the blur has run.
    float s_cov = max(U.size.x / gsz.x, U.size.y / gsz.y);
    vec2 cov = gsz * s_cov / U.size;
    vec2 t = (vUV - 0.5) / max(cov, vec2(0.0001)) + 0.5;
    vec2 uv = mix(U.uv0.xy, U.uv1.xy, t);   // handles a flipped V axis (v0 > v1)

    vec2 texel = 1.0 / gsz;
    vec4 c = texture(uGame, uv) * 0.40;
    c += texture(uGame, uv + vec2( texel.x, 0.0)) * 0.15;
    c += texture(uGame, uv + vec2(-texel.x, 0.0)) * 0.15;
    c += texture(uGame, uv + vec2(0.0,  texel.y)) * 0.15;
    c += texture(uGame, uv + vec2(0.0, -texel.y)) * 0.15;
    oColor = c;
}