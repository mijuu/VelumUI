/* Built-in Metal backend: cached Dual-Kawase backdrop, analytic-SDF rounded rectangles with
 * analytic soft shadows, and the shared glyph atlas (src/velum_atlas.c) over CoreText.
 *
 * The MSL source is compiled at init, so the library ships no .metallib. Two pipeline sets are
 * built (linear and sRGB attachment formats) because a pipeline's colour format must match its
 * target; the frame's texture decides which set is used. */

#import <Metal/Metal.h>
#import <Foundation/Foundation.h>

#include <stdio.h>
#include <stdlib.h>

#include "velum_atlas.h"
#include "velum_internal.h"

/* ---------------------------------------------------------------------------------------------
 * Shaders
 * ------------------------------------------------------------------------------------------- */

static const char *kMSL =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"\n"
"struct FrameU { float2 size; float2 pad0; float4 dim; float4 uv0; float4 uv1;\n"
"                float4 cover; float4 vign; float4 flags; };\n"
"struct RectInst { float4 a; float4 f0; float4 f1; float4 p; float4 sh; float4 bd; float4 g; };\n"
"struct TextVert { float2 pos; float2 uv; float4 col; };\n"
"\n"
"static inline float3 srgb_encode(float3 c) {\n"
"  c = clamp(c, 0.0, 1.0);\n"
"  return select(1.055 * pow(c, 1.0 / 2.4) - 0.055, c * 12.92, c <= 0.0031308);\n"
"}\n"
"/* Premultiplied linear -> premultiplied sRGB. */\n"
"static inline float3 encode_premul(float3 c, float a) {\n"
"  if (a <= 0.0001) return float3(0.0);\n"
"  return srgb_encode(c / a) * a;\n"
"}\n"
"\n"
"static inline float2 map_uv(float2 uv, constant FrameU &U) {\n"
"  float2 t = (uv - 0.5) / max(U.cover.xy, float2(0.0001)) + 0.5;\n"
"  return mix(U.uv0.xy, U.uv1.xy, t);\n"
"}\n"
"\n"
"struct VOut { float4 pos [[position]]; float2 uv; };\n"
"vertex VOut vs_full(uint vid [[vertex_id]]) {\n"
"  float2 p[3] = { float2(-1.0, -3.0), float2(-1.0, 1.0), float2(3.0, 1.0) };\n"
"  VOut o; o.pos = float4(p[vid], 0.0, 1.0);\n"
"  o.uv = float2((p[vid].x + 1.0) * 0.5, (1.0 - p[vid].y) * 0.5);\n"
"  return o;\n"
"}\n"
"\n"
"/* Capture: aspect-cover sample of the game frame, 5-tap prefilter, into half resolution. */\n"
"fragment float4 fs_capture(VOut in [[stage_in]], constant FrameU &U [[buffer(0)]],\n"
"                           texture2d<float> game [[texture(0)]]) {\n"
"  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"  float2 uv = map_uv(in.uv, U);\n"
"  float2 t = float2(1.0 / max((float)game.get_width(), 1.0),\n"
"                    1.0 / max((float)game.get_height(), 1.0));\n"
"  float4 c = game.sample(s, uv) * 0.40;\n"
"  c += game.sample(s, uv + float2( t.x, 0.0)) * 0.15;\n"
"  c += game.sample(s, uv + float2(-t.x, 0.0)) * 0.15;\n"
"  c += game.sample(s, uv + float2(0.0,  t.y)) * 0.15;\n"
"  c += game.sample(s, uv + float2(0.0, -t.y)) * 0.15;\n"
"  return c;\n"
"}\n"
"\n"
"/* Dual-Kawase downsample: half -> quarter. */\n"
"fragment float4 fs_down(VOut in [[stage_in]], texture2d<float> src [[texture(0)]]) {\n"
"  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"  float2 t = 1.0 / float2(max((float)src.get_width(), 1.0), max((float)src.get_height(), 1.0));\n"
"  float4 c = src.sample(s, in.uv) * 0.25;\n"
"  float4 n = src.sample(s, in.uv + float2( 0.0, -t.y) * 2.0) +\n"
"             src.sample(s, in.uv + float2(-t.x,  0.0) * 2.0) +\n"
"             src.sample(s, in.uv + float2( t.x,  0.0) * 2.0) +\n"
"             src.sample(s, in.uv + float2( 0.0,  t.y) * 2.0);\n"
"  float4 d = src.sample(s, in.uv + float2(-t.x, -t.y) * 1.5) +\n"
"             src.sample(s, in.uv + float2( t.x, -t.y) * 1.5) +\n"
"             src.sample(s, in.uv + float2(-t.x,  t.y) * 1.5) +\n"
"             src.sample(s, in.uv + float2( t.x,  t.y) * 1.5);\n"
"  return c + n * 0.125 + d * 0.0625;\n"
"}\n"
"\n"
"/* Dual-Kawase upsample, one level. Pure blur: no unblurred base is mixed back in. */\n"
"fragment float4 fs_up(VOut in [[stage_in]], texture2d<float> src [[texture(0)]],\n"
"                      constant FrameU &U [[buffer(0)]]) {\n"
"  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"  float2 t = 1.0 / float2(max((float)src.get_width(), 1.0), max((float)src.get_height(), 1.0)) * U.flags.x;\n"
"  float4 c = src.sample(s, in.uv) * 0.25;\n"
"  c += (src.sample(s, in.uv + float2(-t.x, 0.0) * 2.0) +\n"
"        src.sample(s, in.uv + float2( t.x, 0.0) * 2.0) +\n"
"        src.sample(s, in.uv + float2(0.0, -t.y) * 2.0) +\n"
"        src.sample(s, in.uv + float2(0.0,  t.y) * 2.0)) * 0.125;\n"
"  c += (src.sample(s, in.uv + float2(-t.x, -t.y) * 1.5) +\n"
"        src.sample(s, in.uv + float2( t.x, -t.y) * 1.5) +\n"
"        src.sample(s, in.uv + float2(-t.x,  t.y) * 1.5) +\n"
"        src.sample(s, in.uv + float2( t.x,  t.y) * 1.5)) * 0.0625;\n"
"  return c;\n"
"}\n"
"\n"
"/* Backdrop: the frozen frame and its cached blur share one geometry, the aspect-cover sample.\n"
" * Mixing between them must never move the image: an aspect-fit sharp frame over an\n"
" * aspect-cover blur zooms as the menu opens whenever the target is not the game's aspect. */\n"
"fragment float4 fs_backdrop(VOut in [[stage_in]], constant FrameU &U [[buffer(0)]],\n"
"                            texture2d<float> game [[texture(0)]],\n"
"                            texture2d<float> blur [[texture(1)]]) {\n"
"  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"  float4 soft = blur.sample(s, in.uv);\n"
"  float2 t_cov = (in.uv - 0.5) / max(U.cover.xy, float2(0.0001)) + 0.5;\n"
"  float4 sharp = game.sample(s, mix(U.uv0.xy, U.uv1.xy, t_cov));\n"
"  float3 c = max(mix(sharp.rgb, soft.rgb, clamp(U.flags.z, 0.0, 1.0)), float3(0.0));\n"
"  float2 d = in.uv - 0.5;\n"
"  float v = smoothstep(0.28, 0.90, length(d * float2(1.0, 1.15)));\n"
"  c = mix(c, U.vign.rgb, v * U.vign.a);\n"
"  c = mix(c, U.dim.rgb, U.dim.a);\n"
"  if (U.flags.w > 0.5) c = srgb_encode(c);\n"
"  return float4(c, 1.0);\n"
"}\n"
"\n"
"/* Rounded rectangles with analytic shadow, AA fill and hairline border. */\n"
"struct RR { float4 pos [[position]]; float2 lp; uint iid [[flat]]; };\n"
"\n"
"vertex RR vs_rect(uint vid [[vertex_id]], uint iid [[instance_id]],\n"
"                  device const RectInst *R [[buffer(0)]], constant FrameU &U [[buffer(1)]]) {\n"
"  float2 corner = float2((vid & 1u) ? 1.0 : -1.0, (vid & 2u) ? 1.0 : -1.0);\n"
"  uint idx = uint(U.pad0.x + 0.5) + iid;\n"
"  RectInst r = R[idx];\n"
"  float pad = r.p.z * 2.4 + abs(r.p.w) + abs(r.p.y) + 2.0;\n"
"  float2 ext = r.a.zw + pad;\n"
"  float2 px = r.a.xy + corner * ext;\n"
"  RR o;\n"
"  o.pos = float4(px.x / U.size.x * 2.0 - 1.0, 1.0 - px.y / U.size.y * 2.0, 0.0, 1.0);\n"
"  o.lp = corner * ext;\n"
"  o.iid = idx;\n"
"  return o;\n"
"}\n"
"\n"
"static inline float sd_round(float2 p, float2 hb, float r) {\n"
"  float2 q = abs(p) - (hb - r);\n"
"  return length(max(q, float2(0.0))) + min(max(q.x, q.y), 0.0) - r;\n"
"}\n"
"\n"
"/* MSL has no erf(), so evaluate it here: Abramowitz & Stegun 7.1.26, |error| <= 1.5e-7.\n"
" * The shadow is then a true analytic Gaussian blur of the rounded rect's silhouette. */\n"
"static inline float velum_erf(float x) {\n"
"  float sign = x < 0.0 ? -1.0 : 1.0;\n"
"  float a = abs(x);\n"
"  float t = 1.0 / (1.0 + 0.3275911 * a);\n"
"  float y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t\n"
"                    - 0.284496736) * t + 0.254829592) * t * exp(-a * a);\n"
"  return sign * y;\n"
"}\n"
"\n"
"/* Sine-free algebraic 2D hash and value noise: the optional paper grain. GLSL's velum_hash /\n"
" * velum_vnoise are the same expressions, so the two renderers agree to the bit. */\n"
"static inline float velum_hash(float2 p) {\n"
"  float3 p3 = fract(float3(p.xyx) * 0.1031);\n"
"  p3 += dot(p3, p3.yzx + 33.33);\n"
"  return fract((p3.x + p3.y) * p3.z);\n"
"}\n"
"\n"
"static inline float velum_vnoise(float2 p) {\n"
"  float2 i = floor(p), f = fract(p);\n"
"  float2 u = f * f * (3.0 - 2.0 * f);\n"
"  float a = velum_hash(i);\n"
"  float b = velum_hash(i + float2(1.0, 0.0));\n"
"  float c = velum_hash(i + float2(0.0, 1.0));\n"
"  float d = velum_hash(i + float2(1.0, 1.0));\n"
"  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);\n"
"}\n"
"\n"
"fragment float4 fs_rect(RR in [[stage_in]], device const RectInst *R [[buffer(0)]],\n"
"                        constant FrameU &U [[buffer(1)]]) {\n"
"  RectInst r = R[in.iid];\n"
"  float rad = clamp(r.p.x, 0.0, min(r.a.z, r.a.w));\n"
"  float d = sd_round(in.lp, r.a.zw, rad);\n"
"  float fw = max(fwidth(d), 0.0001);\n"
"  float fill_a = saturate(0.5 - d / fw);\n"
"  float inner = saturate(0.5 - (d + r.p.y) / fw);\n"
"  float band = max(fill_a - inner, 0.0);\n"
"  float ty = saturate((in.lp.y + r.a.w) / (2.0 * max(r.a.w, 0.0001)));\n"
"  float4 fill = mix(r.f0, r.f1, ty);\n"
"  /* Optional surface finish (the g instance: grain, vignette, inner-rule inset, dp scale).\n"
"   * Every term is gated on its own token, so a flat theme reaches the same instruction it\n"
"   * always did. Mirrors rect.frag exactly. */\n"
"  float4 g = r.g;\n"
"  if (g.x > 0.001 || g.y > 0.001 || g.z > 0.5) {\n"
"    float sc = max(g.w, 1.0);\n"
"    /* Warm inner edge: a paper sheet darkens where it meets its own shadow. */\n"
"    if (g.y > 0.001) {\n"
"      float ed = saturate(-d / max(min(r.a.z, r.a.w) * 0.45, 1.0));\n"
"      float vig = 1.0 - smoothstep(0.0, 1.0, ed);\n"
"      vig *= vig;\n"
"      fill.rgb *= (1.0 - vig * g.y);\n"
"    }\n"
"    /* Two octaves in dp, so a grain cell is the same optical size at every scale. */\n"
"    if (g.x > 0.001) {\n"
"      float n = (velum_vnoise(in.lp / (2.5 * sc)) * 0.45 +\n"
"                 velum_vnoise(in.lp / (18.0 * sc)) * 0.55) - 0.5;\n"
"      fill.rgb = clamp(fill.rgb * (1.0 + n * g.x * 2.0), float3(0.0), float3(fill.a));\n"
"    }\n"
"    /* Concentric inner rule: the classical double border, one hairline inside the edge. */\n"
"    if (g.z > 0.5) {\n"
"      float ring_w = max(0.45 * sc, 0.45);\n"
"      float ring_a = saturate(0.5 - (abs(d + g.z) - ring_w) / fw) * inner;\n"
"      float4 ir = r.bd * 0.55;\n"
"      fill = ir * ring_a + fill * (1.0 - ir.a * ring_a);\n"
"    }\n"
"  }\n"
"  float4 col = fill * inner + r.bd * band;\n"
"  if (r.p.z > 0.05) {\n"
"    float ds = sd_round(in.lp - float2(0.0, r.p.w), r.a.zw, rad);\n"
"    float sigma = max(r.p.z * 0.5, 0.0001);\n"
"    float sh = 0.5 * (1.0 - velum_erf(ds / (sigma * 1.41421356)));\n"
"    sh *= r.sh.a * saturate(1.0 - fill_a);\n"
"    col += float4(r.sh.rgb * sh, sh);\n"
"  }\n"
"  if (U.flags.w > 0.5) col = float4(encode_premul(col.rgb, col.a), col.a);\n"
"  return col;\n"
"}\n"
"\n"
"/* Text: premultiplied coverage quads. */\n"
"struct TV { float4 pos [[position]]; float2 uv; float4 col; };\n"
"vertex TV vs_text(uint vid [[vertex_id]], device const TextVert *V [[buffer(0)]]) {\n"
"  TextVert v = V[vid];\n"
"  TV o; o.pos = float4(v.pos, 0.0, 1.0); o.uv = v.uv; o.col = v.col;\n"
"  return o;\n"
"}\n"
"fragment float4 fs_text(TV in [[stage_in]], texture2d<float> atlas [[texture(0)]],\n"
"                        constant FrameU &U [[buffer(0)]]) {\n"
"  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"  float cov = atlas.sample(s, in.uv).r;\n"
"  float a = in.col.a * cov;\n"
"  float3 c = in.col.rgb * cov;\n"
"  if (U.flags.w > 0.5) c = encode_premul(c, a);\n"
"  return float4(c, a);\n"
"}\n";

/* ---------------------------------------------------------------------------------------------
 * Types
 * ------------------------------------------------------------------------------------------- */

typedef struct { float v[4]; } f4;

typedef struct { f4 a, f0, f1, p, sh, bd, g; } rect_inst;
typedef struct { float x, y, u, v, r, g, b, a; } text_vert;
typedef struct { float size[2], pad0[2]; float dim[4], uv0[4], uv1[4], cover[4], vign[4], flags[4]; } frame_u;

#define MAX_RECTS 4096
#define MAX_TV 65536

/* Entry of the clip stack: a clamped integer rect in target pixels. Both backends keep the same
 * 8-deep intersection stack, so a nested clip composes and a pop restores the previous intersection
 * instead of resetting to the whole target. */
typedef struct { int32_t x0, y0, x1, y1; } clip_rect_t;
#define CLIP_STACK_MAX 8

typedef struct { id<MTLRenderPipelineState> capture, down, up, backdrop, rect, text; } pipes_t;

typedef struct {
    id<MTLDevice> dev;
    id<MTLCommandQueue> q;
    id<MTLLibrary> lib;
    pipes_t unorm, srgb;
    int32_t unorm_ready, srgb_ready;
    id<MTLSamplerState> samp;

    id<MTLTexture> half, quarter, eighth;
    uint32_t tex_w, tex_h;
    uint32_t blur_rev;
    int32_t blur_valid;

    id<MTLTexture> atlas;
    /* The glyph cache, shelf packer and text emitter are shared with the Vulkan backend
     * (src/velum_atlas.c); this backend only says where a row lands and where a quad goes. */
    velum_atlas_t glyph_atlas;

    id<MTLBuffer> rect_buf[3], tv_buf[3];
    uint32_t ring;
    rect_inst *rects;
    text_vert *tvs;
    int32_t rect_base, n_rect, tv_base, n_tv;

    float W, H;
    int32_t encode_srgb;
    /* The context owns the theme, so tightening the atlas reads font_style per tier. */
    const velum_context_t *ctx;
} metal_impl;

static inline MTLScissorRect make_scissor(NSUInteger x, NSUInteger y, NSUInteger w, NSUInteger h) {
    MTLScissorRect r; r.x = x; r.y = y; r.width = w; r.height = h; return r;
}

static const MTLPixelFormat kFmtLinear = MTLPixelFormatBGRA8Unorm;
static const MTLPixelFormat kFmtSrgb = MTLPixelFormatBGRA8Unorm_sRGB;

/* ---------------------------------------------------------------------------------------------
 * Glyph atlas
 *
 * The cache, the shelf packer and the text emitter live in src/velum_atlas.c and are shared with
 * the Vulkan backend, so the two renderers cannot disagree about an advance, a bearing or where an
 * ellipsis lands. This backend supplies the two things that are actually Metal-specific: where a
 * new row is written, and how one quad enters the frame.
 * ------------------------------------------------------------------------------------------- */

/* A glyph row lands straight in the shared-storage atlas texture: no staging, no barrier, and a
 * frame never waits. Always accepted -- Metal has no per-frame row budget to exceed. */
static int mtl_atlas_upload(void *user, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                            const uint8_t *pixels) {
    metal_impl *m = (metal_impl *)user;
    if (!m || !m->atlas || !pixels) return 0;
    [m->atlas replaceRegion:MTLRegionMake2D((NSUInteger)x, (NSUInteger)y, (NSUInteger)w,
                                           (NSUInteger)h)
                mipmapLevel:0 withBytes:pixels bytesPerRow:(NSUInteger)w];
    return 1;
}

static float mtl_measure(void *impl, const char *s, int32_t tier, float size_px) {
    metal_impl *m = (metal_impl *)impl;
    if (!m) return velum_text_estimate(s, size_px);
    return velum_atlas_measure(&m->glyph_atlas, m->ctx, s, tier, size_px);
}

/* A runtime locale change: reopen the face chain and drop the cached glyphs, so the next frame
 * warms the new language's shapes. The atlas texture is reused; unreferenced rows go stale. */
static void mtl_set_locale(void *impl, const char *locale, const char *font_path) {
    metal_impl *m = (metal_impl *)impl;
    if (!m) return;
    velum_atlas_set_locale(&m->glyph_atlas, locale, font_path);
}
/* ---------------------------------------------------------------------------------------------
 * Pipelines
 * ------------------------------------------------------------------------------------------- */

static id<MTLRenderPipelineState> make_pipe(metal_impl *m, const char *vs, const char *fs,
                                            MTLPixelFormat fmt, BOOL blend) {
    MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor alloc] init];
    id<MTLFunction> vf = [m->lib newFunctionWithName:[NSString stringWithUTF8String:vs]];
    id<MTLFunction> ff = [m->lib newFunctionWithName:[NSString stringWithUTF8String:fs]];
    d.vertexFunction = vf;
    d.fragmentFunction = ff;
    d.colorAttachments[0].pixelFormat = fmt;
    if (blend) {
        d.colorAttachments[0].blendingEnabled = YES;
        d.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
        d.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
        d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
        d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    }
    NSError *err = nil;
    id<MTLRenderPipelineState> ps = [m->dev newRenderPipelineStateWithDescriptor:d error:&err];
    if (!ps) fprintf(stderr, "velum metal: pipeline %s/%s failed: %s\n", vs, fs,
                     err ? err.localizedDescription.UTF8String : "?");
    [vf release];
    [ff release];
    [d release];
    return ps;
}

static void build_pipes(metal_impl *m, pipes_t *p, MTLPixelFormat fmt) {
    p->capture  = make_pipe(m, "vs_full", "fs_capture",  MTLPixelFormatRGBA16Float, NO);
    p->down     = make_pipe(m, "vs_full", "fs_down",     MTLPixelFormatRGBA16Float, NO);
    p->up       = make_pipe(m, "vs_full", "fs_up",       MTLPixelFormatRGBA16Float, NO);
    p->backdrop = make_pipe(m, "vs_full", "fs_backdrop", fmt, NO);
    p->rect     = make_pipe(m, "vs_rect", "fs_rect",     fmt, YES);
    p->text     = make_pipe(m, "vs_text", "fs_text",     fmt, YES);
}

static void blur_textures(metal_impl *m, uint32_t w, uint32_t h) {
    if (m->half && m->tex_w == w && m->tex_h == h) return;
    [m->half release]; [m->quarter release]; [m->eighth release];
    m->half = m->quarter = m->eighth = nil;

    MTLTextureDescriptor *d = [[MTLTextureDescriptor alloc] init];
    d.pixelFormat = MTLPixelFormatRGBA16Float;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModePrivate;
    d.width = w / 2 ? w / 2 : 1;
    d.height = h / 2 ? h / 2 : 1;
    m->half = [m->dev newTextureWithDescriptor:d];
    d.width = w / 4 ? w / 4 : 1;
    d.height = h / 4 ? h / 4 : 1;
    m->quarter = [m->dev newTextureWithDescriptor:d];
    d.width = w / 8 ? w / 8 : 1;
    d.height = h / 8 ? h / 8 : 1;
    m->eighth = [m->dev newTextureWithDescriptor:d];
    [d release];
    m->tex_w = w; m->tex_h = h;
    m->blur_valid = 0;
}

static void pass_fullscreen(metal_impl *m, id<MTLCommandBuffer> cb, id<MTLTexture> dst,
                            id<MTLRenderPipelineState> ps, id<MTLTexture> t0,
                            const frame_u *U) {
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = dst;
    rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    [e setRenderPipelineState:ps];
    [e setFragmentBytes:U length:sizeof *U atIndex:0];
    if (t0) [e setFragmentTexture:t0 atIndex:0];
    [e setFragmentSamplerState:m->samp atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
}

/* ---------------------------------------------------------------------------------------------
 * Drawing
 * ------------------------------------------------------------------------------------------- */

/* Each flush copies its batch into the buffer slice that starts at the current base, and the
 * shader is told that base so instance ids stay absolute. Without this, a second flush would
 * overwrite the first batch in place before the GPU ever executed it. */
static void flush_rects(metal_impl *m, id<MTLRenderCommandEncoder> e, frame_u *U, const pipes_t *p) {
    if (!m->n_rect) return;
    id<MTLBuffer> buf = m->rect_buf[m->ring];
    memcpy((rect_inst *)buf.contents + m->rect_base, &m->rects[m->rect_base],
           sizeof(rect_inst) * (size_t)m->n_rect);
    U->pad0[0] = (float)m->rect_base;
    [e setRenderPipelineState:p->rect];
    [e setVertexBuffer:buf offset:0 atIndex:0];
    [e setVertexBytes:U length:sizeof *U atIndex:1];
    [e setFragmentBuffer:buf offset:0 atIndex:0];
    [e setFragmentBytes:U length:sizeof *U atIndex:1];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4
        instanceCount:(NSUInteger)m->n_rect];
    m->rect_base += m->n_rect;
    m->n_rect = 0;
}

static void flush_text(metal_impl *m, id<MTLRenderCommandEncoder> e, frame_u *U, const pipes_t *p) {
    if (!m->n_tv) return;
    id<MTLBuffer> buf = m->tv_buf[m->ring];
    memcpy((text_vert *)buf.contents + m->tv_base, &m->tvs[m->tv_base],
           sizeof(text_vert) * (size_t)m->n_tv);
    [e setRenderPipelineState:p->text];
    [e setVertexBuffer:buf offset:0 atIndex:0];
    [e setFragmentBytes:U length:sizeof *U atIndex:0];
    [e setFragmentTexture:m->atlas atIndex:0];
    [e setFragmentSamplerState:m->samp atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:(NSUInteger)m->tv_base
          vertexCount:(NSUInteger)m->n_tv];
    m->tv_base += m->n_tv;
    m->n_tv = 0;
}

/* The shared atlas hands over display pixels; the Metal vertex shader wants NDC. Vulkan keeps the
 * display-pixel form and converts in its own shader, which is what lets the two share one atlas. */
static void mtl_push_quad(void *user, float x0, float y0, float x1, float y1,
                          float u0, float v0, float u1, float v1, velum_color_t col) {
    metal_impl *m = (metal_impl *)user;
    if (m->tv_base + m->n_tv + 6 > MAX_TV) return;
    float ax = x0 / m->W * 2.0f - 1.0f, bx = x1 / m->W * 2.0f - 1.0f;
    float ay = 1.0f - y0 / m->H * 2.0f, by = 1.0f - y1 / m->H * 2.0f;
    text_vert q[6] = {
        { ax, ay, u0, v0, col.r, col.g, col.b, col.a },
        { bx, ay, u1, v0, col.r, col.g, col.b, col.a },
        { ax, by, u0, v1, col.r, col.g, col.b, col.a },
        { bx, ay, u1, v0, col.r, col.g, col.b, col.a },
        { bx, by, u1, v1, col.r, col.g, col.b, col.a },
        { ax, by, u0, v1, col.r, col.g, col.b, col.a },
    };
    memcpy(&m->tvs[m->tv_base + m->n_tv], q, sizeof q);
    m->n_tv += 6;
}

static void clip_apply(id<MTLRenderCommandEncoder> e, const clip_rect_t *r) {
    NSUInteger w = r->x1 > r->x0 ? (NSUInteger)(r->x1 - r->x0) : 0u;
    NSUInteger h = r->y1 > r->y0 ? (NSUInteger)(r->y1 - r->y0) : 0u;
    if (w == 0u || h == 0u) {
        /* An empty intersection still needs a legal rect: {0,0,0,0} is inside every target. */
        [e setScissorRect:make_scissor(0, 0, 0, 0)];
        return;
    }
    [e setScissorRect:make_scissor((NSUInteger)r->x0, (NSUInteger)r->y0, w, h)];
}

static int mtl_render(void *impl, velum_context_t *c, const velum_frame_t *f) {
    metal_impl *m = (metal_impl *)impl;
    if (!m || !f->be.mtl.target_texture || !f->be.mtl.cmd_buffer) return 0;

    id<MTLTexture> target = (id<MTLTexture>)f->be.mtl.target_texture;
    id<MTLTexture> game = (id<MTLTexture>)f->be.mtl.backdrop_texture;
    m->W = (float)target.width;
    m->H = (float)target.height;
    m->ring = (m->ring + 1u) % 3u;
    m->rect_base = 0;
    m->n_rect = 0;
    m->tv_base = 0;
    m->n_tv = 0;

    int32_t srgb_target = (target.pixelFormat == MTLPixelFormatBGRA8Unorm_sRGB ||
                           target.pixelFormat == MTLPixelFormatRGBA8Unorm_sRGB);
    m->encode_srgb = srgb_target ? 0 : 1;

    pipes_t *pipes;
    if (srgb_target) {
        if (!m->srgb_ready) { build_pipes(m, &m->srgb, kFmtSrgb); m->srgb_ready = 1; }
        pipes = &m->srgb;
    } else {
        if (!m->unorm_ready) { build_pipes(m, &m->unorm, kFmtLinear); m->unorm_ready = 1; }
        pipes = &m->unorm;
    }

    blur_textures(m, (uint32_t)target.width, (uint32_t)target.height);

    /* Warm every glyph this frame will draw before any encoder exists, so a crowded atlas can be
     * reset and re-warmed here rather than failing to build a glyph mid-pass. The upload writes
     * into the shared-storage texture directly, which is only legal outside a render pass. */
    if (velum_atlas_warm_cmds(&m->glyph_atlas, c, c->cmds, c->cmd_n)) c->chrome_dirty = 1;

    frame_u U;
    memset(&U, 0, sizeof U);
    U.size[0] = m->W; U.size[1] = m->H;
    U.uv0[0] = f->backdrop_uv_rect[0]; U.uv0[1] = f->backdrop_uv_rect[1];
    U.uv1[0] = f->backdrop_uv_rect[2]; U.uv1[1] = f->backdrop_uv_rect[3];
    if (U.uv1[0] == 0.0f && U.uv1[1] == 0.0f) { U.uv1[0] = 1.0f; U.uv1[1] = 1.0f; }
    U.cover[0] = 1.0f; U.cover[1] = 1.0f;
    U.flags[0] = 1.15f;
    U.flags[1] = 1.0f;
    U.flags[2] = 1.0f;
    U.flags[3] = (float)m->encode_srgb;

    id<MTLCommandBuffer> cb = (id<MTLCommandBuffer>)f->be.mtl.cmd_buffer;

    /* A frame that carries no backdrop command is a toast-only frame over a closed menu. The
     * target must keep whatever the host already had in it, and the blur chain must be skipped:
     * there is nothing to blur and the player is looking at a live game frame, not a frozen one. */
    int32_t has_backdrop_cmd = 0;
    for (int32_t i = 0; i < c->cmd_n; ++i)
        if (c->cmds[i].kind == VELUM_CMD_BACKDROP) { has_backdrop_cmd = 1; break; }

    if (game) {
        float gw = (float)game.width, gh = (float)game.height;
        float s_cov = fmaxf(m->W / gw, m->H / gh);
        float s_fit = fminf(m->W / gw, m->H / gh);
        U.cover[0] = gw * s_cov / m->W;
        U.cover[1] = gh * s_cov / m->H;
        U.cover[2] = gw * s_fit / m->W;
        U.cover[3] = gh * s_fit / m->H;

        if (has_backdrop_cmd && (!m->blur_valid || m->blur_rev != f->backdrop_revision)) {
            pass_fullscreen(m, cb, m->half, pipes->capture, game, &U);
            pass_fullscreen(m, cb, m->quarter, pipes->down, m->half, &U);
            pass_fullscreen(m, cb, m->eighth, pipes->down, m->quarter, &U);
            pass_fullscreen(m, cb, m->quarter, pipes->up, m->eighth, &U);
            pass_fullscreen(m, cb, m->half, pipes->up, m->quarter, &U);
            m->blur_rev = f->backdrop_revision;
            m->blur_valid = 1;
        }
    }

    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = target;
    /* Load when the host's own render is what the toasts sit on; clear otherwise, exactly as
     * before, so every existing whole-menu scenario is byte-identical. */
    rp.colorAttachments[0].loadAction = (!has_backdrop_cmd && !game) ? MTLLoadActionLoad
                                                                     : MTLLoadActionClear;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0.02, 0.025, 0.035, 1.0);
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    clip_rect_t clip_st[CLIP_STACK_MAX];
    int32_t clip_depth = 1, clip_overflow = 0;
    clip_st[0].x0 = 0; clip_st[0].y0 = 0;
    clip_st[0].x1 = (int32_t)m->W; clip_st[0].y1 = (int32_t)m->H;
    clip_apply(e, &clip_st[0]);

    /* A standalone previewer hands over a game texture instead of a pre-rendered target: draw it
     * sharp and un-dimmed, because there is no menu and therefore no scrim to apply. */
    if (!has_backdrop_cmd && game) {
        U.dim[0] = 0.0f; U.dim[1] = 0.0f; U.dim[2] = 0.0f; U.dim[3] = 0.0f;
        U.vign[0] = 0.0f; U.vign[1] = 0.0f; U.vign[2] = 0.0f; U.vign[3] = 0.0f;
        U.flags[2] = 0.0f;
        [e setRenderPipelineState:pipes->backdrop];
        [e setFragmentBytes:&U length:sizeof U atIndex:0];
        [e setFragmentTexture:game atIndex:0];
        [e setFragmentTexture:game atIndex:1];
        [e setFragmentSamplerState:m->samp atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }

    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        switch (k->kind) {
            case VELUM_CMD_BACKDROP: {
                flush_rects(m, e, &U, pipes);
                flush_text(m, e, &U, pipes);
                velum_color_t d = velum_color_linear(&k->fill);
                U.dim[0] = d.r; U.dim[1] = d.g; U.dim[2] = d.b; U.dim[3] = k->fill.a;
                velum_color_t v = velum_color_linear(&k->border);
                U.vign[0] = v.r; U.vign[1] = v.g; U.vign[2] = v.b; U.vign[3] = k->border.a;
                U.flags[2] = velum_clampf(k->glass, 0.0f, 1.0f);
                [e setRenderPipelineState:pipes->backdrop];
                [e setFragmentBytes:&U length:sizeof U atIndex:0];
                [e setFragmentTexture:game atIndex:0];
                [e setFragmentTexture:m->blur_valid ? m->half : game atIndex:1];
                [e setFragmentSamplerState:m->samp atIndex:0];
                [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                break;
            }
            case VELUM_CMD_RECT: {
                /* A rect that follows text is above it, so the pending glyphs go out first. */
                flush_text(m, e, &U, pipes);
                if (m->rect_base + m->n_rect >= MAX_RECTS) flush_rects(m, e, &U, pipes);
                if (m->rect_base + m->n_rect >= MAX_RECTS) break;
                rect_inst *r = &m->rects[m->rect_base + m->n_rect++];
                memset(r, 0, sizeof *r);
                r->a.v[0] = k->x + k->w * 0.5f;
                r->a.v[1] = k->y + k->h * 0.5f;
                r->a.v[2] = k->w * 0.5f;
                r->a.v[3] = k->h * 0.5f;
                velum_color_t t0 = velum_premul_linear(k->fill), t1 = velum_premul_linear(k->fill2);
                r->f0.v[0] = t0.r; r->f0.v[1] = t0.g; r->f0.v[2] = t0.b; r->f0.v[3] = t0.a;
                r->f1.v[0] = t1.r; r->f1.v[1] = t1.g; r->f1.v[2] = t1.b; r->f1.v[3] = t1.a;
                r->p.v[0] = k->radius;
                r->p.v[1] = k->border_w;
                r->p.v[2] = k->shadow_blur;
                r->p.v[3] = k->shadow_off;
                velum_color_t sc = velum_color_linear(&k->shadow);
                r->sh.v[0] = sc.r; r->sh.v[1] = sc.g; r->sh.v[2] = sc.b; r->sh.v[3] = k->shadow_alpha;
                velum_color_t bc = velum_premul_linear(k->border);
                r->bd.v[0] = bc.r; r->bd.v[1] = bc.g; r->bd.v[2] = bc.b; r->bd.v[3] = bc.a;
                r->g.v[0] = k->effect[0];
                r->g.v[1] = k->effect[1];
                r->g.v[2] = k->effect[2];
                r->g.v[3] = k->effect[3];
                break;
            }
            case VELUM_CMD_TEXT:
                flush_rects(m, e, &U, pipes);
                velum_atlas_emit_text(&m->glyph_atlas, c, k, mtl_push_quad, m);
                break;
            case VELUM_CMD_CLIP:
                flush_rects(m, e, &U, pipes);
                flush_text(m, e, &U, pipes);
                if (k->h < 0.0f) {
                    /* Pop: the previous intersection comes back. A pop past the cap is
                     * swallowed, so a balanced pair never underflows the stack. */
                    if (clip_overflow > 0) --clip_overflow;
                    else if (clip_depth > 1) --clip_depth;
                } else if (clip_depth < CLIP_STACK_MAX) {
                    const clip_rect_t *top = &clip_st[clip_depth - 1];
                    clip_rect_t r;
                    float fx0 = fmaxf(k->x, 0.0f), fy0 = fmaxf(k->y, 0.0f);
                    float fx1 = fminf(k->x + k->w, m->W), fy1 = fminf(k->y + k->h, m->H);
                    r.x0 = (int32_t)fx0; r.y0 = (int32_t)fy0;
                    r.x1 = (int32_t)fx1; r.y1 = (int32_t)fy1;
                    if (r.x0 < top->x0) r.x0 = top->x0;
                    if (r.y0 < top->y0) r.y0 = top->y0;
                    if (r.x1 > top->x1) r.x1 = top->x1;
                    if (r.y1 > top->y1) r.y1 = top->y1;
                    clip_st[clip_depth++] = r;
                } else {
                    ++clip_overflow;
                }
                clip_apply(e, &clip_st[clip_depth - 1]);
                break;
            default: break;
        }
    }
    flush_rects(m, e, &U, pipes);
    flush_text(m, e, &U, pipes);
    [e endEncoding];
    return 1;
}

static void mtl_destroy(void *impl) {
    metal_impl *m = (metal_impl *)impl;
    if (!m) return;
    [m->half release]; [m->quarter release]; [m->eighth release];
    [m->atlas release];
    [m->rect_buf[0] release]; [m->tv_buf[0] release];
    [m->rect_buf[1] release]; [m->tv_buf[1] release];
    [m->rect_buf[2] release]; [m->tv_buf[2] release];
    [m->srgb.capture release]; [m->srgb.down release]; [m->srgb.up release];
    [m->srgb.backdrop release]; [m->srgb.rect release]; [m->srgb.text release];
    [m->unorm.capture release]; [m->unorm.down release]; [m->unorm.up release];
    [m->unorm.backdrop release]; [m->unorm.rect release]; [m->unorm.text release];
    [m->samp release]; [m->lib release]; [m->q release]; [m->dev release];
    velum_atlas_destroy(&m->glyph_atlas);
    free(m->rects);
    free(m->tvs);
    free(m);
}

int velum_metal_attach(velum_context_t *c) {
    metal_impl *m = (metal_impl *)calloc(1, sizeof *m);
    if (!m) return -1;

    m->dev = (id<MTLDevice>)c->cfg.be.mtl.device;
    if (!m->dev) m->dev = MTLCreateSystemDefaultDevice();
    if (!m->dev) { free(m); return -1; }
    [m->dev retain];

    /* The context owns the theme; the shared atlas reads font_style per tier, so a runtime
     * set_theme() switches family without rebuilding the atlas. */
    m->ctx = c;

    m->q = [m->dev newCommandQueue];
    NSError *err = nil;
    m->lib = [m->dev newLibraryWithSource:[NSString stringWithUTF8String:kMSL]
                                  options:nil error:&err];
    if (!m->lib) {
        fprintf(stderr, "velum metal: shader compile failed: %s\n",
                err ? err.localizedDescription.UTF8String : "?");
        mtl_destroy(m);
        return -1;
    }

    MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
    td.pixelFormat = MTLPixelFormatR8Unorm;
    td.width = VELUM_ATLAS_W; td.height = VELUM_ATLAS_H;
    td.usage = MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    m->atlas = [m->dev newTextureWithDescriptor:td];
    [td release];
    uint8_t *zero = (uint8_t *)calloc(VELUM_ATLAS_W * VELUM_ATLAS_H, 1);
    if (m->atlas && zero) {
        [m->atlas replaceRegion:MTLRegionMake2D(0, 0, VELUM_ATLAS_W, VELUM_ATLAS_H)
                    mipmapLevel:0 withBytes:zero bytesPerRow:VELUM_ATLAS_W];
    }
    free(zero);

    /* The atlas must have its texture before its first upload, so this comes after the texture
     * above. A build with no rasterizer still succeeds: it measures through the estimator. */
    if (!velum_atlas_init(&m->glyph_atlas, c->cfg.locale, c->cfg.font_path, mtl_atlas_upload, m)) {
        mtl_destroy(m);
        return -1;
    }

    m->rects = (rect_inst *)calloc(MAX_RECTS, sizeof(rect_inst));
    m->tvs = (text_vert *)calloc(MAX_TV, sizeof(text_vert));
    m->rect_buf[0] = [m->dev newBufferWithLength:sizeof(rect_inst) * MAX_RECTS
                                        options:MTLResourceStorageModeShared];
    m->tv_buf[0] = [m->dev newBufferWithLength:sizeof(text_vert) * MAX_TV
                                      options:MTLResourceStorageModeShared];
    m->rect_buf[1] = [m->dev newBufferWithLength:sizeof(rect_inst) * MAX_RECTS
                                        options:MTLResourceStorageModeShared];
    m->tv_buf[1] = [m->dev newBufferWithLength:sizeof(text_vert) * MAX_TV
                                      options:MTLResourceStorageModeShared];
    m->rect_buf[2] = [m->dev newBufferWithLength:sizeof(rect_inst) * MAX_RECTS
                                        options:MTLResourceStorageModeShared];
    m->tv_buf[2] = [m->dev newBufferWithLength:sizeof(text_vert) * MAX_TV
                                      options:MTLResourceStorageModeShared];

    MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
    sd.minFilter = MTLSamplerMinMagFilterLinear;
    sd.magFilter = MTLSamplerMinMagFilterLinear;
    sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
    sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    m->samp = [m->dev newSamplerStateWithDescriptor:sd];
    [sd release];

    c->be.impl = m;
    c->be.render = mtl_render;
    c->be.measure = mtl_measure;
    c->be.set_locale = mtl_set_locale;
    c->be.destroy = mtl_destroy;
    return 0;
}