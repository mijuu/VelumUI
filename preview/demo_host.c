/* The previewer's host-side demo model. See demo_host.h for what this is and is not. */
#include "demo_host.h"

#include "scenarios.h"

#include <stdio.h>
#include <string.h>

static char g_badge[32];   /* the live "N of 6 active" badge, rebuilt on every change */

void velum_demo_refresh(velum_demo_t *d) {
    if (!d || !d->api || !d->ctx) return;
    int active = velum_scenario_cheats_active();
    snprintf(g_badge, sizeof g_badge, velum_scenario_zh ? "已启用 %d / %d" : "%d / %d active",
             active, VELUM_SCENARIO_CHEAT_TOTAL);
    /* The count belongs to the file, so it lives on the file's own line. */
    d->api->set_item_state(d->ctx, "c_file", -1, g_badge);
    /* Nothing to disable once every code is already off. */
    d->api->set_item_state(d->ctx, "c_disable_all", active == 0 ? 1 : 0, NULL);
}

void velum_demo_set_value(velum_demo_t *d, const char *id, int32_t value) {
    if (!d || !d->api || !d->ctx || !id) return;
    velum_value_t v;
    memset(&v, 0, sizeof v);
    v.i = value;
    d->api->set_value(d->ctx, id, &v);
}

/* A value the user changed in the library. The host owns what happens next: here it only keeps
 * the counts honest. A real host would write the flag into the game's memory. */
void velum_demo_on_change(void *user, const char *item_id, velum_value_t value) {
    velum_demo_t *d = (velum_demo_t *)user;
    if (!d || !d->ctx) return;
    /* The library reports; the host decides. Mirroring the value into the host's own model is
     * what a real host would do before writing it into the game. */
    if (item_id) {
        for (int i = 0; i < velum_scenario_cheat_count; ++i) {
            velum_item_t *it = &velum_scenario_cheat_items[i];
            if (it->id && !strcmp(it->id, item_id)) { it->value = value; break; }
        }
    }
    velum_demo_refresh(d);
}

/* Page-level actions. Each one is a `set_page`, so the other pages, their edited values and the
 * focus row all survive: importing a file is not a reason to throw the menu away. */
void velum_demo_on_action(void *user, const char *id) {
    velum_demo_t *d = (velum_demo_t *)user;
    if (!d || !d->api || !d->ctx || !id) return;
    const velum_api_t *api = d->api;
    velum_context_t *ui = d->ctx;
    if (!strcmp(id, "c_import") || !strcmp(id, "c_reimport")) {
        api->set_page(ui, "cheats", &velum_scenario_page_cheats_loaded);
        velum_demo_refresh(d);
        api->post_toast_ex(ui, velum_scenario_zh ? "已导入金手指文件：6 条" : "Cheat file imported: 6 codes",
                           VELUM_TOAST_ICON_SUCCESS, 3000);
    } else if (!strcmp(id, "c_disable_all")) {
        for (int i = 0; i < velum_scenario_cheat_count; ++i) {
            velum_item_t *it = &velum_scenario_cheat_items[i];
            if (it->is_static || it->kind != VELUM_ITEM_SWITCH) continue;
            it->value.i = 0;
            velum_demo_set_value(d, it->id, 0);
        }
        velum_demo_refresh(d);
        api->post_toast_ex(ui, velum_scenario_zh ? "已禁用全部金手指" : "All cheats disabled",
                           VELUM_TOAST_ICON_INFO, 2200);
    } else if (!strcmp(id, "c_clear")) {
        for (int i = 0; i < velum_scenario_cheat_count; ++i) {
            velum_item_t *it = &velum_scenario_cheat_items[i];
            if (it->is_static == 0 && it->kind == VELUM_ITEM_SWITCH) {
                it->value.i = 0;
                it->default_value.i = 0;
            }
        }
        api->set_page(ui, "cheats", &velum_scenario_page_cheats_empty);
        api->post_toast_ex(ui, velum_scenario_zh ? "已清除所有金手指" : "All cheats cleared",
                           VELUM_TOAST_ICON_WARN, 2600);
    } else if (!strcmp(id, "c_arrows")) {
        /* A one-shot code: it fires and switches itself back off. */
        velum_demo_set_value(d, "c_arrows", 0);
        api->post_toast_ex(ui, velum_scenario_zh ? "补满箭矢：已生效" : "Refill Arrows applied",
                           VELUM_TOAST_ICON_SUCCESS, 2200);
    }
}