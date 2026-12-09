/* Input: the gamepad truth table, pointer paths and focus navigation.
 *
 * Shared fixtures live in test_harness.h; anything used only here is static below. */

#include "test_harness.h"

/* Several rows can show the same glyph; scope the lookup to the row under test. */
static const velum_cmd_t *find_text_in_row(velum_context_t *c, const char *s, int32_t tier,
                                           int32_t row_index) {
    if (row_index < 0 || row_index >= c->row_n) return NULL;
    float x0 = c->rows[row_index].x - 1.0f;
    float x1 = c->rows[row_index].x + c->rows[row_index].w + 1.0f;
    float y0 = c->rows[row_index].y - 1.0f;
    float y1 = c->rows[row_index].y + c->rows[row_index].h + 1.0f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || k->tier != tier || !k->text) continue;
        if (strcmp(k->text, s) != 0) continue;
        if (k->x >= x0 && k->x <= x1 && k->y >= y0 && k->y <= y1) return k;
    }
    return NULL;
}

/* List-backed values are explicit steppers: ‹ value › ▾ on the focused row, value ▾ otherwise.
 * The arrow slots never collapse, so the value column does not move. */
static const char *const k_step_opts[] = { "Alpha", "Bravo", "Charlie", "Delta", "Echo" };

/* An action strip is one focus stop holding up to four verbs. Moving inside it is a cursor move,
 * not a value change; firing a button is an action, and a destructive one can ask first. Neither
 * path may ever call on_change: a host that mirrors values would otherwise store a button index
 * as if it were a setting. */
static int g_ab_action_n = 0;

static char g_ab_action_id[32];

static void ab_action_cb(void *user, const char *id) {
    (void)user;
    ++g_ab_action_n;
    g_ab_action_id[0] = 0;
    if (id) snprintf(g_ab_action_id, sizeof g_ab_action_id, "%s", id);
}

static int g_ab_change_n = 0;

static void ab_change_cb(void *user, const char *id, velum_value_t v) {
    (void)user; (void)id; (void)v; ++g_ab_change_n;
}

static void test_lifecycle(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c != NULL, "context creation failed");
    if (!c) return;
    API()->set_schema(c, &g_schema);

    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "a new context must start closed");
    CHECK(!API()->is_capturing_input(c), "a closed menu must not capture input");

    API()->open(c, g_now);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPENING, "open() must enter OPENING");
    CHECK(API()->is_capturing_input(c), "an opening menu must capture input");
    CHECK(API()->want_frame(c, g_now), "the open animation must want frames");

    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu must settle to OPEN, got %d",
          (int)API()->lifecycle(c));
    CHECK(!API()->want_frame(c, g_now), "an idle open menu must not want frames (0 fps idle)");

    API()->request_close(c, g_now);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE, "close must enter the release phase");
    API()->destroy(c);
}

static void test_focus_and_visibility(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "menu did not open");

    CHECK(velum_page_visible_focusable(c, 0) == 3, "page 0 should have 3 visible rows, has %d",
          velum_page_visible_focusable(c, 0));
    CHECK(c->item == 0, "focus must start on the first row");

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "down must move to row 1, got %d", c->item);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 2, "down must move to row 2, got %d", c->item);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 2, "focus must clamp at the last row, got %d", c->item);

    pad(c, VELUM_BTN_UP); pad(c, 0);
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(c->item == 0, "up must reach the first row, got %d", c->item);

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "right on a switch must toggle it on");
    CHECK(velum_page_visible_focusable(c, 0) == 4, "sharp must become visible, page has %d",
          velum_page_visible_focusable(c, 0));

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus must land on the revealed slider, got %d", c->item);

    pad(c, VELUM_BTN_UP); pad(c, 0);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "right on a switch must toggle it off");
    advance_ms(c, 80);
    CHECK(c->item <= 2, "focus must be clamped after a row disappeared, got %d", c->item);

    API()->destroy(c);
}

static void test_reset_and_restart(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "sr must be on");
    CHECK(API()->is_modified(c, "sr"), "sr must report as modified");
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "X must restore the default");
    CHECK(!API()->is_modified(c, "sr"), "sr must report as unmodified after the reset");

    CHECK(!API()->needs_restart(c), "nothing changed yet");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus should be on fps (sharp hidden), got %d", c->item);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[2].value.i == 3, "segmented must step, got %d", c->items[2].value.i);
    CHECK(API()->needs_restart(c), "a changed restart-required item must be reported");

    API()->destroy(c);
}

static void test_key_release_drain(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    pad(c, VELUM_BTN_B);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE, "B at root must start closing");
    for (int i = 0; i < 40; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
        CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE,
              "a held B must keep the release phase (i=%d state=%d)", i, (int)API()->lifecycle(c));
        CHECK(API()->is_capturing_input(c), "the release phase must keep capturing input");
    }

    pad(c, 0);
    advance_ms(c, 600);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "releasing B must finish the close, state=%d",
          (int)API()->lifecycle(c));
    CHECK(!API()->is_capturing_input(c), "a closed menu must not capture input");

    API()->destroy(c);
}

/* Pointer DOWN locates, UP on the same target activates; drags and mismatches cancel. */
static void test_pointer_root(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    /* Switch pill: the tap toggles it and focuses the row. */
    const velum_zone_t *z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    CHECK(z != NULL, "the switch must have a zone");
    if (!z) { API()->destroy(c); return; }
    pt_click(c, zone_cx(z), zone_cy(z));
    CHECK(c->items[0].value.i == 1, "tapping a switch must toggle it");
    CHECK(c->item == 0, "a switch tap must focus its row");
    render_null(c, 1920, 1080);   /* sharp becomes visible */

    /* Slider: DOWN sets, MOVE drags, UP only ends the drag. */
    const velum_zone_t *zt = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_TRACK, 1, -1);
    CHECK(zt != NULL, "the slider must have a track zone");
    if (zt) {
        float tx = zt->x, tw = zt->w, ty = zone_cy(zt);
        pt_event(c, VELUM_POINTER_DOWN, tx + tw * 0.8f, ty, 0.0f);
        CHECK(fabsf(c->items[1].value.f - 80.0f) < 0.01f,
              "DOWN must set the slider to 80, got %.1f", c->items[1].value.f);
        pt_event(c, VELUM_POINTER_MOVE, tx - 100.0f, ty, 0.0f);
        CHECK(c->items[1].value.f == 0.0f, "a drag left must clamp to the minimum");
        pt_event(c, VELUM_POINTER_UP, tx - 100.0f, ty, 0.0f);
        CHECK(c->overlay == 0, "a slider drag must not activate");

        pt_event(c, VELUM_POINTER_DOWN, tx + tw * 0.5f, ty, 0.0f);
        CHECK(fabsf(c->items[1].value.f - 50.0f) < 0.01f, "DOWN at 50%% must set 50");
        pt_event(c, VELUM_POINTER_MOVE, tx + tw + 100.0f, ty, 0.0f);
        CHECK(c->items[1].value.f == 100.0f, "a drag right must clamp to the maximum");
        pt_event(c, VELUM_POINTER_UP, tx + tw + 100.0f, ty, 0.0f);
        CHECK(c->items[1].value.f == 100.0f, "UP must keep the dragged value");
    }

    /* A slider label tap is inert. */
    const velum_zone_t *zrow1 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 1, -1);
    CHECK(zrow1 != NULL, "the slider row must have a ROW zone");
    if (zrow1) pt_click(c, zone_cx(zrow1), zone_cy(zrow1));
    CHECK(c->items[1].value.f == 100.0f, "the slider label must not change the value");

    /* Switch off via the pill, then focus another row and tap the switch label. */
    z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    if (z) pt_click(c, zone_cx(z), zone_cy(z));
    CHECK(c->items[0].value.i == 0, "the second switch tap must toggle it off");
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 1, "gamepad focus must move before the label tap");
    const velum_zone_t *zrow0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(zrow0 != NULL, "the switch row must have a ROW zone");
    if (zrow0) pt_click(c, zone_cx(zrow0), zone_cy(zrow0));
    CHECK(c->item == 0, "a row label tap must focus it");
    CHECK(c->items[0].value.i == 0, "a switch label tap must not toggle the switch");
    render_null(c, 1920, 1080);

    /* Turn it back on from its own control so the slider row is visible again. */
    z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    if (z) pt_click(c, zone_cx(z), zone_cy(z));
    CHECK(c->items[0].value.i == 1, "the pill must still toggle the switch");
    render_null(c, 1920, 1080);

    /* Segmented cell. */
    const velum_zone_t *zc = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SEG_CELL, 2, 3);
    CHECK(zc != NULL, "the segmented row must have cell 3");
    if (zc) pt_click(c, zone_cx(zc), zone_cy(zc));
    CHECK(c->items[2].value.i == 3, "tapping cell 3 must select it, got %d", c->items[2].value.i);

    /* Stepper arrows are part of the gamepad cursor: the pad draws and uses them. A pointer
     * hides them, so its path for a list-backed value is the value window (below). Renders keep
     * the boundary zones honest. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 3, "focus must be on the dropdown row (item=%d)", c->item);
    const velum_zone_t *zl = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, 3, -1);
    const velum_zone_t *zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1);
    CHECK(zl && zr, "the pad cursor must show both stepper arrows at value 1");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[3].value.i == 4, "the pad must step to the last value, got %d",
          c->items[3].value.i);
    render_null(c, 1920, 1080);
    CHECK(!find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1),
          "the last value must hide the right arrow zone");
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[3].value.i == 2, "the pad must step back to 2, got %d", c->items[3].value.i);

    /* A pointer tap hides the arrows: with no cursor the row is a picker. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zrow_tap = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 3, -1);
    CHECK(zrow_tap != NULL, "the dropdown row must have a ROW zone");
    if (zrow_tap) pt_click(c, zone_cx(zrow_tap), zone_cy(zrow_tap));
    render_null(c, 1920, 1080);
    CHECK(!find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, 3, -1) &&
          !find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1),
          "a pointer must hide the stepper arrows");

    /* Value opens the list; scroll is ignored under an overlay; outside closes the overlay. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zv = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, 3, -1);
    CHECK(zv != NULL, "the stepper value must have a zone");
    if (zv) pt_click(c, zone_cx(zv), zone_cy(zv));
    CHECK(c->overlay == 1 && c->overlay_sel == 2,
          "tapping the value must open the list on the current value (overlay=%d sel=%d)",
          c->overlay, c->overlay_sel);
    {
        float st = c->scroll_target;
        pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
        CHECK(c->scroll_target == st, "scrolling must be ignored under an overlay");
    }
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0, "a click outside the overlay must close the overlay");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "closing an overlay must keep the menu open");

    /* The list opener and the value open the overlay; the label only focuses the row. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zo = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_LIST_OPENER, 3, -1);
    CHECK(zo != NULL, "the list opener must have a zone");
    if (zo) pt_click(c, zone_cx(zo), zone_cy(zo));
    CHECK(c->overlay == 1, "tapping the list opener must open the overlay");
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must still close the overlay");
    render_null(c, 1920, 1080);
    const velum_zone_t *zrow3 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 3, -1);
    CHECK(zrow3 != NULL, "the dropdown row must have a ROW zone");
    if (zrow3) pt_click(c, zone_cx(zrow3), zone_cy(zrow3));
    CHECK(c->overlay == 0, "a dropdown label tap must not open the overlay");
    const velum_zone_t *zvopen = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, 3, -1);
    CHECK(zvopen != NULL, "the stepper value must have a zone");
    if (zvopen) pt_click(c, zone_cx(zvopen), zone_cy(zvopen));
    CHECK(c->overlay == 1, "the stepper value must open the overlay");

    /* Commit an overlay row. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zopt = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW,
                                         3, 4);
    CHECK(zopt != NULL, "the overlay must expose its fifth row");
    if (zopt) pt_click(c, zone_cx(zopt), zone_cy(zopt));
    CHECK(c->items[3].value.i == 4, "tapping an overlay row must commit it, got %d",
          c->items[3].value.i);
    CHECK(c->overlay == 0, "committing must close the overlay");

    /* Tab to page 1 and drive the ROW confirmation with the pointer. */
    render_null(c, 1920, 1080);
    const velum_zone_t *ztab1 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 1);
    CHECK(ztab1 != NULL, "the second tab must have a zone");
    if (ztab1) pt_click(c, zone_cx(ztab1), zone_cy(ztab1));
    CHECK(c->page == 1, "a tab tap must switch pages");
    render_null(c, 1920, 1080);
    const velum_zone_t *zreset = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    CHECK(zreset != NULL, "the reset ROW must have a zone");
    if (zreset) pt_click(c, zone_cx(zreset), zone_cy(zreset));
    CHECK(c->overlay == 2, "a confirming ROW tap must open the modal");
    render_null(c, 1920, 1080);
    int before = g_actions;
    const velum_zone_t *zbtn0 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 0);
    CHECK(zbtn0 != NULL, "the modal must expose its Cancel button");
    if (zbtn0) pt_click(c, zone_cx(zbtn0), zone_cy(zbtn0));
    CHECK(c->overlay == 0 && g_actions == before, "Cancel must close without firing");

    /* Clicking outside the modal closes only the modal. */
    render_null(c, 1920, 1080);
    zreset = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    if (zreset) pt_click(c, zone_cx(zreset), zone_cy(zreset));
    CHECK(c->overlay == 2, "the modal must reopen");
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "a click outside a modal must close the modal and keep the menu");

    /* Confirm fires the action. */
    render_null(c, 1920, 1080);
    zreset = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    if (zreset) pt_click(c, zone_cx(zreset), zone_cy(zreset));
    render_null(c, 1920, 1080);
    const velum_zone_t *zbtn1 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 1);
    CHECK(zbtn1 != NULL, "the modal must expose its Confirm button");
    if (zbtn1) pt_click(c, zone_cx(zbtn1), zone_cy(zbtn1));
    CHECK(c->overlay == 0 && g_actions == before + 1, "Confirm must fire exactly one action");

    /* Cancellation and purity of the press. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zrowp = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    const velum_zone_t *ztab0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0);
    const velum_zone_t *ztab1b = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 1);
    CHECK(zrowp && ztab0 && ztab1b, "the root zones must be present for cancellation");
    if (zrowp) {
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(zrowp), zone_cy(zrowp), 0.0f);
        pt_event(c, VELUM_POINTER_UP, 4.0f, 4.0f, 0.0f);
        CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
              "DOWN inside / UP outside must cancel, not close");
        pt_event(c, VELUM_POINTER_DOWN, 4.0f, 4.0f, 0.0f);
        pt_event(c, VELUM_POINTER_UP, zone_cx(zrowp), zone_cy(zrowp), 0.0f);
        CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
              "DOWN outside / UP inside must cancel");
    }
    if (ztab0 && ztab1b) {
        int32_t page = c->page;
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(ztab0), zone_cy(ztab0), 0.0f);
        pt_event(c, VELUM_POINTER_UP, zone_cx(ztab1b), zone_cy(ztab1b), 0.0f);
        CHECK(c->page == page, "a tab mismatch must cancel");
    }

    /* This short page fits, so a root wheel must not move it; the long-page wheel path has
     * its own test below. An outside click still closes the menu. */
    {
        float st = c->scroll_target;
        pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
        CHECK(c->scroll_max == 0.0f, "a short page has no scroll range");
        CHECK(c->scroll_target == st, "a fitting root page must not scroll");
    }

    /* A vertical drag on a page that fits cancels the tap but must not bounce the list, and it
     * must not move the pill: the press only focuses when the release confirms a tap. */
    if (zrowp) {
        pad(c, VELUM_BTN_UP); pad(c, 0);
        render_null(c, 1920, 1080);
        int32_t item_before = c->item;
        CHECK(item_before != 5, "the drag must start on a row that is not focused (item=%d)",
              item_before);
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(zrowp), zone_cy(zrowp), 0.0f);
        pt_event(c, VELUM_POINTER_MOVE, zone_cx(zrowp), zone_cy(zrowp) - 100.0f, 0.0f);
        CHECK(c->press.scroll_drag, "the vertical drag must still cancel the tap");
        CHECK(c->item == item_before,
              "a press that becomes a scroll must leave focus put (item=%d, was %d)",
              c->item, item_before);
        CHECK(c->scroll_target == 0.0f && c->scroll_band == 0.0f,
              "a fitting page must not band: target=%.2f band=%.2f",
              c->scroll_target, c->scroll_band);
        pt_event(c, VELUM_POINTER_UP, zone_cx(zrowp), zone_cy(zrowp) - 100.0f, 0.0f);
        CHECK(c->item == item_before && c->overlay == 0,
              "a fitting-page drag must neither activate nor focus the row");
    }
    pt_click(c, 4.0f, 4.0f);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE,
          "a click outside the root panel must close the menu");

    API()->destroy(c);
}

/* A label tap only focuses. Every widget with a control column is inert from the label, so a
 * touch near the text can never change a value by accident, while a plain ROW - whose only
 * control is the row itself - keeps its A semantics. */
static void test_pointer_label_inert(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    /* Switch: focus moves, the value stays. */
    const velum_zone_t *zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(zrow != NULL, "the switch row must have a ROW zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->item == 0 && c->items[0].value.i == 0,
          "a switch label tap must focus without toggling (item=%d value=%d)",
          c->item, c->items[0].value.i);

    /* Segmented: the pills are the control. The switch is off, so the hidden slider means
     * the segmented row is visible index 1 (raw item 2). */
    zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 2, -1);
    CHECK(zrow != NULL, "the segmented row must have a ROW zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->item == 1 && c->items[2].value.i == 2,
          "a segmented label tap must focus without selecting (item=%d value=%d)",
          c->item, c->items[2].value.i);

    /* Dropdown: the value/list opener opens the list, the label does not. */
    zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 3, -1);
    CHECK(zrow != NULL, "the dropdown row must have a ROW zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->item == 2 && c->overlay == 0,
          "a dropdown label tap must focus without opening (item=%d overlay=%d)",
          c->item, c->overlay);

    /* A plain ROW has no control column: the row itself is the button. */
    render_null(c, 1920, 1080);
    const velum_zone_t *ztab1 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 1);
    CHECK(ztab1 != NULL, "the second tab must have a zone");
    if (ztab1) pt_click(c, zone_cx(ztab1), zone_cy(ztab1));
    render_null(c, 1920, 1080);
    zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    CHECK(zrow != NULL, "the reset ROW must have a zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->overlay == 2, "a plain ROW label tap must still open its confirmation");

    API()->destroy(c);
}

/* The focus emphasis is the gamepad's cursor. A pointer draws none of it - a finger acts
 * directly and a mouse carries its own pointer - but still moves the shared focus, so the next
 * gamepad press resumes on the row it left focused. */
static void test_pointer_cursor(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(velum_focus_visible(c) == 1, "the cursor must start visible");

    /* A gamepad press moves focus and keeps the cursor. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 1 && velum_focus_visible(c) == 1,
          "a gamepad press must keep the cursor (item=%d)", c->item);

    /* A pointer tap focuses the row it confirms and hides the emphasis. */
    const velum_zone_t *zrow0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(zrow0 != NULL, "the first row must have a ROW zone");
    if (zrow0) {
        pt_click(c, zone_cx(zrow0), zone_cy(zrow0));
        CHECK(c->item == 0, "a pointer tap must still move the shared focus (item=%d)", c->item);
        CHECK(velum_focus_visible(c) == 0, "a pointer must hide the focus emphasis");
    }

    /* The next gamepad press takes the cursor back, on the row the tap left focused. */
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(velum_focus_visible(c) == 1 && c->item == 0,
          "a gamepad press must take the cursor back where the tap left focus (item=%d)",
          c->item);

    /* A wheel is a pointer too: scrolling hides the emphasis, the pad brings it back. */
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(velum_focus_visible(c) == 0, "a wheel must hide the focus emphasis");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(velum_focus_visible(c) == 1, "a gamepad press must take the cursor back after a wheel");

    API()->destroy(c);
}

/* A list scrolled away from the focused row must stay put under the finger: the press does not
 * end the scroll gesture, the tap that lands focus does. (Regression: a press after a scroll
 * snapped the list back to the old focused row before the release moved focus.) */
static void test_pointer_tap_after_scroll(void) {
    static velum_item_t it[30];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    static char ids[30][16], labels[30][16];
    memset(it, 0, sizeof it);
    for (int i = 0; i < 30; ++i) {
        snprintf(ids[i], sizeof ids[i], "r%d", i);
        snprintf(labels[i], sizeof labels[i], "Row %d", i);
        item(&it[i], ids[i], labels[i], VELUM_ITEM_SWITCH);
    }
    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "long"; pg[0].title = "Long"; pg[0].items = it; pg[0].item_count = 30;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(c->item == 0 && c->scroll_max > 0.0f, "the long page must open at the top");

    /* Wheel to the bottom; the focus stays on row 0. */
    for (int i = 0; i < 40; ++i)
        pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    render_null(c, 1920, 1080);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    float max = c->scroll_max;
    CHECK(c->item == 0 && fabsf(c->scroll.x - max) < 1.0f,
          "the wheel must leave the list at the bottom (x=%.1f max=%.1f)", c->scroll.x, max);

    /* A press alone must not move it: the gesture still owns the list. */
    const velum_zone_t *z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 29, -1);
    CHECK(z != NULL, "the last row must be visible at the bottom");
    if (z) {
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(z), zone_cy(z), 0.0f);
        render_null(c, 1920, 1080);
        CHECK(fabsf(c->scroll_target - max) < 1.0f,
              "a press must not snap the list back to the old focused row (target=%.1f)",
              c->scroll_target);
        pt_event(c, VELUM_POINTER_UP, zone_cx(z), zone_cy(z), 0.0f);
        render_null(c, 1920, 1080);
        CHECK(c->item == 29, "the tap must focus the tapped row (item=%d)", c->item);
        CHECK(fabsf(c->scroll_target - max) < 1.0f,
              "the tap must not scroll away from the tapped row (target=%.1f)",
              c->scroll_target);
    }
    API()->destroy(c);
}

/* Overlay paging and commit through the pointer; the overlay owns scroll and outside clicks. */
static void test_pointer_overlay_pager(void) {
    static const char *const k_opts[] = { "One", "Two", "Three", "Four", "Five" };
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "paged", "Paged", VELUM_ITEM_PAGED_LIST);
    it[0].options = k_opts; it[0].option_count = 5; it[0].page_size = 3; it[0].value.i = 0;

    velum_context_t *c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->overlay == 1 && c->overlay_page == 0, "the paged overlay must open on page 0");
    float s = c->ui_scale;
    const velum_zone_t *zn = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, -1, 1);
    const velum_zone_t *zp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    CHECK(zn && zp, "the pager must expose both arrow zones");
    CHECK(zn && zn->h >= 44.0f * s && zp && zp->h >= 44.0f * s,
          "pager targets must reach 44 dp");
    CHECK(zn && zp && zp->x + zp->w <= zn->x + 0.01f,
          "expanded pager targets must not overlap");
    if (zn) pt_click(c, zone_cx(zn), zone_cy(zn));
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "the next pager tap must page and select the first row");
    render_null(c, 1920, 1080);
    zn = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, -1, 1);
    if (zn) pt_click(c, zone_cx(zn), zone_cy(zn));
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3, "the last page must clamp");
    zp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    if (zp) pt_click(c, zone_cx(zp), zone_cy(zp));
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "the previous pager tap must page back");
    render_null(c, 1920, 1080);
    zp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    if (zp) pt_click(c, zone_cx(zp), zone_cy(zp));
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "the first page must clamp");

    /* Row commit. */
    const velum_zone_t *zo = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, 0, 2);
    CHECK(zo != NULL, "the overlay must expose row 2");
    if (zo) pt_click(c, zone_cx(zo), zone_cy(zo));
    CHECK(c->items[0].value.i == 2 && c->overlay == 0,
          "an overlay row tap must commit and close");

    /* Outside closes only the overlay. */
    render_null(c, 1920, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->overlay == 1, "the overlay must reopen");
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "an outside click must close the overlay, not the menu");

    /* Scroll is ignored under the overlay and works again at the root. */
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    float st = c->scroll_target;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(c->scroll_target == st, "an overlay must ignore scrolling");
    pad(c, VELUM_BTN_B); pad(c, 0);
    render_null(c, 1920, 1080);
    st = c->scroll_target;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(c->scroll_target == st, "a fitting root page must not scroll after the overlay closes");

    API()->destroy(c);
}

static void test_select_stepper(void) {
    static velum_item_t it[4];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(it, 0, sizeof it);
    item(&it[0], "toggle", "Toggle", VELUM_ITEM_SWITCH);
    item(&it[1], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    it[1].options = k_step_opts; it[1].option_count = 5; it[1].value.i = 2;
    item(&it[2], "cheat", "Cheat", VELUM_ITEM_PAGED_LIST);
    it[2].options = k_step_opts; it[2].option_count = 5; it[2].page_size = 3;
    it[2].value.i = 1;
    item(&it[3], "mode", "Mode", VELUM_ITEM_SEGMENTED);
    it[3].options = k_seg_long; it[3].option_count = 3; it[3].value.i = 1;

    velum_context_t *c = make_single_item_ctx(it, 4, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);

    float s = c->ui_scale;
    float vx = 0.0f, vw = 0.0f;
    int32_t r = row_of_item(c, 1);
    CHECK(r >= 0, "the dropdown row must be laid out");
    if (r >= 0) stepper_geometry(c, 1, s, &vx, &vw);

    float body_px = c->theme.type_body * s;
    float title_px = c->theme.type_title * s;

    /* Unfocused: value + ▾, no step arrows; the value sits in the permanent slot. */
    const velum_cmd_t *val = find_text_cmd(c, "Charlie", 1);
    const velum_cmd_t *chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);   /* ▾ */
    CHECK(val != NULL && chev != NULL, "an unfocused list value must show its value and ▾");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL,
          "an unfocused row must not show step arrows");
    if (val && r >= 0) {
        CHECK(fabsf(val->x - vx) < 0.5f, "the value must start in the stepper slot (%.1f vs %.1f)",
              val->x, vx);
        CHECK(fabsf(val->max_w - vw) < 0.5f, "the value column is w - 60 dp (%.1f vs %.1f)",
              val->max_w, vw);
        CHECK(fabsf(val->size - body_px) < 0.01f, "the value stays on the body tier");
        float cx0 = c->rows[r].x + 8.0f * s;
        float cw0 = c->rows[r].w - 16.0f * s;
        float rw = cw0 * 0.42f;
        if (rw > cw0 * 0.58f) rw = cw0 * 0.58f;
        if (rw > cw0 - 60.0f * s) rw = cw0 - 60.0f * s;
        CHECK(fabsf((cx0 + cw0 - rw) - (val->x - 20.0f * s)) < 0.5f,
              "list-backed rows must use a 42%% control column");
    }
    CHECK(chev && color_is(chev->fill, c->theme.text_secondary),
          "an unfocused ▾ uses one quiet ink: text_secondary");
    CHECK(chev && fabsf(chev->size - title_px) < 0.01f,
          "▾ must use the title tier (%.2f, want %.2f)", chev ? chev->size : -1.0f, title_px);
    float base_x = val ? val->x : -1.0f;
    float base_w = val ? val->max_w : -1.0f;

    /* Focused mid-value: both step arrows plus an accent list marker; same slot. */
    c->item = 1;
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Charlie", 1);
    const velum_cmd_t *larr = find_text_in_row(c, "\xE2\x80\xB9", 0, r);   /* ‹ */
    const velum_cmd_t *rarr = find_text_in_row(c, "\xE2\x80\xBA", 0, r);   /* › */
    chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);
    CHECK(larr && rarr, "a focused mid-value row must show ‹ ›");
    CHECK(chev != NULL, "the list marker must stay visible on the focused row");
    CHECK(chev && color_is(chev->fill, c->theme.accent),
          "the focused list marker is accent, not hidden");
    CHECK(chev && fabsf(chev->size - title_px) < 0.01f,
          "the focused ▾ keeps the title tier (%.2f, want %.2f)", chev ? chev->size : -1.0f,
          title_px);
    CHECK(val && fabsf(val->x - base_x) < 0.01f && fabsf(val->max_w - base_w) < 0.01f,
          "focus must not move or resize the value column");
    CHECK(larr && color_is(larr->fill, c->theme.accent), "step arrows are accent when focused");
    CHECK(larr && fabsf(larr->size - title_px) < 0.01f,
          "‹ must use the title tier (%.2f, want %.2f)", larr ? larr->size : -1.0f, title_px);
    CHECK(rarr && fabsf(rarr->size - title_px) < 0.01f,
          "› must use the title tier (%.2f, want %.2f)", rarr ? rarr->size : -1.0f, title_px);

    /* First value: ‹ hidden, › present, slot kept. */
    set_i(c, "filter", 0);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Alpha", 1);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL, "no previous arrow at the first option");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, r) != NULL, "a next arrow remains at the first option");
    CHECK(val && fabsf(val->x - base_x) < 0.01f && fabsf(val->max_w - base_w) < 0.01f,
          "the value column must not shift at the first option");

    /* Last value: › hidden, ‹ present, slot kept. */
    set_i(c, "filter", 4);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Echo", 1);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) != NULL, "a previous arrow remains at the last option");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL, "no next arrow at the last option");
    CHECK(val && fabsf(val->x - base_x) < 0.01f && fabsf(val->max_w - base_w) < 0.01f,
          "the value column must not shift at the last option");

    /* Disabled focused: value, arrows and marker use the disabled ink. */
    set_i(c, "filter", 2);
    c->items[1].disabled = 1;
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Charlie", 1);
    larr = find_text_in_row(c, "\xE2\x80\xB9", 0, r);
    chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);
    CHECK(val && color_is(val->fill, c->theme.text_disabled), "a disabled value is dimmed");
    CHECK(larr && color_is(larr->fill, c->theme.text_disabled), "disabled step arrows are dimmed");
    CHECK(chev && color_is(chev->fill, c->theme.text_disabled),
          "a focused disabled row keeps ▾ in the disabled ink");

    /* Disabled unfocused: the marker is still present, in the disabled ink. */
    c->item = 0;
    render_null(c, 1920, 1080);
    chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);
    CHECK(chev && color_is(chev->fill, c->theme.text_disabled),
          "an unfocused disabled ▾ uses the disabled ink");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL,
          "a disabled unfocused row still shows no step arrows");
    c->items[1].disabled = 0;

    /* L/R still step; A still opens the full list on the current page/value. */
    c->item = 1;
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[1].value.i == 3, "right must step the dropdown, got %d", c->items[1].value.i);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[1].value.i == 2, "left must step back, got %d", c->items[1].value.i);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1 && c->overlay_sel == 2,
          "A must open the full list on the current value (overlay=%d sel=%d)",
          c->overlay, c->overlay_sel);
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must close the list");

    /* PAGED_LIST uses the same stepper. */
    c->item = 2;
    render_null(c, 1920, 1080);
    int32_t rp = row_of_item(c, 2);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rp) &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, rp),
          "a focused PAGED_LIST row must show ‹ ›");
    CHECK(find_text_in_row(c, "\xE2\x96\xBE", 0, rp) &&
          color_is(find_text_in_row(c, "\xE2\x96\xBE", 0, rp)->fill, c->theme.accent),
          "a focused PAGED_LIST row must keep an accent ▾");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[2].value.i == 2, "the PAGED_LIST stepper must step in place");
    set_i(c, "cheat", 0);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rp) == NULL, "no previous arrow on a PAGED_LIST first row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rp) != NULL, "a PAGED_LIST next arrow remains at the first row");
    set_i(c, "cheat", 4);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rp) != NULL, "a PAGED_LIST previous arrow remains at the last row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rp) == NULL, "no next arrow on a PAGED_LIST last row");
    set_i(c, "cheat", 1);

    /* A collapsed SEGMENTED row uses the same stepper. */
    c->item = 3;
    render_null(c, 1920, 1080);
    int32_t rm = row_of_item(c, 3);
    CHECK(rm >= 0 && c->rows[rm].select_form == 1, "the long segmented row must be a select");
    CHECK(find_text_cmd(c, "Performance (unlocked)", 1) != NULL,
          "the collapsed row must show its current value");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rm) &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, rm),
          "a collapsed SEGMENTED row must show ‹ ›");
    CHECK(find_text_in_row(c, "\xE2\x96\xBE", 0, rm) &&
          color_is(find_text_in_row(c, "\xE2\x96\xBE", 0, rm)->fill, c->theme.accent),
          "a focused collapsed SEGMENTED row must keep an accent ▾");
    set_i(c, "mode", 0);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rm) == NULL, "no previous arrow on a segmented first row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rm) != NULL, "a segmented next arrow remains at the first row");
    set_i(c, "mode", 2);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rm) != NULL, "a segmented previous arrow remains at the last row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rm) == NULL, "no next arrow on a segmented last row");
    set_i(c, "mode", 1);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1 && c->overlay_sel == 1,
          "A must open the collapsed segmented list");
    pad(c, VELUM_BTN_B); pad(c, 0);

    API()->destroy(c);

    /* A single option has nothing to step or open: only the value. */
    static const char *const k_one[] = { "Solo" };
    memset(it, 0, sizeof it);
    item(&it[0], "only", "Only", VELUM_ITEM_DROPDOWN);
    it[0].options = k_one; it[0].option_count = 1;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    int32_t r1 = row_of_item(c, 0);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r1) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r1) == NULL &&
          find_text_in_row(c, "\xE2\x96\xBE", 0, r1) == NULL,
          "a single-option value must draw neither arrows nor ▾");
    val = find_text_cmd(c, "Solo", 1);
    CHECK(val != NULL, "the single option must be drawn");
    API()->destroy(c);

    /* The approved 42% control column plus 60 dp of slots leaves the real filter value intact;
     * the CJK sample is verified by the snapshots because the headless estimator overestimates
     * CJK advance widths. */
    static const char *const k_fsr[] = { "Nearest", "Bilinear", "Bicubic (FSR)", "Lanczos",
                                         "SGSR 1.0" };
    memset(it, 0, sizeof it);
    item(&it[0], "filter", "Scaling Filter", VELUM_ITEM_DROPDOWN);
    it[0].options = k_fsr; it[0].option_count = 5; it[0].value.i = 2;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Bicubic (FSR)", 1);
    CHECK(val != NULL, "the filter value must be drawn");
    if (val) {
        float fx = 0.0f, fw = 0.0f;
        stepper_geometry(c, 0, c->ui_scale, &fx, &fw);
        CHECK(fabsf(val->max_w - fw) < 0.5f, "the filter value must use the 42%% value column");
        CHECK(velum_text_estimate("Bicubic (FSR)", c->theme.type_body * c->ui_scale) <=
                  val->max_w + 0.01f,
              "the 42%% column must leave 'Bicubic (FSR)' intact (%.1f <= %.1f)",
              velum_text_estimate("Bicubic (FSR)", c->theme.type_body * c->ui_scale),
              val->max_w);
    }
    API()->destroy(c);

    /* A long option is ellipsised inside the stepper; the type size does not shrink. */
    static const char *const k_long[] = { "Short",
        "This option is far too long for the stepper value column" };
    memset(it, 0, sizeof it);
    item(&it[0], "long", "Long", VELUM_ITEM_DROPDOWN);
    it[0].options = k_long; it[0].option_count = 2; it[0].value.i = 1;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, k_long[1], 1);
    CHECK(val != NULL, "the long value must be emitted");
    if (val) {
        float lx = 0.0f, lw = 0.0f;
        stepper_geometry(c, 0, c->ui_scale, &lx, &lw);
        CHECK(fabsf(val->max_w - lw) < 0.5f,
              "the long value must be capped at the value column (%.1f vs %.1f)", val->max_w, lw);
        CHECK(fabsf(val->size - c->theme.type_body * c->ui_scale) < 0.01f,
              "the value must keep its type size instead of shrinking");
        CHECK(velum_text_estimate(val->text, val->size) > val->max_w,
              "the long value must actually overflow and be ellipsised");
    }
    API()->destroy(c);
}

/* A picker is a command row, not a setting: it shows the localized verb and `▾`, holds no
 * value, and A opens its verb list. Left/Right, L2/R2 and X do nothing; the chosen verb fires
 * on_action with its own id and never on_change. A destructive verb asks first, exactly like a
 * strip button, and a disabled verb is shown but skipped. */
static int g_pk_action_n = 0;
static char g_pk_action_id[32];
static int g_pk_change_n = 0;

static void pk_action_cb(void *user, const char *id) {
    (void)user;
    ++g_pk_action_n;
    g_pk_action_id[0] = 0;
    if (id) snprintf(g_pk_action_id, sizeof g_pk_action_id, "%s", id);
}

static void pk_change_cb(void *user, const char *id, velum_value_t v) {
    (void)user; (void)id; (void)v; ++g_pk_change_n;
}

static int g_pk_visit_n = 0;
static int g_pk_visit_saw_picker = 0;

static void pk_visit_cb(void *user, const char *id, velum_item_kind_t kind,
                        const velum_value_t *v) {
    (void)user; (void)kind; (void)v;
    ++g_pk_visit_n;
    if (id && strcmp(id, "import") == 0) g_pk_visit_saw_picker = 1;
}

static void test_picker(void) {
    static velum_item_t it[2];
    static velum_action_btn_t btns[3];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(btns, 0, sizeof btns);
    for (int i = 0; i < 3; ++i) btns[i].struct_size = (uint32_t)sizeof btns[i];
    btns[0].id = "save1"; btns[0].label = "20251208-140200";
    btns[1].id = "save2"; btns[1].label = "20251207-221530";
    btns[1].disabled = 1;
    btns[2].id = "save3"; btns[2].label = "20251206-040115";
    btns[2].destructive = 1;
    btns[2].confirm_title = "Overwrite this save?";
    btns[2].confirm_body = "The existing slot will be replaced.";

    memset(it, 0, sizeof it);
    item(&it[0], "import", "Import save", VELUM_ITEM_PICKER);
    it[0].actions = btns; it[0].action_count = 3;
    it[0].has_default = 1;      /* must still be inert: a picker has no value to reset */
    item(&it[1], "after", "Another row", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Saves";
    pg[0].items = it; pg[0].item_count = 2;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    /* The action callback is a config field, so the fixture builds its own context. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = pk_action_cb;
    velum_context_t *c = API()->create(&cfg);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    API()->set_on_change(c, pk_change_cb);
    g_pk_action_n = 0; g_pk_change_n = 0;
    advance_ms(c, 700); render_null(c, 1920, 1080);

    CHECK(velum_page_visible_focusable(c, 0) == 2, "both rows must be focus stops, got %d",
          velum_page_visible_focusable(c, 0));
    int32_t r = row_of_item(c, 0);
    CHECK(r >= 0, "the picker row must be laid out");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL,
          "a picker row must show no step arrows");
    CHECK(find_text_in_row(c, "\xE2\x96\xBE", 0, r) == NULL,
          "a picker row draws no list marker: the row itself is the command");
    CHECK(find_text_in_row(c, velum_str(c, VELUM_STR_PICK), 1, r) == NULL,
          "a picker row draws no choose verb");
    CHECK(find_text_cmd(c, "X  Reset", 2) == NULL,
          "a picker must not advertise a reset that does nothing");

    /* The whole row is the button: a tap anywhere on it opens the verb list. */
    pt_click(c, c->rows[r].x + 8.0f, c->rows[r].y + c->rows[r].h * 0.5f);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "a tap on a picker row must open its list");
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "B must close the picker list");

    /* Stepping and reset are inert: a picker is not a value. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && g_pk_action_n == 0 && g_pk_change_n == 0,
          "step keys and X must do nothing on a picker (overlay=%d actions=%d changes=%d)",
          c->overlay, g_pk_action_n, g_pk_change_n);

    /* A opens the list on its first enabled option; there is no current-value check. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST && c->overlay_sel == 0,
          "A must open the picker list on its first enabled option (overlay=%d sel=%d)",
          c->overlay, c->overlay_sel);
    advance_ms(c, 500); render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "20251208-140200", 1) != NULL, "the first verb must be drawn");
    CHECK(find_text_cmd(c, "20251207-221530", 1) != NULL,
          "a disabled verb is shown, not hidden");
    CHECK(find_text_cmd(c, "\xE2\x9C\x93", 1) == NULL,
          "a picker list must never draw a current-value check");
    CHECK(count_zones(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW) == 3,
          "every verb keeps a hit zone, disabled or not");

    /* Down skips the disabled verb; the destructive one is tinted. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 2, "Down must skip the disabled verb, got %d", c->overlay_sel);
    render_null(c, 1920, 1080);
    const velum_cmd_t *danger = find_text_cmd(c, "20251206-040115", 1);
    CHECK(danger && color_is(danger->fill, c->theme.danger),
          "a destructive verb is tinted danger in the list");

    /* A opens that verb's confirmation, open on Cancel, and Cancel fires nothing. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM && c->overlay_action_idx == 2 &&
          c->overlay_sel == 0,
          "a verb with a confirm_title must ask first (overlay=%d idx=%d sel=%d)",
          c->overlay, c->overlay_action_idx, c->overlay_sel);
    advance_ms(c, 500); render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Overwrite this save?", 0) != NULL,
          "the confirmation must use the verb's own title");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && g_pk_action_n == 0,
          "Cancel must close without firing");

    /* Confirming reports the verb's own id, closes, and writes no value. */
    advance_ms(c, 900);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "A must reopen the list");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "the destructive verb must ask again");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_pk_action_n == 1 && strcmp(g_pk_action_id, "save3") == 0,
          "Confirm must fire the verb id, got '%s' (%d)", g_pk_action_id, g_pk_action_n);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "committing a verb must close the list and keep the menu open");
    CHECK(g_pk_change_n == 0 && c->items[0].value.i == 0,
          "a picker must never write a value (changes=%d value=%d)",
          g_pk_change_n, c->items[0].value.i);

    /* A plain verb fires directly on A. */
    advance_ms(c, 900);
    pad(c, VELUM_BTN_A); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_pk_action_n == 2 && strcmp(g_pk_action_id, "save1") == 0,
          "a plain verb must fire on A, got '%s' (%d)", g_pk_action_id, g_pk_action_n);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "a plain verb must close the list");
    CHECK(!API()->is_modified(c, "import"), "a picker is never modified as a value");
    CHECK(!API()->needs_restart(c), "a picker never asks for a restart");
    g_pk_visit_n = 0; g_pk_visit_saw_picker = 0;
    API()->for_each_value(c, pk_visit_cb, NULL);
    CHECK(g_pk_visit_n == 1 && !g_pk_visit_saw_picker,
          "for_each_value must skip a picker (visited=%d)", g_pk_visit_n);

    /* Pointer: a tap anywhere on the row opens the list; a tap on a disabled verb is inert;
     * a tap on an enabled verb fires it. */
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    const velum_zone_t *rowz = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(rowz != NULL, "the picker row must have a row zone");
    if (rowz) {
        pt_click(c, rowz->x + rowz->w * 0.2f, rowz->y + rowz->h * 0.5f);
        CHECK(c->overlay == VELUM_OVERLAY_LIST,
              "a tap on the picker row must open its list");
    }
    advance_ms(c, 500); render_null(c, 1920, 1080);
    const velum_zone_t *zdis = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 1);
    CHECK(zdis != NULL, "the disabled verb must keep its zone");
    if (zdis) {
        pt_click(c, zone_cx(zdis), zone_cy(zdis));
        CHECK(c->overlay == VELUM_OVERLAY_LIST && c->overlay_sel == 0,
              "a tap on a disabled verb must not move the selection or fire");
    }
    const velum_zone_t *z0 = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 0);
    if (z0) {
        pt_click(c, zone_cx(z0), zone_cy(z0));
        CHECK(g_pk_action_n == 3 && strcmp(g_pk_action_id, "save1") == 0,
              "a tap on an enabled verb must fire it, got '%s' (%d)",
              g_pk_action_id, g_pk_action_n);
        CHECK(c->overlay == VELUM_OVERLAY_NONE, "a tapped verb must close the list");
    }

    /* The host can still grey out one verb by its id, like a strip button. */
    API()->set_item_state(c, "save1", 1, NULL);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST && c->overlay_sel == 2,
          "set_item_state must disable a picker verb (overlay=%d sel=%d)",
          c->overlay, c->overlay_sel);
    pad(c, VELUM_BTN_B); pad(c, 0);

    API()->set_on_change(c, NULL);
    API()->destroy(c);
}

static void test_gamepad_type_keeps_semantics(void) {
    const velum_gamepad_type_t types[3] = { VELUM_GAMEPAD_GENERIC, VELUM_GAMEPAD_PLAYSTATION,
                                            VELUM_GAMEPAD_SWITCH };
    for (int k = 0; k < 3; ++k) {
        g_actions = 0;
        velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
        API()->set_schema(c, &g_schema);
        API()->set_gamepad_type(c, types[k]);
        API()->open(c, g_now);
        advance_ms(c, 600);
        render_null(c, 1920, 1080);

        int32_t before = c->items[0].value.i;
        pad(c, VELUM_BTN_RIGHT);
        pad(c, 0);
        CHECK(c->items[0].value.i == !before,
              "type %d must not change the SWITCH toggle result", (int)types[k]);

        /* Row "resetall" lives on page 1, row 1; its A opens a confirm modal. */
        pad(c, VELUM_BTN_R1); pad(c, 0);
        pad(c, VELUM_BTN_DOWN); pad(c, 0);
        pad(c, VELUM_BTN_A); pad(c, 0);
        CHECK(c->overlay == 2, "type %d must not change ROW A semantics, overlay=%d",
              (int)types[k], c->overlay);
        API()->destroy(c);
    }
}

/* Static headings and notes take vertical space and draw, but they are not focus stops: Down
 * steps over them, they register no zone, and the focus pill measures their height exactly. */
static void test_static_items_and_focus(void) {
    static velum_item_t it[6];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    static_item(&it[0], "sec_a", "Section A", NULL, VELUM_STATIC_SECTION);
    static_item(&it[1], "note_a", "Setup note", "Some body text.", VELUM_STATIC_NOTE);
    item(&it[2], "s0", "First switch", VELUM_ITEM_SWITCH);
    static_item(&it[3], "sec_b", "Section B", NULL, VELUM_STATIC_SECTION);
    static_item(&it[4], "note_b", "Careful", "Warn body.", VELUM_STATIC_NOTE_WARN);
    item(&it[5], "s1", "Second switch", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Static";
    pg[0].items = it; pg[0].item_count = 6;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "s0") == 0,
          "focus must start on the first focusable row, got %s", f && f->id ? f->id : "(none)");
    CHECK(velum_page_visible_focusable(c, 0) == 2,
          "only the two switches may be focus stops, got %d",
          velum_page_visible_focusable(c, 0));

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "s1") == 0,
          "Down must skip the heading and the warn note, got %s", f && f->id ? f->id : "(none)");
    pad(c, VELUM_BTN_UP); pad(c, 0);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "s0") == 0,
          "Up must skip them in reverse, got %s", f && f->id ? f->id : "(none)");

    CHECK(count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW) == 2,
          "static items must register no ROW zone, found %d",
          count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW));

    /* The pill is positioned in page coordinates, so the two blocks above s0 shift it down by
     * exactly their measured height plus one gap each. */
    float y_dp = 0.0f, h_dp = 0.0f;
    CHECK(velum_focus_rect_dp(c, &y_dp, &h_dp), "the focused row must have a rect");
    float expect_y = 0.0f;
    for (int i = 0; i < 2; ++i)
        expect_y += velum_item_h_dp(c, &c->items[i], c->last_content_w, c->ui_scale) +
                    c->theme.row_gap;
    CHECK(y_dp > 0.0f, "a heading and a note above the row must push the pill down, got %.2f",
          (double)y_dp);
    CHECK(fabsf(y_dp - expect_y) < 0.5f,
          "the pill must sit under the static blocks: %.2f vs %.2f", (double)y_dp,
          (double)expect_y);
    CHECK(fabsf(h_dp - velum_row_h_dp(&c->theme, &c->items[2])) < 0.5f,
          "the pill height must be the row height, not a note's, got %.2f", (double)h_dp);

    /* The heading text is drawn as a caption; the note body is wrapped, not ellipsised. */
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Section A", 2) != NULL, "a section heading must be drawn");
    CHECK(find_text_cmd(c, "Careful", 2) != NULL, "a warn note heading must be drawn");

    /* Neither tip form may paint a band behind itself: a full-width tint reads as a selected
     * row, and at linear alpha it lands as a muddy block. The bar and the heading carry the
     * tone instead, so no wide rect may use the warn colour as a fill anywhere on the page. */
    {
        int32_t wide_warn_bands = 0;
        for (int32_t i = 0; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind != VELUM_CMD_RECT) continue;
            if (k->w < 10.0f * c->ui_scale) continue;
            if (color_is(k->fill, c->theme.warn)) ++wide_warn_bands;
        }
        CHECK(wide_warn_bands == 0,
              "a warn tip must not paint a background band, found %d", wide_warn_bands);
        /* The bar itself survives: a 2.5 dp `warn` rule is the whole signal. */
        int32_t bars = 0;
        for (int32_t i = 0; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind != VELUM_CMD_RECT) continue;
            if (k->w <= 3.0f * c->ui_scale + 0.5f && color_is(k->fill, c->theme.warn)) ++bars;
        }
        CHECK(bars >= 1, "the warn tip must keep its left bar, found %d", bars);
    }
    API()->destroy(c);

    /* A summary is one metadata line: a label and a state pill on the right, never a focus
     * stop, never a hit zone. Its pill is state, so it only appears while the badge is set. */
    static velum_item_t sit[3];
    static velum_page_t spg[1];
    static velum_schema_t ssc;
    static_item(&sit[0], "sum", "hyrule.txt", NULL, VELUM_STATIC_SUMMARY);
    sit[0].right_badge = "0 / 6 active";
    static_item(&sit[1], "sum_plain", "no badge here", NULL, VELUM_STATIC_SUMMARY);
    item(&sit[2], "sum_row", "Real row", VELUM_ITEM_SWITCH);

    memset(spg, 0, sizeof spg);
    spg[0].struct_size = (uint32_t)sizeof spg[0];
    spg[0].id = "s"; spg[0].title = "Summary";
    spg[0].items = sit; spg[0].item_count = 3;
    memset(&ssc, 0, sizeof ssc);
    ssc.struct_size = (uint32_t)sizeof ssc;
    ssc.game_title = "G"; ssc.pages = spg; ssc.page_count = 1;

    velum_context_t *sc2 = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(sc2, &ssc);
    API()->open(sc2, g_now);
    advance_ms(sc2, 700);
    render_null(sc2, 1920, 1080);
    CHECK(velum_page_visible_focusable(sc2, 0) == 1,
          "a summary must not be a focus stop, got %d",
          velum_page_visible_focusable(sc2, 0));
    CHECK(count_zones(sc2, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW) == 1,
          "a summary must register no ROW zone, found %d",
          count_zones(sc2, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW));
    CHECK(find_text_cmd(sc2, "hyrule.txt", 2) != NULL, "the summary label must be drawn");
    CHECK(find_text_cmd(sc2, "0 / 6 active", 2) != NULL, "the summary badge must be drawn");
    CHECK(find_text_cmd(sc2, "no badge here", 2) != NULL,
          "a summary without a badge must still draw its label");
    /* The band is exactly one section tall, whatever the text. */
    float sum_dp = velum_item_h_dp(sc2, &sc2->items[0], sc2->last_content_w, sc2->ui_scale);
    CHECK(fabsf(sum_dp - sc2->theme.section_h) < 0.01f,
          "a summary must take one section band, got %.2f", (double)sum_dp);
    API()->destroy(sc2);
    /* A tall page: the heading block above the focused row is revealed with it, not scrolled
     * half out of view. */
    static velum_item_t tall[12];
    static velum_page_t tpage[1];
    static velum_schema_t tsc;
    static char tall_ids[8][16];
    memset(tall, 0, sizeof tall);
    static_item(&tall[0], "tsec_a", "Working", NULL, VELUM_STATIC_SECTION);
    static_item(&tall[1], "tnote_a", "How it works", "These rows are padding.", VELUM_STATIC_NOTE);
    item(&tall[2], "t0", "Row zero", VELUM_ITEM_SWITCH);
    for (int i = 3; i < 9; ++i) {
        snprintf(tall_ids[i - 3], sizeof tall_ids[i - 3], "f%d", i);
        item(&tall[i], tall_ids[i - 3], "Filler", VELUM_ITEM_SWITCH);
    }
    tall[2].subtitle = "with a second line";
    static_item(&tall[9], "tsec_b", "Tuning", NULL, VELUM_STATIC_SECTION);
    static_item(&tall[10], "tnote_b", "One-shot", "Read this before enabling.", VELUM_STATIC_NOTE_WARN);
    item(&tall[11], "t1", "Last row", VELUM_ITEM_SWITCH);

    memset(tpage, 0, sizeof tpage);
    tpage[0].struct_size = (uint32_t)sizeof tpage[0];
    tpage[0].id = "t"; tpage[0].title = "Tall";
    tpage[0].items = tall; tpage[0].item_count = 12;
    memset(&tsc, 0, sizeof tsc);
    tsc.struct_size = (uint32_t)sizeof tsc;
    tsc.game_title = "G"; tsc.pages = tpage; tsc.page_count = 1;

    velum_context_t *tc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(tc, &tsc);
    API()->open(tc, g_now);
    advance_ms(tc, 700);
    render_null(tc, 1920, 1080);
    CHECK(tc->page_total_h > tc->page_view_h,
          "the tall page must overflow for the reveal to matter (%.0f vs %.0f)",
          (double)tc->page_total_h, (double)tc->page_view_h);

    /* Walk to the last row so the heading block above it must come into view with it. The
     * scroll target is only computed by a layout, so render once before letting it settle. */
    for (int i = 0; i < 10; ++i) { pad(tc, VELUM_BTN_DOWN); pad(tc, 0); }
    render_null(tc, 1920, 1080);
    advance_ms(tc, 900);
    render_null(tc, 1920, 1080);
    const velum_item_t *tf = velum_focused_item(tc);
    CHECK(tf && tf->id && strcmp(tf->id, "t1") == 0,
          "focus must reach the last row, got %s", tf && tf->id ? tf->id : "(none)");

    /* Page-space y of the second heading: everything above it, measured the same way. */
    float sec_y = 0.0f;
    for (int i = 0; i < 9; ++i)
        sec_y += velum_item_h_dp(tc, &tc->items[i], tc->last_content_w, tc->ui_scale) +
                 tc->theme.row_gap;
    sec_y *= tc->ui_scale;
    float top = sec_y - tc->scroll.x;
    CHECK(top >= -0.5f && top < tc->page_view_h,
          "the heading above the focused row must be revealed with it: top=%.1f view=%.1f",
          (double)top, (double)tc->page_view_h);
    API()->destroy(tc);
}

/* L2/R2 jump between sections, or by one viewport on a flat page that overflows. On a flat page
 * that fits, the old meaning survives: a focused PAGED_LIST still steps. */
static void test_section_and_page_jump(void) {
    static velum_item_t it[9];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    static_item(&it[0], "h1", "One", NULL, VELUM_STATIC_SECTION);
    item(&it[1], "a0", "A zero", VELUM_ITEM_SWITCH);
    item(&it[2], "a1", "A one", VELUM_ITEM_SWITCH);
    static_item(&it[3], "h2", "Two", NULL, VELUM_STATIC_SECTION);
    item(&it[4], "b0", "B zero", VELUM_ITEM_SWITCH);
    item(&it[5], "b1", "B one", VELUM_ITEM_SWITCH);
    static_item(&it[6], "h3", "Three", NULL, VELUM_STATIC_SECTION);
    item(&it[7], "c0", "C zero", VELUM_ITEM_SWITCH);
    item(&it[8], "c1", "C one", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Sections";
    pg[0].items = it; pg[0].item_count = 9;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    CHECK(velum_page_has_sections(c, 0), "the fixture must report two inner sections");
    CHECK(c->item == 0, "focus starts at the top, got %d", c->item);

    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 2, "R2 must jump to the first row of section Two, got %d", c->item);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 4, "R2 must jump to the first row of section Three, got %d", c->item);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 5, "past the last section R2 must land on the last row, got %d", c->item);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 5, "a further R2 must clamp, not wrap, got %d", c->item);

    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 4, "L2 must return to the last section's first row, got %d", c->item);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 2, "L2 must return to section Two, got %d", c->item);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 0, "L2 must return to the top, got %d", c->item);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 0, "a further L2 must clamp at the top, got %d", c->item);
    API()->destroy(c);

    /* Flat page, no headings: the jump becomes one viewport of rows. */
    static velum_item_t flat[20];
    static velum_page_t fpage[1];
    static velum_schema_t fsc;
    static char fids[20][16];
    for (int i = 0; i < 20; ++i) {
        snprintf(fids[i], sizeof fids[i], "r%d", i);
        item(&flat[i], fids[i], "Flat row", VELUM_ITEM_SWITCH);
    }
    memset(fpage, 0, sizeof fpage);
    fpage[0].struct_size = (uint32_t)sizeof fpage[0];
    fpage[0].id = "f"; fpage[0].title = "Flat";
    fpage[0].items = flat; fpage[0].item_count = 20;
    memset(&fsc, 0, sizeof fsc);
    fsc.struct_size = (uint32_t)sizeof fsc;
    fsc.game_title = "G"; fsc.pages = fpage; fsc.page_count = 1;

    velum_context_t *fc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(fc, &fsc);
    API()->open(fc, g_now);
    advance_ms(fc, 700);
    render_null(fc, 1920, 1080);
    CHECK(!velum_page_has_sections(fc, 0), "the flat page must report no sections");
    CHECK(fc->page_total_h > fc->page_view_h, "the flat page must overflow");

    pad(fc, VELUM_BTN_R2); pad(fc, 0);
    CHECK(fc->item > 1 && fc->item < 19,
          "R2 on an overflowing flat page must stride by a viewport, got %d", fc->item);
    int32_t after = fc->item;
    pad(fc, VELUM_BTN_L2); pad(fc, 0);
    CHECK(fc->item == 0, "L2 must stride back to the top, got %d (from %d)", fc->item, after);
    pad(fc, VELUM_BTN_L2); pad(fc, 0);
    CHECK(fc->item == 0, "L2 must clamp at the top, got %d", fc->item);
    API()->destroy(fc);

    /* A flat page that fits keeps the PAGED_LIST meaning of the shoulder keys. */
    velum_context_t *pc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(pc, &g_schema);
    API()->open(pc, g_now);
    advance_ms(pc, 700);
    render_null(pc, 1920, 1080);
    pad(pc, VELUM_BTN_R1); pad(pc, 0);
    render_null(pc, 1920, 1080);
    const velum_item_t *pf = velum_focused_item(pc);
    CHECK(pf && pf->kind == VELUM_ITEM_PAGED_LIST,
          "the fixture must focus the paged list on its second page");
    int32_t v0 = pf ? pf->value.i : -1;
    pad(pc, VELUM_BTN_R2); pad(pc, 0);
    pf = velum_focused_item(pc);
    CHECK(pf && pf->value.i == v0 + 1,
          "on a fitting flat page R2 must still step the paged list (was %d, now %d)",
          v0, pf ? pf->value.i : -999);
    API()->destroy(pc);
}

static void test_action_bar(void) {
    static velum_item_t it[2];
    static velum_action_btn_t btns[4];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(btns, 0, sizeof btns);
    for (int i = 0; i < 4; ++i) btns[i].struct_size = (uint32_t)sizeof btns[i];
    btns[0].id = "reimport";   btns[0].label = "Re-import";
    btns[1].id = "disable";    btns[1].label = "Disable All";
    btns[2].id = "clear";      btns[2].label = "Clear";
    btns[2].destructive = 1;
    btns[2].confirm_title = "Clear all cheats?";
    btns[2].confirm_body = "The imported file will be removed.";
    btns[3].id = "spare";      btns[3].label = "Spare";
    btns[3].disabled = 1;

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "toolbar"; it[0].label = "Toolbar";
    it[0].kind = VELUM_ITEM_ACTION_BAR; it[0].is_static = 0;
    it[0].actions = btns; it[0].action_count = 4;
    item(&it[1], "row", "A plain row", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Bar";
    pg[0].items = it; pg[0].item_count = 2;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    /* The action callback is a config field, so this fixture builds its own context: the test
     * has to see which button id fired. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = ab_action_cb;
    velum_context_t *c = API()->create(&cfg);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    API()->set_on_change(c, ab_change_cb);
    g_ab_action_n = 0;
    g_ab_change_n = 0;
    advance_ms(c, 700);    render_null(c, 1920, 1080);

    /* One focus stop, and it is the strip. */
    CHECK(velum_page_visible_focusable(c, 0) == 2,
          "the strip and the switch must be the only stops, got %d",
          velum_page_visible_focusable(c, 0));
    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "toolbar") == 0, "focus must start on the strip");
    CHECK(c->items[0].value.i == 0, "the cursor must start on the first enabled button, got %d",
          c->items[0].value.i);

    /* One button zone per button, even the disabled one, so the row has no dead holes. */
    int32_t zn = 0;
    for (int32_t i = 0; i < c->zone_n; ++i)
        if (c->zones[i].surface == VELUM_SURFACE_ROOT &&
            c->zones[i].part == VELUM_ZONE_ACTION_BTN) ++zn;
    CHECK(zn == 4, "the strip must expose one zone per button, found %d", zn);

    /* Every button is drawn, and the row ring is suppressed in favour of the strip's own
     * emphasis inside the buttons. */
    CHECK(find_text_cmd(c, "Re-import", 2) != NULL, "the first button must be drawn");
    CHECK(find_text_cmd(c, "Clear", 2) != NULL, "the destructive button must be drawn");
    const velum_zone_t *z0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 0);
    const velum_zone_t *z3 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 3);
    CHECK(z0 && z3, "the first and last buttons must have zones");
    if (z0 && z3) {
        CHECK(fabsf(z0->w - z3->w) < 0.5f,
              "the buttons must be equal width (%.1f vs %.1f)", (double)z0->w, (double)z3->w);
        CHECK(z3->x > z0->x, "the last button must sit to the right of the first");
        float span = z0->w * 4.0f + c->theme.button_gap * c->ui_scale * 3.0f;
        CHECK(fabsf(z3->x + z3->w - (z0->x + span)) < 1.0f,
              "the four cells and their gutters must fill one content column");
    }

    /* Right steps, skipping the disabled fourth button and clamping at the last enabled one. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "Right must move to the second button, got %d",
          c->items[0].value.i);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 2, "Right must move to the destructive button, got %d",
          c->items[0].value.i);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 2,
          "Right must skip the disabled button and clamp at it, got %d", c->items[0].value.i);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "Left must step back, got %d", c->items[0].value.i);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "Left must clamp at the first button, got %d",
          c->items[0].value.i);
    CHECK(g_ab_change_n == 0, "moving inside a strip must never call on_change, got %d",
          g_ab_change_n);
    CHECK(g_ab_action_n == 0, "moving inside a strip must never fire an action, got %d",
          g_ab_action_n);

    /* A fires the selected button with its own id, and the menu stays open. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_ab_action_n == 1, "A must fire the selected button, got %d", g_ab_action_n);
    CHECK(strcmp(g_ab_action_id, "reimport") == 0,
          "the action must report the button id, got %s", g_ab_action_id);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "an unconfirmed button must not open or close anything");
    CHECK(g_ab_change_n == 0, "firing a button must never call on_change");

    /* A destructive button asks first, and the safe default is Cancel. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 2, "the destructive button must be selected");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM,
          "a button with a confirm_title must open the confirmation, overlay=%d", c->overlay);
    CHECK(c->overlay_sel == 0, "a destructive confirm must open on Cancel, got %d",
          c->overlay_sel);
    CHECK(c->overlay_action_idx == 2,
          "the confirmation must remember which button it belongs to, got %d",
          c->overlay_action_idx);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Clear all cheats?", 0) != NULL,
          "the confirmation must use the button's own title");
    CHECK(find_text_cmd(c, "The imported file will be removed.", 2) != NULL,
          "the confirmation must use the button's own body");

    /* Cancel: nothing fires. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_ab_action_n == 1, "Cancel must not fire the action, got %d", g_ab_action_n);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Cancel must close the confirmation");
    advance_ms(c, 900);

    /* Confirm: it fires with the button's id. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "A must reopen the confirmation");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_sel == 1, "Right must move to Confirm");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_ab_action_n == 2, "Confirm must fire once, got %d", g_ab_action_n);
    CHECK(strcmp(g_ab_action_id, "clear") == 0,
          "a strip confirmation must report the button id, got %s", g_ab_action_id);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "Confirm must close the modal and keep the menu open");
    advance_ms(c, 900);

    /* The host can grey out one verb by its own id, and a selection may not sit on it. */
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "the first button must be selected");
    API()->set_item_state(c, "reimport", 1, NULL);
    CHECK(c->items[0].actions[0].disabled == 1, "the button must be disabled by its own id");
    CHECK(c->items[0].value.i == 1,
          "a selection must move off a newly disabled button, got %d", c->items[0].value.i);
    CHECK(c->items[0].disabled == 0, "disabling a button must not disable the whole strip");
    API()->set_item_state(c, "reimport", 0, NULL);
    CHECK(c->items[0].actions[0].disabled == 0, "the button must re-enable");
    CHECK(API()->get_value(c, "toolbar", NULL) == 1,
          "the strip must still be findable by its item id");

    /* A pointer tap selects on DOWN and fires on UP; a disabled button does neither. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zb0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 0);
    CHECK(zb0 != NULL, "the first button must still have a zone");
    if (zb0) pt_click(c, zone_cx(zb0), zone_cy(zb0));
    CHECK(g_ab_action_n == 3, "a pointer tap must fire the button, got %d", g_ab_action_n);
    CHECK(strcmp(g_ab_action_id, "reimport") == 0,
          "a pointer tap must report the tapped id, got %s", g_ab_action_id);

    API()->set_item_state(c, "spare", 0, NULL);
    API()->set_item_state(c, "spare", 1, NULL);
    render_null(c, 1920, 1080);
    const velum_zone_t *zb3 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 3);
    CHECK(zb3 != NULL, "a disabled button keeps its zone");
    if (zb3) pt_click(c, zone_cx(zb3), zone_cy(zb3));
    CHECK(g_ab_action_n == 3, "a disabled button must not fire, got %d", g_ab_action_n);
    CHECK(g_ab_change_n == 0, "no path through a strip may call on_change, got %d",
          g_ab_change_n);

    /* X has nothing to reset on a strip, and Y does nothing without a detail text. */
    API()->set_on_change(c, NULL);
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "X must not reset a strip cursor, got %d",
          c->items[0].value.i);
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Y on a strip without details must do nothing");
    API()->destroy(c);
}

/* The rail action is chrome, not a schema item: a top-level action after the last row in the
 * focus order, whose destructive confirmation reports its id through on_action. It must not
 * disturb the rows, and clearing it must remove the extra focus stop. */
static void test_rail_action(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_CARD_CENTER);
    API()->set_schema(c, &g_schema);
    velum_rail_action_t ra;
    VELUM_INIT_STRUCT(&ra);
    ra.id = "quit"; ra.label = "Quit Game";
    ra.confirm_title = "Quit the game?"; ra.confirm_body = "Unsaved progress is lost.";
    ra.destructive = 1; ra.icon = VELUM_RAIL_ICON_POWER;
    API()->set_rail_action(c, &ra);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Quit Game", 1) != NULL,
          "the card rail action row always names the action");

    int32_t n = velum_page_visible_focusable(c, (uint32_t)c->page);
    CHECK(n > 0, "the fixture page must have rows");
    c->item = n - 1;
    int32_t page_at_rail = c->page;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    advance_ms(c, 300);
    CHECK(c->rail_focus == 1, "Down past the last row must reach the rail action");
    CHECK(c->page == page_at_rail,
          "focusing the rail action must not change the active page");
    render_null(c, 1920, 1080);
    const velum_zone_t *zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, 0);
    CHECK(zr != NULL, "the rail action must register a hit zone");
    CHECK(find_text_cmd(c, "Quit Game", 1) != NULL,
          "the focused rail action row keeps its label");
    CHECK(find_text_cmd(c, "A  Quit Game", 2) != NULL,
          "the hint bar must name the focused rail action");
    CHECK(find_text_cmd(c, "A  Select", 2) == NULL,
          "the select hint must yield to the rail action");

    /* Up returns to the last row, Down comes back; A opens on Cancel (destructive). */
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(c->rail_focus == 0 && c->item == n - 1, "Up must return to the last row");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->rail_focus == 1, "Down must return to the rail action");
    int before = g_actions;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "A on the rail action must open the confirmation");
    CHECK(c->overlay_sel == 0, "a destructive confirmation must open on Cancel");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Confirm must close the modal");
    CHECK(g_actions == before + 1, "Confirm must fire exactly one action, got %d", g_actions - before);
    CHECK(c->rail_focus == 1, "focus must stay on the rail action after its confirmation");
    advance_ms(c, 300);

    /* Pointer: the same confirmation, and Cancel fires nothing. */
    render_null(c, 1920, 1080);
    zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, 0);
    before = g_actions;
    if (zr) pt_click(c, zone_cx(zr), zone_cy(zr));
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "a tap on the rail action must open the confirmation");
    render_null(c, 1920, 1080);
    const velum_zone_t *z0 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 0);
    if (z0) pt_click(c, zone_cx(z0), zone_cy(z0));
    CHECK(c->overlay == VELUM_OVERLAY_NONE && g_actions == before, "Cancel must not fire the action");
    advance_ms(c, 300);

    /* A pointer tap on a row takes focus off the rail action: both input paths must leave the
     * same focus behind, and the row it lands on is the row it focuses. */
    CHECK(c->rail_focus == 1, "the rail action still holds focus before the row tap");
    c->item = 0;
    render_null(c, 1920, 1080);
    const velum_zone_t *rowz = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 2, 0);
    CHECK(rowz != NULL, "the fixture must register the FPS row");
    if (rowz) pt_click(c, zone_cx(rowz), zone_cy(rowz));
    CHECK(c->rail_focus == 0 && c->item == 1,
          "a tap on a row must take focus off the rail action");
    advance_ms(c, 200);

    /* Left/Right on a top-level action are inert: it has no second level to step into. */
    c->item = n - 1;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->rail_focus == 1, "Down must reach the rail action again");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->rail_focus == 1, "Right must be a no-op on the rail action");

    /* Shoulders leave the rail action and switch category: the active page and the focus are
     * separate, so focus returns to the new page's first row instead of staying on the action. */
    int32_t page_before = c->page;
    pad(c, VELUM_BTN_L1); pad(c, 0);
    CHECK(c->rail_focus == 0, "L1 must take focus off the rail action");
    CHECK(c->page != page_before, "L1 must switch category");
    CHECK(c->item == 0, "L1 must put focus on the new page's first row");
    advance_ms(c, 200);
    pad(c, VELUM_BTN_R1); pad(c, 0);
    CHECK(c->rail_focus == 0 && c->page == page_before && c->item == 0,
          "R1 must return to the previous category with focus in the rows");
    advance_ms(c, 200);

    /* Tapping the button itself opens its confirmation without moving the row focus: the zone
     * is not a row and reports no focus target. */
    c->item = 1;
    render_null(c, 1920, 1080);
    zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, 0);
    if (zr) pt_click(c, zone_cx(zr), zone_cy(zr));
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "tapping the rail action must open its confirmation");
    CHECK(c->item == 1, "tapping the rail action must not move the row focus");
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && c->item == 1,
          "cancelling the rail confirmation must leave the row focus alone");
    advance_ms(c, 300);

    /* The drawer clamps the drawn circle to keep its gutters; the tap target must still keep the
     * platform minimum in both axes. */
    velum_context_t *d = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(d, &g_schema);
    API()->set_rail_action(d, &ra);
    API()->open(d, g_now);
    advance_ms(d, 400);
    render_null(d, 1920, 1080);
    const velum_zone_t *zd = find_zone(d, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, 0);
    float touch = 44.0f * (d->ui_scale > 0.0f ? d->ui_scale : 1.0f);
    CHECK(zd != NULL && zd->w >= touch && zd->h >= touch,
          "the rail action's tap target must keep the touch minimum (got %.2f x %.2f, need %.2f)",
          zd ? zd->w : 0.0f, zd ? zd->h : 0.0f, touch);
    API()->destroy(d);

    /* Clearing it removes the last stop and returns focus to the rows. */
    API()->set_rail_action(c, NULL);
    CHECK(c->rail_focus == 0, "a cleared rail action must drop its focus");
    render_null(c, 1920, 1080);
    CHECK(find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, 0) == NULL,
          "a cleared rail action must register no zone");
    c->item = n - 1;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->rail_focus == 0 && c->item == n - 1, "without an action, Down stays on the last row");
    API()->destroy(c);
}

/* The left stick is navigation, not a second input path: it presses and releases the same four
 * direction bits the D-pad does, so every rule below is a rule about those bits. The test sticks
 * to the thresholds and the dominance rule, because those are the only decisions the fold makes. */
static void pad_stick(velum_context_t *c, uint32_t buttons, float lx, float ly) {
    velum_gamepad_t p;
    VELUM_INIT_STRUCT(&p);
    p.buttons = buttons;
    p.lx = lx;
    p.ly = ly;
    API()->submit_gamepad(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
}

static void test_left_stick_navigation(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    set_i(c, "sr", 1);              /* reveals `sharp`, so page 0 holds four rows */
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(velum_page_visible_focusable(c, 0) == 4, "the fixture must offer four rows");

    /* Inside the deadzone nothing is pressed at all: no step, and no direction reported. */
    pad_stick(c, 0, 0.0f, 0.40f);
    CHECK(c->item == 0, "a stick inside the deadzone must not move focus, got %d", c->item);
    CHECK(c->stick_dir == 0, "a stick inside the deadzone must report no direction");

    /* Past the enter threshold the dominant axis becomes one press of that direction. */
    pad_stick(c, 0, 0.0f, 0.70f);
    CHECK(c->item == 1, "a stick held down must step once, got %d", c->item);
    CHECK(c->stick_dir == VELUM_BTN_DOWN, "the fold must report Down");

    /* Hysteresis: between the two thresholds the direction stays held, so it neither releases
     * and re-presses (a second step) nor drops the repeat. */
    pad_stick(c, 0, 0.0f, 0.45f);
    CHECK(c->item == 1, "a held stick between the thresholds must not step again, got %d", c->item);
    CHECK(c->stick_dir == VELUM_BTN_DOWN, "a held stick must keep its direction below 0.55");

    pad_stick(c, 0, 0.0f, 0.20f);
    CHECK(c->stick_dir == 0, "a stick past the release threshold must report no direction");

    /* The dominant axis wins even when both are far past the threshold. */
    pad_stick(c, 0, 0.40f, 0.75f);
    CHECK(c->stick_dir == VELUM_BTN_DOWN, "the larger axis must win a diagonal push");
    CHECK(c->item == 2, "a diagonal push must step down once, got %d", c->item);
    pad_stick(c, 0, 0.0f, 0.0f);
    CHECK(c->stick_dir == 0, "a centred stick must release");

    /* Up returns, and then a right-dominant diagonal steps the focused slider. */
    pad_stick(c, 0, 0.0f, -0.70f);
    CHECK(c->item == 1 && c->stick_dir == VELUM_BTN_UP, "Up must step back to row 1, got %d",
          c->item);
    pad_stick(c, 0, 0.0f, 0.0f);

    velum_value_t v;
    memset(&v, 0, sizeof v);
    CHECK(API()->get_value(c, "sharp", &v) && v.f == 60.0f, "the slider starts at 60");
    pad_stick(c, 0, 0.80f, 0.30f);
    CHECK(c->stick_dir == VELUM_BTN_RIGHT, "a right-dominant diagonal must report Right");
    CHECK(API()->get_value(c, "sharp", &v) && v.f == 65.0f,
          "a stick step must move the value like a D-pad press, got %.1f", v.f);
    pad_stick(c, 0, 0.0f, 0.0f);

    /* Holding the stick repeats on the D-pad's own clock: one press on entry, then the 320 ms
     * delay and the accelerated steps, with no new press in between. */
    pad_stick(c, 0, 0.0f, 0.80f);
    CHECK(c->item == 2, "the entry press must move one row, got %d", c->item);
    for (int i = 0; i < 10; ++i) {
        g_now += 50000000ll;
        pad_stick(c, 0, 0.0f, 0.80f);
    }
    CHECK(c->item >= 3, "a held stick must repeat past its single entry step, got %d", c->item);
    pad_stick(c, 0, 0.0f, 0.0f);

    /* The controller test reads the stick as a value: the surface must see it raw and the fold
     * must stay out of the way, or the display would contradict what the player is doing. */
    const int32_t item_before = c->item;
    API()->open_gamepad_test(c, g_now);
    advance_ms(c, 400);
    CHECK(c->overlay == VELUM_OVERLAY_PADTEST, "the test surface must be open");
    pad_stick(c, 0, 0.0f, 0.85f);
    CHECK(c->padtest.live.ly > 0.8f, "the surface must receive the raw stick, got %.2f",
          c->padtest.live.ly);
    CHECK(c->stick_dir == 0, "the stick must not navigate the controller test");
    CHECK(c->item == item_before, "nothing behind the test surface may move");
    API()->destroy(c);

    /* A host that binds the left stick to something else opts out and keeps it untouched. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    cfg.disable_stick_nav = 1;
    velum_context_t *o = API()->create(&cfg);
    if (o) {
        API()->set_schema(o, &g_schema);
        API()->open(o, g_now);
        advance_ms(o, 600);
        render_null(o, 1920, 1080);
        pad_stick(o, 0, 0.0f, 0.85f);
        CHECK(o->item == 0, "disable_stick_nav must leave focus alone, got %d", o->item);
        CHECK(o->stick_dir == 0, "disable_stick_nav must never fold the stick");
        API()->destroy(o);
    } else {
        CHECK(0, "create with disable_stick_nav");
    }
}

void run_suite_input(void) {
    test_lifecycle();
    test_focus_and_visibility();
    test_reset_and_restart();
    test_key_release_drain();
    test_pointer_root();
    test_pointer_label_inert();
    test_pointer_cursor();
    test_pointer_tap_after_scroll();
    test_pointer_overlay_pager();
    test_select_stepper();
    test_picker();
    test_gamepad_type_keeps_semantics();
    test_static_items_and_focus();
    test_section_and_page_jump();
    test_action_bar();
    test_rail_action();
    test_left_stick_navigation();
}
