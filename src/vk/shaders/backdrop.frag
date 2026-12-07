#version 450
// Backdrop composite: a sharp frame tucked inside its own aspect-fit rect over an aspect-cover
// blur, plus vignette and dim. Mirrors fs_backdrop in src/metal/velum_metal.m line for line.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uGame;
layout(set = 0, binding = 1) uniform sampler2D uBlur;

#include "velum_common.glsl"

void main() {
    vec4 soft = texture(uBlur, vUV);

    ivec2 isz = textureSize(uGame, 0);
    vec2 gsz = max(vec2(isz), vec2(1.0));
    float s_fit = min(U.size.x / gsz.x, U.size.y / gsz.y);
    vec2 fit = gsz * s_fit / U.size;
    vec2 t_fit = (vUV - 0.5) / max(fit, vec2(0.0001)) + 0.5;
    bool in_fit = all(greaterThanEqual(t_fit, vec2(0.0))) && all(lessThanEqual(t_fit, vec2(1.0)));
    vec4 sharp = in_fit ? texture(uGame, mix(U.uv0.xy, U.uv1.xy, t_fit)) : soft;

    vec3 c = max(mix(sharp.rgb, soft.rgb, clamp(U.flags.z, 0.0, 1.0)), vec3(0.0));

    vec2 d = vUV - 0.5;
    float v = smoothstep(0.28, 0.90, length(d * vec2(1.0, 1.15)));
    c = mix(c, U.vign.rgb, v * U.vign.a);
    c = mix(c, U.dim.rgb, U.dim.a);

    if (U.flags.w > 0.5) c = velum_srgb_encode(c);
    oColor = vec4(c, 1.0);
}