// Shared frame uniform, included textually by tools/compile_vk_shaders.py.
//
// Laid out field-for-field like Metal's `FrameU` in src/metal/velum_metal.m, so one struct and
// one push-constant range serve every pipeline. 112 bytes fits Vulkan's guaranteed minimum of 128
// bytes of push constants, which is why no uniform buffer is needed at all.
//
// Note: this file is NOT a shader; it has no #version and is pasted into each stage.

layout(push_constant) uniform FrameU {
    vec2 size;      // target size in pixels
    vec2 pad0;      // pad0.x = base rect index for this draw
    vec4 dim;       // rgb linear, a = dim alpha
    vec4 uv0;       // backdrop uv rect, top-left
    vec4 uv1;       // backdrop uv rect, bottom-right
    vec4 cover;     // cover xy, fit zw (the backend derives these from textureSize)
    vec4 vign;      // rgb linear, a = vignette strength
    vec4 flags;     // x upscale tap, y unused, z glass mix, w 1 = encode sRGB in shader
} U;

// Metal has saturate(); GLSL does not. Same definition, so the ports stay literal.
float saturate(float x) { return clamp(x, 0.0, 1.0); }

// sRGB encode, matching Metal's srgb_encode exactly (12.92 below the knee).
vec3 velum_srgb_encode(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    bvec3 lo = lessThanEqual(c, vec3(0.0031308));
    return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92, lo);
}

// Premultiplied linear -> premultiplied sRGB: divide out alpha, encode, multiply back.
vec3 velum_encode_premul(vec3 c, float a) {
    if (a <= 0.0001) return vec3(0.0);
    return velum_srgb_encode(c / a) * a;
}

// Sine-free algebraic 2D hash (Mikkelsen / McEwan), and value noise built on it. Used only for
// the optional paper grain, so a flat theme costs one compare. Mirrored character for character
// in Metal's velum_hash / velum_vnoise: a snapshot diff must measure the renderer, not the port.
float velum_hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float velum_vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = velum_hash(i);
    float b = velum_hash(i + vec2(1.0, 0.0));
    float c = velum_hash(i + vec2(0.0, 1.0));
    float d = velum_hash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}