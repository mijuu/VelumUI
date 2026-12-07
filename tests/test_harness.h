/* Shared fixtures for the headless logic tests.
 *
 * The suite is split by concern (motion, input, layout, surfaces, schema and ABI); everything
 * the suites have in common lives here: the check macro and its counters, the null renderer, the
 * schema every case builds on, the draw-list probes and the pointer/gamepad helpers. A fixture
 * used by exactly one suite stays static in that suite's file, so the dependency between suites
 * is visible in this header alone.
 *
 * No GPU, no window: every case here proves a rule about state, geometry or the key-release
 * handshake without a display. */
#ifndef VELUM_TEST_HARNESS_H
#define VELUM_TEST_HARNESS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/velum_internal.h"

/* The check counters are shared so one line at the end can report the whole run. */
extern int g_fail;
extern int g_checks;

#define CHECK(cond, ...) do { ++g_checks; if (!(cond)) { ++g_fail; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

extern int g_actions;
void on_action(void *user, const char *id);
const velum_api_t *API(void);
void render_null(velum_context_t *c, uint32_t w, uint32_t h);
const velum_zone_t *find_zone(const velum_context_t *c, int32_t surface, int32_t part, int32_t item, int32_t index);
velum_context_t *make_ctx(velum_layout_preset_t layout);
extern int64_t g_now;
void pad(velum_context_t *c, uint32_t buttons);
void advance_ms(velum_context_t *c, int ms);
extern const char *const k_options[];
extern const char *const k_fps[];
extern const char *const k_cheats[];
extern velum_item_t g_items[6];
extern velum_page_t g_pages[2];
extern velum_schema_t g_schema;
void item(velum_item_t *it, const char *id, const char *label, velum_item_kind_t kind);
void build_schema(void);
const velum_cmd_t *find_text_cmd(velum_context_t *c, const char *s, int32_t tier);
int32_t row_of_item(const velum_context_t *c, int32_t item_index);
int32_t collect_text_cmds(velum_context_t *c, const char *s, int32_t tier, const velum_cmd_t *out[], int32_t cap);
int32_t count_zones(const velum_context_t *c, int32_t surface, int32_t part);
void pt_event(velum_context_t *c, velum_pointer_kind_t kind, float x, float y, float dy);
void pt_click(velum_context_t *c, float x, float y);
float zone_cx(const velum_zone_t *z);
float zone_cy(const velum_zone_t *z);
int32_t color_is(velum_color_t a, velum_color_t b);
void stepper_geometry(const velum_context_t *c, int32_t item_index, float s, float *value_x, float *value_w);
velum_context_t *make_single_item_ctx(velum_item_t *items, uint32_t n, velum_page_t *page, velum_schema_t *schema, velum_layout_preset_t layout);
void set_i(velum_context_t *c, const char *id, int32_t v);
extern const char *const k_seg_long[];
void static_item(velum_item_t *it, const char *id, const char *label, const char *body, velum_static_style_t style);

/* Suite entry points, called once each in this order by test_main.c. */
void run_suite_motion(void);
void run_suite_input(void);
void run_suite_layout(void);
void run_suite_surfaces(void);
void run_suite_schema_abi(void);

#endif /* VELUM_TEST_HARNESS_H */
