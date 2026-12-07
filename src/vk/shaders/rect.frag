#version 450
// Analytic rounded rect: SDF fill, inner border band, and a true Gaussian soft shadow computed
// from the silhouette's own distance field. Mirrors fs_rect exactly, so a VelumUI panel is
// pixel-identical to the Metal renderer.

layout(location = 0) in vec2 vLP;
layout(location = 1) flat in uint vIID;
layout(location = 0) out vec4 oColor;

struct RectInst {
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

float sd_round(vec2 p, vec2 hb, float r) {
    vec2 q = abs(p) - (hb - r);
    return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

// GLSL has no erf() either; same Abramowitz & Stegun 7.1.26 approximation as Metal's, so the
// shadow's falloff matches to within its own 1.5e-7.
float velum_erf(float x) {
    float s = x < 0.0 ? -1.0 : 1.0;
    float a = abs(x);
    float t = 1.0 / (1.0 + 0.3275911 * a);
    float y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t
                      - 0.284496736) * t + 0.254829592) * t * exp(-a * a);
    return s * y;
}

void main() {
    vec4 a = R[vIID].a;
    vec4 p = R[vIID].p;

    float rad = clamp(p.x, 0.0, min(a.z, a.w));
    float d = sd_round(vLP, a.zw, rad);
    float fw = max(fwidth(d), 0.0001);

    float fill_a = saturate(0.5 - d / fw);
    float inner = saturate(0.5 - (d + p.y) / fw);
    float band = max(fill_a - inner, 0.0);

    float ty = saturate((vLP.y + a.w) / (2.0 * max(a.w, 0.0001)));
    vec4 fill = mix(R[vIID].f0, R[vIID].f1, ty);

    vec4 col = fill * inner + R[vIID].bd * band;

    if (p.z > 0.05) {
        float ds = sd_round(vLP - vec2(0.0, p.w), a.zw, rad);
        float sigma = max(p.z * 0.5, 0.0001);
        float sh = 0.5 * (1.0 - velum_erf(ds / (sigma * 1.41421356)));
        sh *= R[vIID].sh.a * saturate(1.0 - fill_a);
        col += vec4(R[vIID].sh.rgb * sh, sh);
    }

    // A UNORM target needs the encode here; an sRGB one lets the format do it. Doing it in the
    // shader for both would double-encode.
    if (U.flags.w > 0.5) col = vec4(velum_encode_premul(col.rgb, col.a), col.a);
    oColor = col;
}