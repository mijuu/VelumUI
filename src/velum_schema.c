/* Schema ownership: cloning the host's descriptors, releasing them, and the two incremental
 * update calls that edit a live schema in place.
 *
 * Every string a host hands over is copied, because the host owns its memory and may free it the
 * moment set_schema returns. Every public descriptor is copied through velum_copy_struct, so a
 * host built against an older header passes a shorter struct and its appended fields read as
 * "not provided" instead of as garbage past its own end.
 *
 * This file never draws, never measures and never touches focus springs: core does that, and the
 * two incremental calls reach it through velum_internal.h.
 */
#include "velum_internal.h"

#include <stdlib.h>
#include <string.h>

/* Release everything one item owns. The item struct itself stays put: it may live inside the
 * context's flat array, which the caller resizes separately. */
static void item_free_fields(velum_item_t *it) {
    free((void *)it->id);
    free((void *)it->label);
    free((void *)it->subtitle);
    free((void *)it->right_badge);
    free((void *)it->visible_if_id);
    free((void *)it->confirm_title);
    free((void *)it->confirm_body);
    free((void *)it->detail_text);
    free((void *)it->value_format);
    if (it->actions) {
        for (uint32_t k = 0; k < it->action_count; ++k) {
            free((void *)it->actions[k].id);
            free((void *)it->actions[k].label);
            free((void *)it->actions[k].confirm_title);
            free((void *)it->actions[k].confirm_body);
        }
        free((void *)it->actions);
    }
    if (it->options) {
        for (uint32_t k = 0; k < it->option_count; ++k) free((void *)it->options[k]);
        free((void *)it->options);
    }
    memset(it, 0, sizeof *it);
}

/* The struct_size a descriptor declares, read without assuming anything about its alignment. */
static uint32_t elem_declared(const void *p) {
    uint32_t declared = 0;
    if (p) memcpy(&declared, p, sizeof declared);
    return declared;
}

/* Deep copy one item from a host descriptor. `struct_size` is honoured, so a short descriptor
 * from an older header reads its appended fields as zero rather than past its own end. */
static int32_t item_clone(const velum_context_t *c, velum_item_t *di, const void *si_raw) {
    velum_copy_struct(di, sizeof *di, si_raw, elem_declared(si_raw));
    di->struct_size = (uint32_t)sizeof *di;
    di->id = velum_dup_str(di->id);
    di->label = velum_dup_str(di->label);
    di->subtitle = velum_dup_str(di->subtitle);
    di->right_badge = velum_dup_str(di->right_badge);
    di->visible_if_id = velum_dup_str(di->visible_if_id);
    di->confirm_title = velum_dup_str(di->confirm_title);
    di->confirm_body = velum_dup_str(di->confirm_body);
    di->detail_text = velum_dup_str(di->detail_text);
    di->value_format = velum_dup_str(di->value_format);
    if (di->options && di->option_count) {
        uint32_t option_count = di->option_count;
        const char *const *option_src = di->options;
        const char **opts = (const char **)calloc(option_count, sizeof *opts);
        if (opts) {
            for (uint32_t o = 0; o < option_count; ++o) opts[o] = velum_dup_str(option_src[o]);
        }
        di->options = opts;
    } else {
        di->options = NULL;
        di->option_count = 0;
    }
    if (di->actions && di->action_count) {
        uint32_t n = di->action_count;
        if (di->kind == VELUM_ITEM_ACTION_BAR && n > VELUM_ACTION_BAR_MAX) {
            /* A strip of five verbs has no honest layout, so the extra buttons are dropped
             * rather than squeezed: say so, because the host lost an action. A picker is paged,
             * so it keeps every button its host supplies. */
            velum_log(c, VELUM_LOG_WARN,
                      "item '%s': action_count %u exceeds the %d-button limit; the rest are "
                      "dropped",
                      (di->id && *di->id) ? di->id : "(no id)", (unsigned)di->action_count,
                      (int)VELUM_ACTION_BAR_MAX);
            n = VELUM_ACTION_BAR_MAX;
        }
        const uint8_t *src = (const uint8_t *)di->actions;
        size_t stride = velum_elem_stride(src, sizeof(velum_action_btn_t));
        velum_action_btn_t *btns = (velum_action_btn_t *)calloc(n, sizeof *btns);
        if (btns) {
            for (uint32_t b = 0; b < n; ++b) {
                /* The array is strided by its first button's declared struct_size, so a host may
                 * append fields to a button without upgrading the whole array. Each button is
                 * then sanitised individually, because each one declares its own size. */
                velum_copy_struct(&btns[b], sizeof btns[b], src + (size_t)b * stride,
                                  elem_declared(src + (size_t)b * stride));
                btns[b].struct_size = (uint32_t)sizeof btns[b];
                btns[b].id = velum_dup_str(btns[b].id);
                btns[b].label = velum_dup_str(btns[b].label);
                btns[b].confirm_title = velum_dup_str(btns[b].confirm_title);
                btns[b].confirm_body = velum_dup_str(btns[b].confirm_body);
            }
            di->actions = btns;
            di->action_count = n;
        } else {
            di->actions = NULL;
            di->action_count = 0;
        }
        /* The strip's cursor must start on a button that can actually fire. A picker has no
         * cursor: its list opens on the first enabled option every time. */
        if (di->kind == VELUM_ITEM_ACTION_BAR && di->actions && di->action_count) {
            int32_t sel = di->value.i;
            if (sel < 0) sel = 0;
            if (sel >= (int32_t)di->action_count) sel = (int32_t)di->action_count - 1;
            if (di->actions[sel].disabled) {
                for (uint32_t b = 0; b < di->action_count; ++b) {
                    if (!di->actions[b].disabled) { sel = (int32_t)b; break; }
                }
            }
            di->value.i = sel;
        }
    } else {
        di->actions = NULL;
        di->action_count = 0;
    }
    return 1;
}

void velum_schema_free(velum_context_t *c) {
    free(c->item_springs);
    c->item_springs = NULL;
    if (c->items) {
        for (uint32_t i = 0; i < c->item_total; ++i) item_free_fields(&c->items[i]);
        free(c->items);
        c->items = NULL;
    }
    /* A page's id, title and rail glyph are owned copies made by schema_replace(). */
    if (c->pages) {
        for (uint32_t p = 0; p < c->page_count; ++p) {
            free((void *)c->pages[p].id);
            free((void *)c->pages[p].title);
            free((void *)c->pages[p].glyph);
        }
        free(c->pages);
    }
    c->pages = NULL;
    c->item_total = 0;
    c->page_count = 0;
    free(c->snapshot);
    c->snapshot = NULL;
    c->snapshot_valid = 0;
    free(c->item_hidden);
    c->item_hidden = NULL;
}

/* Copies one host page descriptor, reading only the bytes it declares, and reports the raw item
 * array it pointed at. The cloned page never keeps that pointer: the context's flat item array
 * owns the items, so `dst->items` is always NULL on return. A count without an array describes
 * nothing and is cleared. */
static void page_clone(velum_page_t *dst, const void *src_raw, const uint8_t **out_raw_items) {
    velum_copy_struct(dst, sizeof *dst, src_raw, elem_declared(src_raw));
    dst->struct_size = (uint32_t)sizeof *dst;
    dst->id = velum_dup_str(dst->id);
    dst->title = velum_dup_str(dst->title);
    dst->glyph = velum_dup_str(dst->glyph);
    if (!dst->items) dst->item_count = 0;
    if (out_raw_items) *out_raw_items = (const uint8_t *)dst->items;
    dst->items = NULL;   /* the flat item array owns the items */
}

/* Reports the schema mistakes that a host would otherwise only notice as "my menu looks wrong".
 * Runs only when a host asked for diagnostics, so a shipped build pays nothing for it, and it
 * never changes the schema: every case below is accepted and drawn, just reported.
 *
 * Findings are deliberately one line each and name the item id, because the host's own log is the
 * only place a developer will see them. */
static void schema_validate(const velum_context_t *c) {
    for (uint32_t i = 0; i < c->item_total; ++i) {
        const velum_item_t *it = &c->items[i];
        const char *id = (it->id && *it->id) ? it->id : "(no id)";

        if (it->kind == VELUM_ITEM_SLIDER) {
            if (it->max_f <= it->min_f)
                velum_log(c, VELUM_LOG_WARN,
                          "item '%s': slider max (%.3g) must be above min (%.3g)",
                          id, (double)it->max_f, (double)it->min_f);
            if (it->step_f < 0.0f)
                velum_log(c, VELUM_LOG_WARN, "item '%s': slider step is negative (%.3g)",
                          id, (double)it->step_f);
        }

        if (!it->is_static &&
            (it->kind == VELUM_ITEM_SEGMENTED || it->kind == VELUM_ITEM_DROPDOWN ||
             it->kind == VELUM_ITEM_PAGED_LIST) &&
            it->option_count == 0) {
            velum_log(c, VELUM_LOG_WARN, "item '%s': no options to choose from", id);
        }
        if (!it->is_static && it->kind == VELUM_ITEM_ACTION_BAR && it->action_count == 0)
            velum_log(c, VELUM_LOG_WARN, "item '%s': action bar has no buttons", id);
        if (!it->is_static && it->kind == VELUM_ITEM_PICKER && it->action_count == 0)
            velum_log(c, VELUM_LOG_WARN, "item '%s': picker has no verbs", id);

        /* A later item with the same id shadows the earlier one for set_value and for
         * visible_if_id, which is never what a host meant. */
        for (uint32_t j = i + 1; it->id && *it->id && j < c->item_total; ++j) {
            if (c->items[j].id && strcmp(c->items[j].id, it->id) == 0)
                velum_log(c, VELUM_LOG_WARN, "item '%s': duplicate id (also at row %u)",
                          it->id, (unsigned)j);
        }

        if (it->visible_if_id && *it->visible_if_id) {
            uint32_t k = 0;
            for (; k < c->item_total; ++k)
                if (c->items[k].id && strcmp(c->items[k].id, it->visible_if_id) == 0) break;
            if (k == c->item_total)
                velum_log(c, VELUM_LOG_WARN,
                          "item '%s': visible_if_id '%s' matches no item, so it never shows",
                          id, it->visible_if_id);
        }
    }

    /* A page whose every row is a heading or a note can be opened and never focused into: the
     * user sees a dead page and the back button is the only way out. */
    uint32_t first = 0;
    for (uint32_t p = 0; p < c->page_count; ++p) {
        uint32_t count = c->pages[p].item_count;
        uint32_t focusable = 0;
        for (uint32_t i = 0; i < count; ++i)
            if (!c->items[first + i].is_static) ++focusable;
        if (count > 0 && focusable == 0)
            velum_log(c, VELUM_LOG_WARN, "page '%s': every item is static, so nothing is focusable",
                      (c->pages[p].id && *c->pages[p].id) ? c->pages[p].id : "(no id)");
        first += count;
    }
}

static void schema_replace(velum_context_t *c, const velum_schema_t *s_raw) {
    /* Sanitised first: only the bytes the host declared are readable, so a host built against an
     * older header cannot be read past its own end. Everything below goes through this copy. */
    velum_schema_t s;
    if (s_raw) velum_copy_struct(&s, sizeof s, s_raw, elem_declared(s_raw));
    else memset(&s, 0, sizeof s);

    /* Switching the schema is also how a host changes language. Values the user already changed
     * must survive that, so capture them by id before the old items are released. */
    typedef struct { char *id; velum_value_t v; } keep_t;
    keep_t *keep = NULL;
    uint32_t keep_n = 0;
    if (c->item_total && s_raw) {
        keep = (keep_t *)calloc(c->item_total, sizeof *keep);
        if (keep) {
            for (uint32_t i = 0; i < c->item_total; ++i) {
                if (!c->items[i].id || !c->items[i].has_default) continue;
                if (memcmp(&c->items[i].value, &c->items[i].default_value,
                           sizeof(velum_value_t)) == 0) continue;
                keep[keep_n].id = velum_dup_str(c->items[i].id);
                if (!keep[keep_n].id) continue;
                keep[keep_n].v = c->items[i].value;
                ++keep_n;
            }
        }
    }

    velum_schema_free(c);
    if (!s_raw) {
        if (keep) { for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id); free(keep); }
        return;
    }

    free(c->title); free(c->subtitle);
    c->title = velum_dup_str(s.game_title);
    c->subtitle = velum_dup_str(s.subtitle);

    /* The page array is strided by the first page's own struct_size, and each page is cloned
     * through velum_copy_struct, so both an older shorter descriptor and a newer longer one are
     * read correctly. Counting therefore happens on the sanitised copies, not on the raw array. */
    uint32_t page_count = s.pages ? s.page_count : 0;
    size_t page_stride = (s.pages && page_count) ? velum_elem_stride(s.pages, sizeof(velum_page_t))
                                                 : sizeof(velum_page_t);
    c->page_count = page_count;
    c->pages = (velum_page_t *)calloc(page_count ? page_count : 1, sizeof *c->pages);
    /* Each page's raw item array, captured while the page is cloned: the clone never retains it. */
    const uint8_t **raw_items = (const uint8_t **)calloc(page_count ? page_count : 1,
                                                        sizeof *raw_items);
    if (!c->pages || !raw_items) {
        free(raw_items);
        c->page_count = 0;
        velum_schema_free(c);
        if (keep) { for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id); free(keep); }
        return;
    }

    uint32_t total = 0;
    for (uint32_t p = 0; p < page_count; ++p) {
        page_clone(&c->pages[p], (const uint8_t *)s.pages + (size_t)p * page_stride,
                   &raw_items[p]);
        total += c->pages[p].item_count;
    }

    c->item_total = total;
    c->items = (velum_item_t *)calloc(total ? total : 1, sizeof *c->items);
    c->item_springs = (velum_spring_t *)calloc(total ? total : 1, sizeof *c->item_springs);
    c->item_hidden = (uint8_t *)calloc(total ? total : 1, sizeof *c->item_hidden);
    if (!c->items || !c->item_springs || !c->item_hidden) {
        free(raw_items);
        velum_schema_free(c);
        if (keep) { for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id); free(keep); }
        return;
    }

    uint32_t k = 0;
    for (uint32_t p = 0; p < page_count; ++p) {
        uint32_t item_count = c->pages[p].item_count;
        size_t item_stride = (raw_items[p] && item_count)
                                 ? velum_elem_stride(raw_items[p], sizeof(velum_item_t))
                                 : sizeof(velum_item_t);
        for (uint32_t i = 0; i < item_count; ++i, ++k) {
            /* An item from an older header may end before the appended fields. Everything is
             * read back from the sanitised copy, so a short descriptor is never read past its
             * declared end, and the array is stepped by its own stride. */
            item_clone(c, &c->items[k], raw_items[p] + (size_t)i * item_stride);
        }
    }
    free(raw_items);
    velum_clamp_focus(c);
    if (c->cfg.on_log) schema_validate(c);
    if (c->state != VELUM_STATE_CLOSED) velum_snapshot_take(c);

    /* Re-apply every edited value onto the freshly built schema, matched by id. */
    for (uint32_t i = 0; i < keep_n && keep; ++i) {
        velum_item_t *dst = NULL;
        for (uint32_t j = 0; j < c->item_total; ++j) {
            if (c->items[j].id && strcmp(c->items[j].id, keep[i].id) == 0) { dst = &c->items[j]; break; }
        }
        if (dst && dst->has_default) dst->value = keep[i].v;
    }
    if (keep) {
        for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id);
        free(keep);
    }
    /* Widgets start at their own values: a schema swap is not an animation. The pill and the
     * page indicator are placed the same way, since the rows they referred to are gone. */
    for (uint32_t i = 0; i < c->item_total; ++i)
        velum_spring_init_unit(&c->item_springs[i], c->theme.omega_widget, c->theme.zeta_widget,
                               velum_item_spring_target(&c->items[i]));
    c->focus_valid = 0;
    velum_sync_focus_spring(c, 1);
    velum_spring_snap(&c->tab_anim, (float)c->page);
    velum_spring_snap(&c->page_anim, 1.0f);
    velum_spring_snap(&c->overlay_anim, 0.0f);
    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
    velum_spring_snap(&c->overlay_page_anim, 1.0f);
    c->overlay_closing = VELUM_OVERLAY_NONE;
    c->overlay_closing_item = -1;
    /* A new schema starts a fresh dwell; a stale overlay ticker cannot survive it. */
    velum_row_ticker_reset(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_padtest_reset(c);
    velum_info_free(c);
    velum_info_reset(c);
    velum_scroll_gesture_end(c);
    c->scroll_max = 0.0f;
    velum_press_clear(c);
}

void velum_set_schema(velum_context_t *c, const velum_schema_t *schema) {
    if (!c) return;
    schema_replace(c, schema);
}

/* The focus index of `id` among the page's visible focusable items, or -1. */
static int32_t page_focus_index_of(const velum_context_t *c, uint32_t page, const char *id) {
    if (!id) return -1;
    uint32_t first, count;
    velum_page_span(c, page, &first, &count);
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!velum_item_visible(c, it)) continue;
        if (it->is_static) continue;
        if (it->id && strcmp(it->id, id) == 0) return k;
        ++k;
    }
    return -1;
}

/* Replaces one page's items in place, keeping every other page, the focus row (matched by id,
 * so a re-import does not throw the user back to the top) and the scroll position. */
void velum_set_page(velum_context_t *c, const char *page_id, const velum_page_t *page_raw) {
    if (!c || !page_id || !page_raw || c->page_count == 0) return;
    int32_t target_p = -1;
    for (uint32_t p = 0; p < c->page_count; ++p) {
        if (c->pages[p].id && strcmp(c->pages[p].id, page_id) == 0) { target_p = (int32_t)p; break; }
    }
    if (target_p < 0) {
        velum_log(c, VELUM_LOG_WARN, "set_page: unknown page id '%s'", page_id);
        return;
    }

    /* Sanitised through the declared prefix, exactly as schema_replace does, so a page
     * descriptor from an older header never reads past its own end. */
    velum_page_t page;
    velum_copy_struct(&page, sizeof page, page_raw, elem_declared(page_raw));

    uint32_t old_first = 0, old_count = 0;
    velum_page_span(c, (uint32_t)target_p, &old_first, &old_count);
    uint32_t new_count = page.items ? page.item_count : 0;
    int32_t delta = (int32_t)new_count - (int32_t)old_count;
    uint32_t new_total = c->item_total - old_count + new_count;
    int32_t on_this_page = (c->page == target_p);

    /* Captured before the old slice is released: the strings it points at die with it. */
    char *keep_id = NULL;
    if (on_this_page) {
        const velum_item_t *f = velum_focused_item(c);
        if (f && f->id) keep_id = velum_dup_str(f->id);
    }

    velum_item_t *items = (velum_item_t *)calloc(new_total ? new_total : 1, sizeof *items);
    velum_spring_t *springs =
        (velum_spring_t *)calloc(new_total ? new_total : 1, sizeof *springs);
    /* Hidden flags are per session, not per page content: a replacement page shows its new rows,
     * and only the pages that actually survived carry their flags across. */
    uint8_t *hidden = (uint8_t *)calloc(new_total ? new_total : 1, sizeof *hidden);
    velum_value_t *snap = NULL;
    if (c->snapshot_valid)
        snap = (velum_value_t *)calloc(new_total ? new_total : 1, sizeof *snap);
    if (!items || !springs || !hidden || (c->snapshot_valid && !snap)) {
        free(items); free(springs); free(hidden); free(snap); free(keep_id);
        return;
    }

    /* Prefix: pages before this one, untouched. */
    for (uint32_t i = 0; i < old_first; ++i) {
        items[i] = c->items[i];
        springs[i] = c->item_springs[i];
        if (snap) snap[i] = c->snapshot[i];
        if (c->item_hidden) hidden[i] = c->item_hidden[i];
    }
    /* The replaced page: cloned from the host's descriptors, strided by the first one's own
     * struct_size so a host built against an older header is read correctly. */
    size_t item_stride = (page.items && new_count)
                             ? velum_elem_stride(page.items, sizeof(velum_item_t))
                             : sizeof(velum_item_t);
    for (uint32_t i = 0; i < new_count; ++i) {
        uint32_t d = old_first + i;
        memset(&items[d], 0, sizeof items[d]);
        item_clone(c, &items[d], (const uint8_t *)page.items + (size_t)i * item_stride);
        velum_spring_init_unit(&springs[d], c->theme.omega_widget, c->theme.zeta_widget,
                               velum_item_spring_target(&items[d]));
        /* A page swap is not a user edit: the new rows start unmodified. */
        if (snap) snap[d] = items[d].value;
    }
    /* Suffix: pages after this one, shifted by delta. */
    for (uint32_t i = old_first + old_count; i < c->item_total; ++i) {
        uint32_t d = (uint32_t)((int32_t)i + delta);
        items[d] = c->items[i];
        springs[d] = c->item_springs[i];
        if (snap) snap[d] = c->snapshot[i];
        if (c->item_hidden) hidden[d] = c->item_hidden[i];
    }

    /* Release only the slice that was actually replaced. */
    for (uint32_t i = 0; i < old_count; ++i) item_free_fields(&c->items[old_first + i]);
    free(c->items);
    free(c->item_springs);
    free(c->snapshot);
    free(c->item_hidden);
    c->items = items;
    c->item_springs = springs;
    c->snapshot = snap;
    c->item_hidden = hidden;
    if (!snap) c->snapshot_valid = 0;
    c->item_total = new_total;

    if (page.title) {
        free((void *)c->pages[target_p].title);
        c->pages[target_p].title = velum_dup_str(page.title);
    }
    if (page.glyph) {
        free((void *)c->pages[target_p].glyph);
        c->pages[target_p].glyph = velum_dup_str(page.glyph);
    }
    c->pages[target_p].item_count = new_count;

    /* A closing overlay may have been captured from an item that no longer exists. */
    if (c->overlay_closing_item >= 0) {
        if (c->overlay_closing_item >= (int32_t)old_first &&
            c->overlay_closing_item < (int32_t)(old_first + old_count)) {
            c->overlay_closing = VELUM_OVERLAY_NONE;
            c->overlay_closing_item = -1;
            c->overlay_closing_action_idx = -1;
        } else if (c->overlay_closing_item >= (int32_t)(old_first + old_count)) {
            c->overlay_closing_item += delta;
        }
    }

    if (on_this_page) {
        /* An option list or a confirm built from a replaced row is stale by construction. A
         * rail button's or the host's own confirmation is not: it belongs to no item on any page,
         * so replacing an unrelated page must leave it standing. */
        if (c->overlay == VELUM_OVERLAY_LIST ||
            (c->overlay == VELUM_OVERLAY_CONFIRM && !c->rail_confirm && !c->host_confirm)) {
            velum_overlay_close(c);
            c->overlay_closing = VELUM_OVERLAY_NONE;
            c->overlay_closing_item = -1;
            c->overlay_action_idx = -1;
            c->overlay_closing_action_idx = -1;
            c->info.from_row = 0;
        }
        int32_t kept = page_focus_index_of(c, (uint32_t)target_p, keep_id);
        if (kept >= 0) {
            c->item = kept;
        } else {
            c->item = 0;
            velum_clamp_focus(c);
            /* The focused row is gone: start the page from the top rather than from a scroll
             * offset that now belongs to different content. */
            c->scroll_target = 0.0f;
            velum_spring_snap(&c->scroll, 0.0f);
            velum_spring_snap(&c->page_anim, 0.0f);
            c->page_dir = 1;
            velum_spring_set(&c->page_anim, 1.0f);
        }
        c->focus_valid = 0;
        velum_sync_focus_spring(c, 1);
        velum_row_ticker_reset(c);
        velum_scroll_gesture_end(c);
        velum_press_clear(c);
    }
    free(keep_id);
    c->chrome_dirty = 1;
}

/* Cheap per-row state: a disabled flag and a short right-hand badge. Never moves focus. */
void velum_set_item_state(velum_context_t *c, const char *item_id, int32_t disabled,
                          const char *right_badge) {
    if (!c || !item_id) return;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) {
        /* A button id is not an item id: a strip or a picker is patched through its own
         * buttons, so the host can grey out one verb ("Disable all" with nothing enabled) without
         * rebuilding the page it is drawing. A badge belongs to the row, not to a button, so a
         * badge-only patch has nothing to look for here. */
        if (!*item_id) return;
        if (disabled >= 0) {
            for (uint32_t i = 0; i < c->item_total; ++i) {
                velum_item_t *bar = &c->items[i];
                if ((bar->kind != VELUM_ITEM_ACTION_BAR && bar->kind != VELUM_ITEM_PICKER) ||
                    !bar->actions)
                    continue;
                uint32_t n = bar->action_count;
                if (bar->kind == VELUM_ITEM_ACTION_BAR && n > VELUM_ACTION_BAR_MAX)
                    n = VELUM_ACTION_BAR_MAX;
                for (uint32_t b = 0; b < n; ++b) {
                    velum_action_btn_t *btn = (velum_action_btn_t *)&bar->actions[b];
                    if (!btn->id || strcmp(btn->id, item_id) != 0) continue;
                    int32_t d = disabled ? 1 : 0;
                    if (btn->disabled == d) return;
                    btn->disabled = d;
                    /* A strip's cursor may not sit on a button that can no longer fire; a picker has
                     * no cursor. */
                    if (d && bar->kind == VELUM_ITEM_ACTION_BAR && bar->value.i == (int32_t)b) {
                        int32_t next = velum_action_bar_next(bar, -1, 1, n);
                        if (next >= 0) bar->value.i = next;
                        velum_sync_item_spring(c, bar, 0);
                    }
                    c->chrome_dirty = 1;
                    return;
                }
            }
        }
        velum_log(c, VELUM_LOG_WARN, "set_item_state: unknown item id '%s'", item_id);
        return;
    }
    velum_item_t *it = (velum_item_t *)found;
    int32_t changed = 0;
    if (disabled >= 0) {
        int32_t d = disabled ? 1 : 0;
        if (it->disabled != d) { it->disabled = d; changed = 1; }
    }
    if (right_badge) {
        const char *cur = it->right_badge ? it->right_badge : "";
        if (strcmp(cur, right_badge) != 0) {
            char *copy = *right_badge ? velum_dup_str(right_badge) : NULL;
            if (copy || !*right_badge) {
                free((void *)it->right_badge);
                it->right_badge = copy;
                changed = 1;
            }
        }
    }
    if (!changed) return;
    /* Disabling the focused row does not move focus, but the pill and the ticker must agree. */
    if (it == velum_focused_item(c)) {
        velum_sync_focus_spring(c, 0);
        velum_row_ticker_reset(c);
    }
    c->chrome_dirty = 1;
}

/* Programmatic visibility: independent of `visible_if_id`, and preserved across set_page on
 * another page. Hiding is not removing: the value stays, so a row that comes back is where the
 * user left it. */
void velum_set_item_hidden(velum_context_t *c, const char *item_id, int32_t hidden) {
    if (!c || !item_id || !*item_id) return;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) {
        velum_log(c, VELUM_LOG_WARN, "set_item_hidden: unknown item id '%s'", item_id);
        return;
    }
    if (!c->item_hidden) return;
    uint32_t idx = (uint32_t)(found - c->items);
    uint8_t h = hidden ? 1u : 0u;
    if (c->item_hidden[idx] == h) return;

    int32_t was_focused = (found == velum_focused_item(c));
    c->item_hidden[idx] = h;

    /* An option list or a confirm whose row just vanished cannot be answered honestly, so it
     * closes. A rail or host confirmation belongs to no row and is unaffected. */
    if (h && (c->overlay == VELUM_OVERLAY_LIST ||
              (c->overlay == VELUM_OVERLAY_CONFIRM && !c->rail_confirm && !c->host_confirm)) &&
        c->overlay_closing_item == (int32_t)idx) {
        velum_overlay_close(c);
    }

    if (h) {
        velum_clamp_focus(c);
        if (was_focused) c->scroll_target = 0.0f;
    }
    /* Visibility changed the row list, so the pill and the ticker are re-derived either way. */
    c->focus_valid = 0;
    velum_sync_focus_spring(c, 1);
    velum_row_ticker_reset(c);
    c->chrome_dirty = 1;
}

