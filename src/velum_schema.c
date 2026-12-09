/* Schema ownership: cloning the host's descriptors, releasing them, the two incremental update
 * calls that edit a live schema in place, and the language packs that resolve its content
 * strings per locale.
 *
 * Every string a host hands over is copied, because the host owns its memory and may free it the
 * moment set_schema returns. Every public descriptor is copied through velum_copy_struct, so a
 * host built against an older header passes a shorter struct and its appended fields read as
 * "not provided" instead of as garbage past its own end.
 *
 * For every translatable string the context keeps the source (the lookup key and the fallback)
 * and the display copy for the active language, so set_locale re-resolves in place without
 * asking the host for the schema again.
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
            free((void *)it->actions[k].subtitle);
        }
        free((void *)it->actions);
    }
    if (it->options) {
        for (uint32_t k = 0; k < it->option_count; ++k) free((void *)it->options[k]);
        free((void *)it->options);
    }
    if (it->option_subtitles) {
        for (uint32_t k = 0; k < it->option_count; ++k)
            free((void *)it->option_subtitles[k]);
        free((void *)it->option_subtitles);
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
 * from an older header reads its appended fields as zero rather than past its own end. Every
 * translatable string is copied twice: the untranslated source into `src` (the lookup key and
 * the fallback) and the display copy, resolved through the active language pack, onto the item. */
static int32_t item_clone(velum_context_t *c, velum_item_t *di, const void *si_raw,
                          velum_item_src_t *src) {
    memset(src, 0, sizeof *src);
    velum_copy_struct(di, sizeof *di, si_raw, elem_declared(si_raw));
    di->struct_size = (uint32_t)sizeof *di;
    di->id = velum_dup_str(di->id);
    di->right_badge = velum_dup_str(di->right_badge);
    di->visible_if_id = velum_dup_str(di->visible_if_id);
    di->value_format = velum_dup_str(di->value_format);
#define CLONE_TR(field)                                                                \
    do {                                                                               \
        src->field = velum_dup_str(di->field);                                         \
        di->field = velum_tr_dup(c, src->field);                                       \
    } while (0)
    CLONE_TR(label);
    CLONE_TR(subtitle);
    CLONE_TR(confirm_title);
    CLONE_TR(confirm_body);
    CLONE_TR(detail_text);
#undef CLONE_TR
    if (di->options && di->option_count) {
        uint32_t option_count = di->option_count;
        const char *const *option_host = di->options;
        const char **opts = (const char **)calloc(option_count, sizeof *opts);
        src->options = (char **)calloc(option_count, sizeof *src->options);
        if (opts && src->options) {
            for (uint32_t o = 0; o < option_count; ++o) {
                src->options[o] = velum_dup_str(option_host[o]);
                opts[o] = velum_tr_dup(c, src->options[o]);
            }
            src->option_count = option_count;
            di->options = opts;
        } else {
            free(opts);
            free(src->options);
            src->options = NULL;
            src->option_count = 0;
            di->options = NULL;
            di->option_count = 0;
        }
    } else {
        di->options = NULL;
        di->option_count = 0;
    }
    if (di->options && di->option_count && di->option_subtitles) {
        uint32_t n = di->option_count;
        const char *const *sub_host = di->option_subtitles;
        const char **subs = (const char **)calloc(n, sizeof *subs);
        src->option_subtitles = (char **)calloc(n, sizeof *src->option_subtitles);
        if (subs && src->option_subtitles) {
            for (uint32_t o = 0; o < n; ++o) {
                src->option_subtitles[o] = velum_dup_str(sub_host[o]);
                subs[o] = velum_tr_dup(c, src->option_subtitles[o]);
            }
            di->option_subtitles = subs;
        } else {
            free(subs);
            free(src->option_subtitles);
            src->option_subtitles = NULL;
            di->option_subtitles = NULL;
        }
    } else {
        di->option_subtitles = NULL;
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
        const uint8_t *raw = (const uint8_t *)di->actions;
        size_t stride = velum_elem_stride(raw, sizeof(velum_action_btn_t));
        velum_action_btn_t *btns = (velum_action_btn_t *)calloc(n, sizeof *btns);
        src->actions = (velum_btn_src_t *)calloc(n, sizeof *src->actions);
        if (btns && src->actions) {
            for (uint32_t b = 0; b < n; ++b) {
                /* The array is strided by its first button's declared struct_size, so a host may
                 * append fields to a button without upgrading the whole array. Each button is
                 * then sanitised individually, because each one declares its own size. */
                velum_copy_struct(&btns[b], sizeof btns[b], raw + (size_t)b * stride,
                                  elem_declared(raw + (size_t)b * stride));
                btns[b].struct_size = (uint32_t)sizeof btns[b];
                btns[b].id = velum_dup_str(btns[b].id);
                src->actions[b].label = velum_dup_str(btns[b].label);
                btns[b].label = velum_tr_dup(c, src->actions[b].label);
                src->actions[b].confirm_title = velum_dup_str(btns[b].confirm_title);
                btns[b].confirm_title = velum_tr_dup(c, src->actions[b].confirm_title);
                src->actions[b].confirm_body = velum_dup_str(btns[b].confirm_body);
                btns[b].confirm_body = velum_tr_dup(c, src->actions[b].confirm_body);
                src->actions[b].subtitle = velum_dup_str(btns[b].subtitle);
                btns[b].subtitle = velum_tr_dup(c, src->actions[b].subtitle);
            }
            src->action_count = n;
            di->actions = btns;
            di->action_count = n;
        } else {
            free(btns);
            free(src->actions);
            src->actions = NULL;
            src->action_count = 0;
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

/* Releases one item's untranslated source strings. */
static void item_src_free(velum_item_src_t *s) {
    if (!s) return;
    free(s->label);
    free(s->subtitle);
    free(s->confirm_title);
    free(s->confirm_body);
    free(s->detail_text);
    if (s->options) {
        for (uint32_t i = 0; i < s->option_count; ++i) free(s->options[i]);
        free(s->options);
    }
    if (s->option_subtitles) {
        for (uint32_t i = 0; i < s->option_count; ++i) free(s->option_subtitles[i]);
        free(s->option_subtitles);
    }
    if (s->actions) {
        for (uint32_t i = 0; i < s->action_count; ++i) {
            free(s->actions[i].label);
            free(s->actions[i].confirm_title);
            free(s->actions[i].confirm_body);
            free(s->actions[i].subtitle);
        }
        free(s->actions);
    }
    memset(s, 0, sizeof *s);
}

void velum_schema_free(velum_context_t *c) {
    free(c->item_springs);
    c->item_springs = NULL;
    if (c->items) {
        for (uint32_t i = 0; i < c->item_total; ++i) item_free_fields(&c->items[i]);
        free(c->items);
        c->items = NULL;
    }
    if (c->item_src) {
        for (uint32_t i = 0; i < c->item_total; ++i) item_src_free(&c->item_src[i]);
        free(c->item_src);
        c->item_src = NULL;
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
    if (c->page_src) {
        for (uint32_t p = 0; p < c->page_count; ++p) free(c->page_src[p].title);
        free(c->page_src);
        c->page_src = NULL;
    }
    free(c->src_title);
    free(c->src_subtitle);
    c->src_title = c->src_subtitle = NULL;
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
static void page_clone(velum_context_t *c, velum_page_t *dst, const void *src_raw,
                       const uint8_t **out_raw_items, velum_page_src_t *src_out) {
    velum_copy_struct(dst, sizeof *dst, src_raw, elem_declared(src_raw));
    dst->struct_size = (uint32_t)sizeof *dst;
    dst->id = velum_dup_str(dst->id);
    src_out->title = velum_dup_str(dst->title);
    dst->title = velum_tr_dup(c, src_out->title);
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
    free(c->src_title); free(c->src_subtitle);
    c->src_title = velum_dup_str(s.game_title);
    c->src_subtitle = velum_dup_str(s.subtitle);
    c->title = velum_tr_dup(c, c->src_title);
    c->subtitle = velum_tr_dup(c, c->src_subtitle);

    /* The page array is strided by the first page's own struct_size, and each page is cloned
     * through velum_copy_struct, so both an older shorter descriptor and a newer longer one are
     * read correctly. Counting therefore happens on the sanitised copies, not on the raw array. */
    uint32_t page_count = s.pages ? s.page_count : 0;
    size_t page_stride = (s.pages && page_count) ? velum_elem_stride(s.pages, sizeof(velum_page_t))
                                                 : sizeof(velum_page_t);
    c->page_count = page_count;
    c->pages = (velum_page_t *)calloc(page_count ? page_count : 1, sizeof *c->pages);
    c->page_src = (velum_page_src_t *)calloc(page_count ? page_count : 1, sizeof *c->page_src);
    /* Each page's raw item array, captured while the page is cloned: the clone never retains it. */
    const uint8_t **raw_items = (const uint8_t **)calloc(page_count ? page_count : 1,
                                                        sizeof *raw_items);
    if (!c->pages || !c->page_src || !raw_items) {
        free(raw_items);
        c->page_count = 0;
        free(c->title); free(c->subtitle);
        c->title = c->subtitle = NULL;
        velum_schema_free(c);
        if (keep) { for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id); free(keep); }
        return;
    }

    uint32_t total = 0;
    for (uint32_t p = 0; p < page_count; ++p) {
        page_clone(c, &c->pages[p], (const uint8_t *)s.pages + (size_t)p * page_stride,
                   &raw_items[p], &c->page_src[p]);
        total += c->pages[p].item_count;
    }

    c->item_total = total;
    c->items = (velum_item_t *)calloc(total ? total : 1, sizeof *c->items);
    c->item_src = (velum_item_src_t *)calloc(total ? total : 1, sizeof *c->item_src);
    c->item_springs = (velum_spring_t *)calloc(total ? total : 1, sizeof *c->item_springs);
    c->item_hidden = (uint8_t *)calloc(total ? total : 1, sizeof *c->item_hidden);
    if (!c->items || !c->item_src || !c->item_springs || !c->item_hidden) {
        free(raw_items);
        free(c->title); free(c->subtitle);
        c->title = c->subtitle = NULL;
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
            item_clone(c, &c->items[k], raw_items[p] + (size_t)i * item_stride, &c->item_src[k]);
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
    velum_item_src_t *srcs =
        (velum_item_src_t *)calloc(new_total ? new_total : 1, sizeof *srcs);
    velum_spring_t *springs =
        (velum_spring_t *)calloc(new_total ? new_total : 1, sizeof *springs);
    /* Hidden flags are per session, not per page content: a replacement page shows its new rows,
     * and only the pages that actually survived carry their flags across. */
    uint8_t *hidden = (uint8_t *)calloc(new_total ? new_total : 1, sizeof *hidden);
    velum_value_t *snap = NULL;
    if (c->snapshot_valid)
        snap = (velum_value_t *)calloc(new_total ? new_total : 1, sizeof *snap);
    if (!items || !srcs || !springs || !hidden || (c->snapshot_valid && !snap)) {
        free(items); free(srcs); free(springs); free(hidden); free(snap); free(keep_id);
        return;
    }

    /* Prefix: pages before this one, untouched. */
    for (uint32_t i = 0; i < old_first; ++i) {
        items[i] = c->items[i];
        srcs[i] = c->item_src[i];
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
        item_clone(c, &items[d], (const uint8_t *)page.items + (size_t)i * item_stride, &srcs[d]);
        velum_spring_init_unit(&springs[d], c->theme.omega_widget, c->theme.zeta_widget,
                               velum_item_spring_target(&items[d]));
        /* A page swap is not a user edit: the new rows start unmodified. */
        if (snap) snap[d] = items[d].value;
    }
    /* Suffix: pages after this one, shifted by delta. */
    for (uint32_t i = old_first + old_count; i < c->item_total; ++i) {
        uint32_t d = (uint32_t)((int32_t)i + delta);
        items[d] = c->items[i];
        srcs[d] = c->item_src[i];
        springs[d] = c->item_springs[i];
        if (snap) snap[d] = c->snapshot[i];
        if (c->item_hidden) hidden[d] = c->item_hidden[i];
    }

    /* Release only the slice that was actually replaced. */
    for (uint32_t i = 0; i < old_count; ++i) {
        item_free_fields(&c->items[old_first + i]);
        item_src_free(&c->item_src[old_first + i]);
    }
    free(c->items);
    free(c->item_src);
    free(c->item_springs);
    free(c->snapshot);
    free(c->item_hidden);
    c->items = items;
    c->item_src = srcs;
    c->item_springs = springs;
    c->snapshot = snap;
    c->item_hidden = hidden;
    if (!snap) c->snapshot_valid = 0;
    c->item_total = new_total;

    if (page.title) {
        free((void *)c->pages[target_p].title);
        free(c->page_src[target_p].title);
        c->page_src[target_p].title = velum_dup_str(page.title);
        c->pages[target_p].title = velum_tr_dup(c, c->page_src[target_p].title);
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


/* ---------------------------------------------------------------------------------------------
 * Language packs
 *
 * A pack maps the schema's own source strings to one language; the menu keeps both copies, so
 * selecting a locale re-resolves every display string in place. Nothing here parses a file or
 * reads host state: the host loads its own data and hands over plain tables. Adding a language
 * is therefore data, never a branch in a feature.
 * ------------------------------------------------------------------------------------------- */

static void lang_pack_free(velum_lang_pack_t *p) {
    if (!p) return;
    free(p->locale);
    if (p->pairs) {
        for (uint32_t i = 0; i < p->pair_count; ++i) {
            free((void *)p->pairs[i].source);
            free((void *)p->pairs[i].localized);
        }
        free(p->pairs);
    }
    velum_strings_free(&p->strings);
    memset(p, 0, sizeof *p);
}

/* Replace one display string from its source. A failed allocation keeps the previous string. */
static void replace_tr(velum_context_t *c, const char **dst, const char *source) {
    char *next = velum_tr_dup(c, source);
    if (!next && source) return;
    free((void *)*dst);
    *dst = next;
}

static void item_resolve(velum_context_t *c, velum_item_t *it, const velum_item_src_t *s) {
    replace_tr(c, &it->label, s->label);
    replace_tr(c, &it->subtitle, s->subtitle);
    replace_tr(c, &it->confirm_title, s->confirm_title);
    replace_tr(c, &it->confirm_body, s->confirm_body);
    replace_tr(c, &it->detail_text, s->detail_text);
    if (it->options && s->options) {
        char **opts = (char **)it->options;   /* owned by the item */
        for (uint32_t i = 0; i < s->option_count && i < it->option_count; ++i)
            replace_tr(c, (const char **)&opts[i], s->options[i]);
    }
    if (it->option_subtitles && s->option_subtitles) {
        char **subs = (char **)it->option_subtitles;   /* owned by the item */
        for (uint32_t i = 0; i < s->option_count && i < it->option_count; ++i)
            replace_tr(c, (const char **)&subs[i], s->option_subtitles[i]);
    }
    if (it->actions && s->actions) {
        velum_action_btn_t *btns = (velum_action_btn_t *)it->actions;   /* owned by the item */
        for (uint32_t i = 0; i < s->action_count && i < it->action_count; ++i) {
            replace_tr(c, &btns[i].label, s->actions[i].label);
            replace_tr(c, &btns[i].confirm_title, s->actions[i].confirm_title);
            replace_tr(c, &btns[i].confirm_body, s->actions[i].confirm_body);
            replace_tr(c, &btns[i].subtitle, s->actions[i].subtitle);
        }
    }
}

/* The primary subtag, lowercased: "zh-Hant" -> "zh", "KO-kr" -> "ko". */
static void primary_subtag(const char *tag, char out[16]) {
    size_t n = 0;
    out[0] = '\0';
    if (!tag) return;
    while (tag[n] && tag[n] != '-' && tag[n] != '_' && n < 15) {
        char ch = tag[n];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        out[n] = ch;
        ++n;
    }
    out[n] = '\0';
}

/* A pack's locale selects a runtime tag when the primary subtags agree. Chinese is the one
 * family where the script is the language: "zh-TW" must never pick a Simplified pack. */
static int32_t lang_matches(const char *pack_locale, const char *tag) {
    char a[16], b[16];
    primary_subtag(pack_locale, a);
    primary_subtag(tag, b);
    if (!a[0] || strcmp(a, b) != 0) return 0;
    if (strcmp(a, "zh") == 0) {
        velum_chrome_lang_t la = velum_parse_lang(pack_locale);
        velum_chrome_lang_t lb = velum_parse_lang(tag);
        int32_t a_cjk = (la == VELUM_LANG_ZH_HANS || la == VELUM_LANG_ZH_HANT);
        int32_t b_cjk = (lb == VELUM_LANG_ZH_HANS || lb == VELUM_LANG_ZH_HANT);
        if (a_cjk && b_cjk && la != lb) return 0;
    }
    return 1;
}

static const char *lang_lookup(const velum_context_t *c, const char *source) {
    if (!c || c->active_lang < 0 || !source) return NULL;
    const velum_lang_pack_t *p = &c->langs[c->active_lang];
    for (uint32_t i = 0; i < p->pair_count; ++i) {
        const velum_translation_t *tr = &p->pairs[i];
        if (tr->source && strcmp(tr->source, source) == 0)
            return (tr->localized && *tr->localized) ? tr->localized : NULL;
    }
    return NULL;
}

char *velum_tr_dup(velum_context_t *c, const char *source) {
    if (!source) return NULL;
    const char *tr = lang_lookup(c, source);
    return velum_dup_str(tr ? tr : source);
}

static int32_t lang_find(const velum_context_t *c) {
    if (!c->locale || !*c->locale) return -1;
    for (uint32_t i = 0; i < c->lang_count; ++i)
        if (lang_matches(c->langs[i].locale, c->locale)) return (int32_t)i;
    return -1;
}

/* Re-match the current locale and apply both halves of the language live: content through the
 * pack's pairs, chrome through its strings. Page, focus, values, scroll and an open overlay are
 * untouched; only text widths change, so the pill is re-measured on the next frame. */
void velum_language_select(velum_context_t *c) {
    if (!c) return;
    c->active_lang = lang_find(c);
    velum_strings_free(&c->lang_strings);
    if (c->active_lang >= 0 && c->langs[c->active_lang].strings.struct_size)
        velum_strings_dup(&c->lang_strings, &c->langs[c->active_lang].strings);

    for (uint32_t i = 0; i < c->item_total; ++i)
        item_resolve(c, &c->items[i], &c->item_src[i]);
    for (uint32_t p = 0; p < c->page_count; ++p)
        replace_tr(c, &c->pages[p].title, c->page_src[p].title);
    replace_tr(c, (const char **)&c->title, c->src_title);
    replace_tr(c, (const char **)&c->subtitle, c->src_subtitle);
    if (c->rail_set) {
        replace_tr(c, (const char **)&c->rail_label, c->rail_src_label);
        replace_tr(c, (const char **)&c->rail_confirm_title, c->rail_src_confirm_title);
        replace_tr(c, (const char **)&c->rail_confirm_body, c->rail_src_confirm_body);
    }

    /* A row-opened reading pane is a copy of that row's own text: refresh it in place so a
     * language switch never leaves one surface in the old language. A host-opened pane has no
     * source row and is left alone (its text belongs to the host). */
    if (c->overlay == VELUM_OVERLAY_INFO && c->info.from_row) {
        const velum_item_t *fit = velum_focused_item(c);
        if (fit && fit->detail_text && *fit->detail_text) {
            const char *title = (fit->label && *fit->label) ? fit->label
                                                            : velum_str(c, VELUM_STR_SETTINGS);
            char *nt = velum_dup_str(title);
            char *nb = velum_dup_str(fit->detail_text);
            if (nt && nb) {
                free(c->info.title);
                free(c->info.body);
                c->info.title = nt;
                c->info.body = nb;
            } else {
                free(nt);
                free(nb);
            }
        }
    }

    c->focus_valid = 0;
    velum_sync_focus_spring(c, 1);
    velum_row_ticker_reset(c);
    c->chrome_dirty = 1;
}

/* Replace the registered packs. Every string is copied; a pack without a locale or a pair
 * without a source is dropped (a pack is data, and data can be wrong). */
void velum_languages_set(velum_context_t *c, const velum_language_t *languages, uint32_t count) {
    if (!c) return;
    for (uint32_t i = 0; i < c->lang_count; ++i) lang_pack_free(&c->langs[i]);
    free(c->langs);
    c->langs = NULL;
    c->lang_count = 0;

    if (languages && count) {
        size_t stride = velum_elem_stride(languages, sizeof(velum_language_t));
        velum_lang_pack_t *packs = (velum_lang_pack_t *)calloc(count, sizeof *packs);
        uint32_t kept = 0;
        if (packs) {
            for (uint32_t i = 0; i < count; ++i) {
                const uint8_t *raw = (const uint8_t *)languages + (size_t)i * stride;
                velum_language_t d;
                velum_copy_struct(&d, sizeof d, raw, elem_declared(raw));
                if (!d.locale || !*d.locale) {
                    velum_log(c, VELUM_LOG_WARN,
                              "set_languages: pack %u has no locale, dropped", (unsigned)i);
                    continue;
                }
                velum_lang_pack_t *p = &packs[kept];
                p->locale = velum_dup_str(d.locale);
                if (!p->locale) continue;
                if (d.pairs && d.pair_count) {
                    size_t pstride = velum_elem_stride(d.pairs, sizeof(velum_translation_t));
                    p->pairs = (velum_translation_t *)calloc(d.pair_count, sizeof *p->pairs);
                    if (p->pairs) {
                        uint32_t kept_pairs = 0;
                        for (uint32_t j = 0; j < d.pair_count; ++j) {
                            const uint8_t *praw = (const uint8_t *)d.pairs + (size_t)j * pstride;
                            velum_translation_t t;
                            velum_copy_struct(&t, sizeof t, praw, elem_declared(praw));
                            if (!t.source || !*t.source) continue;
                            velum_translation_t *slot = &p->pairs[kept_pairs];
                            slot->struct_size = (uint32_t)sizeof *slot;
                            slot->source = velum_dup_str(t.source);
                            slot->localized = (t.localized && *t.localized)
                                                  ? velum_dup_str(t.localized)
                                                  : NULL;
                            ++kept_pairs;
                        }
                        p->pair_count = kept_pairs;
                    }
                }
                if (d.strings) velum_strings_dup(&p->strings, d.strings);
                ++kept;
            }
            c->langs = packs;
            c->lang_count = kept;
        }
    }
    velum_language_select(c);
}

/* Drop every pack (the context is going away). */
void velum_languages_free(velum_context_t *c) {
    if (!c) return;
    for (uint32_t i = 0; i < c->lang_count; ++i) lang_pack_free(&c->langs[i]);
    free(c->langs);
    c->langs = NULL;
    c->lang_count = 0;
    c->active_lang = -1;
    velum_strings_free(&c->lang_strings);
}
