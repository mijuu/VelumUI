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