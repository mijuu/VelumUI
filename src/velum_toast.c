/* The non-blocking notice channel. A toast is a display, not a surface.
 *
 * It is deliberately not built on velum_surface_ops_t: a surface is entered by focus, owns a
 * selection and captures input, and every one of those properties is exactly what a toast must
 * never have. This module therefore owns its own small ring queue, runs on its own springs, adds
 * no hit zones, and keeps stepping while the menu is CLOSED so a host can confirm a change
 * ("frame generation on", "resolution lowered") to a player who is in combat and never opened the
 * menu at all.
 *
 * Queue order is the drawing order: logical slot 0 is the oldest and sits at the far end of the
 * stack from the anchor; the newest is drawn last, on top and nearest the anchor edge. Slots are
 * retired by compaction, so a notice that was posted second can leave first without leaving a
 * hole.
 *
 * Layout follows `c->toast_anchor`, inside the safe insets, and defaults to the top centre: a
 * phone player holds the bottom corners, so a notice there would sit under a thumb. Top anchors
 * stack downward and bottom anchors upward; the entrance, the push and the exit drift all mirror
 * with the anchor. The pill, the badge and the type all derive from existing theme tokens: no
 * number here is invented. */
#include "velum_draw.h"

/* ------------------------------------------------------------------------------------------ */
/* Queue helpers                                                                               */

static velum_toast_slot_t *slot_at(velum_toast_queue_t *q, uint32_t idx) {
    return &q->slots[(q->head + idx) % VELUM_TOAST_RING_CAP];
}

static const velum_toast_slot_t *slot_at_c(const velum_toast_queue_t *q, uint32_t idx) {
    return &q->slots[(q->head + idx) % VELUM_TOAST_RING_CAP];
}

/* One row of the stack: the pill's own height plus the gap that separates it from its neighbour. */
static float toast_stride_dp(const velum_theme_t *t) {
    return t->type_body * 2.3f + t->row_gap;
}

/* The stack is anchored: the newest notice keeps offset 0 and every older one is pushed one
 * stride further from the anchor edge per notice on top of it. The sign of the displacement is
 * applied at layout time, so this function is direction-blind. Retargeting is a spring target
 * change, never a snap, so a notice that is already on screen glides to its new row. */
static void retarget_offsets(velum_context_t *c) {
    velum_toast_queue_t *q = &c->toast_q;
    float stride = toast_stride_dp(&c->theme);
    int32_t rank = 0;
    for (uint32_t i = q->count; i > 0; --i) {
        velum_toast_slot_t *s = slot_at(q, i - 1u);
        if (s->exiting) continue;
        velum_spring_set(&s->offset_y, (float)rank * stride);
        ++rank;
    }
}

/* A notice that leaves fades where it stands and also drifts a little further from the anchor
 * edge (offset_y grows, and the layout applies that sign), so the stack behind it does not
 * appear to snap into its place. */
static void begin_exit(velum_context_t *c, velum_toast_slot_t *s) {
    if (s->exiting) return;
    s->exiting = 1;
    velum_spring_set(&s->alpha, 0.0f);
    velum_spring_set(&s->offset_y, s->offset_y.target + c->theme.pad_y * 0.5f);
}

/* Out-of-order compaction: the head only advances when the oldest slot goes, otherwise the
 * later slots shift down over the hole. */
static void remove_at(velum_toast_queue_t *q, uint32_t idx) {
    if (!q->count) return;
    if (idx == 0u) {
        q->head = (q->head + 1u) % VELUM_TOAST_RING_CAP;
        if (--q->count == 0u) q->head = 0u;
        return;
    }
    for (uint32_t i = idx; i + 1u < q->count; ++i) {
        *slot_at(q, i) = *slot_at(q, i + 1u);
    }
    --q->count;
}

/* ------------------------------------------------------------------------------------------ */
/* Lifecycle                                                                                   */

void velum_toast_init(velum_context_t *c) {
    if (!c) return;
    memset(&c->toast_q, 0, sizeof c->toast_q);
    c->toast_anchor = VELUM_TOAST_ANCHOR_TOP_CENTER;
}

void velum_set_toast_anchor(velum_context_t *c, velum_toast_anchor_t anchor) {
    if (!c) return;
    /* A host that passes a name from its own config must not be able to park the stack
     * off-screen: anything outside the enum is the default. */
    if (anchor != VELUM_TOAST_ANCHOR_TOP_LEFT && anchor != VELUM_TOAST_ANCHOR_TOP_RIGHT &&
        anchor != VELUM_TOAST_ANCHOR_BOTTOM_CENTER && anchor != VELUM_TOAST_ANCHOR_BOTTOM_LEFT &&
        anchor != VELUM_TOAST_ANCHOR_BOTTOM_RIGHT)
        anchor = VELUM_TOAST_ANCHOR_TOP_CENTER;
    c->toast_anchor = anchor;
    /* Nothing to retarget: the anchor is read by the layout, so the stack moves on its own and
     * every notice keeps its elapsed time, its springs and its row. */
}

int32_t velum_toast_want_frame(const velum_context_t *c) {
    return (c && c->toast_q.count > 0u) ? 1 : 0;
}

int32_t velum_toast_has_visible(const velum_context_t *c) {
    if (!c) return 0;
    for (uint32_t i = 0; i < c->toast_q.count; ++i)
        if (slot_at_c(&c->toast_q, i)->alpha.x > VELUM_ANIM_SNAP) return 1;
    return 0;
}

void velum_toast_apply_theme(velum_context_t *c) {
    if (!c) return;
    velum_toast_queue_t *q = &c->toast_q;
    for (uint32_t i = 0; i < q->count; ++i) {
        velum_toast_slot_t *s = slot_at(q, i);
        /* Adopt the new constants on the live springs: a theme swap must not teleport a pill. */
        s->alpha.omega = c->theme.omega_toast;
        s->alpha.zeta = c->theme.zeta_toast;
        s->offset_y.omega = c->theme.omega_toast;
        s->offset_y.zeta = c->theme.zeta_toast;
    }
    /* A type or gap change moves every row: retarget so the stack re-measures itself. */
    retarget_offsets(c);
}

void velum_post_toast_ex(velum_context_t *c, const char *message, velum_toast_icon_t icon,
                         uint32_t duration_ms) {
    if (!c || !message || !*message) return;
    if (icon != VELUM_TOAST_ICON_SUCCESS && icon != VELUM_TOAST_ICON_WARN &&
        icon != VELUM_TOAST_ICON_ERROR)
        icon = VELUM_TOAST_ICON_INFO;

    velum_toast_queue_t *q = &c->toast_q;

    /* The ring is a hard cap on memory, not on policy: the oldest slot is dropped outright
     * rather than refusing the newest, because a notice the host posts late is still news. */
    if (q->count >= VELUM_TOAST_RING_CAP) remove_at(q, 0u);

    /* At most VELUM_TOAST_MAX_VISIBLE dwelling at once. The oldest one leaves early: it is the
     * one the player has had the longest to read. */
    for (;;) {
        uint32_t live = 0;
        uint32_t oldest = q->count;
        for (uint32_t i = 0; i < q->count; ++i) {
            const velum_toast_slot_t *s = slot_at_c(q, i);
            if (s->exiting) continue;
            ++live;
            if (oldest == q->count) oldest = i;
        }
        if (live < VELUM_TOAST_MAX_VISIBLE || oldest == q->count) break;
        begin_exit(c, slot_at(q, oldest));
    }

    velum_toast_slot_t *s = slot_at(q, q->count);
    memset(s, 0, sizeof *s);

    size_t n = strlen(message);
    if (n > VELUM_TOAST_MAX - 1u) {
        n = VELUM_TOAST_MAX - 1u;
        /* Never split a codepoint: back up off a continuation byte to the lead byte. */
        while (n > 0u && ((unsigned char)message[n] & 0xC0u) == 0x80u) --n;
    }
    memcpy(s->text, message, n);
    s->text[n] = 0;

    s->icon = icon;
    s->duration = (float)(duration_ms ? duration_ms : VELUM_TOAST_DEFAULT_MS) * 0.001f;
    s->elapsed = 0.0f;
    s->exiting = 0;
    s->just_posted = 1;
    /* It slides into its slot from just outside the anchor edge and fades in on its own spring. */
    velum_spring_init_unit(&s->alpha, c->theme.omega_toast, c->theme.zeta_toast, 0.0f);
    velum_spring_set(&s->alpha, 1.0f);
    velum_spring_init(&s->offset_y, c->theme.omega_toast, c->theme.zeta_toast,
                      -c->theme.pad_y * 0.67f);
    velum_spring_set(&s->offset_y, 0.0f);
    ++q->count;

    /* The new notice owns the innermost row, so everything already on screen moves one stride
     * further from the anchor edge. */
    retarget_offsets(c);
}

void velum_post_toast(velum_context_t *c, const char *message, int32_t is_error,
                      uint32_t duration_ms) {
    velum_post_toast_ex(c, message, is_error ? VELUM_TOAST_ICON_ERROR : VELUM_TOAST_ICON_INFO,
                        duration_ms);
}

void velum_toast_step(velum_context_t *c, float dt) {
    if (!c) return;
    velum_toast_queue_t *q = &c->toast_q;
    if (!q->count) return;

    int32_t any_exit = 0;
    for (uint32_t i = 0; i < q->count; ++i) {
        velum_toast_slot_t *s = slot_at(q, i);
        if (s->just_posted) {
            /* The first step after a post must not bill the notice for a stall that happened
             * before it existed: a frame that arrives 200 ms late would otherwise eat a fifth of
             * a default dwell and skip the entrance. */
            s->just_posted = 0;
            if (dt >= 0.1f) continue;
        }
        if (!s->exiting) {
            s->elapsed += dt;
            if (s->elapsed >= s->duration) {
                begin_exit(c, s);
                any_exit = 1;
            }
        }
        velum_spring_step(&s->alpha, dt);
        velum_spring_step(&s->offset_y, dt);
    }
    if (any_exit) retarget_offsets(c);

    /* A slot is only dropped once its fade has settled: the string is the arrival's anchor and
     * must survive every frame that still draws it. */
    uint32_t i = 0;
    while (i < q->count) {
        const velum_toast_slot_t *s = slot_at_c(q, i);
        if (s->exiting && s->alpha.target <= VELUM_ANIM_SNAP && velum_spring_rest(&s->alpha)) {
            remove_at(q, i);
            continue;
        }
        ++i;
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Layout                                                                                      */

/* Per-tone badge and rim. The tone is the only thing that differs between pills, so a single
 * switch keeps the five surfaces (fill, rim, glyph, ink, pill rim) from drifting apart. */
typedef struct {
    const char *glyph;
    velum_color_t badge_fill;
    velum_color_t badge_rim;
    float badge_rim_w;      /* in dp; 0 = no rim */
    velum_color_t glyph_col;
    velum_color_t pill_rim;
    velum_color_t ink;
} toast_tone_t;

static toast_tone_t tone_for(const velum_theme_t *t, velum_toast_icon_t icon) {
    toast_tone_t c;
    memset(&c, 0, sizeof c);
    switch (icon) {
        case VELUM_TOAST_ICON_SUCCESS:
            c.glyph = "\xE2\x9C\x93";   /* check: already in the glyph chain (velum_overlay.c) */
            c.badge_fill = t->accent;
            c.badge_rim = t->accent;
            c.badge_rim_w = 0.0f;
            c.glyph_col = velum_ink_on_accent(t);   /* ink on the solid disc */
            c.pill_rim = velum_color_mix(&t->hairline_strong, &t->accent, 0.55f);
            c.ink = t->text_primary;
            break;
        case VELUM_TOAST_ICON_WARN:
            c.glyph = "!";
            c.badge_fill = t->warn;
            c.badge_rim = t->warn;
            c.badge_rim_w = 0.0f;
            c.glyph_col = velum_ink_on_accent(t);
            c.pill_rim = velum_color_mix(&t->hairline_strong, &t->warn, 0.55f);
            c.ink = t->text_primary;
            break;
        case VELUM_TOAST_ICON_ERROR:
            c.glyph = "!";
            c.badge_fill = t->danger;
            c.badge_rim = t->danger;
            c.badge_rim_w = 0.0f;
            c.glyph_col = velum_ink_on_accent(t);
            c.pill_rim = t->danger;
            c.ink = t->danger;
            break;
        case VELUM_TOAST_ICON_INFO:
        default:
            c.glyph = "i";
            c.badge_fill = t->accent_soft;
            c.badge_rim = t->accent;
            c.badge_rim_w = 1.0f;
            c.glyph_col = t->accent;
            c.pill_rim = t->hairline_strong;
            c.ink = t->text_primary;
            break;
    }
    return c;
}

void velum_toast_layout(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t) {
    const velum_toast_queue_t *q = &c->toast_q;
    if (!q->count) return;

    /* Note the absence of velum_zone_add: this function adds no hit zones at all, so the input
     * module's pure query can never resolve a point to a toast. */
    float s = L->s;
    float body = t->type_body * s;
    float cap = t->type_caption * s;
    float th = body * 2.3f;
    float badge_d = t->line_caption * s + 4.0f * s;
    float pad_l = t->pad_x * s * 0.55f;
    float pad_r = t->pad_x * s * 0.75f;
    float icon_gap = t->row_gap * s * 1.25f;

    /* The stack lives between the safe insets, with one `pad_x` of breathing room on each side;
     * the pill itself may not be wider than the info modal, so a long notice stays readable on a
     * phone instead of stretching edge to edge. */
    float avail_x0 = L->ins_l + t->pad_x * s;
    float avail_x1 = L->W - L->ins_r - t->pad_x * s;
    float avail_w = avail_x1 - avail_x0;
    if (avail_w < 0.0f) avail_w = 0.0f;
    float max_w = t->info_modal_w * s;
    if (max_w > avail_w) max_w = avail_w;

    /* Top anchors stack downward from the top margin, bottom anchors upward from the bottom
     * margin. `ty` applies the anchor's sign to the slot offset, so an older notice is always
     * further from the anchor edge than a newer one. */
    velum_toast_anchor_t anc = c->toast_anchor;
    int32_t is_top = (anc == VELUM_TOAST_ANCHOR_TOP_CENTER ||
                      anc == VELUM_TOAST_ANCHOR_TOP_LEFT ||
                      anc == VELUM_TOAST_ANCHOR_TOP_RIGHT);
    float base_y = is_top ? (L->ins_t + t->pad_y * s * 0.75f)
                          : (L->H - L->ins_b - th - t->pad_y * s * 0.75f);

    for (uint32_t i = 0; i < q->count; ++i) {
        const velum_toast_slot_t *slot = slot_at_c(q, i);
        float a = velum_clampf(slot->alpha.x, 0.0f, 1.0f);
        if (a <= VELUM_ANIM_SNAP) continue;

        toast_tone_t tone = tone_for(t, slot->icon);

        float text_w = velum_measure(c, slot->text, 1, body);
        /* Solve the pill width from the message column, not the message column from the pill
         * width: at x ~ 2000 a float32 subtraction loses about a ULP (0.00024 px), and that is
         * enough for `emit_text()`'s `w > max_w` test to ellipsise a string that fits exactly.
         * A message that fits gets 1 px of headroom; left-aligned text ignores it in its own
         * offset and the right padding absorbs it visually. */
        float chrome_w = pad_l + badge_d + icon_gap + pad_r;
        float max_msg_w = max_w - chrome_w;
        if (max_msg_w < 0.0f) max_msg_w = 0.0f;
        int32_t fits = text_w <= max_msg_w;
        float draw_w = fits ? text_w : max_msg_w;
        float tw = chrome_w + draw_w;
        /* Centre is the default and the widest case: solving x from the available band rather
         * than from the right edge keeps a fitted pill centred to within a float ULP. */
        float tx = (anc == VELUM_TOAST_ANCHOR_TOP_LEFT || anc == VELUM_TOAST_ANCHOR_BOTTOM_LEFT)
                       ? avail_x0
                   : (anc == VELUM_TOAST_ANCHOR_TOP_RIGHT ||
                      anc == VELUM_TOAST_ANCHOR_BOTTOM_RIGHT)
                       ? avail_x1 - tw
                       : avail_x0 + (avail_w - tw) * 0.5f;
        float ty = is_top ? (base_y + slot->offset_y.x * s)
                          : (base_y - slot->offset_y.x * s);

        int32_t start = c->cmd_n;

        velum_cmd_t *pill = velum_cmd_push(c, VELUM_CMD_RECT);
        if (!pill) return;
        pill->x = tx; pill->y = ty; pill->w = tw; pill->h = th;
        pill->radius = th * 0.5f;
        pill->fill = t->toast_bg;
        pill->fill2 = t->toast_bg;
        velum_shadow(pill, t, s, 1.0f);
        velum_border(pill, tone.pill_rim, 1.0f * s);

        float bx = tx + pad_l;
        float by = ty + (th - badge_d) * 0.5f;
        velum_cmd_t *badge = velum_cmd_push(c, VELUM_CMD_RECT);
        if (!badge) return;
        badge->x = bx; badge->y = by; badge->w = badge_d; badge->h = badge_d;
        badge->radius = badge_d * 0.5f;
        badge->fill = tone.badge_fill;
        badge->fill2 = tone.badge_fill;
        if (tone.badge_rim_w > 0.0f) velum_border(badge, tone.badge_rim, tone.badge_rim_w * s);

        velum_text(c, bx, by + badge_d * 0.5f - cap * 0.52f, badge_d, tone.glyph, 2,
                   tone.glyph_col, 1);

        float msg_x = bx + badge_d + icon_gap;
        float msg_w = fits ? (text_w + 1.0f) : max_msg_w;
        if (msg_w > 0.0f)
            velum_text(c, msg_x, ty + th * 0.5f - body * 0.52f, msg_w, slot->text, 1,
                       tone.ink, 0);

        /* It slides into place from just outside its row and fades on the same spring. The fade
         * is not multiplied by the menu's open progress: a combat toast is fully legible. */
        velum_cmds_transform(c, start, tx + tw * 0.5f, ty + th * 0.5f, 0.96f + 0.04f * a, 0.0f,
                             0.0f, a, 0);
    }
}