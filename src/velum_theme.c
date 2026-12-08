/* Color helpers, text utilities and the built-in themes.
 * Every visual constant in the library originates here or in velum_theme_t. */
#include "velum_internal.h"

#include <stdlib.h>

float velum_clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

velum_color_t velum_color_srgb(float r, float g, float b, float a) {
    velum_color_t c = { r / 255.0f, g / 255.0f, b / 255.0f, a };
    return c;
}

float velum_srgb_to_linear1(float c) {
    if (c <= 0.04045f) return c / 12.92f;
    return powf((c + 0.055f) / 1.055f, 2.4f);
}

float velum_linear_to_srgb1(float c) {
    if (c <= 0.0031308f) return c * 12.92f;
    return 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
}

velum_color_t velum_color_linear(const velum_color_t *c) {
    velum_color_t o = { velum_srgb_to_linear1(c->r), velum_srgb_to_linear1(c->g),
                        velum_srgb_to_linear1(c->b), c->a };
    return o;
}

velum_color_t velum_color_mul_a(const velum_color_t *c, float k) {
    velum_color_t o = { c->r, c->g, c->b, c->a * k };
    return o;
}

velum_color_t velum_color_mix(const velum_color_t *a, const velum_color_t *b, float t) {
    velum_color_t o = { a->r + (b->r - a->r) * t, a->g + (b->g - a->g) * t,
                        a->b + (b->b - a->b) * t, a->a + (b->a - a->a) * t };
    return o;
}

/* ------------------------------------------------------------------------------------------ */

uint32_t velum_utf8_count(const char *s) {
    uint32_t n = 0;
    if (!s) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if ((*p & 0xC0u) != 0x80u) ++n;
    return n;
}

/* Deterministic fallback measurement: wide glyphs (CJK) count 1.0 em, ASCII about 0.55 em.
 * Layout and headless tests must agree exactly, so this must stay deterministic. */
float velum_text_estimate(const char *s, float size) {
    if (!s) return 0.0f;
    float w = 0.0f;
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        uint32_t cp;
        if (*p < 0x80u) { cp = *p; p += 1; }
        else if ((*p & 0xE0u) == 0xC0u) { cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu); p += 2; }
        else if ((*p & 0xF0u) == 0xE0u) { cp = ((uint32_t)(p[0] & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu); p += 3; }
        else { cp = ((uint32_t)(p[0] & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12) | ((uint32_t)(p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu); p += 4; }
        if (cp < 0x80u) {
            if (cp == ' ') w += 0.28f;
            else if (cp == 'i' || cp == 'l' || cp == 'j' || cp == 't' || cp == 'f' || cp == 'r') w += 0.34f;
            else if (cp == 'm' || cp == 'w' || cp == 'M' || cp == 'W') w += 0.86f;
            else w += 0.55f;
        } else if (cp < 0x2000u) {
            w += 0.85f;           /* Cyrillic, Greek, and friends */
        } else if (cp >= 0x3000u && cp < 0xA000u) {
            w += 1.0f;            /* CJK ideographs and kana */
        } else if (cp >= 0xFF00u) {
            w += 1.0f;            /* fullwidth forms */
        } else {
            w += 0.6f;
        }
    }
    return w * size;
}

uint64_t velum_hash_bytes(uint64_t h, const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

uint64_t velum_hash_str(uint64_t h, const char *s) {
    if (!s) return velum_hash_bytes(h, "\0", 1);
    return velum_hash_bytes(h, s, strlen(s) + 1);
}

int64_t velum_now_ns(void) {
    return velum_platform_now_ns();
}

/* ------------------------------------------------------------------------------------------ */
/* Themes. Values are the ones in docs/DESIGN_SPEC.md section 3.                               */

static void theme_common(velum_theme_t *t) {
    memset(t, 0, sizeof *t);
    t->struct_size = (uint32_t)sizeof *t;
    t->type_title = 21.0f;
    t->type_body = 15.5f;
    t->type_caption = 12.5f;
    t->line_title = 27.0f;
    t->line_caption = 17.0f;
    t->radius_panel = 18.0f;
    t->radius_row = 10.0f;
    t->radius_modal = 20.0f;
    t->shadow_blur = 28.0f;
    t->shadow_offset_y = 8.0f;
    t->shadow_alpha = 0.45f;
    t->glow_width = 2.0f;
    t->pad_x = 24.0f;
    t->pad_y = 24.0f;
    t->row_height = 56.0f;
    t->row_gap = 8.0f;
    t->rail_width = 56.0f;
    t->max_card_w = 760.0f;
    t->max_card_h = 480.0f;

    /* Widget geometry defaults. A custom theme that leaves these 0 gets these values. */
    t->drawer_w = 400.0f;
    t->drawer_max_h = 640.0f;
    t->rail_row_h = 44.0f;
    t->card_side_w = 190.0f;
    t->card_side_row_h = 42.0f;
    t->switch_h = 24.0f;
    t->switch_aspect = 1.75f;
    t->segmented_h = 36.0f;
    t->slider_value_w = 44.0f;
    t->slider_track_h = 6.0f;
    t->slider_knob = 10.0f;
    t->modal_w = 440.0f;
    t->modal_h = 240.0f;
    t->overlay_w = 400.0f;
    t->overlay_row_h = 44.0f;
    t->button_h = 44.0f;
    t->button_gap = 12.0f;
    t->focus_pad_x = 8.0f;
    t->focus_pad_y = 3.0f;
    t->badge_pad_x = 14.0f;
    t->omega_panel = 24.0f;  t->zeta_panel = 1.00f;
    t->omega_focus = 28.0f;  t->zeta_focus = 1.00f;
    t->omega_scroll = 26.0f; t->zeta_scroll = 1.00f;
    t->omega_widget = 32.0f; t->zeta_widget = 0.92f;
    t->ticker_delay = 0.7f;
    t->ticker_speed = 32.0f;
    t->ticker_gap = 24.0f;
    t->scroll_over = 48.0f;
    t->scroll_resist = 0.25f;
    t->scroll_over_delay = 0.15f;
    t->omega_scroll_band = 14.0f;
    t->zeta_scroll_band = 0.90f;
    t->omega_toast = 26.0f;
    t->zeta_toast = 0.95f;
    t->omega_modal = 28.0f;
    t->zeta_modal = 0.95f;
    t->padtest_w = 560.0f;
    t->padtest_h = 396.0f;
    t->padtest_exit_hold = 1.0f;
    t->info_modal_w = 480.0f;
    t->info_modal_max_h = 420.0f;
    t->section_h = 32.0f;

    t->bg_vignette = velum_color_srgb(0, 0, 0, 0.35f);
    t->backdrop_blur = 1.0f;    /* the historical fully softened backdrop */
    t->rail_dim = 0.50f;        /* active page recedes while the rail action holds focus */
    t->rail_tab_dim = 0.28f;    /* its tab/page indicator becomes a weak anchor */
    t->hairline = velum_color_srgb(255, 255, 255, 0.11f);
    t->hairline_strong = velum_color_srgb(255, 255, 255, 0.22f);
    t->text_primary = velum_color_srgb(242, 245, 250, 1.0f);
    t->text_secondary = velum_color_srgb(154, 164, 184, 1.0f);
    t->text_disabled = velum_color_srgb(92, 100, 120, 1.0f);
    t->warn = velum_color_srgb(255, 184, 77, 1.0f);
    t->danger = velum_color_srgb(255, 92, 108, 1.0f);
    t->toast_bg = velum_color_srgb(11, 14, 20, 0.94f);
}

void velum_theme_builtin(velum_theme_t *t, velum_theme_preset_t preset) {
    theme_common(t);
    if (preset == VELUM_THEME_PARCHMENT) {
        /* A classical tactical-RPG surface: opaque warm paper, sepia ink, burnished bronze.
         * The panel alphas are near 1.0 on purpose -- parchment is not glass, so the game frame
         * must not glow through it. Contrast of `text_primary` on the composited panel clears
         * 11:1 over both a black and a white frame (see docs/DESIGN_SPEC.md section 10). */
        t->bg_dim = velum_color_srgb(18, 13, 8, 0.58f);
        t->bg_vignette = velum_color_srgb(14, 9, 5, 0.45f);
        t->surface = velum_color_srgb(238, 230, 211, 0.98f);
        t->surface_bottom = velum_color_srgb(222, 209, 181, 0.98f);
        t->surface_raised = velum_color_srgb(248, 242, 228, 0.99f);
        t->surface_sunken = velum_color_srgb(207, 193, 165, 0.90f);
        t->hairline = velum_color_srgb(92, 72, 48, 0.24f);
        t->hairline_strong = velum_color_srgb(92, 72, 48, 0.48f);
        t->text_primary = velum_color_srgb(43, 33, 24, 1.0f);
        t->text_secondary = velum_color_srgb(94, 77, 58, 1.0f);
        t->text_disabled = velum_color_srgb(150, 134, 112, 1.0f);
        t->accent = velum_color_srgb(142, 95, 32, 1.0f);
        t->accent_soft = velum_color_srgb(156, 108, 40, 0.18f);
        t->warn = velum_color_srgb(160, 88, 16, 1.0f);
        t->danger = velum_color_srgb(166, 51, 46, 1.0f);
        t->toast_bg = velum_color_srgb(242, 234, 215, 0.96f);
        t->text_on_accent = velum_color_srgb(251, 246, 234, 1.0f);
        t->control_thumb = velum_color_srgb(251, 246, 234, 1.0f);
        /* Restrained rounded corners: softer than the battle-card idiom, tighter than the glass
         * presets, and close enough to the pill controls inside the panel that the two
         * geometries read as one language. The inner rule follows the same curve. */
        t->radius_panel = 12.0f;
        t->radius_row = 8.0f;
        t->radius_modal = 14.0f;
        /* A tighter, softer shadow: paper on a table, not glass floating over a frame. */
        t->shadow_blur = 24.0f;
        t->shadow_offset_y = 6.0f;
        t->shadow_alpha = 0.42f;
        t->panel_grain = 0.045f;
        t->panel_vignette = 0.13f;
        /* Sits inside the 5 dp rail indicator, so the double rule never collides with it. */
        t->panel_inner_border = 3.0f;
        t->font_style = VELUM_FONT_SERIF;
        return;
    }
    if (preset == VELUM_THEME_BLACKOUT) {
        /* An opaque slab over a mostly sharp frame: the literal-zero flags are what let the
         * corners, the shadow and the backdrop actually reach 0 instead of being completed
         * back to a 2 dp approximation. The focus rim stays (glow_width 2), because a
         * near-black raised surface needs it to keep focus visible. */
        t->flags = VELUM_THEME_LITERAL_RADIUS | VELUM_THEME_LITERAL_SHADOW |
                   VELUM_THEME_LITERAL_BACKDROP;
        t->bg_dim = velum_color_srgb(0, 0, 0, 0.60f);
        t->bg_vignette = velum_color_srgb(0, 0, 0, 0.50f);
        t->surface = velum_color_srgb(5, 6, 7, 0.98f);
        t->surface_raised = velum_color_srgb(23, 26, 31, 0.99f);
        t->surface_sunken = velum_color_srgb(0, 0, 0, 0.80f);
        t->hairline = velum_color_srgb(255, 255, 255, 0.12f);
        t->hairline_strong = velum_color_srgb(255, 255, 255, 0.24f);
        t->text_primary = velum_color_srgb(255, 255, 255, 1.0f);
        t->text_secondary = velum_color_srgb(169, 176, 184, 1.0f);
        t->text_disabled = velum_color_srgb(95, 101, 108, 1.0f);
        t->accent = velum_color_srgb(255, 214, 10, 1.0f);
        t->accent_soft = velum_color_srgb(255, 214, 10, 0.18f);
        t->warn = velum_color_srgb(255, 159, 10, 1.0f);
        t->danger = velum_color_srgb(255, 69, 58, 1.0f);
        t->toast_bg = velum_color_srgb(10, 11, 13, 0.98f);
        t->text_on_accent = velum_color_srgb(0, 0, 0, 1.0f);
        t->control_thumb = velum_color_srgb(255, 255, 255, 1.0f);
        t->radius_panel = t->radius_row = t->radius_modal = 0.0f;
        t->shadow_blur = 0.0f;
        t->shadow_alpha = 0.0f;
        t->backdrop_blur = 0.35f;
        return;
    }
    if (preset == VELUM_THEME_GUNMETAL) {
        /* Opaque graphite: the panel gradient is the light falling on the slab, the grain is
         * its pitting, and the tight shadow keeps it sitting on the frame instead of floating
         * over it. No finish flags: every value here is non-zero. */
        t->bg_dim = velum_color_srgb(5, 7, 10, 0.62f);
        t->bg_vignette = velum_color_srgb(0, 0, 0, 0.40f);
        t->surface = velum_color_srgb(38, 43, 50, 0.97f);
        t->surface_bottom = velum_color_srgb(14, 17, 21, 0.97f);
        t->surface_raised = velum_color_srgb(50, 56, 64, 0.985f);
        t->surface_sunken = velum_color_srgb(11, 13, 16, 0.85f);
        t->hairline = velum_color_srgb(217, 226, 234, 0.16f);
        t->hairline_strong = velum_color_srgb(217, 226, 234, 0.32f);
        t->text_primary = velum_color_srgb(244, 246, 248, 1.0f);
        t->text_secondary = velum_color_srgb(180, 188, 196, 1.0f);
        t->text_disabled = velum_color_srgb(102, 110, 118, 1.0f);
        t->accent = velum_color_srgb(255, 158, 61, 1.0f);
        t->accent_soft = velum_color_srgb(255, 158, 61, 0.16f);
        t->warn = velum_color_srgb(255, 194, 77, 1.0f);
        t->danger = velum_color_srgb(255, 91, 82, 1.0f);
        t->toast_bg = velum_color_srgb(16, 19, 24, 0.97f);
        t->text_on_accent = velum_color_srgb(26, 18, 8, 1.0f);
        t->control_thumb = velum_color_srgb(233, 237, 240, 1.0f);
        t->radius_panel = 6.0f;
        t->radius_row = 4.0f;
        t->radius_modal = 8.0f;
        t->shadow_blur = 12.0f;
        t->shadow_offset_y = 4.0f;
        t->shadow_alpha = 0.60f;
        t->panel_grain = 0.02f;
        t->panel_vignette = 0.25f;
        return;
    }
    if (preset == VELUM_THEME_PHOSPHOR) {
        /* A terminal: square, unlit except for the phosphor accent, with the fixed-pitch face.
         * Han and the controller glyphs stay proportional through the sans cascade; see
         * font_style. */
        t->flags = VELUM_THEME_LITERAL_RADIUS | VELUM_THEME_LITERAL_SHADOW;
        t->font_style = VELUM_FONT_MONO;
        t->bg_dim = velum_color_srgb(0, 0, 0, 0.52f);
        t->bg_vignette = velum_color_srgb(0, 0, 0, 0.55f);
        t->surface = velum_color_srgb(5, 8, 6, 0.99f);
        t->surface_raised = velum_color_srgb(10, 18, 12, 0.99f);
        t->surface_sunken = velum_color_srgb(0, 0, 0, 0.90f);
        t->hairline = velum_color_srgb(107, 255, 154, 0.10f);
        t->hairline_strong = velum_color_srgb(107, 255, 154, 0.20f);
        t->text_primary = velum_color_srgb(214, 255, 223, 1.0f);
        t->text_secondary = velum_color_srgb(130, 201, 148, 1.0f);
        t->text_disabled = velum_color_srgb(76, 122, 88, 1.0f);
        t->accent = velum_color_srgb(57, 255, 136, 1.0f);
        t->accent_soft = velum_color_srgb(57, 255, 136, 0.16f);
        t->warn = velum_color_srgb(255, 209, 102, 1.0f);
        t->danger = velum_color_srgb(255, 107, 107, 1.0f);
        t->toast_bg = velum_color_srgb(4, 10, 6, 0.98f);
        t->text_on_accent = velum_color_srgb(2, 16, 6, 1.0f);
        t->control_thumb = velum_color_srgb(184, 255, 203, 1.0f);
        t->radius_panel = t->radius_row = t->radius_modal = 0.0f;
        t->shadow_blur = 0.0f;
        t->shadow_alpha = 0.0f;
        t->glow_width = 3.0f;
        t->backdrop_blur = 0.70f;
        t->panel_grain = 0.025f;
        t->panel_vignette = 0.30f;
        return;
    }
    if (preset == VELUM_THEME_HORIZON_SLATE) {
        t->bg_dim = velum_color_srgb(10, 14, 20, 0.45f);
        t->surface = velum_color_srgb(42, 51, 64, 0.92f);
        t->surface_raised = velum_color_srgb(54, 65, 82, 0.94f);
        t->surface_sunken = velum_color_srgb(22, 28, 38, 0.58f);
        t->accent = velum_color_srgb(46, 229, 157, 1.0f);
        t->accent_soft = velum_color_srgb(46, 229, 157, 0.16f);
    } else {
        t->bg_dim = velum_color_srgb(8, 10, 16, 0.56f);
        t->surface = velum_color_srgb(24, 28, 38, 0.90f);
        t->surface_raised = velum_color_srgb(34, 39, 54, 0.92f);
        t->surface_sunken = velum_color_srgb(14, 17, 24, 0.55f);
        t->accent = velum_color_srgb(76, 194, 255, 1.0f);
        t->accent_soft = velum_color_srgb(76, 194, 255, 0.18f);
    }
}

/* A host may fill in only the fields it cares about. Any geometry field left at 0, and any
 * spring left at 0, takes the built-in default; colors are used exactly as given. */
void velum_theme_complete(velum_theme_t *t) {
    velum_theme_t d;
    theme_common(&d);

    if (!(t->type_title   > 0.0f)) t->type_title   = d.type_title;
    if (!(t->type_body    > 0.0f)) t->type_body    = d.type_body;
    if (!(t->type_caption > 0.0f)) t->type_caption = d.type_caption;
    if (!(t->line_title   > 0.0f)) t->line_title   = d.line_title;
    if (!(t->line_caption > 0.0f)) t->line_caption = d.line_caption;
    /* Shape and elevation groups may opt into a literal zero. Without the flag the historical
     * "0 means unset" rule stays, which is what keeps every pre-flag theme byte-identical. */
    if (!(t->flags & VELUM_THEME_LITERAL_RADIUS)) {
        if (!(t->radius_panel > 0.0f)) t->radius_panel = d.radius_panel;
        if (!(t->radius_row   > 0.0f)) t->radius_row   = d.radius_row;
        if (!(t->radius_modal > 0.0f)) t->radius_modal = d.radius_modal;
    }
    if (!(t->flags & VELUM_THEME_LITERAL_SHADOW)) {
        if (!(t->shadow_blur > 0.0f)) t->shadow_blur = d.shadow_blur;
    }
    if (!(t->flags & VELUM_THEME_LITERAL_GLOW)) {
        if (!(t->glow_width > 0.0f)) t->glow_width = d.glow_width;
    }
    /* Backdrop softness: 1 is the historical look, and 0 is a real value only on request. */
    if (!(t->flags & VELUM_THEME_LITERAL_BACKDROP)) {
        if (!(t->backdrop_blur > 0.0f)) t->backdrop_blur = d.backdrop_blur;
    }
    if (!(t->backdrop_blur >= 0.0f)) t->backdrop_blur = 0.0f;
    if (t->backdrop_blur > 1.0f) t->backdrop_blur = 1.0f;
    if (!(t->rail_dim > 0.0f)) t->rail_dim = d.rail_dim;
    if (t->rail_dim > 1.0f) t->rail_dim = 1.0f;
    if (!(t->rail_tab_dim > 0.0f)) t->rail_tab_dim = d.rail_tab_dim;
    if (t->rail_tab_dim > 1.0f) t->rail_tab_dim = 1.0f;
    if (!(t->pad_x > 0.0f)) t->pad_x = d.pad_x;
    if (!(t->pad_y > 0.0f)) t->pad_y = d.pad_y;
    if (!(t->row_height > 0.0f)) t->row_height = d.row_height;
    if (!(t->rail_width > 0.0f)) t->rail_width = d.rail_width;
    if (!(t->max_card_w > 0.0f)) t->max_card_w = d.max_card_w;
    if (!(t->max_card_h > 0.0f)) t->max_card_h = d.max_card_h;

    if (!(t->drawer_w        > 0.0f)) t->drawer_w        = d.drawer_w;
    if (!(t->drawer_max_h    > 0.0f)) t->drawer_max_h    = d.drawer_max_h;
    if (!(t->rail_row_h      > 0.0f)) t->rail_row_h      = d.rail_row_h;
    if (!(t->card_side_w     > 0.0f)) t->card_side_w     = d.card_side_w;
    if (!(t->card_side_row_h > 0.0f)) t->card_side_row_h = d.card_side_row_h;
    if (!(t->switch_h        > 0.0f)) t->switch_h        = d.switch_h;
    if (!(t->switch_aspect   > 0.0f)) t->switch_aspect   = d.switch_aspect;
    if (!(t->segmented_h     > 0.0f)) t->segmented_h     = d.segmented_h;
    if (!(t->slider_value_w  > 0.0f)) t->slider_value_w  = d.slider_value_w;
    if (!(t->slider_track_h  > 0.0f)) t->slider_track_h  = d.slider_track_h;
    if (!(t->slider_knob     > 0.0f)) t->slider_knob     = d.slider_knob;
    if (!(t->modal_w         > 0.0f)) t->modal_w         = d.modal_w;
    if (!(t->modal_h         > 0.0f)) t->modal_h         = d.modal_h;
    if (!(t->overlay_w       > 0.0f)) t->overlay_w       = d.overlay_w;
    if (!(t->overlay_row_h   > 0.0f)) t->overlay_row_h   = d.overlay_row_h;
    if (!(t->button_h        > 0.0f)) t->button_h        = d.button_h;
    if (!(t->badge_pad_x     > 0.0f)) t->badge_pad_x     = d.badge_pad_x;

    if (!(t->omega_panel  > 0.0f)) t->omega_panel  = d.omega_panel;
    if (!(t->zeta_panel   > 0.0f)) t->zeta_panel   = d.zeta_panel;
    if (!(t->omega_focus  > 0.0f)) t->omega_focus  = d.omega_focus;
    if (!(t->zeta_focus   > 0.0f)) t->zeta_focus   = d.zeta_focus;
    if (!(t->omega_scroll > 0.0f)) t->omega_scroll = d.omega_scroll;
    if (!(t->zeta_scroll  > 0.0f)) t->zeta_scroll  = d.zeta_scroll;
    if (!(t->omega_widget > 0.0f)) t->omega_widget = d.omega_widget;
    if (!(t->zeta_widget  > 0.0f)) t->zeta_widget  = d.zeta_widget;
    if (!(t->ticker_delay > 0.0f)) t->ticker_delay = d.ticker_delay;
    if (!(t->ticker_speed > 0.0f)) t->ticker_speed = d.ticker_speed;
    if (!(t->ticker_gap   > 0.0f)) t->ticker_gap   = d.ticker_gap;
    if (!(t->scroll_over  > 0.0f)) t->scroll_over  = d.scroll_over;
    if (!(t->scroll_resist > 0.0f)) t->scroll_resist = d.scroll_resist;
    if (!(t->scroll_over_delay > 0.0f)) t->scroll_over_delay = d.scroll_over_delay;
    if (!(t->omega_scroll_band > 0.0f)) t->omega_scroll_band = d.omega_scroll_band;
    if (!(t->zeta_scroll_band  > 0.0f)) t->zeta_scroll_band  = d.zeta_scroll_band;
    if (!(t->omega_toast > 0.0f)) t->omega_toast = d.omega_toast;
    if (!(t->zeta_toast  > 0.0f)) t->zeta_toast  = d.zeta_toast;
    if (!(t->omega_modal > 0.0f)) t->omega_modal = d.omega_modal;
    if (!(t->zeta_modal  > 0.0f)) t->zeta_modal  = d.zeta_modal;
    if (!(t->padtest_w > 0.0f)) t->padtest_w = d.padtest_w;
    if (!(t->padtest_h > 0.0f)) t->padtest_h = d.padtest_h;
    if (!(t->padtest_exit_hold > 0.0f)) t->padtest_exit_hold = d.padtest_exit_hold;
    if (!(t->info_modal_w > 0.0f)) t->info_modal_w = d.info_modal_w;
    if (!(t->info_modal_max_h > 0.0f)) t->info_modal_max_h = d.info_modal_max_h;
    if (!(t->section_h > 0.0f)) t->section_h = d.section_h;

    /* Surface finish. Zero is the documented "inert" value, so these are clamped rather than
     * defaulted: a theme that asks for no grain must not inherit someone else's paper. */
    if (!(t->panel_grain > 0.0f)) t->panel_grain = 0.0f;
    if (t->panel_grain > 1.0f) t->panel_grain = 1.0f;
    if (!(t->panel_vignette > 0.0f)) t->panel_vignette = 0.0f;
    if (t->panel_vignette > 1.0f) t->panel_vignette = 1.0f;
    if (!(t->panel_inner_border > 0.0f)) t->panel_inner_border = 0.0f;
    if (t->font_style != VELUM_FONT_SERIF && t->font_style != VELUM_FONT_MONO)
        t->font_style = VELUM_FONT_SANS;

    t->struct_size = (uint32_t)sizeof *t;
}

/* ------------------------------------------------------------------------------------------ */
/* Derived inks.                                                                               */

velum_color_t velum_ink_on_accent(const velum_theme_t *t) {
    /* `toast_bg` is the historical ink here: every dark preset already painted its accent-filled
     * buttons and badges with it, so falling back to it keeps those frames byte-identical. */
    if (!t) { velum_color_t z = { 0, 0, 0, 1 }; return z; }
    velum_color_t c = t->text_on_accent.a > 0.0f ? t->text_on_accent : t->toast_bg;
    c.a = 1.0f;
    return c;
}

velum_color_t velum_control_thumb(const velum_theme_t *t) {
    if (!t) { velum_color_t z = { 0, 0, 0, 1 }; return z; }
    return t->control_thumb.a > 0.0f ? t->control_thumb : t->text_primary;
}

/* ------------------------------------------------------------------------------------------ */
/* struct_size-safe copies                                                                    */

/* Only the bytes the host declared are read. A short struct therefore leaves every appended
 * field at zero instead of reading past its end, and `size == 0` keeps meaning "the whole
 * struct" so a zero-initialized custom theme still works. */
void velum_copy_struct(void *dst, size_t dst_size, const void *src, uint32_t src_size) {
    if (!dst || dst_size == 0) return;
    memset(dst, 0, dst_size);
    if (!src) return;
    size_t n = src_size ? (size_t)src_size : dst_size;
    if (n > dst_size) n = dst_size;
    memcpy(dst, src, n);
}

/* Per field, not all-or-nothing: a host built against an older header keeps the chrome it did
 * provide and falls back per field for everything it did not. A zero `struct_size` is "no
 * chrome provided" rather than "read the whole struct", because a zeroed config is normal.
 *
 * Every string is duplicated: the context owns all of them, so a host may free (or reuse) its
 * own strings the moment the call returns. */
void velum_strings_free(velum_strings_t *s) {
    if (!s) return;
#define VELUM_FREE_STR(field) do { free((void *)(s)->field); (s)->field = NULL; } while (0)
    VELUM_FREE_STR(hint_select);
    VELUM_FREE_STR(hint_back);
    VELUM_FREE_STR(hint_reset);
    VELUM_FREE_STR(hint_category);
    VELUM_FREE_STR(cancel);
    VELUM_FREE_STR(confirm);
    VELUM_FREE_STR(restart_badge);
    VELUM_FREE_STR(settings_title);
    VELUM_FREE_STR(confirm_title);
    VELUM_FREE_STR(reset_to_default);
    VELUM_FREE_STR(page_counter_format);
    VELUM_FREE_STR(hint_page);
    VELUM_FREE_STR(padtest_title);
    VELUM_FREE_STR(padtest_close);
    VELUM_FREE_STR(padtest_hold_exit);
    VELUM_FREE_STR(padtest_hint);
    VELUM_FREE_STR(hint_detail);
    VELUM_FREE_STR(hint_section);
    VELUM_FREE_STR(info_close);
    VELUM_FREE_STR(info_scroll_hint);
    VELUM_FREE_STR(pick);
#undef VELUM_FREE_STR
    memset(s, 0, sizeof *s);
}

void velum_strings_dup(velum_strings_t *dst, const velum_strings_t *src) {
    if (!dst) return;
    velum_strings_free(dst);
    dst->struct_size = (uint32_t)sizeof *dst;
    if (!src) return;
    /* A zero struct_size is the common zero-initialized descriptor: nothing was declared. */
    uint32_t declared = src->struct_size;
    if (declared < (uint32_t)sizeof(uint32_t)) return;
    size_t avail = (size_t)declared;
    if (avail > sizeof *dst) avail = sizeof *dst;
#define VELUM_DUP_STR(field)                                                          \
    do {                                                                              \
        if (offsetof(velum_strings_t, field) + sizeof(dst->field) <= avail)            \
            dst->field = velum_dup_str(src->field);                                   \
    } while (0)
    VELUM_DUP_STR(hint_select);
    VELUM_DUP_STR(hint_back);
    VELUM_DUP_STR(hint_reset);
    VELUM_DUP_STR(hint_category);
    VELUM_DUP_STR(cancel);
    VELUM_DUP_STR(confirm);
    VELUM_DUP_STR(restart_badge);
    VELUM_DUP_STR(settings_title);
    VELUM_DUP_STR(confirm_title);
    VELUM_DUP_STR(reset_to_default);
    VELUM_DUP_STR(page_counter_format);
    VELUM_DUP_STR(hint_page);
    VELUM_DUP_STR(padtest_title);
    VELUM_DUP_STR(padtest_close);
    VELUM_DUP_STR(padtest_hold_exit);
    VELUM_DUP_STR(padtest_hint);
    VELUM_DUP_STR(hint_detail);
    VELUM_DUP_STR(hint_section);
    VELUM_DUP_STR(info_close);
    VELUM_DUP_STR(info_scroll_hint);
    VELUM_DUP_STR(pick);
#undef VELUM_DUP_STR
}

/* The stride of a host array: the first element's own struct_size when it declares one, and the
 * header's size otherwise. A host built against an older header declares a shorter element, and
 * stepping by the new size would mis-index it from element 1 on; a host built against a newer one
 * declares a longer element, and stepping by the header's size would too. (Reading such an element
 * is safe because only its declared prefix is ever copied -- see velum_copy_struct.) */
size_t velum_elem_stride(const void *base, size_t elem_size) {
    if (!base) return elem_size;
    uint32_t declared = 0;
    memcpy(&declared, base, sizeof declared);
    if (declared < sizeof(uint32_t)) return elem_size;
    return (size_t)declared;
}

/* ------------------------------------------------------------------------------------------ */
/* Chrome strings: a NULL field means the built-in English default.                            */

static const char *string_field(const velum_strings_t *s, velum_string_kind_t kind) {
    switch (kind) {
        case VELUM_STR_HINT_SELECT:   return s->hint_select;
        case VELUM_STR_HINT_BACK:     return s->hint_back;
        case VELUM_STR_HINT_RESET:    return s->hint_reset;
        case VELUM_STR_HINT_CATEGORY: return s->hint_category;
        case VELUM_STR_CANCEL:        return s->cancel;
        case VELUM_STR_CONFIRM:       return s->confirm;
        case VELUM_STR_RESTART_BADGE: return s->restart_badge;
        case VELUM_STR_SETTINGS:      return s->settings_title;
        case VELUM_STR_CONFIRM_TITLE: return s->confirm_title;
        case VELUM_STR_RESET_TOAST:   return s->reset_to_default;
        case VELUM_STR_COUNTER_FMT:   return s->page_counter_format;
        case VELUM_STR_HINT_PAGE:     return s->hint_page;
        case VELUM_STR_PADTEST_TITLE: return s->padtest_title;
        case VELUM_STR_PADTEST_CLOSE: return s->padtest_close;
        case VELUM_STR_PADTEST_HOLD_EXIT: return s->padtest_hold_exit;
        case VELUM_STR_PADTEST_HINT:  return s->padtest_hint;
        case VELUM_STR_HINT_DETAIL:   return s->hint_detail;
        case VELUM_STR_HINT_SECTION:  return s->hint_section;
        case VELUM_STR_INFO_CLOSE:    return s->info_close;
        case VELUM_STR_INFO_SCROLL:   return s->info_scroll_hint;
        case VELUM_STR_PICK:          return s->pick;
        case VELUM_STR_COUNT:         break;
    }
    return NULL;
}

/* Host string if it provided one, otherwise the built-in preset for the context's language,
 * otherwise the family default. velum_strings_dup already normalised a short incoming struct to
 * "provided field or NULL", so this reads per field and never needs to know the host's
 * struct_size. */
const char *velum_str(const velum_context_t *c, velum_string_kind_t kind) {
    /* Host strings win, then the active language pack's chrome, then the built-in preset. */
    if (c && c->owned_strings.struct_size >= (uint32_t)sizeof(velum_strings_t)) {
        const char *v = string_field(&c->owned_strings, kind);
        if (v && *v) return v;
    }
    if (c && c->lang_strings.struct_size >= (uint32_t)sizeof(velum_strings_t)) {
        const char *v = string_field(&c->lang_strings, kind);
        if (v && *v) return v;
    }
    return velum_locale_string(c ? c->lang : VELUM_LANG_EN,
                               c ? c->gamepad_type : VELUM_GAMEPAD_GENERIC, kind);
}

/* Position semantics, not printed labels: the bottom face button is always confirm, the right
 * one always back, the left one always reset. Switch prints B/A/Y because that is what is
 * moulded on those physical buttons; PlayStation prints its shapes.
 *
 * The tables below are indexed by gamepad family, so a locale preset localizes the *words* and
 * keeps the glyphs correct for whatever controller the player is holding. That composition is the
 * whole point: a host that translated the hints itself had to keep four variants of every hint in
 * sync with set_gamepad_type, which nobody does correctly.
 *
 * Order inside each row: select, back, reset, category, detail, section, padtest hold-exit. */
#define VELUM_HINT_KINDS 7

static const char *const k_zh_hans[4][VELUM_HINT_KINDS] = {
    { "A  选择", "B  返回", "X  重置", "L1 / R1  分类", "Y  说明", "L2 / R2  跳转",
      "按住 B 退出" },
    { "A  选择", "B  返回", "X  重置", "LB / RB  分类", "Y  说明", "LT / RT  跳转",
      "按住 B 退出" },
    { "✕  选择", "○  返回", "□  重置", "L1 / R1  分类", "△  说明", "L2 / R2  跳转",
      "按住 ○ 退出" },
    { "B  选择", "A  返回", "Y  重置", "L / R  分类", "X  说明", "ZL / ZR  跳转",
      "按住 A 退出" },
};

static const char *const k_zh_hant[4][VELUM_HINT_KINDS] = {
    { "A  選擇", "B  返回", "X  重設", "L1 / R1  分類", "Y  說明", "L2 / R2  跳轉",
      "按住 B 退出" },
    { "A  選擇", "B  返回", "X  重設", "LB / RB  分類", "Y  說明", "LT / RT  跳轉",
      "按住 B 退出" },
    { "✕  選擇", "○  返回", "□  重設", "L1 / R1  分類", "△  說明", "L2 / R2  跳轉",
      "按住 ○ 退出" },
    { "B  選擇", "A  返回", "Y  重設", "L / R  分類", "X  說明", "ZL / ZR  跳轉",
      "按住 A 退出" },
};

static const char *const k_ja[4][VELUM_HINT_KINDS] = {
    { "A  決定", "B  戻る", "X  リセット", "L1 / R1  カテゴリ", "Y  詳細", "L2 / R2  移動",
      "B 長押しで終了" },
    { "A  決定", "B  戻る", "X  リセット", "LB / RB  カテゴリ", "Y  詳細", "LT / RT  移動",
      "B 長押しで終了" },
    { "✕  決定", "○  戻る", "□  リセット", "L1 / R1  カテゴリ", "△  詳細", "L2 / R2  移動",
      "○ 長押しで終了" },
    { "B  決定", "A  戻る", "Y  リセット", "L / R  カテゴリ", "X  詳細", "ZL / ZR  移動",
      "A 長押しで終了" },
};

/* Everything that is not a controller hint: cancel, confirm, restart badge, settings title,
 * confirm title, reset toast, page counter, paging hint, padtest title, padtest close,
 * padtest hint, info close, info scroll. */
typedef struct {
    const char *cancel, *confirm, *restart, *settings, *confirm_title;
    const char *reset_toast, *counter_fmt, *hint_page;
    const char *padtest_title, *padtest_close, *padtest_hint;
    const char *info_close, *info_scroll;
    const char *pick;
} chrome_words_t;

static const chrome_words_t k_words_en = {
    "Cancel", "Confirm", "RESTART", "Settings", "Confirm",
    "Reset to default", "%d / %d", "← / →  Page",
    "Controller Test", "Close", "Press any button or move a stick",
    "Close", "↑ / ↓  Scroll", "Choose"
};

static const chrome_words_t k_words_zh_hans = {
    "取消", "确认", "需重启", "设置", "确认",
    "已重置为默认值", "%d / %d", "← / →  翻页",
    "手柄测试", "关闭", "按任意键或推动摇杆",
    "关闭", "↑ / ↓  滚动", "选择"
};

static const chrome_words_t k_words_zh_hant = {
    "取消", "確認", "需重啟", "設定", "確認",
    "已重設為預設值", "%d / %d", "← / →  翻頁",
    "手把測試", "關閉", "按任意鍵或推動搖桿",
    "關閉", "↑ / ↓  捲動", "選擇"
};

static const chrome_words_t k_words_ja = {
    "キャンセル", "決定", "要再起動", "設定", "決定",
    "初期値に戻しました", "%d / %d", "← / →  ページ",
    "コントローラーテスト", "閉じる", "いずれかのボタンかスティック",
    "閉じる", "↑ / ↓  スクロール", "選択"
};

velum_chrome_lang_t velum_parse_lang(const char *locale) {
    if (!locale) return VELUM_LANG_EN;
    /* A tiny, allocation-free comparison: enough for a BCP 47 primary subtag plus the script or
     * region that decides Chinese. A full parser would accept things this library cannot localize
     * anyway, so it would only add weight. */
    char p[16];
    size_t n = 0;
    while (locale[n] && n < sizeof p - 1) {
        char ch = locale[n];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        p[n] = ch;
        ++n;
    }
    p[n] = '\0';
    if (n < 2) return VELUM_LANG_EN;

    if (p[0] == 'j' && p[1] == 'a' && (n == 2 || p[2] == '-' || p[2] == '_'))
        return VELUM_LANG_JA;
    if (p[0] == 'z' && p[1] == 'h' && (n == 2 || p[2] == '-' || p[2] == '_')) {
        /* The script or region decides which side of the strait the word for "reset" comes from;
         * a bare "zh" means Simplified, which is the larger audience. */
        if (strstr(p, "hant") || strstr(p, "-tw") || strstr(p, "_tw") ||
            strstr(p, "-hk") || strstr(p, "_hk") || strstr(p, "-mo") || strstr(p, "_mo"))
            return VELUM_LANG_ZH_HANT;
        return VELUM_LANG_ZH_HANS;
    }
    return VELUM_LANG_EN;
}

static const chrome_words_t *words_for(velum_chrome_lang_t lang) {
    switch (lang) {
        case VELUM_LANG_ZH_HANS: return &k_words_zh_hans;
        case VELUM_LANG_ZH_HANT: return &k_words_zh_hant;
        case VELUM_LANG_JA:      return &k_words_ja;
        default:                 return &k_words_en;
    }
}

static const char *hint_for(velum_chrome_lang_t lang, velum_gamepad_type_t type,
                           velum_string_kind_t kind) {
    int row = ((int)type >= 0 && (int)type <= 3) ? (int)type : 0;
    int col;
    switch (kind) {
        case VELUM_STR_HINT_SELECT:         col = 0; break;
        case VELUM_STR_HINT_BACK:           col = 1; break;
        case VELUM_STR_HINT_RESET:          col = 2; break;
        case VELUM_STR_HINT_CATEGORY:       col = 3; break;
        case VELUM_STR_HINT_DETAIL:         col = 4; break;
        case VELUM_STR_HINT_SECTION:        col = 5; break;
        case VELUM_STR_PADTEST_HOLD_EXIT:   col = 6; break;
        default:                            return NULL;
    }
    switch (lang) {
        case VELUM_LANG_ZH_HANS: return k_zh_hans[row][col];
        case VELUM_LANG_ZH_HANT: return k_zh_hant[row][col];
        case VELUM_LANG_JA:      return k_ja[row][col];
        default:                 return NULL;   /* English is built by velum_type_string */
    }
}

const char *velum_locale_string(velum_chrome_lang_t lang, velum_gamepad_type_t type,
                                velum_string_kind_t kind) {
    const char *hint = hint_for(lang, type, kind);
    if (hint) return hint;

    const chrome_words_t *w = words_for(lang);
    switch (kind) {
        case VELUM_STR_CANCEL:        return w->cancel;
        case VELUM_STR_CONFIRM:       return w->confirm;
        case VELUM_STR_RESTART_BADGE: return w->restart;
        case VELUM_STR_SETTINGS:      return w->settings;
        case VELUM_STR_CONFIRM_TITLE: return w->confirm_title;
        case VELUM_STR_RESET_TOAST:   return w->reset_toast;
        case VELUM_STR_COUNTER_FMT:   return w->counter_fmt;
        case VELUM_STR_HINT_PAGE:     return w->hint_page;
        case VELUM_STR_PADTEST_TITLE: return w->padtest_title;
        case VELUM_STR_PADTEST_CLOSE: return w->padtest_close;
        case VELUM_STR_PADTEST_HINT:  return w->padtest_hint;
        case VELUM_STR_INFO_CLOSE:    return w->info_close;
        case VELUM_STR_INFO_SCROLL:   return w->info_scroll;
        case VELUM_STR_PICK:          return w->pick;
        default:                      break;
    }
    /* The seven hint kinds are the only ones hint_for() answers, and it answered for every
     * language above. Falling back keeps this total for a kind appended later. */
    return velum_type_string(type, kind);
}

/* Position semantics, not printed labels: the bottom face button is always confirm, the right
 * one always back, the left one always reset. Switch prints B/A/Y because that is what is
 * moulded on those physical buttons; PlayStation prints its shapes. */
const char *velum_type_string(velum_gamepad_type_t type, velum_string_kind_t kind) {
    switch (kind) {
        case VELUM_STR_HINT_SELECT:
            switch (type) {
                case VELUM_GAMEPAD_XBOX:        return "A  Select";
                case VELUM_GAMEPAD_PLAYSTATION: return "✕  Select";
                case VELUM_GAMEPAD_SWITCH:      return "B  Select";
                default:                        return "A  Select";
            }
        case VELUM_STR_HINT_BACK:
            switch (type) {
                case VELUM_GAMEPAD_XBOX:        return "B  Back";
                case VELUM_GAMEPAD_PLAYSTATION: return "○  Back";
                case VELUM_GAMEPAD_SWITCH:      return "A  Back";
                default:                        return "B  Back";
            }
        case VELUM_STR_HINT_RESET:
            switch (type) {
                case VELUM_GAMEPAD_XBOX:        return "X  Reset";
                case VELUM_GAMEPAD_PLAYSTATION: return "□  Reset";
                case VELUM_GAMEPAD_SWITCH:      return "Y  Reset";
                default:                        return "X  Reset";
            }
        case VELUM_STR_HINT_CATEGORY:
            switch (type) {
                case VELUM_GAMEPAD_XBOX:   return "LB / RB  Category";
                case VELUM_GAMEPAD_SWITCH: return "L / R  Category";
                default:                   return "L1 / R1  Category";
            }
        case VELUM_STR_HINT_PAGE:
            return "← / →  Page";
        case VELUM_STR_HINT_DETAIL:
            switch (type) {
                case VELUM_GAMEPAD_XBOX:        return "Y  Details";
                case VELUM_GAMEPAD_PLAYSTATION: return "△  Details";
                case VELUM_GAMEPAD_SWITCH:      return "X  Details";
                default:                        return "Y  Details";
            }
        case VELUM_STR_HINT_SECTION:
            switch (type) {
                case VELUM_GAMEPAD_XBOX:   return "LT / RT  Jump";
                case VELUM_GAMEPAD_SWITCH: return "ZL / ZR  Jump";
                default:                   return "L2 / R2  Jump";
            }
        case VELUM_STR_PADTEST_HOLD_EXIT:
            switch (type) {
                case VELUM_GAMEPAD_PLAYSTATION: return "Hold ○ to exit";
                case VELUM_GAMEPAD_SWITCH:      return "Hold A to exit";
                default:                        return "Hold B to exit";
            }
        default:
            return velum_default_string(kind);
    }
}

const char *velum_default_string(velum_string_kind_t kind) {
    static const char *const k_defaults[] = {
        "A  Select", "B  Back", "X  Reset", "L1 / R1  Category",
        "Cancel", "Confirm", "RESTART", "Settings", "Confirm",
        "Reset to default", "%d / %d", "← / →  Page",
        "Controller Test", "Close", "Hold B to exit", "Press any button or move a stick",
        "Y  Details", "L2 / R2  Jump", "Close", "↑ / ↓  Scroll", "Choose"
    };
    return k_defaults[kind];
}
