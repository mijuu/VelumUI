/* Surfaces: overlays, the modals, the controller test and toasts.
 *
 * Shared fixtures live in test_harness.h; anything used only here is static below. */

#include "test_harness.h"

/* The overlay is emitted after the panel, so its copy of a repeated string is the later one. */
static const velum_cmd_t *find_last_text_cmd(velum_context_t *c, const char *s, int32_t tier) {
    for (int32_t i = c->cmd_n - 1; i >= 0; --i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind == VELUM_CMD_TEXT && k->tier == tier && k->text && strcmp(k->text, s) == 0)
            return k;
    }
    return NULL;
}

/* Overlay check gutter + explicit paging footer + mode-aware hints. */
static const char *const k_ov_five[] = { "One", "Two", "Three", "Four", "Five" };

static const char *const k_ov_nine[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };

/* A confirm body that cannot fit one line must be broken into several, and the modal must grow
 * to hold them. Without wrapping the text ran under the buttons. */

/* True when `s` is well-formed UTF-8: no truncated sequence, no stray continuation byte. */
static int utf8_well_formed(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int n;
        if (p[0] < 0x80u) { ++p; continue; }
        else if ((p[0] & 0xE0u) == 0xC0u) n = 2;
        else if ((p[0] & 0xF0u) == 0xE0u) n = 3;
        else if ((p[0] & 0xF8u) == 0xF0u) n = 4;
        else return 0;
        for (int i = 1; i < n; ++i)
            if (!p[i] || (p[i] & 0xC0u) != 0x80u) return 0;
        p += n;
    }
    return 1;
}

/* Copy `src` into `dst`, collapsing every whitespace run to one space and trimming the ends, so
 * a wrapped-and-rejoined paragraph can be compared with the original body. */
static void normalize_ws(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    int pending = 0;
    for (const char *p = src; *p; ++p) {
        int space = (*p == ' ' || *p == '\n' || *p == '\t');
        if (space) { pending = (o > 0); continue; }
        if (pending && o + 1 < cap) dst[o++] = ' ';
        pending = 0;
        if (o + 1 < cap) dst[o++] = *p;
    }
    if (o < cap) dst[o] = 0;
}

/* Tier-2 text runs drawn inside the modal rect: those are the wrapped body lines. */
typedef struct { int32_t idx[16]; int32_t n; } body_runs_t;

static void collect_body_runs(velum_context_t *c, body_runs_t *r) {
    r->n = 0;
    for (int32_t i = 0; i < c->cmd_n && r->n < 16; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || k->tier != 2) continue;
        if (!k->text || !*k->text) continue;
        if (k->y < c->panel_y || k->y > c->panel_y + c->panel_h) continue;
        if (k->x < c->panel_x || k->x > c->panel_x + c->panel_w) continue;
        r->idx[r->n++] = i;
    }
}

static void check_wrapped_body(velum_context_t *c, const char *body) {
    body_runs_t r;
    collect_body_runs(c, &r);
    CHECK(c->overlay == 2, "the confirm modal must be open, overlay=%d", c->overlay);
    CHECK(r.n >= 2, "the long body must wrap onto several lines, got %d", r.n);
    if (r.n < 2) return;

    size_t joined_cap = strlen(body) + 16;
    char *joined = (char *)malloc(joined_cap);
    CHECK(joined != NULL, "out of memory");
    if (!joined) return;
    joined[0] = 0;

    float widest_allowed = 0.0f;
    for (int32_t i = 0; i < r.n; ++i) {
        const velum_cmd_t *k = &c->cmds[r.idx[i]];
        CHECK(utf8_well_formed(k->text), "body line %d is not well-formed UTF-8: %s", i, k->text);
        widest_allowed = k->max_w;
        if (i + 1 < r.n) {
            /* Every line but the last must fit the column; the last may overflow and is
             * ellipsised by the backend when drawn. */
            float w = velum_text_estimate(k->text, k->size);
            CHECK(w <= k->max_w + 0.5f, "body line %d is %.1f px wide, column is %.1f px", i, w,
                  k->max_w);
        }
        if (i > 0) {
            /* The breaker consumes the space at a break, so a latin line break is rejoined with
             * one; a CJK break has no space to restore. */
            const char *prev = c->cmds[r.idx[i - 1]].text;
            size_t plen = strlen(prev);
            if (plen > 0 && (unsigned char)prev[plen - 1] < 0x80u)
                strncat(joined, " ", joined_cap - strlen(joined) - 1);
        }
        strncat(joined, k->text, joined_cap - strlen(joined) - 1);
    }

    char *a = (char *)malloc(joined_cap);
    char *b = (char *)malloc(joined_cap);
    if (a && b) {
        normalize_ws(a, joined_cap, body);
        normalize_ws(b, joined_cap, joined);
        CHECK(strcmp(a, b) == 0, "the wrapped lines must reproduce the body:\n  want %s\n  got  %s",
              a, b);
    } else {
        CHECK(0, "out of memory");
    }
    free(a); free(b); free(joined);
    (void)widest_allowed;

    /* The body must stop above the button row, whatever the line count. */
    float body_bottom = 0.0f, button_top = 1e9f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT) continue;
        if (k->y < c->panel_y || k->y > c->panel_y + c->panel_h) continue;
        if (k->tier == 2 && k->y + k->size * 1.25f > body_bottom) body_bottom = k->y + k->size * 1.25f;
        if (k->tier == 1 && k->y < button_top) button_top = k->y;
    }
    CHECK(button_top > 1e8f || body_bottom <= button_top,
          "the body (bottom %.1f) must stay above the buttons (top %.1f)", body_bottom, button_top);
}

/* ------------------------------------------------------------------------------------------ */
/* Controller test                                                                              */

static int g_sfx_back = 0;

static int g_sfx_confirm = 0;

static void on_sfx_count(void *user, velum_sfx_t cue) {
    (void)user;
    if (cue == VELUM_SFX_BACK) ++g_sfx_back;
    else if (cue == VELUM_SFX_CONFIRM) ++g_sfx_confirm;
}

/* A context that also reports cues, so the test can prove the hold fires exactly one BACK. */
static velum_context_t *make_pad_ctx(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    cfg.on_sfx = on_sfx_count;
    return API()->create(&cfg);
}

/* Opens the menu, settles it, then pushes the test surface and settles that too. */
static velum_context_t *open_padtest_ctx(velum_gamepad_type_t type, int32_t with_schema) {
    velum_context_t *c = make_pad_ctx();
    if (with_schema) API()->set_schema(c, &g_schema);
    API()->set_gamepad_type(c, type);
    API()->open(c, g_now);
    advance_ms(c, 900);
    API()->open_gamepad_test(c, g_now);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    return c;
}

/* The two stick wells are the largest equal-sided circles the diagram emits; the left one is the
 * smaller x. PlayStation swaps the stick and D-pad columns, so its left well sits further right. */
static int32_t stick_well_x(velum_context_t *c, float *out_x) {
    float best = 0.0f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_RECT || k->w <= 0.0f) continue;
        if (fabsf(k->w - k->h) > 0.5f) continue;
        if (fabsf(k->radius - k->w * 0.5f) > 0.5f) continue;
        if (k->w > best) best = k->w;
    }
    if (best <= 0.0f) return 0;
    float xs[2] = { 0.0f, 0.0f };
    int32_t n = 0;
    for (int32_t i = 0; i < c->cmd_n && n < 2; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_RECT) continue;
        if (fabsf(k->w - best) > 0.5f || fabsf(k->h - best) > 0.5f) continue;
        xs[n++] = k->x + k->w * 0.5f;
    }
    if (n != 2) return 0;
    *out_x = xs[0] < xs[1] ? xs[0] : xs[1];
    return 1;
}

/* The toast channel is a stack, not a single string. These cases cover the queue's whole
 * contract: entrance and dwell, the push-up of the older rows, the visible cap, out-of-order
 * retirement, the four tones, UTF-8 truncation, survival across a menu close, and the guarantee
 * that a toast never becomes something the player can click or focus. */
/* The ring arithmetic the module keeps private, mirrored here so the cases can read slots by
 * logical index (0 = oldest) instead of raw array position. */
static const velum_toast_slot_t *slot_at_test(const velum_toast_queue_t *q, uint32_t i) {
    return &q->slots[(q->head + i) % VELUM_TOAST_RING_CAP];
}

static uint32_t count_live_toasts(const velum_toast_queue_t *q) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < q->count; ++i)
        if (!slot_at_test(q, i)->exiting) ++n;
    return n;
}

/* The notice that was posted last: the one a case just added, whatever its array position. */
static const velum_toast_slot_t *newest_toast(const velum_toast_queue_t *q) {
    return q->count ? slot_at_test(q, q->count - 1u) : NULL;
}

/* The detail text: an `i` marker on the row, Y (or a tap) opens a read-only modal, and the
 * modal scrolls, settles to rest and dismisses without ever closing the menu. */
static char g_detail_buf[4096];

static void build_detail(void) {
    size_t off = (size_t)snprintf(g_detail_buf, sizeof g_detail_buf,
                                  "Infinite Stamina keeps the stamina wheel full.\n\n");
    for (int i = 0; i < 10 && off + 260 < sizeof g_detail_buf; ++i) {
        off += (size_t)snprintf(g_detail_buf + off, sizeof g_detail_buf - off,
                                "Paragraph %d: this paragraph only exists so the body is "
                                "longer than the modal, and it repeats a sentence so that it "
                                "wraps onto more than one line.\n\n", i);
    }
}

static void test_overlays(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    /* "sharp" is hidden while sr == 0, so page 0 exposes three focusable rows
     * (sr, fps, filter) and focus indexes those, not the raw item array. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 2, "focus should be on the dropdown row, got %d", c->item);

    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A on a dropdown must push its overlay, overlay=%d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu must stay open under an overlay");

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 2, "down must move inside the overlay, sel=%d", c->overlay_sel);
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must pop the overlay");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "B in an overlay must not close the menu");
    CHECK(c->items[3].value.i == 1, "B must leave the value unchanged");

    pad(c, VELUM_BTN_A); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 0, "A must commit and pop");
    CHECK(c->items[3].value.i == 2, "A must commit the new value, got %d", c->items[3].value.i);

    pad(c, VELUM_BTN_R1); pad(c, 0);
    CHECK(c->page == 1, "R1 must change page, page=%d", c->page);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus should be on reset-all, got %d", c->item);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "a confirming ROW must push a modal, overlay=%d", c->overlay);
    CHECK(c->overlay_sel == 0, "a destructive modal must focus Cancel, sel=%d", c->overlay_sel);

    render_null(c, 1920, 1080);
    const velum_zone_t *mb0 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 0);
    const velum_zone_t *mb1 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 1);
    CHECK(mb0 && mb1, "the modal must expose both button zones");
    if (mb0 && mb1) {
        CHECK(mb0->h >= 44.0f * c->ui_scale && mb1->h >= 44.0f * c->ui_scale,
              "modal button targets must reach 44 dp");
        velum_hit_t h = velum_hit_test(c, mb0->x + mb0->w * 0.5f, mb0->y + mb0->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_MODAL && h.part == VELUM_ZONE_MODAL_BUTTON &&
              h.index == 0, "the first modal button must hit MODAL_BUTTON 0");
        h = velum_hit_test(c, mb1->x + mb1->w * 0.5f, mb1->y + mb1->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_MODAL && h.part == VELUM_ZONE_MODAL_BUTTON &&
              h.index == 1, "the second modal button must hit MODAL_BUTTON 1");
        h = velum_hit_test(c, c->panel_x + c->panel_w * 0.5f,
                           c->panel_y + c->panel_h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_MODAL && h.surface != VELUM_SURFACE_ROOT,
              "the modal panel must never leak a ROOT hit");
    }

    int before = g_actions;
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must pop the modal");
    CHECK(g_actions == before, "B must not fire the action");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "B in a modal must not close the menu");

    /* Confirming fires exactly one action. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "A must reopen the modal");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_sel == 1, "right must move to Confirm, sel=%d", c->overlay_sel);
    int before2 = g_actions;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 0, "A on Confirm must pop the modal");
    CHECK(g_actions == before2 + 1, "A on Confirm must fire exactly one action (%d -> %d)",
          before2, g_actions);

    API()->destroy(c);
}

static void test_overlay_gutter_and_pager(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    /* A PAGED_LIST opened on a non-first page. */
    memset(it, 0, sizeof it);
    item(&it[0], "cheat", "Cheat", VELUM_ITEM_PAGED_LIST);
    it[0].options = k_ov_five; it[0].option_count = 5; it[0].page_size = 3; it[0].value.i = 4;

    velum_context_t *c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A must open the paged list overlay");
    CHECK(c->overlay_page == 1, "the overlay must open on the current value's page, page=%d",
          c->overlay_page);
    advance_ms(c, 500);   /* the enter spring settles in ~340 ms; glyphs and arrows are at rest */
    render_null(c, 2400, 1080);

    const velum_cmd_t *counter = find_text_cmd(c, "2 / 2", 2);
    const velum_cmd_t *larr = find_text_cmd(c, "\xE2\x80\xB9", 2);
    const velum_cmd_t *rarr = find_text_cmd(c, "\xE2\x80\xBA", 2);
    const velum_cmd_t *check = find_text_cmd(c, "\xE2\x9C\x93", 1);
    CHECK(counter != NULL, "a multi-page overlay must show ‹ page / pages ›");
    CHECK(larr != NULL && rarr != NULL, "the pager must have both arrows");
    CHECK(check != NULL, "the current option must carry a check");
    CHECK(find_text_cmd(c, "← / →  Page", 2) != NULL,
          "a multi-page overlay must name the paging input");
    CHECK(find_text_cmd(c, "X  Reset", 2) == NULL,
          "an overlay must not advertise actions that do nothing");
    CHECK(find_text_cmd(c, "A  Select", 2) != NULL, "an overlay still advertises select");

    if (counter && larr && rarr && check) {
        float s = c->ui_scale;
        float padx = c->theme.pad_x * s;
        float check_size = c->theme.type_body * s;
        float check_w = velum_text_estimate("\xE2\x9C\x93", check_size);
        CHECK(fabsf(check->x - (c->panel_x + c->panel_w - padx - check_w)) < 0.5f,
              "the check must sit one pad inside the border (x=%.2f)", check->x);
        float distance = (c->panel_x + c->panel_w) - (check->x + check->max_w);
        CHECK(distance >= padx - 0.01f,
              "the check must keep at least pad_x from the border, got %.2f", distance);

        const velum_cmd_t *five = find_last_text_cmd(c, "Five", 1);
        CHECK(five != NULL, "the current option text must be drawn");
        if (five)
            CHECK(fabsf((five->x + five->max_w) - (check->x - 8.0f * s)) < 0.5f,
                  "the option column must stop short of the check gutter (% .2f vs %.2f)",
                  five->x + five->max_w, check->x - 8.0f * s);

        CHECK(color_is(larr->fill, c->theme.accent),
              "a non-first page must light the previous arrow");
        CHECK(color_is(rarr->fill, c->theme.text_disabled),
              "the last page must dim the next arrow");
    }

    /* The pager arrows and the overlay rows are hit zones from the same rects. */
    const velum_zone_t *pp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    const velum_zone_t *pn = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, -1, 1);
    const velum_zone_t *orow = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 4);
    CHECK(pp && pn && orow, "the paged overlay must expose pager and row zones");
    if (pp && pn) {
        velum_hit_t h = velum_hit_test(c, pp->x + pp->w * 0.5f, pp->y + pp->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_OVERLAY && h.part == VELUM_ZONE_PAGER_PREV,
              "the previous pager arrow must hit PAGER_PREV");
        h = velum_hit_test(c, pn->x + pn->w * 0.5f, pn->y + pn->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_OVERLAY && h.part == VELUM_ZONE_PAGER_NEXT,
              "the next pager arrow must hit PAGER_NEXT");
    }

    /* L2/R2 page; the selection follows the page. */
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "L2 must page back to the first page");
    advance_ms(c, 500);   /* let the page transition settle before reading its colours */
    render_null(c, 2400, 1080);
    larr = find_text_cmd(c, "\xE2\x80\xB9", 2);
    rarr = find_text_cmd(c, "\xE2\x80\xBA", 2);
    CHECK(find_text_cmd(c, "1 / 2", 2) != NULL, "the footer must follow the page");
    CHECK(larr && color_is(larr->fill, c->theme.text_disabled),
          "the first page must dim the previous arrow");
    CHECK(rarr && color_is(rarr->fill, c->theme.accent),
          "a non-last page must light the next arrow");

    /* Left/Right page exactly like L2/R2; the selection lands on the page's first row. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "right must page forward and select the page's first row (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "right at the last page must clamp");
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0,
          "left must page back and select the first row (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0,
          "left at the first page must clamp");

    /* L2/R2 still page. */
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3, "R2 must still page forward");
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "L2 must still page back");

    /* Down past the page's last row moves the page with it. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 2 && c->overlay_page == 0, "the selection must stay on page 0");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 3 && c->overlay_page == 1,
          "down past the page edge must page forward (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "2 / 2", 2) != NULL, "the footer must show the new page");
    API()->destroy(c);

    /* A five-option DROPDOWN is one page: no footer, no paging hint, check gutter still there. */
    memset(it, 0, sizeof it);
    item(&it[0], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    it[0].options = k_ov_five; it[0].option_count = 5; it[0].value.i = 2;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 2400, 1080);
    CHECK(c->overlay == 1, "A must open the dropdown overlay");
    CHECK(find_text_cmd(c, "1 / 1", 2) == NULL, "a single-page overlay must not show a counter");
    CHECK(find_text_cmd(c, "\xE2\x80\xB9", 2) == NULL, "a single-page overlay must not show arrows");
    CHECK(find_text_cmd(c, "← / →  Page", 2) == NULL,
          "a single-page overlay must not advertise paging");
    CHECK(find_text_cmd(c, "\xE2\x9C\x93", 1) != NULL, "the check must still be drawn");
    API()->destroy(c);

    /* Nine DROPDOWN options auto-page and therefore get the same explicit footer. */
    memset(it, 0, sizeof it);
    item(&it[0], "lang", "Language", VELUM_ITEM_DROPDOWN);
    it[0].options = k_ov_nine; it[0].option_count = 9; it[0].value.i = 7;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay_page == 0, "an auto-paged dropdown must open on page 0");
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "1 / 2", 2) != NULL,
          "an auto-paged dropdown must show the same footer as a PAGED_LIST");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 8 && c->overlay_page == 1,
          "down must page the auto-paged dropdown (sel=%d page=%d)", c->overlay_sel,
          c->overlay_page);
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "2 / 2", 2) != NULL, "the dropdown footer must advance");
    API()->destroy(c);

    /* The modal advertises only select/back. */
    memset(it, 0, sizeof it);
    item(&it[0], "wipe", "Wipe", VELUM_ITEM_ROW);
    it[0].confirm_title = "Wipe?";
    it[0].confirm_destructive = 1;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "A must push the confirm modal");
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "A  Select", 2) != NULL, "the modal advertises select");
    CHECK(find_text_cmd(c, "B  Back", 2) != NULL, "the modal advertises back");
    CHECK(find_text_cmd(c, "X  Reset", 2) == NULL, "the modal must not advertise reset");
    CHECK(find_text_cmd(c, "L1 / R1  Category", 2) == NULL,
          "the modal must not advertise category");
    API()->destroy(c);
}

static void test_modal_body_wraps(void) {
    static velum_item_t body_items[1];
    static velum_page_t body_page[1];
    static velum_schema_t body_schema;

    memset(body_items, 0, sizeof body_items);
    body_items[0].struct_size = (uint32_t)sizeof body_items[0];
    body_items[0].id = "wipe";
    body_items[0].label = "Reset all settings";
    body_items[0].kind = VELUM_ITEM_ROW;
    body_items[0].is_static = 0;
    body_items[0].confirm_title = "Reset all settings?";
    body_items[0].confirm_body =
        "Every graphics, performance and gamepad setting will return to its default value. "
        "Imported cheat files are kept. This cannot be undone.";
    body_items[0].confirm_destructive = 1;

    memset(body_page, 0, sizeof body_page);
    body_page[0].struct_size = (uint32_t)sizeof body_page[0];
    body_page[0].id = "p";
    body_page[0].title = "System";
    body_page[0].items = body_items;
    body_page[0].item_count = 1;

    memset(&body_schema, 0, sizeof body_schema);
    body_schema.struct_size = (uint32_t)sizeof body_schema;
    body_schema.game_title = "G";
    body_schema.pages = body_page;
    body_schema.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &body_schema);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_A);          /* ROW with a confirm opens the modal */
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    check_wrapped_body(c, body_items[0].confirm_body);

    API()->destroy(c);
}

/* Chinese has no spaces at all: the breaker must fall back to CJK boundaries. */
static void test_modal_body_wraps_cjk(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "wipe";
    it[0].label = "重置所有设置";
    it[0].kind = VELUM_ITEM_ROW;
    it[0].is_static = 0;
    it[0].confirm_title = "重置所有设置？";
    it[0].confirm_body =
        "所有画质、性能与手柄设置都将恢复为默认值，已导入的金手指文件会保留，此操作无法撤销。";
    it[0].confirm_destructive = 1;

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p";
    pg[0].title = "系统";
    pg[0].items = it;
    pg[0].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G";
    sc.pages = pg;
    sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_A);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    check_wrapped_body(c, it[0].confirm_body);

    API()->destroy(c);
}

/* A theme with a short modal must grow to fit the body rather than let it slide under the
 * buttons. */
static void test_modal_grows_for_body(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "wipe";
    it[0].label = "Reset all settings";
    it[0].kind = VELUM_ITEM_ROW;
    it[0].is_static = 0;
    it[0].confirm_title = "Reset all settings?";
    it[0].confirm_body =
        "Every graphics, performance and gamepad setting will return to its default value. "
        "Imported cheat files are kept. This cannot be undone.";

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p";
    pg[0].title = "System";
    pg[0].items = it;
    pg[0].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G";
    sc.pages = pg;
    sc.page_count = 1;

    velum_theme_t th;
    memset(&th, 0, sizeof th);
    th.struct_size = (uint32_t)sizeof th;
    th.modal_h = 120.0f;          /* far too short for three caption lines */

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &th;

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with a custom theme must succeed");
    if (!c) return;

    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    CHECK(c->overlay == 2, "the confirm modal must be open, overlay=%d", c->overlay);
    CHECK(c->panel_h > c->theme.modal_h * c->ui_scale + 1.0f,
          "the modal must grow past modal_h (%.1f) for a wrapped body, got %.1f",
          c->theme.modal_h * c->ui_scale, c->panel_h);
    check_wrapped_body(c, it[0].confirm_body);

    API()->destroy(c);
}

/* A body longer than the 3-line clamp must stop at 3 lines, with the remainder handed over
 * whole so the backend can ellipsise it instead of spilling under the buttons. */
static void test_modal_body_clamps(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    const char *body =
        "Every graphics, performance and gamepad setting will return to its default value, "
        "including the resolution, the frame rate cap, the scaling filter and the menu blur "
        "strength. Imported cheat files are kept. Custom per-game profiles are kept too. "
        "This cannot be undone, and there is no way to recover the previous values.";

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "wipe";
    it[0].label = "Reset all settings";
    it[0].kind = VELUM_ITEM_ROW;
    it[0].is_static = 0;
    it[0].confirm_title = "Reset all settings?";
    it[0].confirm_body = body;

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p";
    pg[0].title = "System";
    pg[0].items = it;
    pg[0].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G";
    sc.pages = pg;
    sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    body_runs_t r;
    collect_body_runs(c, &r);
    CHECK(c->overlay == 2, "the confirm modal must be open, overlay=%d", c->overlay);
    CHECK(r.n == VELUM_PARAGRAPH_MAX_LINES, "the body must clamp to %d lines, got %d",
          VELUM_PARAGRAPH_MAX_LINES, r.n);
    if (r.n == VELUM_PARAGRAPH_MAX_LINES) {
        const velum_cmd_t *last = &c->cmds[r.idx[r.n - 1]];
        CHECK(velum_text_estimate(last->text, last->size) > last->max_w,
              "the clamped last line must overflow so the backend ellipsises it (%.1f <= %.1f)",
              velum_text_estimate(last->text, last->size), last->max_w);
        CHECK(strstr(last->text, "\n") == NULL, "a drawn line must not contain a newline");
    }

    /* Still clear of the buttons. */
    float bottom = 0.0f, top = 1e9f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT) continue;
        if (k->y < c->panel_y || k->y > c->panel_y + c->panel_h) continue;
        if (k->tier == 2 && k->y + k->size * 1.25f > bottom) bottom = k->y + k->size * 1.25f;
        if (k->tier == 1 && k->y < top) top = k->y;
    }
    CHECK(top > 1e8f || bottom <= top, "the clamped body (%.1f) must stay above the buttons (%.1f)",
          bottom, top);

    API()->destroy(c);
}

/* The surface belongs to no schema row and is pushed by the host, so its only guard is the
 * lifecycle: closed means no-op, open means overlay 3. */
static void test_padtest_open_guard(void) {
    velum_context_t *c = make_pad_ctx();
    API()->set_schema(c, &g_schema);

    API()->open_gamepad_test(c, g_now);
    CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_CLOSED,
          "open_gamepad_test must be a no-op while the menu is closed");

    API()->open(c, g_now);
    advance_ms(c, 900);
    API()->open_gamepad_test(c, g_now);
    CHECK(c->overlay == 3, "open_gamepad_test must push overlay 3, got %d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu stays OPEN under the test");

    /* A second call while it is already up is harmless, not a re-enter. */
    API()->open_gamepad_test(c, g_now);
    CHECK(c->overlay == 3, "re-pushing the test must keep it up");
    API()->destroy(c);
}

/* Everything is displayed and nothing is routed: no button may move the root list, flip a value
 * or close the menu, MENU included. */
static void test_padtest_swallows_input(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_XBOX, 1);
    int32_t page = c->page, item = c->item;
    int32_t v0 = c->items[0].value.i, v2 = c->items[2].value.i;

    const uint32_t all[] = {
        VELUM_BTN_MENU, VELUM_BTN_UP, VELUM_BTN_DOWN, VELUM_BTN_LEFT, VELUM_BTN_RIGHT,
        VELUM_BTN_A, VELUM_BTN_B, VELUM_BTN_X, VELUM_BTN_Y, VELUM_BTN_L1, VELUM_BTN_R1,
        VELUM_BTN_L2, VELUM_BTN_R2, VELUM_BTN_L3, VELUM_BTN_R3, VELUM_BTN_SELECT
    };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; ++i) {
        pad(c, all[i]);
        pad(c, 0);
    }

    CHECK(c->page == page && c->item == item,
          "the test must not move the root focus (page %d item %d)", c->page, c->item);
    CHECK(c->items[0].value.i == v0 && c->items[2].value.i == v2,
          "the test must not change a row value");
    CHECK(c->overlay == 3, "a button press must not leave the test surface");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "MENU must not close the menu from the test surface");
    API()->destroy(c);
}

/* B is the only exit, and only when held: a short press does nothing, the bar tracks the hold,
 * a release clears it, and the firing hold must not leak into the root list. */
static void test_padtest_hold_exit(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_GENERIC, 1);
    g_sfx_back = 0;

    pad(c, VELUM_BTN_B);
    advance_ms(c, 500);
    CHECK(c->overlay == 3, "a 500 ms hold must not close the test");
    CHECK(c->padtest.holding == 1, "the hold must be running");
    CHECK(c->padtest.hold_frac > 0.3f && c->padtest.hold_frac < 0.7f,
          "the bar must report partial progress, got %.3f", c->padtest.hold_frac);
    CHECK(API()->want_frame(c, g_now) == 1, "a running hold must keep asking for frames");

    pad(c, 0);
    CHECK(c->padtest.holding == 0 && c->padtest.hold_frac == 0.0f,
          "releasing B must clear the hold progress");
    CHECK(c->overlay == 3, "a short hold must not close the test");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "a short hold must keep the menu open");
    CHECK(g_sfx_back == 0, "a short hold must make no sound, got %d", g_sfx_back);

    pad(c, VELUM_BTN_B);
    advance_ms(c, 1100);
    CHECK(c->overlay == 0, "a full hold must pop the test surface, overlay=%d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "the menu must stay open after the test closes, lifecycle=%d",
          (int)API()->lifecycle(c));
    CHECK(g_sfx_back == 1, "the hold must fire exactly one BACK cue, got %d", g_sfx_back);

    /* The release after the firing hold is not a second back press. */
    pad(c, 0);
    advance_ms(c, 200);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "releasing B after the hold must not close the menu, lifecycle=%d",
          (int)API()->lifecycle(c));
    CHECK(c->overlay == 0, "the root list must own input again");
    CHECK(g_sfx_back == 1, "the release must not fire another BACK cue, got %d", g_sfx_back);
    API()->destroy(c);
}

/* Only two pointer targets exist: Close, and outside the panel. The diagram is a read-out, and a
 * hit query must be pure. */
static void test_padtest_pointer(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_PLAYSTATION, 1);

    const velum_zone_t *z = find_zone(c, VELUM_SURFACE_PADTEST, VELUM_ZONE_PADTEST_CLOSE, -1, -1);
    CHECK(z != NULL, "the test must register its Close button");
    if (!z) { API()->destroy(c); return; }

    int32_t page = c->page, item = c->item;
    velum_hit_t h = velum_hit_test(c, zone_cx(z), z->y + z->h * 0.5f);
    CHECK(h.surface == VELUM_SURFACE_PADTEST && h.part == VELUM_ZONE_PADTEST_CLOSE,
          "a hit on Close must resolve to the test surface, got %d/%d", h.surface, h.part);
    CHECK(c->page == page && c->item == item && c->overlay == 3,
          "a hit query must not change page, focus or overlay");

    g_sfx_back = 0;
    pt_click(c, c->panel_x + c->panel_w * 0.5f, c->panel_y + c->panel_h * 0.5f);
    CHECK(c->overlay == 3, "a tap inside the diagram must not leave the test");
    CHECK(g_sfx_back == 0, "a tap inside the diagram must make no sound, got %d", g_sfx_back);

    pt_click(c, zone_cx(z), z->y + z->h * 0.5f);
    CHECK(c->overlay == 0, "the Close button must pop the test, overlay=%d", c->overlay);
    CHECK(g_sfx_back == 1, "Close must fire one BACK cue, got %d", g_sfx_back);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "Close must keep the menu open");

    /* An outside tap pops it too; the menu underneath does not close. */
    advance_ms(c, 600);
    API()->open_gamepad_test(c, g_now);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    g_sfx_back = 0;
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0, "an outside tap must pop the test, overlay=%d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "an outside tap must keep the menu open");
    CHECK(g_sfx_back == 1, "an outside tap must fire one BACK cue, got %d", g_sfx_back);
    API()->destroy(c);
}

/* The surface animates nothing, so a resting pad costs zero frames; a changed value, family or
 * device name buys exactly one repaint. */
static void test_padtest_idle_and_wake(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_XBOX, 1);
    pad(c, 0);
    advance_ms(c, 900);
    CHECK(API()->want_frame(c, g_now) == 0, "a resting test surface must ask for zero frames");

    velum_gamepad_t p;
    VELUM_INIT_STRUCT(&p);
    p.lx = 0.25f;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "a stick nudge must wake the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");

    p.rt = 0.40f;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "a trigger pull must wake the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_PLAYSTATION);
    CHECK(API()->want_frame(c, g_now) == 1, "a family change must repaint the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");

    API()->set_gamepad_name(c, "DualSense Wireless Controller");
    CHECK(API()->want_frame(c, g_now) == 1, "a device-name change must repaint the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");
    API()->set_gamepad_name(c, "DualSense Wireless Controller");
    CHECK(API()->want_frame(c, g_now) == 0, "an identical name must not repaint");

    /* And a changed button still wakes it. A *held* button deliberately keeps the repeat clock
     * alive, so the release is the frame that settles back to zero. */
    p.buttons = VELUM_BTN_A;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "a button press must wake the surface");
    p.buttons = 0;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "the release is one more change");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");
    API()->destroy(c);
}

/* Every family lays out inside the safe rect, at 1080p and on a cramped phone viewport, and the
 * printed glyphs and the stick column follow the family. */
static void test_padtest_families_and_bounds(void) {
    const velum_gamepad_type_t fam[4] = { VELUM_GAMEPAD_GENERIC, VELUM_GAMEPAD_XBOX,
                                          VELUM_GAMEPAD_PLAYSTATION, VELUM_GAMEPAD_SWITCH };
    const uint32_t dims[2][2] = { { 1920u, 1080u }, { 480u, 800u } };
    for (int d = 0; d < 2; ++d) {
        for (int k = 0; k < 4; ++k) {
            velum_context_t *c = make_pad_ctx();
            API()->set_schema(c, &g_schema);
            API()->set_gamepad_type(c, fam[k]);
            API()->open(c, g_now);
            advance_ms(c, 900);
            API()->open_gamepad_test(c, g_now);
            advance_ms(c, 900);
            render_null(c, dims[d][0], dims[d][1]);
            float w = (float)dims[d][0], ht = (float)dims[d][1];
            CHECK(c->panel_w > 0.0f && c->panel_h > 0.0f,
                  "family %d at %ux%u must lay out a panel", (int)fam[k], dims[d][0], dims[d][1]);
            CHECK(c->panel_x >= c->ins_l - 0.5f && c->panel_y >= c->ins_t - 0.5f &&
                  c->panel_x + c->panel_w <= w - c->ins_r + 0.5f &&
                  c->panel_y + c->panel_h <= ht - c->ins_b + 0.5f,
                  "family %d at %ux%u must stay inside the safe rect (%.1f,%.1f %.1fx%.1f)",
                  (int)fam[k], dims[d][0], dims[d][1], c->panel_x, c->panel_y,
                  c->panel_w, c->panel_h);
            API()->destroy(c);
        }
    }

    /* The face cluster prints the family's own glyphs; the bottom one is confirm. */
    static const struct { velum_gamepad_type_t t; const char *bottom; const char *left; } k_face[3] = {
        { VELUM_GAMEPAD_PLAYSTATION, "\xE2\x9C\x95", "\xE2\x96\xA1" },  /* ✕  □ */
        { VELUM_GAMEPAD_SWITCH,      "B",            "Y" },
        { VELUM_GAMEPAD_XBOX,        "A",            "X" }
    };
    for (int k = 0; k < 3; ++k) {
        velum_context_t *c = open_padtest_ctx(k_face[k].t, 1);
        CHECK(find_text_cmd(c, k_face[k].bottom, 2) != NULL,
              "family %d must print its confirm glyph", (int)k_face[k].t);
        CHECK(find_text_cmd(c, k_face[k].left, 2) != NULL,
              "family %d must print its left face glyph", (int)k_face[k].t);
        API()->destroy(c);
    }

    /* PlayStation mirrors the layout: the left stick moves to the other column and the D-pad takes
     * its place, while the right stick and face cluster never move. */
    velum_context_t *xb = open_padtest_ctx(VELUM_GAMEPAD_XBOX, 1);
    velum_context_t *ps = open_padtest_ctx(VELUM_GAMEPAD_PLAYSTATION, 1);
    float xb_lx = 0.0f, ps_lx = 0.0f;
    int32_t ok_xb = stick_well_x(xb, &xb_lx);
    int32_t ok_ps = stick_well_x(ps, &ps_lx);
    CHECK(ok_xb && ok_ps, "both families must draw two stick wells (xbox=%d ps=%d)", ok_xb, ok_ps);
    if (ok_xb && ok_ps)
        CHECK(ps_lx > xb_lx + 20.0f,
              "the PS left stick must sit right of the Xbox one (%.1f vs %.1f)", ps_lx, xb_lx);
    API()->destroy(xb);
    API()->destroy(ps);
}

/* An older host declares a shorter velum_gamepad_t: the appended trigger fields must read as
 * released instead of as whatever follows its struct in memory. */
static void test_padtest_old_gamepad_struct(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_GENERIC, 1);

    struct old_pad {
        uint32_t struct_size;
        uint32_t buttons;
        float lx, ly, rx, ry;
        float garbage_lt, garbage_rt;
    } old;
    memset(&old, 0, sizeof old);
    old.struct_size = (uint32_t)offsetof(velum_gamepad_t, lt);
    old.buttons = VELUM_BTN_A;
    old.lx = 0.5f;
    old.garbage_lt = 99.0f;   /* past the declared end: must never be read */
    old.garbage_rt = 99.0f;

    API()->submit_gamepad(c, (const velum_gamepad_t *)&old, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->padtest.live.lt == 0.0f && c->padtest.live.rt == 0.0f,
          "an old pad struct must read its triggers as released, got %.2f/%.2f",
          c->padtest.live.lt, c->padtest.live.rt);
    CHECK(c->padtest.live.lx > 0.4f && c->padtest.live.lx < 0.6f,
          "an old pad struct still carries its sticks, got %.2f", c->padtest.live.lx);
    render_null(c, 1920, 1080);   /* the layout must not read the garbage either */
    CHECK(c->overlay == 3, "an old pad struct must not break the test surface");
    API()->destroy(c);
}

static void test_toast_motion(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    /* One notice: it enters, dwells, then leaves and retires to 0 fps idle. */
    API()->post_toast(c, "Saved", 0, 1200);
    CHECK(c->toast_q.count == 1, "one post must queue exactly one notice");
    const velum_toast_slot_t *s0 = &c->toast_q.slots[c->toast_q.head];
    CHECK(s0->alpha.x == 0.0f && s0->alpha.target == 1.0f,
          "a new toast must enter from nothing");
    CHECK(s0->icon == VELUM_TOAST_ICON_INFO, "is_error 0 must map to INFO");
    advance_ms(c, 60);
    render_null(c, 1920, 1080);
    CHECK(s0->alpha.x > 0.0f && s0->alpha.x < 1.0f,
          "the toast must animate in, got %.3f", s0->alpha.x);
    CHECK(find_text_cmd(c, "Saved", 1) != NULL, "the toast text must be drawn while it enters");
    advance_ms(c, 700);
    CHECK(s0->alpha.x == 1.0f, "the toast must settle fully visible, got %.3f", s0->alpha.x);

    /* Past its deadline it leaves on the same spring and the string survives the fade. */
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(s0->exiting, "the deadline must start the exit");
    CHECK(s0->text[0] != 0, "the string must still exist while the toast fades");
    CHECK(s0->alpha.x < 1.0f && s0->alpha.x > 0.0f,
          "the toast must fade out smoothly, got %.3f", s0->alpha.x);
    CHECK(find_text_cmd(c, "Saved", 1) != NULL, "a fading toast must still be drawn");

    advance_ms(c, 800);
    CHECK(c->toast_q.count == 0, "a settled exit must retire the slot");
    CHECK(!API()->want_frame(c, g_now), "a finished toast must reach 0 fps idle");

    /* A stack: the newest owns the row nearest the anchor and every older one is pushed one
     * stride further into the stack. */
    API()->post_toast_ex(c, "First", VELUM_TOAST_ICON_INFO, 9000);
    advance_ms(c, 400);
    API()->post_toast_ex(c, "Second", VELUM_TOAST_ICON_SUCCESS, 9000);
    advance_ms(c, 400);
    API()->post_toast_ex(c, "Third", VELUM_TOAST_ICON_WARN, 9000);
    const velum_toast_slot_t *a = &c->toast_q.slots[c->toast_q.head];
    const velum_toast_slot_t *b = slot_at_test(&c->toast_q, 1);
    const velum_toast_slot_t *d = slot_at_test(&c->toast_q, 2);
    float stride = c->theme.type_body * 2.3f + c->theme.row_gap;
    CHECK(c->toast_q.count == 3, "three posts must stack three notices, got %u", c->toast_q.count);
    CHECK(fabsf(d->offset_y.target) < 1e-4f, "the newest must stay on the innermost row");
    CHECK(fabsf(b->offset_y.target - stride) < 1e-4f,
          "the second must be pushed one stride further, got %.2f", b->offset_y.target);
    CHECK(fabsf(a->offset_y.target - 2.0f * stride) < 1e-4f,
          "the oldest must be pushed two strides further, got %.2f", a->offset_y.target);
    CHECK(a->offset_y.x > 0.0f && a->offset_y.x < 2.0f * stride,
          "the push-up must animate, not teleport, got %.2f", a->offset_y.x);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    {   /* every row of the stack is drawn, one below the other on the default top anchor */
        const velum_cmd_t *f1 = find_text_cmd(c, "First", 1);
        const velum_cmd_t *f2 = find_text_cmd(c, "Second", 1);
        const velum_cmd_t *f3 = find_text_cmd(c, "Third", 1);
        CHECK(f1 && f2 && f3, "all three notices must be drawn at once");
        if (f1 && f2 && f3)
            CHECK(f1->y > f2->y && f2->y > f3->y,
                  "older rows must sit below newer ones on the top anchor (%.1f %.1f %.1f)",
                  f1->y, f2->y, f3->y);
    }
    API()->post_toast_ex(c, "Fourth", VELUM_TOAST_ICON_ERROR, 9000);
    API()->post_toast_ex(c, "Fifth", VELUM_TOAST_ICON_INFO, 9000);
    CHECK(count_live_toasts(&c->toast_q) == VELUM_TOAST_MAX_VISIBLE,
          "a fifth notice must retire the oldest, live=%u", count_live_toasts(&c->toast_q));
    CHECK(a->exiting, "the notice that leaves early must be the oldest live one");
    advance_ms(c, 40);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "!" , 2) != NULL, "an ERROR notice must draw its badge glyph");
    /* A burst never grows past the ring and always drains to nothing. */
    for (int i = 0; i < 12; ++i) API()->post_toast_ex(c, "Burst", VELUM_TOAST_ICON_INFO, 300);
    CHECK(c->toast_q.count <= VELUM_TOAST_RING_CAP, "the ring must cap at %u slots, got %u",
          (unsigned)VELUM_TOAST_RING_CAP, c->toast_q.count);
    advance_ms(c, 3000);
    CHECK(c->toast_q.count == 0, "a burst must drain to nothing, got %u", c->toast_q.count);
    CHECK(!API()->want_frame(c, g_now), "a drained stack must reach 0 fps idle");

    /* Out-of-order retirement: the short one leaves first, the long one slides back to the row
     * the short one was occupying. */
    API()->post_toast_ex(c, "Long", VELUM_TOAST_ICON_INFO, 6000);
    advance_ms(c, 300);
    API()->post_toast_ex(c, "Short", VELUM_TOAST_ICON_SUCCESS, 400);
    const velum_toast_slot_t *lo = &c->toast_q.slots[c->toast_q.head];
    CHECK(c->toast_q.count == 2, "two notices must be alive");
    CHECK(lo->offset_y.target > 1e-4f, "the older notice must start pushed up");
    advance_ms(c, 1200);
    CHECK(c->toast_q.count == 1, "the short notice must retire on its own, got %u",
          c->toast_q.count);
    CHECK(&c->toast_q.slots[c->toast_q.head] == lo, "the survivor must stay in its own slot");
    CHECK(fabsf(lo->offset_y.target) < 1e-4f,
          "the survivor must slide back to the bottom row, got %.2f", lo->offset_y.target);
    CHECK(!lo->exiting, "the survivor must still be dwelling");
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Long", 1) != NULL, "the survivor must still be drawn");
    API()->post_toast(c, "Boom", 1, 800);
    render_null(c, 1920, 1080);
    CHECK(c->toast_q.count == 2, "the error notice must be queued");
    CHECK(slot_at_test(&c->toast_q, 1)->icon == VELUM_TOAST_ICON_ERROR,
          "is_error 1 must map to ERROR");
    advance_ms(c, 7000);
    CHECK(c->toast_q.count == 0, "the stack must drain fully, got %u", c->toast_q.count);

    /* UTF-8 truncation: 210 bytes of CJK is far past the cap, and the cut must land on a
     * codepoint boundary rather than mid-sequence. */
    char utf8_long[220];
    memset(utf8_long, 0, sizeof utf8_long);
    for (int i = 0; i < 70; ++i) memcpy(utf8_long + i * 3, "\xE4\xB8\xAD", 3);
    API()->post_toast_ex(c, utf8_long, VELUM_TOAST_ICON_WARN, 5000);
    const velum_toast_slot_t *ts = newest_toast(&c->toast_q);
    CHECK(ts != NULL, "the truncated notice must be queued");
    if (!ts) { API()->destroy(c); return; }
    size_t len = strlen(ts->text);
    CHECK(len == 189, "the cut must back up to a codepoint boundary (189), got %zu", len);
    CHECK(len % 3u == 0, "a 3-byte CJK string must truncate on a 3-byte boundary, len=%zu", len);
    int32_t chunks_ok = 1;
    for (size_t k = 0; k + 3u <= len; k += 3u) {
        if ((unsigned char)ts->text[k] != 0xE4u || (unsigned char)ts->text[k + 1] != 0xB8u ||
            (unsigned char)ts->text[k + 2] != 0xADu)
            chunks_ok = 0;
    }
    CHECK(chunks_ok, "every kept codepoint must be whole, no split continuation byte");
    CHECK(ts->icon == VELUM_TOAST_ICON_WARN, "the WARN tone must be recorded");
    advance_ms(c, 7000);
    CHECK(c->toast_q.count == 0, "the truncated notice must retire too");

    /* A toast survives the menu closing, and a closed menu still posts and draws one. */
    API()->post_toast(c, "Saved", 0, 4000);
    advance_ms(c, 200);
    CHECK(c->toast_q.count == 1, "the toast must be live before the close");
    API()->request_close(c, g_now);
    CHECK(c->toast_q.count == 1, "closing must not clear the toast channel");
    advance_ms(c, 900);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "the menu must finish closing");
    CHECK(c->toast_q.count == 1, "the toast must outlive the menu, got %u", c->toast_q.count);
    CHECK(!API()->is_capturing_input(c), "a closed menu must not capture input");

    /* Combat: the menu is closed, nothing was opened, and a notice still renders on its own. */
    API()->post_toast_ex(c, "Frame Generation: 2x", VELUM_TOAST_ICON_SUCCESS, 4000);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "posting must never open the menu");
    CHECK(API()->want_frame(c, g_now), "a closed menu owes frames while a toast is visible");
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(c->zone_n == 0, "a toast-only frame must add no hit zones, got %d", c->zone_n);
    for (int32_t i = 0; i < c->cmd_n; ++i)
        CHECK(c->cmds[i].kind != VELUM_CMD_BACKDROP,
              "a toast-only frame must not dim the frame (cmd %d)", i);
    CHECK(find_text_cmd(c, "Frame Generation: 2x", 1) != NULL,
          "the combat toast must be drawn with the menu closed");
    {   /* A short message must not be ellipsised by float32 ULP loss at a large x. */
        const velum_cmd_t *k = find_text_cmd(c, "Frame Generation: 2x", 1);
        float need = velum_text_estimate("Frame Generation: 2x", k ? k->size : 0.0f);
        CHECK(k && k->max_w >= need + 0.5f,
              "a fitting message must get headroom, max_w=%.2f need=%.2f",
              k ? k->max_w : -1.0f, need);
    }
    CHECK(find_text_cmd(c, "Saved", 1) != NULL, "the earlier notice must still be drawn");
    advance_ms(c, 6000);
    render_null(c, 1920, 1080);
    CHECK(c->toast_q.count == 0, "the combat stack must retire");
    CHECK(!API()->want_frame(c, g_now), "a closed menu with no toast must reach 0 fps idle");

    /* Zero focus preemption: the page, the focus row, the overlay and the selection are all
     * exactly what they were before a burst of notices. */
    API()->open(c, g_now);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    int32_t zone_before = c->zone_n;
    int32_t page_before = c->page, item_before = c->item;
    int32_t overlay_before = c->overlay, sel_before = c->overlay_sel;
    API()->post_toast_ex(c, "Applied", VELUM_TOAST_ICON_SUCCESS, 4000);
    render_null(c, 1920, 1080);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    CHECK(c->zone_n == zone_before, "a toast must add no hit zones (%d -> %d)",
          zone_before, c->zone_n);
    CHECK(c->page == page_before && c->item == item_before,
          "a toast must not move the page or the focus row");
    CHECK(c->overlay == overlay_before && c->overlay_sel == sel_before,
          "a toast must not move an overlay selection");
    /* A press on the pill lands on whatever is underneath, never on the toast. */
    const velum_cmd_t *msg = find_text_cmd(c, "Applied", 1);
    const velum_cmd_t *pill = NULL;
    for (int32_t i = c->cmd_n - 1; msg && i >= 0; --i) {
        if (c->cmds[i].kind == VELUM_CMD_RECT && c->cmds[i].radius > c->cmds[i].h * 0.49f &&
            c->cmds[i].h > 0.0f && c->cmds[i].w > c->cmds[i].h * 1.5f &&
            msg->y >= c->cmds[i].y && msg->y <= c->cmds[i].y + c->cmds[i].h) {
            pill = &c->cmds[i];
            break;
        }
    }
    CHECK(pill != NULL, "the toast pill must be emitted");
    if (pill) {
        velum_hit_t hit = velum_hit_test(c, pill->x + pill->w * 0.5f, pill->y + pill->h * 0.5f);
        CHECK(hit.surface != VELUM_SURFACE_NONE || hit.part == VELUM_ZONE_NONE,
              "a toast rect must never resolve to a toast surface");
        CHECK(hit.part == VELUM_ZONE_NONE,
              "a point on a toast must hit nothing (part=%d)", hit.part);
    }

    API()->destroy(c);
}

/* The stale-dt guard: a host that stalls for seconds before posting must not have that stall
 * charged to the new notice's dwell, or a default 2.2 s toast would expire before it was drawn. */
static void test_toast_stale_dt(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    int64_t before = g_now;
    g_now += 5000000000ll;   /* the host was busy for five seconds */
    API()->post_toast(c, "Queued", 0, 2200);
    (void)API()->want_frame(c, g_now);
    CHECK(g_now != before, "the clock must have jumped");
    const velum_toast_slot_t *s = &c->toast_q.slots[c->toast_q.head];
    CHECK(s->elapsed < 0.1f, "a stalled frame must not be billed to a new toast, elapsed=%.3f",
          s->elapsed);
    CHECK(!s->exiting, "a new toast must not exit on the frame it was posted");
    advance_ms(c, 400);
    CHECK(c->toast_q.count == 1, "the toast must still be dwelling a moment later");
    CHECK(!s->exiting, "the toast must still be dwelling");

    API()->destroy(c);
}

/* Every anchor places the stack inside the safe insets, with the newest notice nearest the
 * anchor edge: top anchors stack downward, bottom anchors upward. The default is the top centre,
 * which keeps a phone's thumb zones and left drawer clear. */
static void test_toast_anchors(void) {
    static const velum_toast_anchor_t k_anchors[6] = {
        VELUM_TOAST_ANCHOR_TOP_CENTER, VELUM_TOAST_ANCHOR_TOP_LEFT,
        VELUM_TOAST_ANCHOR_TOP_RIGHT, VELUM_TOAST_ANCHOR_BOTTOM_CENTER,
        VELUM_TOAST_ANCHOR_BOTTOM_LEFT, VELUM_TOAST_ANCHOR_BOTTOM_RIGHT
    };

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c->toast_anchor == VELUM_TOAST_ANCHOR_TOP_CENTER,
          "the built-in default anchor must be the top centre, got %d", (int)c->toast_anchor);

    /* A host passing a name from its own config must never park the stack off-screen. */
    API()->set_toast_anchor(c, (velum_toast_anchor_t)99);
    CHECK(c->toast_anchor == VELUM_TOAST_ANCHOR_TOP_CENTER,
          "an out-of-range anchor must fall back to the top centre, got %d", (int)c->toast_anchor);

    /* Moving an empty stack must not ask for a frame: the anchor alone is not an animation. */
    API()->set_toast_anchor(c, VELUM_TOAST_ANCHOR_BOTTOM_RIGHT);
    CHECK(!API()->want_frame(c, g_now), "an anchor change with no notice must not want a frame");

    for (size_t k = 0; k < sizeof k_anchors / sizeof k_anchors[0]; ++k) {
        velum_toast_anchor_t anc = k_anchors[k];
        int32_t is_top = (anc == VELUM_TOAST_ANCHOR_TOP_CENTER ||
                          anc == VELUM_TOAST_ANCHOR_TOP_LEFT ||
                          anc == VELUM_TOAST_ANCHOR_TOP_RIGHT);
        int32_t is_left = (anc == VELUM_TOAST_ANCHOR_TOP_LEFT ||
                           anc == VELUM_TOAST_ANCHOR_BOTTOM_LEFT);
        int32_t is_right = (anc == VELUM_TOAST_ANCHOR_TOP_RIGHT ||
                            anc == VELUM_TOAST_ANCHOR_BOTTOM_RIGHT);

        API()->set_toast_anchor(c, anc);
        API()->post_toast_ex(c, "Older", VELUM_TOAST_ICON_INFO, 6000);
        advance_ms(c, 200);
        API()->post_toast_ex(c, "Newer", VELUM_TOAST_ICON_SUCCESS, 6000);
        advance_ms(c, 700);
        render_null(c, 1920, 1080);

        float s = c->ui_scale;
        float avail_x0 = 96.0f + c->theme.pad_x * s;               /* render_null's ins_l */
        float avail_x1 = 1920.0f - 96.0f - c->theme.pad_x * s;      /* render_null's ins_r */
        float mid_x = 0.5f * (avail_x0 + avail_x1);

        const velum_cmd_t *old_t = find_text_cmd(c, "Older", 1);
        const velum_cmd_t *new_t = find_text_cmd(c, "Newer", 1);
        CHECK(old_t && new_t, "both notices must be drawn at anchor %d", (int)anc);

        /* The pill is the rounded rect that contains the newest message's baseline. */
        const velum_cmd_t *pill = NULL;
        for (int32_t i = c->cmd_n - 1; new_t && i >= 0; --i) {
            if (c->cmds[i].kind == VELUM_CMD_RECT && c->cmds[i].h > 0.0f &&
                c->cmds[i].radius > c->cmds[i].h * 0.49f &&
                c->cmds[i].w > c->cmds[i].h * 1.5f &&
                new_t->y >= c->cmds[i].y && new_t->y <= c->cmds[i].y + c->cmds[i].h) {
                pill = &c->cmds[i];
                break;
            }
        }
        CHECK(pill != NULL, "the toast pill must be emitted at anchor %d", (int)anc);
        if (!pill || !old_t || !new_t) { advance_ms(c, 7000); continue; }

        if (is_left)
            CHECK(fabsf(pill->x - avail_x0) < 0.5f,
                  "a left anchor must align to the inset band, x=%.2f want=%.2f",
                  pill->x, avail_x0);
        else if (is_right)
            CHECK(fabsf((pill->x + pill->w) - avail_x1) < 0.5f,
                  "a right anchor must end at the inset band, right=%.2f want=%.2f",
                  pill->x + pill->w, avail_x1);
        else
            CHECK(fabsf((pill->x + pill->w * 0.5f) - mid_x) < 0.5f,
                  "a centre anchor must centre the pill, mid=%.2f want=%.2f",
                  pill->x + pill->w * 0.5f, mid_x);

        if (is_top) {
            CHECK(pill->y < 200.0f, "a top anchor must stay near the top, y=%.2f", pill->y);
            CHECK(old_t->y > new_t->y,
                  "a top anchor must stack older rows below newer ones (%.2f vs %.2f)",
                  old_t->y, new_t->y);
        } else {
            CHECK(pill->y > 1080.0f - 200.0f, "a bottom anchor must stay near the bottom, y=%.2f",
                  pill->y);
            CHECK(old_t->y < new_t->y,
                  "a bottom anchor must stack older rows above newer ones (%.2f vs %.2f)",
                  old_t->y, new_t->y);
        }

        /* Still no hit zone at any anchor: the layer is a display everywhere. */
        CHECK(c->zone_n == 0, "a toast-only frame must add no hit zones at anchor %d", (int)anc);
        advance_ms(c, 7000);
        CHECK(c->toast_q.count == 0, "the stack must drain at anchor %d, got %u", (int)anc,
              c->toast_q.count);
    }

    /* Moving the anchor mid-dwell relocates the stack without touching the notice's clock, its
     * order or anything the menu owns: it is a layout read, not a queue mutation. */
    API()->set_toast_anchor(c, VELUM_TOAST_ANCHOR_TOP_CENTER);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    API()->post_toast_ex(c, "Live", VELUM_TOAST_ICON_SUCCESS, 4000);
    advance_ms(c, 300);
    {
        uint32_t count_before = c->toast_q.count;
        float elapsed_before = newest_toast(&c->toast_q)->elapsed;
        int32_t page_before = c->page, item_before = c->item;
        int32_t overlay_before = c->overlay, sel_before = c->overlay_sel;
        API()->set_toast_anchor(c, VELUM_TOAST_ANCHOR_BOTTOM_LEFT);
        CHECK(c->toast_anchor == VELUM_TOAST_ANCHOR_BOTTOM_LEFT, "the anchor must be adopted");
        CHECK(c->toast_q.count == count_before, "an anchor change must keep the queue");
        CHECK(newest_toast(&c->toast_q)->elapsed == elapsed_before,
              "an anchor change must not reset the dwell clock");
        CHECK(c->page == page_before && c->item == item_before && c->overlay == overlay_before &&
              c->overlay_sel == sel_before,
              "an anchor change must not touch the page, focus or overlay");
    }
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    {
        const velum_cmd_t *live = find_text_cmd(c, "Live", 1);
        CHECK(live != NULL, "the moved notice must still be drawn");
        if (live) CHECK(live->y > 1080.0f - 200.0f, "the moved notice must be at the new anchor");
    }

    API()->destroy(c);
}

static void test_detail_and_info_modal(void) {
    build_detail();

    static velum_item_t it[3];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    item(&it[0], "r_detail", "Infinite Stamina", VELUM_ITEM_SWITCH);
    it[0].detail_text = g_detail_buf;
    item(&it[1], "r_disabled", "Locked code", VELUM_ITEM_SWITCH);
    it[1].detail_text = "Still readable when the row is disabled.";
    it[1].disabled = 1;
    item(&it[2], "r_plain", "Plain row", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Details";
    pg[0].items = it; pg[0].item_count = 3;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    const velum_zone_t *zbtn = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 0, -1);
    CHECK(zbtn != NULL, "a row with a detail text must expose an info marker zone");
    if (zbtn) {
        CHECK(zbtn->h >= 44.0f * c->ui_scale - 0.5f,
              "the marker's touch target must reach 44 dp, got %.1f", (double)zbtn->h);
        const velum_zone_t *zrow0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
        CHECK(zrow0 && zbtn->priority > zrow0->priority,
              "the marker must win over its own row (%d vs %d)", zbtn->priority,
              zrow0 ? zrow0->priority : -1);
    }
    CHECK(find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 2, -1) == NULL,
          "a row without a detail text must expose no marker");

    /* The hint bar advertises the details action only while such a row is focused. */
    CHECK(find_text_cmd(c, velum_str(c, VELUM_STR_HINT_DETAIL), 2) != NULL,
          "the detail hint must appear while a row with a detail text is focused");

    /* The row advertises the key in place, on its own line: a square keycap holding only the
     * key, with the verb as plain text beside it. It sits after the title, nowhere near the
     * control column, so it can never read as a second switch. */
    {
        const char *hint = velum_str(c, VELUM_STR_HINT_DETAIL);
        const char *sp = strstr(hint, "  ");
        char key[16];
        size_t klen = sp ? (size_t)(sp - hint) : strlen(hint);
        if (klen >= sizeof key) klen = sizeof key - 1;
        memcpy(key, hint, klen);
        key[klen] = '\0';

        const velum_cmd_t *kkey = find_text_cmd(c, key, 2);
        CHECK(kkey != NULL, "the focused row must draw the detail key as a keycap");
        /* The hint bar repeats the same verb at the bottom of the panel, so match the one that
         * follows this row's key rather than the first copy in the list. */
        const velum_cmd_t *kverb = NULL;
        if (sp && kkey) {
            for (int32_t i = 0; i < c->cmd_n; ++i) {
                const velum_cmd_t *k = &c->cmds[i];
                if (k->kind != VELUM_CMD_TEXT || k->tier != 2 || !k->text) continue;
                if (strcmp(k->text, sp + 2) != 0) continue;
                if (k->x < kkey->x + kkey->max_w - 0.5f) continue;
                if (k->y > kkey->y + kkey->max_w + 0.5f) continue;
                kverb = k;
                break;
            }
        }
        CHECK(kverb != NULL, "the keycap's verb must be drawn beside the key");

        const velum_zone_t *zi = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 0, -1);
        CHECK(zi != NULL, "the cue must expose its touch target");

        if (kkey && kverb) {
            CHECK(kverb->x >= kkey->x + kkey->max_w - 0.5f,
                  "the verb must follow the key, key ends %.1f verb starts %.1f",
                  (double)(kkey->x + kkey->max_w), (double)kverb->x);
            /* The keycap under the key is a rounded square, never a capsule. */
            const velum_cmd_t *cap = NULL;
            for (int32_t i = 0; i < c->cmd_n; ++i) {
                const velum_cmd_t *k = &c->cmds[i];
                if (k->kind != VELUM_CMD_RECT) continue;
                if (fabsf(k->x - kkey->x) <= 0.5f && fabsf(k->w - kkey->max_w) <= 0.5f &&
                    k->y <= kkey->y + 0.5f && k->y + k->h >= kkey->y + 1.0f) {
                    cap = k;
                }
            }
            CHECK(cap != NULL, "the key must sit inside its own keycap");
            if (cap) {
                CHECK(cap->radius < cap->h * 0.5f - 0.5f,
                      "a keycap must be a rounded square, not a capsule (r=%.1f h=%.1f)",
                      (double)cap->radius, (double)cap->h);
            }
            /* The cue is anchored after the title, not floated at the row's right edge: it can
             * never be read as a second control beside the switch. */
            const velum_cmd_t *label = find_text_cmd(c, "Infinite Stamina", 1);
            CHECK(label != NULL, "the focused row must draw its label");
            if (label) {
                CHECK(kkey->x > label->x + 0.5f,
                      "the cue must follow the title, not precede it");
                CHECK(kkey->x <= label->x + label->max_w + 8.0f * c->ui_scale + 0.5f,
                      "the cue must hug the title, key x=%.1f title col ends %.1f",
                      (double)kkey->x, (double)(label->x + label->max_w));
            }
            CHECK(zi && kkey->x >= zi->x - 0.5f &&
                      kverb->x + kverb->max_w <= zi->x + zi->w + 0.5f,
                  "the cue must sit inside its own touch target, key x=%.1f zone=[%.1f..%.1f]",
                  (double)kkey->x, zi ? (double)zi->x : 0.0, zi ? (double)(zi->x + zi->w) : 0.0);
        }
        /* Only the unfocused row with details keeps the quiet `i`. */
        const velum_cmd_t *dots[8];
        int32_t dn = collect_text_cmds(c, "i", 2, dots, 8);
        CHECK(dn == 1, "only the unfocused detail row may draw the quiet `i`, got %d", dn);
        if (dn == 1) {
            const velum_cmd_t *d = dots[0];
            const velum_cmd_t *ring = NULL;
            for (int32_t i = 0; i < c->cmd_n; ++i) {
                const velum_cmd_t *k = &c->cmds[i];
                if (k->kind != VELUM_CMD_RECT) continue;
                if (k->x <= d->x + 0.5f && k->x + k->w >= d->x + d->max_w - 0.5f &&
                    k->y <= d->y + 0.5f && k->y + k->h >= d->y + 1.0f &&
                    k->h <= d->max_w + 0.5f)
                    ring = k;
            }
            CHECK(ring && ring->radius < ring->h * 0.5f - 0.5f,
                  "the quiet `i` must use the same rounded square, not a capsule");
        }
    }

    /* Y opens it. */
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must open the info modal, overlay=%d", c->overlay);
    CHECK(c->info.from_row == 1,
          "the modal opened from a row must remember its source");
    CHECK(c->info.title && strcmp(c->info.title, "Infinite Stamina") == 0,
          "the title must be the row label, got %s", c->info.title ? c->info.title : "(null)");
    CHECK(c->info.body && strcmp(c->info.body, g_detail_buf) == 0,
          "the body must be a copy of the detail text");

    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    CHECK(c->info.scroll_max > 0.0f, "a long body must be scrollable, max=%.1f",
          (double)c->info.scroll_max);
    CHECK(find_zone(c, VELUM_SURFACE_INFO, VELUM_ZONE_INFO_CLOSE, -1, -1) != NULL,
          "the info modal must expose its Close button");
    CHECK(find_text_cmd(c, velum_str(c, VELUM_STR_INFO_SCROLL), 2) != NULL,
          "an overflowing body must advertise the scroll hint");

    /* Scrolling: the d-pad by lines, the triggers by most of a viewport. */
    float t0 = c->info.scroll_target;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->info.scroll_target > t0, "Down must scroll the modal down");
    float t1 = c->info.scroll_target;
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->info.scroll_target > t1, "R2 must scroll the modal by most of a viewport");
    float t2 = c->info.scroll_target;
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(c->info.scroll_target < t2, "Up must scroll back");
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->info.scroll_target <= t1, "L2 must scroll back by the same viewport step");
    for (int i = 0; i < 40; ++i) { pad(c, VELUM_BTN_UP); pad(c, 0); }
    CHECK(c->info.scroll_target == 0.0f, "scrolling up must clamp at the top, got %.2f",
          (double)c->info.scroll_target);

    /* The wheel scrolls the modal, not the list underneath it. */
    float root_before = c->scroll_target;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 400.0f, 2.0f);
    CHECK(c->info.scroll_target > 0.0f, "the wheel must scroll the info modal");
    CHECK(c->scroll_target == root_before, "the wheel must not reach the root list (%.1f vs %.1f)",
          (double)c->scroll_target, (double)root_before);

    /* It settles: no spring keeps asking for frames once the scroll comes to rest. */
    advance_ms(c, 1200);
    CHECK(velum_spring_rest(&c->info.scroll), "the info scroll must reach rest");
    CHECK(!API()->want_frame(c, g_now), "a settled info modal must reach 0 fps idle");

    /* B dismisses it and the menu stays open. */
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "B must pop the info modal");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "B must keep the menu open");
    advance_ms(c, 900);
    CHECK(c->info.title == NULL && c->info.body == NULL,
          "the strings must be freed once the closing fade has settled");

    /* A dismisses it too: reading is not a two-step flow. */
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must reopen the modal");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "A must dismiss the info modal and keep the menu open");
    advance_ms(c, 900);

    /* So does Y, the pointer Close button, and an outside tap. */
    pad(c, VELUM_BTN_Y); pad(c, 0);
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "a second Y must dismiss the modal");
    advance_ms(c, 900);

    pad(c, VELUM_BTN_Y); pad(c, 0);
    advance_ms(c, 300);
    render_null(c, 1920, 1080);
    const velum_zone_t *zclose = find_zone(c, VELUM_SURFACE_INFO, VELUM_ZONE_INFO_CLOSE, -1, -1);
    CHECK(zclose != NULL, "the info modal must expose its Close button");
    if (zclose) pt_click(c, zone_cx(zclose), zone_cy(zclose));
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "the Close button must dismiss the modal and keep the menu open");
    advance_ms(c, 900);

    pad(c, VELUM_BTN_Y); pad(c, 0);
    advance_ms(c, 300);
    pt_event(c, VELUM_POINTER_UP, 4.0f, 4.0f, 0.0f);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "an outside tap must dismiss the modal and keep the menu open");
    advance_ms(c, 900);

    /* A row with no detail text: Y is a no-op, never an empty modal. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "r_plain") == 0, "focus must reach the plain row");
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Y on a row without a detail text must do nothing");

    /* A disabled row still shows its details: reading changes no value. */
    pad(c, VELUM_BTN_UP); pad(c, 0);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "r_disabled") == 0, "focus must reach the disabled row");
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must open the details of a disabled row");
    pad(c, VELUM_BTN_B); pad(c, 0);
    advance_ms(c, 900);

    render_null(c, 1920, 1080);
    const velum_zone_t *zd = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 1, -1);
    CHECK(zd != NULL, "a disabled row must keep its marker");
    if (zd) pt_click(c, zone_cx(zd), zone_cy(zd));
    CHECK(c->overlay == VELUM_OVERLAY_INFO,
          "tapping a disabled row's marker must open its details");
    CHECK(c->info.from_row == 1,
          "a marker tap must remember its source row too");
    pad(c, VELUM_BTN_B); pad(c, 0);
    advance_ms(c, 900);

    /* The host may open the modal itself, with text that belongs to no row. */
    API()->open_info_modal(c, "Host Title", "Host Body", g_now);
    CHECK(c->overlay == VELUM_OVERLAY_INFO && c->info.title &&
          strcmp(c->info.title, "Host Title") == 0,
          "open_info_modal must push the surface");
    CHECK(c->info.from_row == 0,
          "a host-opened modal has no source row, got %d", c->info.from_row);
    pad(c, VELUM_BTN_B); pad(c, 0);
    advance_ms(c, 900);

    /* A closed or closing menu ignores it. */
    API()->request_close(c, g_now);
    API()->open_info_modal(c, "Late", "Late", g_now);
    CHECK(c->overlay == VELUM_OVERLAY_NONE,
          "a closing menu must ignore open_info_modal");
    CHECK(c->info.title == NULL, "an ignored open must not leak its strings");
    API()->destroy(c);
}

static void test_picker_pager(void) {
    static velum_item_t it[1];
    static velum_action_btn_t btns[7];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    static const char *const labels[] = { "Slot 0", "Slot 1", "Slot 2", "Slot 3",
                                          "Slot 4", "Slot 5", "Slot 6" };

    memset(btns, 0, sizeof btns);
    for (int i = 0; i < 7; ++i) {
        btns[i].struct_size = (uint32_t)sizeof btns[i];
        btns[i].id = labels[i];
        btns[i].label = labels[i];
    }
    memset(it, 0, sizeof it);
    item(&it[0], "pick", "Import save", VELUM_ITEM_PICKER);
    it[0].actions = btns; it[0].action_count = 7; it[0].page_size = 3;

    velum_context_t *c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    int before = g_actions;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST && c->overlay_sel == 0 && c->overlay_page == 0,
          "a paged picker must open on its first verb (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    advance_ms(c, 500); render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "1 / 3", 2) != NULL,
          "a paged picker must show the same ‹ n / m › footer as a paged list");
    CHECK(find_text_cmd(c, "\xE2\x80\xB9", 2) != NULL &&
          find_text_cmd(c, "\xE2\x80\xBA", 2) != NULL, "the picker pager must have both arrows");
    CHECK(find_text_cmd(c, "← / →  Page", 2) != NULL,
          "a paged picker must name the paging input");
    CHECK(find_text_cmd(c, "\xE2\x9C\x93", 1) == NULL, "a picker list never draws a check");

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "Right must page the picker and select the page's first verb (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "2 / 3", 2) != NULL, "the picker footer must follow the page");

    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && g_actions == before + 1,
          "A on a paged picker verb must fire once and close (overlay=%d actions=%d)",
          c->overlay, g_actions - before);
    API()->destroy(c);
}

/* A list option may carry a second line (a save's playtime, a filter's trade-off). One entry
 * with a subtitle gives every row on that list the extra line, so the rows stay even and the
 * pager math stays a row count. */
static void test_option_subtitles(void) {
    velum_page_t pg;
    velum_schema_t sc;
    velum_item_t it[1];
    static const char *const opts[] = { "Nearest", "Bilinear", "Bicubic" };
    static const char *const subs[] = { "Fastest", NULL, "Sharpest" };

    memset(it, 0, sizeof it);
    item(&it[0], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    it[0].options = opts; it[0].option_count = 3; it[0].option_subtitles = subs;
    it[0].value.i = 1;
    velum_context_t *c = make_single_item_ctx(it, 1, &pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    advance_ms(c, 500);   /* let the panel settle before reading geometry and ink */
    render_null(c, 2400, 1080);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "A must open the dropdown list");

    const velum_cmd_t *n = find_last_text_cmd(c, "Nearest", 1);
    const velum_cmd_t *nf = find_last_text_cmd(c, "Fastest", 2);
    const velum_cmd_t *b = find_last_text_cmd(c, "Bilinear", 1);
    const velum_cmd_t *bs = find_last_text_cmd(c, "Sharpest", 2);
    const velum_cmd_t *check = find_text_cmd(c, "\xE2\x9C\x93", 1);
    CHECK(n && nf && b && bs, "both subtitles and the plain label must be drawn");
    CHECK(check != NULL, "a value list still marks the current option");

    float s = c->ui_scale;
    if (n && nf && b && bs && check) {
        CHECK(fabsf(nf->x - n->x) < 0.5f, "the subtitle must start in the label column");
        CHECK(fabsf(nf->y - (n->y + c->theme.type_body * s * 1.18f)) < 0.5f,
              "the subtitle must sit one line under its label (y=%.2f want=%.2f)", nf->y,
              n->y + c->theme.type_body * s * 1.18f);
        CHECK(color_is(nf->fill, c->theme.text_secondary),
              "an option subtitle is secondary ink");
        CHECK(fabsf((nf->x + nf->max_w) - (check->x - 8.0f * s)) < 0.5f,
              "the subtitle must stop at the check gutter like the label");

        /* The middle row has no subtitle of its own, but it keeps the reserved line. */
        const velum_zone_t *z0 =
            find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 0);
        const velum_zone_t *z1 =
            find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 1);
        const velum_zone_t *z2 =
            find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 2);
        float want_h = (c->theme.overlay_row_h + c->theme.type_caption * 1.5f) * s;
        CHECK(z0 && z1 && z2, "every option must keep its row zone");
        if (z0 && z1 && z2) {
            CHECK(fabsf(z0->h - want_h) < 0.5f && fabsf(z1->h - want_h) < 0.5f &&
                      fabsf(z2->h - want_h) < 0.5f,
                  "one subtitle must give every row the two-line height");
            CHECK(fabsf(z1->y - (z0->y + want_h)) < 0.5f &&
                      fabsf(z2->y - (z1->y + want_h)) < 0.5f,
                  "the rows must stack at the two-line pitch");
            CHECK(b->y > z1->y && b->y < z1->y + want_h,
                  "a row without a subtitle still draws its label inside the tall row");
        }
    }
    API()->destroy(c);

    /* A picker carries its second line on the verb, draws no check, and a disabled verb still
     * shows its subtitle in the disabled ink. */
    static velum_action_btn_t btns[2];
    memset(btns, 0, sizeof btns);
    for (int i = 0; i < 2; ++i) btns[i].struct_size = (uint32_t)sizeof btns[i];
    btns[0].id = "load"; btns[0].label = "Load Save"; btns[0].subtitle = "12 h 04 m";
    btns[1].id = "import"; btns[1].label = "Import Save"; btns[1].subtitle = "From another slot";
    btns[1].disabled = 1;

    memset(it, 0, sizeof it);
    item(&it[0], "pick", "Import save", VELUM_ITEM_PICKER);
    it[0].actions = btns; it[0].action_count = 2;
    c = make_single_item_ctx(it, 1, &pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    advance_ms(c, 500);
    render_null(c, 2400, 1080);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "A must open the picker list");
    const velum_cmd_t *p_sub = find_last_text_cmd(c, "12 h 04 m", 2);
    const velum_cmd_t *p_dis = find_last_text_cmd(c, "From another slot", 2);
    CHECK(p_sub && p_dis, "a picker verb's subtitle must be drawn");
    CHECK(find_text_cmd(c, "\xE2\x9C\x93", 1) == NULL, "a picker list still draws no check");
    if (p_dis) CHECK(color_is(p_dis->fill, c->theme.text_disabled),
                     "a disabled verb's subtitle uses the disabled ink");
    API()->destroy(c);

    /* Paging is still a row count with the second line on: the pitch grows, the footer does not. */
    static const char *const nine[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };
    static const char *const nine_subs[] = { "a", "b", "c", "d", "e", "f", "g", "h", "i" };
    memset(it, 0, sizeof it);
    item(&it[0], "nine", "Nine", VELUM_ITEM_DROPDOWN);
    it[0].options = nine; it[0].option_count = 9; it[0].option_subtitles = nine_subs;
    c = make_single_item_ctx(it, 1, &pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    advance_ms(c, 500);
    render_null(c, 2400, 1080);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0,
          "a nine-option list must open on its first page (page=%d sel=%d)", c->overlay_page,
          c->overlay_sel);
    const velum_zone_t *z7 =
        find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 7);
    float sub_h = (c->theme.overlay_row_h + c->theme.type_caption * 1.5f) * c->ui_scale;
    CHECK(z7 && fabsf(z7->h - sub_h) < 0.5f,
          "the last row on the page must keep the two-line height");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 8,
          "Right must page to the last option (page=%d sel=%d)", c->overlay_page, c->overlay_sel);
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "2 / 2", 2) != NULL,
          "a paged list with subtitles keeps the same footer");
    API()->destroy(c);
}

void run_suite_surfaces(void) {
    test_toast_motion();
    test_toast_stale_dt();
    test_toast_anchors();
    test_overlays();
    test_overlay_gutter_and_pager();
    test_option_subtitles();
    test_picker_pager();
    test_modal_body_wraps();
    test_modal_body_wraps_cjk();
    test_modal_body_clamps();
    test_modal_grows_for_body();
    test_padtest_open_guard();
    test_padtest_swallows_input();
    test_padtest_hold_exit();
    test_padtest_pointer();
    test_padtest_idle_and_wake();
    test_padtest_families_and_bounds();
    test_padtest_old_gamepad_struct();
    test_detail_and_info_modal();
}
