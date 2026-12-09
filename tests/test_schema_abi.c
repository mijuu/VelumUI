/* Schema and ABI: lifecycle, incremental updates and struct_size safety.
 *
 * Shared fixtures live in test_harness.h; anything used only here is static below. */

#include "test_harness.h"

#if !defined(_WIN32)
#include <dlfcn.h>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include <stdlib.h>
#include <string.h>

#include "../src/vk/velum_vk_abi.h"

/* The helper header is a host convenience, not part of the library, so the test proves it builds
 * and produces exactly the descriptors the hand-written path would. The loader half is opt-in. */
#define VELUM_ENABLE_LOADER
#include "../include/velum_helpers.h"

/* ------------------------------------------------------------------------------------------- */
/* The v1 layout lock: every public struct's field offsets and widths, checked by the compiler.
 *
 * "v1 is frozen and append-only" was a promise in prose until this block existed. A field
 * inserted in the middle, removed, reordered, or widened would pass every other test in this
 * file -- the library and the test would simply agree on the new, wrong layout -- while a host
 * built against the released header read every later field at the wrong offset. That is a
 * corrupted menu on someone else's machine, so it is a compile error here instead.
 *
 * Everything public is fixed-width (uint32_t/int32_t/float/enum) or a pointer, so the 64-bit
 * table below holds for macOS, Linux, Android and Windows x64 alike. The sizes are asserted as
 * a lower bound, not an equality: appending a field at the end is allowed and expected, and it
 * bumps no number in this block. Adding one is a deliberate act: add its offset assert here.
 * ------------------------------------------------------------------------------------------- */

/* An enum is how a host passes a mode; if an implementation made it 2 bytes, every
 * neighbouring field would move. int-sized is part of the ABI. */
_Static_assert(sizeof(velum_backend_t) == 4, "velum_backend_t must stay int-sized");
_Static_assert(sizeof(velum_theme_preset_t) == 4, "velum_theme_preset_t must stay int-sized");
_Static_assert(sizeof(velum_layout_preset_t) == 4, "velum_layout_preset_t must stay int-sized");
_Static_assert(sizeof(velum_font_style_t) == 4, "velum_font_style_t must stay int-sized");
_Static_assert(sizeof(velum_theme_flag_t) == 4, "velum_theme_flag_t must stay int-sized");
_Static_assert(sizeof(velum_item_kind_t) == 4, "velum_item_kind_t must stay int-sized");
_Static_assert(sizeof(velum_static_style_t) == 4, "velum_static_style_t must stay int-sized");
_Static_assert(sizeof(velum_apply_mode_t) == 4, "velum_apply_mode_t must stay int-sized");
_Static_assert(sizeof(velum_rail_icon_t) == 4, "velum_rail_icon_t must stay int-sized");
_Static_assert(sizeof(velum_gamepad_type_t) == 4, "velum_gamepad_type_t must stay int-sized");
_Static_assert(sizeof(velum_pointer_kind_t) == 4, "velum_pointer_kind_t must stay int-sized");
_Static_assert(sizeof(velum_sfx_t) == 4, "velum_sfx_t must stay int-sized");
_Static_assert(sizeof(velum_log_level_t) == 4, "velum_log_level_t must stay int-sized");
_Static_assert(sizeof(velum_lifecycle_t) == 4, "velum_lifecycle_t must stay int-sized");
_Static_assert(sizeof(velum_toast_icon_t) == 4, "velum_toast_icon_t must stay int-sized");
_Static_assert(sizeof(velum_toast_anchor_t) == 4, "velum_toast_anchor_t must stay int-sized");

#if UINTPTR_MAX == UINT64_MAX

/* Exactly what a 64-bit host compiles against. */

_Static_assert(offsetof(velum_color_t, r) == 0, "velum_color_t.r moved");
_Static_assert(sizeof(((const velum_color_t *)0)->r) == 4, "velum_color_t.r changed width");
_Static_assert(offsetof(velum_color_t, g) == 4, "velum_color_t.g moved");
_Static_assert(sizeof(((const velum_color_t *)0)->g) == 4, "velum_color_t.g changed width");
_Static_assert(offsetof(velum_color_t, b) == 8, "velum_color_t.b moved");
_Static_assert(sizeof(((const velum_color_t *)0)->b) == 4, "velum_color_t.b changed width");
_Static_assert(offsetof(velum_color_t, a) == 12, "velum_color_t.a moved");
_Static_assert(sizeof(((const velum_color_t *)0)->a) == 4, "velum_color_t.a changed width");

_Static_assert(offsetof(velum_value_t, i) == 0, "velum_value_t.i moved");
_Static_assert(sizeof(((const velum_value_t *)0)->i) == 4, "velum_value_t.i changed width");
_Static_assert(offsetof(velum_value_t, f) == 4, "velum_value_t.f moved");
_Static_assert(sizeof(((const velum_value_t *)0)->f) == 4, "velum_value_t.f changed width");

_Static_assert(offsetof(velum_action_btn_t, struct_size) == 0, "velum_action_btn_t.struct_size moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->struct_size) == 4, "velum_action_btn_t.struct_size changed width");
_Static_assert(offsetof(velum_action_btn_t, id) == 8, "velum_action_btn_t.id moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->id) == 8, "velum_action_btn_t.id changed width");
_Static_assert(offsetof(velum_action_btn_t, label) == 16, "velum_action_btn_t.label moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->label) == 8, "velum_action_btn_t.label changed width");
_Static_assert(offsetof(velum_action_btn_t, disabled) == 24, "velum_action_btn_t.disabled moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->disabled) == 4, "velum_action_btn_t.disabled changed width");
_Static_assert(offsetof(velum_action_btn_t, destructive) == 28, "velum_action_btn_t.destructive moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->destructive) == 4, "velum_action_btn_t.destructive changed width");
_Static_assert(offsetof(velum_action_btn_t, confirm_title) == 32, "velum_action_btn_t.confirm_title moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->confirm_title) == 8, "velum_action_btn_t.confirm_title changed width");
_Static_assert(offsetof(velum_action_btn_t, confirm_body) == 40, "velum_action_btn_t.confirm_body moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->confirm_body) == 8, "velum_action_btn_t.confirm_body changed width");
_Static_assert(offsetof(velum_action_btn_t, subtitle) == 48, "velum_action_btn_t.subtitle moved");
_Static_assert(sizeof(((const velum_action_btn_t *)0)->subtitle) == 8, "velum_action_btn_t.subtitle changed width");

_Static_assert(offsetof(velum_item_t, struct_size) == 0, "velum_item_t.struct_size moved");
_Static_assert(sizeof(((const velum_item_t *)0)->struct_size) == 4, "velum_item_t.struct_size changed width");
_Static_assert(offsetof(velum_item_t, id) == 8, "velum_item_t.id moved");
_Static_assert(sizeof(((const velum_item_t *)0)->id) == 8, "velum_item_t.id changed width");
_Static_assert(offsetof(velum_item_t, label) == 16, "velum_item_t.label moved");
_Static_assert(sizeof(((const velum_item_t *)0)->label) == 8, "velum_item_t.label changed width");
_Static_assert(offsetof(velum_item_t, subtitle) == 24, "velum_item_t.subtitle moved");
_Static_assert(sizeof(((const velum_item_t *)0)->subtitle) == 8, "velum_item_t.subtitle changed width");
_Static_assert(offsetof(velum_item_t, right_badge) == 32, "velum_item_t.right_badge moved");
_Static_assert(sizeof(((const velum_item_t *)0)->right_badge) == 8, "velum_item_t.right_badge changed width");
_Static_assert(offsetof(velum_item_t, kind) == 40, "velum_item_t.kind moved");
_Static_assert(sizeof(((const velum_item_t *)0)->kind) == 4, "velum_item_t.kind changed width");
_Static_assert(offsetof(velum_item_t, apply_mode) == 44, "velum_item_t.apply_mode moved");
_Static_assert(sizeof(((const velum_item_t *)0)->apply_mode) == 4, "velum_item_t.apply_mode changed width");
_Static_assert(offsetof(velum_item_t, disabled) == 48, "velum_item_t.disabled moved");
_Static_assert(sizeof(((const velum_item_t *)0)->disabled) == 4, "velum_item_t.disabled changed width");
_Static_assert(offsetof(velum_item_t, is_static) == 52, "velum_item_t.is_static moved");
_Static_assert(sizeof(((const velum_item_t *)0)->is_static) == 4, "velum_item_t.is_static changed width");
_Static_assert(offsetof(velum_item_t, value) == 56, "velum_item_t.value moved");
_Static_assert(sizeof(((const velum_item_t *)0)->value) == 8, "velum_item_t.value changed width");
_Static_assert(offsetof(velum_item_t, default_value) == 64, "velum_item_t.default_value moved");
_Static_assert(sizeof(((const velum_item_t *)0)->default_value) == 8, "velum_item_t.default_value changed width");
_Static_assert(offsetof(velum_item_t, has_default) == 72, "velum_item_t.has_default moved");
_Static_assert(sizeof(((const velum_item_t *)0)->has_default) == 4, "velum_item_t.has_default changed width");
_Static_assert(offsetof(velum_item_t, min_f) == 76, "velum_item_t.min_f moved");
_Static_assert(sizeof(((const velum_item_t *)0)->min_f) == 4, "velum_item_t.min_f changed width");
_Static_assert(offsetof(velum_item_t, max_f) == 80, "velum_item_t.max_f moved");
_Static_assert(sizeof(((const velum_item_t *)0)->max_f) == 4, "velum_item_t.max_f changed width");
_Static_assert(offsetof(velum_item_t, step_f) == 84, "velum_item_t.step_f moved");
_Static_assert(sizeof(((const velum_item_t *)0)->step_f) == 4, "velum_item_t.step_f changed width");
_Static_assert(offsetof(velum_item_t, options) == 88, "velum_item_t.options moved");
_Static_assert(sizeof(((const velum_item_t *)0)->options) == 8, "velum_item_t.options changed width");
_Static_assert(offsetof(velum_item_t, option_count) == 96, "velum_item_t.option_count moved");
_Static_assert(sizeof(((const velum_item_t *)0)->option_count) == 4, "velum_item_t.option_count changed width");
_Static_assert(offsetof(velum_item_t, page_size) == 100, "velum_item_t.page_size moved");
_Static_assert(sizeof(((const velum_item_t *)0)->page_size) == 4, "velum_item_t.page_size changed width");
_Static_assert(offsetof(velum_item_t, visible_if_id) == 104, "velum_item_t.visible_if_id moved");
_Static_assert(sizeof(((const velum_item_t *)0)->visible_if_id) == 8, "velum_item_t.visible_if_id changed width");
_Static_assert(offsetof(velum_item_t, visible_if_int) == 112, "velum_item_t.visible_if_int moved");
_Static_assert(sizeof(((const velum_item_t *)0)->visible_if_int) == 4, "velum_item_t.visible_if_int changed width");
_Static_assert(offsetof(velum_item_t, confirm_title) == 120, "velum_item_t.confirm_title moved");
_Static_assert(sizeof(((const velum_item_t *)0)->confirm_title) == 8, "velum_item_t.confirm_title changed width");
_Static_assert(offsetof(velum_item_t, confirm_body) == 128, "velum_item_t.confirm_body moved");
_Static_assert(sizeof(((const velum_item_t *)0)->confirm_body) == 8, "velum_item_t.confirm_body changed width");
_Static_assert(offsetof(velum_item_t, confirm_destructive) == 136, "velum_item_t.confirm_destructive moved");
_Static_assert(sizeof(((const velum_item_t *)0)->confirm_destructive) == 4, "velum_item_t.confirm_destructive changed width");
_Static_assert(offsetof(velum_item_t, static_style) == 140, "velum_item_t.static_style moved");
_Static_assert(sizeof(((const velum_item_t *)0)->static_style) == 4, "velum_item_t.static_style changed width");
_Static_assert(offsetof(velum_item_t, detail_text) == 144, "velum_item_t.detail_text moved");
_Static_assert(sizeof(((const velum_item_t *)0)->detail_text) == 8, "velum_item_t.detail_text changed width");
_Static_assert(offsetof(velum_item_t, actions) == 152, "velum_item_t.actions moved");
_Static_assert(sizeof(((const velum_item_t *)0)->actions) == 8, "velum_item_t.actions changed width");
_Static_assert(offsetof(velum_item_t, action_count) == 160, "velum_item_t.action_count moved");
_Static_assert(sizeof(((const velum_item_t *)0)->action_count) == 4, "velum_item_t.action_count changed width");
_Static_assert(offsetof(velum_item_t, value_format) == 168, "velum_item_t.value_format moved");
_Static_assert(sizeof(((const velum_item_t *)0)->value_format) == 8, "velum_item_t.value_format changed width");
_Static_assert(offsetof(velum_item_t, option_subtitles) == 176, "velum_item_t.option_subtitles moved");
_Static_assert(sizeof(((const velum_item_t *)0)->option_subtitles) == 8, "velum_item_t.option_subtitles changed width");

_Static_assert(offsetof(velum_page_t, struct_size) == 0, "velum_page_t.struct_size moved");
_Static_assert(sizeof(((const velum_page_t *)0)->struct_size) == 4, "velum_page_t.struct_size changed width");
_Static_assert(offsetof(velum_page_t, id) == 8, "velum_page_t.id moved");
_Static_assert(sizeof(((const velum_page_t *)0)->id) == 8, "velum_page_t.id changed width");
_Static_assert(offsetof(velum_page_t, title) == 16, "velum_page_t.title moved");
_Static_assert(sizeof(((const velum_page_t *)0)->title) == 8, "velum_page_t.title changed width");
_Static_assert(offsetof(velum_page_t, glyph) == 24, "velum_page_t.glyph moved");
_Static_assert(sizeof(((const velum_page_t *)0)->glyph) == 8, "velum_page_t.glyph changed width");
_Static_assert(offsetof(velum_page_t, items) == 32, "velum_page_t.items moved");
_Static_assert(sizeof(((const velum_page_t *)0)->items) == 8, "velum_page_t.items changed width");
_Static_assert(offsetof(velum_page_t, item_count) == 40, "velum_page_t.item_count moved");
_Static_assert(sizeof(((const velum_page_t *)0)->item_count) == 4, "velum_page_t.item_count changed width");

_Static_assert(offsetof(velum_schema_t, struct_size) == 0, "velum_schema_t.struct_size moved");
_Static_assert(sizeof(((const velum_schema_t *)0)->struct_size) == 4, "velum_schema_t.struct_size changed width");
_Static_assert(offsetof(velum_schema_t, game_title) == 8, "velum_schema_t.game_title moved");
_Static_assert(sizeof(((const velum_schema_t *)0)->game_title) == 8, "velum_schema_t.game_title changed width");
_Static_assert(offsetof(velum_schema_t, subtitle) == 16, "velum_schema_t.subtitle moved");
_Static_assert(sizeof(((const velum_schema_t *)0)->subtitle) == 8, "velum_schema_t.subtitle changed width");
_Static_assert(offsetof(velum_schema_t, pages) == 24, "velum_schema_t.pages moved");
_Static_assert(sizeof(((const velum_schema_t *)0)->pages) == 8, "velum_schema_t.pages changed width");
_Static_assert(offsetof(velum_schema_t, page_count) == 32, "velum_schema_t.page_count moved");
_Static_assert(sizeof(((const velum_schema_t *)0)->page_count) == 4, "velum_schema_t.page_count changed width");

_Static_assert(offsetof(velum_rail_action_t, struct_size) == 0, "velum_rail_action_t.struct_size moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->struct_size) == 4, "velum_rail_action_t.struct_size changed width");
_Static_assert(offsetof(velum_rail_action_t, id) == 8, "velum_rail_action_t.id moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->id) == 8, "velum_rail_action_t.id changed width");
_Static_assert(offsetof(velum_rail_action_t, label) == 16, "velum_rail_action_t.label moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->label) == 8, "velum_rail_action_t.label changed width");
_Static_assert(offsetof(velum_rail_action_t, confirm_title) == 24, "velum_rail_action_t.confirm_title moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->confirm_title) == 8, "velum_rail_action_t.confirm_title changed width");
_Static_assert(offsetof(velum_rail_action_t, confirm_body) == 32, "velum_rail_action_t.confirm_body moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->confirm_body) == 8, "velum_rail_action_t.confirm_body changed width");
_Static_assert(offsetof(velum_rail_action_t, destructive) == 40, "velum_rail_action_t.destructive moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->destructive) == 4, "velum_rail_action_t.destructive changed width");
_Static_assert(offsetof(velum_rail_action_t, icon) == 44, "velum_rail_action_t.icon moved");
_Static_assert(sizeof(((const velum_rail_action_t *)0)->icon) == 4, "velum_rail_action_t.icon changed width");

_Static_assert(offsetof(velum_gamepad_t, struct_size) == 0, "velum_gamepad_t.struct_size moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->struct_size) == 4, "velum_gamepad_t.struct_size changed width");
_Static_assert(offsetof(velum_gamepad_t, buttons) == 4, "velum_gamepad_t.buttons moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->buttons) == 4, "velum_gamepad_t.buttons changed width");
_Static_assert(offsetof(velum_gamepad_t, lx) == 8, "velum_gamepad_t.lx moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->lx) == 4, "velum_gamepad_t.lx changed width");
_Static_assert(offsetof(velum_gamepad_t, ly) == 12, "velum_gamepad_t.ly moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->ly) == 4, "velum_gamepad_t.ly changed width");
_Static_assert(offsetof(velum_gamepad_t, rx) == 16, "velum_gamepad_t.rx moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->rx) == 4, "velum_gamepad_t.rx changed width");
_Static_assert(offsetof(velum_gamepad_t, ry) == 20, "velum_gamepad_t.ry moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->ry) == 4, "velum_gamepad_t.ry changed width");
_Static_assert(offsetof(velum_gamepad_t, lt) == 24, "velum_gamepad_t.lt moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->lt) == 4, "velum_gamepad_t.lt changed width");
_Static_assert(offsetof(velum_gamepad_t, rt) == 28, "velum_gamepad_t.rt moved");
_Static_assert(sizeof(((const velum_gamepad_t *)0)->rt) == 4, "velum_gamepad_t.rt changed width");

_Static_assert(offsetof(velum_pointer_t, struct_size) == 0, "velum_pointer_t.struct_size moved");
_Static_assert(sizeof(((const velum_pointer_t *)0)->struct_size) == 4, "velum_pointer_t.struct_size changed width");
_Static_assert(offsetof(velum_pointer_t, kind) == 4, "velum_pointer_t.kind moved");
_Static_assert(sizeof(((const velum_pointer_t *)0)->kind) == 4, "velum_pointer_t.kind changed width");
_Static_assert(offsetof(velum_pointer_t, x) == 8, "velum_pointer_t.x moved");
_Static_assert(sizeof(((const velum_pointer_t *)0)->x) == 4, "velum_pointer_t.x changed width");
_Static_assert(offsetof(velum_pointer_t, y) == 12, "velum_pointer_t.y moved");
_Static_assert(sizeof(((const velum_pointer_t *)0)->y) == 4, "velum_pointer_t.y changed width");
_Static_assert(offsetof(velum_pointer_t, scroll_dy) == 16, "velum_pointer_t.scroll_dy moved");
_Static_assert(sizeof(((const velum_pointer_t *)0)->scroll_dy) == 4, "velum_pointer_t.scroll_dy changed width");

_Static_assert(offsetof(velum_theme_t, struct_size) == 0, "velum_theme_t.struct_size moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->struct_size) == 4, "velum_theme_t.struct_size changed width");
_Static_assert(offsetof(velum_theme_t, bg_dim) == 4, "velum_theme_t.bg_dim moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->bg_dim) == 16, "velum_theme_t.bg_dim changed width");
_Static_assert(offsetof(velum_theme_t, bg_vignette) == 20, "velum_theme_t.bg_vignette moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->bg_vignette) == 16, "velum_theme_t.bg_vignette changed width");
_Static_assert(offsetof(velum_theme_t, surface) == 36, "velum_theme_t.surface moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->surface) == 16, "velum_theme_t.surface changed width");
_Static_assert(offsetof(velum_theme_t, surface_raised) == 52, "velum_theme_t.surface_raised moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->surface_raised) == 16, "velum_theme_t.surface_raised changed width");
_Static_assert(offsetof(velum_theme_t, surface_sunken) == 68, "velum_theme_t.surface_sunken moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->surface_sunken) == 16, "velum_theme_t.surface_sunken changed width");
_Static_assert(offsetof(velum_theme_t, hairline) == 84, "velum_theme_t.hairline moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->hairline) == 16, "velum_theme_t.hairline changed width");
_Static_assert(offsetof(velum_theme_t, hairline_strong) == 100, "velum_theme_t.hairline_strong moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->hairline_strong) == 16, "velum_theme_t.hairline_strong changed width");
_Static_assert(offsetof(velum_theme_t, text_primary) == 116, "velum_theme_t.text_primary moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->text_primary) == 16, "velum_theme_t.text_primary changed width");
_Static_assert(offsetof(velum_theme_t, text_secondary) == 132, "velum_theme_t.text_secondary moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->text_secondary) == 16, "velum_theme_t.text_secondary changed width");
_Static_assert(offsetof(velum_theme_t, text_disabled) == 148, "velum_theme_t.text_disabled moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->text_disabled) == 16, "velum_theme_t.text_disabled changed width");
_Static_assert(offsetof(velum_theme_t, accent) == 164, "velum_theme_t.accent moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->accent) == 16, "velum_theme_t.accent changed width");
_Static_assert(offsetof(velum_theme_t, accent_soft) == 180, "velum_theme_t.accent_soft moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->accent_soft) == 16, "velum_theme_t.accent_soft changed width");
_Static_assert(offsetof(velum_theme_t, warn) == 196, "velum_theme_t.warn moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->warn) == 16, "velum_theme_t.warn changed width");
_Static_assert(offsetof(velum_theme_t, danger) == 212, "velum_theme_t.danger moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->danger) == 16, "velum_theme_t.danger changed width");
_Static_assert(offsetof(velum_theme_t, toast_bg) == 228, "velum_theme_t.toast_bg moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->toast_bg) == 16, "velum_theme_t.toast_bg changed width");
_Static_assert(offsetof(velum_theme_t, type_title) == 244, "velum_theme_t.type_title moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->type_title) == 4, "velum_theme_t.type_title changed width");
_Static_assert(offsetof(velum_theme_t, type_body) == 248, "velum_theme_t.type_body moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->type_body) == 4, "velum_theme_t.type_body changed width");
_Static_assert(offsetof(velum_theme_t, type_caption) == 252, "velum_theme_t.type_caption moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->type_caption) == 4, "velum_theme_t.type_caption changed width");
_Static_assert(offsetof(velum_theme_t, line_title) == 256, "velum_theme_t.line_title moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->line_title) == 4, "velum_theme_t.line_title changed width");
_Static_assert(offsetof(velum_theme_t, line_caption) == 260, "velum_theme_t.line_caption moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->line_caption) == 4, "velum_theme_t.line_caption changed width");
_Static_assert(offsetof(velum_theme_t, radius_panel) == 264, "velum_theme_t.radius_panel moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->radius_panel) == 4, "velum_theme_t.radius_panel changed width");
_Static_assert(offsetof(velum_theme_t, radius_row) == 268, "velum_theme_t.radius_row moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->radius_row) == 4, "velum_theme_t.radius_row changed width");
_Static_assert(offsetof(velum_theme_t, radius_modal) == 272, "velum_theme_t.radius_modal moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->radius_modal) == 4, "velum_theme_t.radius_modal changed width");
_Static_assert(offsetof(velum_theme_t, shadow_blur) == 276, "velum_theme_t.shadow_blur moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->shadow_blur) == 4, "velum_theme_t.shadow_blur changed width");
_Static_assert(offsetof(velum_theme_t, shadow_offset_y) == 280, "velum_theme_t.shadow_offset_y moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->shadow_offset_y) == 4, "velum_theme_t.shadow_offset_y changed width");
_Static_assert(offsetof(velum_theme_t, shadow_alpha) == 284, "velum_theme_t.shadow_alpha moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->shadow_alpha) == 4, "velum_theme_t.shadow_alpha changed width");
_Static_assert(offsetof(velum_theme_t, glow_width) == 288, "velum_theme_t.glow_width moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->glow_width) == 4, "velum_theme_t.glow_width changed width");
_Static_assert(offsetof(velum_theme_t, pad_x) == 292, "velum_theme_t.pad_x moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->pad_x) == 4, "velum_theme_t.pad_x changed width");
_Static_assert(offsetof(velum_theme_t, pad_y) == 296, "velum_theme_t.pad_y moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->pad_y) == 4, "velum_theme_t.pad_y changed width");
_Static_assert(offsetof(velum_theme_t, row_height) == 300, "velum_theme_t.row_height moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->row_height) == 4, "velum_theme_t.row_height changed width");
_Static_assert(offsetof(velum_theme_t, row_gap) == 304, "velum_theme_t.row_gap moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->row_gap) == 4, "velum_theme_t.row_gap changed width");
_Static_assert(offsetof(velum_theme_t, rail_width) == 308, "velum_theme_t.rail_width moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->rail_width) == 4, "velum_theme_t.rail_width changed width");
_Static_assert(offsetof(velum_theme_t, max_card_w) == 312, "velum_theme_t.max_card_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->max_card_w) == 4, "velum_theme_t.max_card_w changed width");
_Static_assert(offsetof(velum_theme_t, max_card_h) == 316, "velum_theme_t.max_card_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->max_card_h) == 4, "velum_theme_t.max_card_h changed width");
_Static_assert(offsetof(velum_theme_t, drawer_w) == 320, "velum_theme_t.drawer_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->drawer_w) == 4, "velum_theme_t.drawer_w changed width");
_Static_assert(offsetof(velum_theme_t, drawer_max_h) == 324, "velum_theme_t.drawer_max_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->drawer_max_h) == 4, "velum_theme_t.drawer_max_h changed width");
_Static_assert(offsetof(velum_theme_t, rail_row_h) == 328, "velum_theme_t.rail_row_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->rail_row_h) == 4, "velum_theme_t.rail_row_h changed width");
_Static_assert(offsetof(velum_theme_t, card_side_w) == 332, "velum_theme_t.card_side_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->card_side_w) == 4, "velum_theme_t.card_side_w changed width");
_Static_assert(offsetof(velum_theme_t, card_side_row_h) == 336, "velum_theme_t.card_side_row_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->card_side_row_h) == 4, "velum_theme_t.card_side_row_h changed width");
_Static_assert(offsetof(velum_theme_t, switch_h) == 340, "velum_theme_t.switch_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->switch_h) == 4, "velum_theme_t.switch_h changed width");
_Static_assert(offsetof(velum_theme_t, switch_aspect) == 344, "velum_theme_t.switch_aspect moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->switch_aspect) == 4, "velum_theme_t.switch_aspect changed width");
_Static_assert(offsetof(velum_theme_t, segmented_h) == 348, "velum_theme_t.segmented_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->segmented_h) == 4, "velum_theme_t.segmented_h changed width");
_Static_assert(offsetof(velum_theme_t, slider_value_w) == 352, "velum_theme_t.slider_value_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->slider_value_w) == 4, "velum_theme_t.slider_value_w changed width");
_Static_assert(offsetof(velum_theme_t, slider_track_h) == 356, "velum_theme_t.slider_track_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->slider_track_h) == 4, "velum_theme_t.slider_track_h changed width");
_Static_assert(offsetof(velum_theme_t, slider_knob) == 360, "velum_theme_t.slider_knob moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->slider_knob) == 4, "velum_theme_t.slider_knob changed width");
_Static_assert(offsetof(velum_theme_t, modal_w) == 364, "velum_theme_t.modal_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->modal_w) == 4, "velum_theme_t.modal_w changed width");
_Static_assert(offsetof(velum_theme_t, modal_h) == 368, "velum_theme_t.modal_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->modal_h) == 4, "velum_theme_t.modal_h changed width");
_Static_assert(offsetof(velum_theme_t, overlay_w) == 372, "velum_theme_t.overlay_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->overlay_w) == 4, "velum_theme_t.overlay_w changed width");
_Static_assert(offsetof(velum_theme_t, overlay_row_h) == 376, "velum_theme_t.overlay_row_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->overlay_row_h) == 4, "velum_theme_t.overlay_row_h changed width");
_Static_assert(offsetof(velum_theme_t, button_h) == 380, "velum_theme_t.button_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->button_h) == 4, "velum_theme_t.button_h changed width");
_Static_assert(offsetof(velum_theme_t, button_gap) == 384, "velum_theme_t.button_gap moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->button_gap) == 4, "velum_theme_t.button_gap changed width");
_Static_assert(offsetof(velum_theme_t, focus_pad_x) == 388, "velum_theme_t.focus_pad_x moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->focus_pad_x) == 4, "velum_theme_t.focus_pad_x changed width");
_Static_assert(offsetof(velum_theme_t, focus_pad_y) == 392, "velum_theme_t.focus_pad_y moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->focus_pad_y) == 4, "velum_theme_t.focus_pad_y changed width");
_Static_assert(offsetof(velum_theme_t, badge_pad_x) == 396, "velum_theme_t.badge_pad_x moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->badge_pad_x) == 4, "velum_theme_t.badge_pad_x changed width");
_Static_assert(offsetof(velum_theme_t, omega_panel) == 400, "velum_theme_t.omega_panel moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_panel) == 4, "velum_theme_t.omega_panel changed width");
_Static_assert(offsetof(velum_theme_t, zeta_panel) == 404, "velum_theme_t.zeta_panel moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_panel) == 4, "velum_theme_t.zeta_panel changed width");
_Static_assert(offsetof(velum_theme_t, omega_focus) == 408, "velum_theme_t.omega_focus moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_focus) == 4, "velum_theme_t.omega_focus changed width");
_Static_assert(offsetof(velum_theme_t, zeta_focus) == 412, "velum_theme_t.zeta_focus moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_focus) == 4, "velum_theme_t.zeta_focus changed width");
_Static_assert(offsetof(velum_theme_t, omega_scroll) == 416, "velum_theme_t.omega_scroll moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_scroll) == 4, "velum_theme_t.omega_scroll changed width");
_Static_assert(offsetof(velum_theme_t, zeta_scroll) == 420, "velum_theme_t.zeta_scroll moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_scroll) == 4, "velum_theme_t.zeta_scroll changed width");
_Static_assert(offsetof(velum_theme_t, omega_widget) == 424, "velum_theme_t.omega_widget moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_widget) == 4, "velum_theme_t.omega_widget changed width");
_Static_assert(offsetof(velum_theme_t, zeta_widget) == 428, "velum_theme_t.zeta_widget moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_widget) == 4, "velum_theme_t.zeta_widget changed width");
_Static_assert(offsetof(velum_theme_t, ticker_delay) == 432, "velum_theme_t.ticker_delay moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->ticker_delay) == 4, "velum_theme_t.ticker_delay changed width");
_Static_assert(offsetof(velum_theme_t, ticker_speed) == 436, "velum_theme_t.ticker_speed moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->ticker_speed) == 4, "velum_theme_t.ticker_speed changed width");
_Static_assert(offsetof(velum_theme_t, ticker_gap) == 440, "velum_theme_t.ticker_gap moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->ticker_gap) == 4, "velum_theme_t.ticker_gap changed width");
_Static_assert(offsetof(velum_theme_t, scroll_over) == 444, "velum_theme_t.scroll_over moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->scroll_over) == 4, "velum_theme_t.scroll_over changed width");
_Static_assert(offsetof(velum_theme_t, scroll_resist) == 448, "velum_theme_t.scroll_resist moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->scroll_resist) == 4, "velum_theme_t.scroll_resist changed width");
_Static_assert(offsetof(velum_theme_t, scroll_over_delay) == 452, "velum_theme_t.scroll_over_delay moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->scroll_over_delay) == 4, "velum_theme_t.scroll_over_delay changed width");
_Static_assert(offsetof(velum_theme_t, omega_scroll_band) == 456, "velum_theme_t.omega_scroll_band moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_scroll_band) == 4, "velum_theme_t.omega_scroll_band changed width");
_Static_assert(offsetof(velum_theme_t, zeta_scroll_band) == 460, "velum_theme_t.zeta_scroll_band moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_scroll_band) == 4, "velum_theme_t.zeta_scroll_band changed width");
_Static_assert(offsetof(velum_theme_t, omega_toast) == 464, "velum_theme_t.omega_toast moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_toast) == 4, "velum_theme_t.omega_toast changed width");
_Static_assert(offsetof(velum_theme_t, zeta_toast) == 468, "velum_theme_t.zeta_toast moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_toast) == 4, "velum_theme_t.zeta_toast changed width");
_Static_assert(offsetof(velum_theme_t, omega_modal) == 472, "velum_theme_t.omega_modal moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->omega_modal) == 4, "velum_theme_t.omega_modal changed width");
_Static_assert(offsetof(velum_theme_t, zeta_modal) == 476, "velum_theme_t.zeta_modal moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->zeta_modal) == 4, "velum_theme_t.zeta_modal changed width");
_Static_assert(offsetof(velum_theme_t, padtest_w) == 480, "velum_theme_t.padtest_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->padtest_w) == 4, "velum_theme_t.padtest_w changed width");
_Static_assert(offsetof(velum_theme_t, padtest_h) == 484, "velum_theme_t.padtest_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->padtest_h) == 4, "velum_theme_t.padtest_h changed width");
_Static_assert(offsetof(velum_theme_t, padtest_exit_hold) == 488, "velum_theme_t.padtest_exit_hold moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->padtest_exit_hold) == 4, "velum_theme_t.padtest_exit_hold changed width");
_Static_assert(offsetof(velum_theme_t, info_modal_w) == 492, "velum_theme_t.info_modal_w moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->info_modal_w) == 4, "velum_theme_t.info_modal_w changed width");
_Static_assert(offsetof(velum_theme_t, info_modal_max_h) == 496, "velum_theme_t.info_modal_max_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->info_modal_max_h) == 4, "velum_theme_t.info_modal_max_h changed width");
_Static_assert(offsetof(velum_theme_t, section_h) == 500, "velum_theme_t.section_h moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->section_h) == 4, "velum_theme_t.section_h changed width");
_Static_assert(offsetof(velum_theme_t, surface_bottom) == 504, "velum_theme_t.surface_bottom moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->surface_bottom) == 16, "velum_theme_t.surface_bottom changed width");
_Static_assert(offsetof(velum_theme_t, text_on_accent) == 520, "velum_theme_t.text_on_accent moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->text_on_accent) == 16, "velum_theme_t.text_on_accent changed width");
_Static_assert(offsetof(velum_theme_t, control_thumb) == 536, "velum_theme_t.control_thumb moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->control_thumb) == 16, "velum_theme_t.control_thumb changed width");
_Static_assert(offsetof(velum_theme_t, panel_grain) == 552, "velum_theme_t.panel_grain moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->panel_grain) == 4, "velum_theme_t.panel_grain changed width");
_Static_assert(offsetof(velum_theme_t, panel_vignette) == 556, "velum_theme_t.panel_vignette moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->panel_vignette) == 4, "velum_theme_t.panel_vignette changed width");
_Static_assert(offsetof(velum_theme_t, panel_inner_border) == 560, "velum_theme_t.panel_inner_border moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->panel_inner_border) == 4, "velum_theme_t.panel_inner_border changed width");
_Static_assert(offsetof(velum_theme_t, font_style) == 564, "velum_theme_t.font_style moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->font_style) == 4, "velum_theme_t.font_style changed width");
_Static_assert(offsetof(velum_theme_t, flags) == 568, "velum_theme_t.flags moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->flags) == 4, "velum_theme_t.flags changed width");
_Static_assert(offsetof(velum_theme_t, backdrop_blur) == 572, "velum_theme_t.backdrop_blur moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->backdrop_blur) == 4, "velum_theme_t.backdrop_blur changed width");
_Static_assert(offsetof(velum_theme_t, rail_dim) == 576, "velum_theme_t.rail_dim moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->rail_dim) == 4, "velum_theme_t.rail_dim changed width");
_Static_assert(offsetof(velum_theme_t, rail_tab_dim) == 580, "velum_theme_t.rail_tab_dim moved");
_Static_assert(sizeof(((const velum_theme_t *)0)->rail_tab_dim) == 4, "velum_theme_t.rail_tab_dim changed width");

_Static_assert(offsetof(velum_strings_t, struct_size) == 0, "velum_strings_t.struct_size moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->struct_size) == 4, "velum_strings_t.struct_size changed width");
_Static_assert(offsetof(velum_strings_t, hint_select) == 8, "velum_strings_t.hint_select moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_select) == 8, "velum_strings_t.hint_select changed width");
_Static_assert(offsetof(velum_strings_t, hint_back) == 16, "velum_strings_t.hint_back moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_back) == 8, "velum_strings_t.hint_back changed width");
_Static_assert(offsetof(velum_strings_t, hint_reset) == 24, "velum_strings_t.hint_reset moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_reset) == 8, "velum_strings_t.hint_reset changed width");
_Static_assert(offsetof(velum_strings_t, hint_category) == 32, "velum_strings_t.hint_category moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_category) == 8, "velum_strings_t.hint_category changed width");
_Static_assert(offsetof(velum_strings_t, cancel) == 40, "velum_strings_t.cancel moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->cancel) == 8, "velum_strings_t.cancel changed width");
_Static_assert(offsetof(velum_strings_t, confirm) == 48, "velum_strings_t.confirm moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->confirm) == 8, "velum_strings_t.confirm changed width");
_Static_assert(offsetof(velum_strings_t, restart_badge) == 56, "velum_strings_t.restart_badge moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->restart_badge) == 8, "velum_strings_t.restart_badge changed width");
_Static_assert(offsetof(velum_strings_t, settings_title) == 64, "velum_strings_t.settings_title moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->settings_title) == 8, "velum_strings_t.settings_title changed width");
_Static_assert(offsetof(velum_strings_t, confirm_title) == 72, "velum_strings_t.confirm_title moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->confirm_title) == 8, "velum_strings_t.confirm_title changed width");
_Static_assert(offsetof(velum_strings_t, reset_to_default) == 80, "velum_strings_t.reset_to_default moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->reset_to_default) == 8, "velum_strings_t.reset_to_default changed width");
_Static_assert(offsetof(velum_strings_t, page_counter_format) == 88, "velum_strings_t.page_counter_format moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->page_counter_format) == 8, "velum_strings_t.page_counter_format changed width");
_Static_assert(offsetof(velum_strings_t, hint_page) == 96, "velum_strings_t.hint_page moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_page) == 8, "velum_strings_t.hint_page changed width");
_Static_assert(offsetof(velum_strings_t, padtest_title) == 104, "velum_strings_t.padtest_title moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->padtest_title) == 8, "velum_strings_t.padtest_title changed width");
_Static_assert(offsetof(velum_strings_t, padtest_close) == 112, "velum_strings_t.padtest_close moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->padtest_close) == 8, "velum_strings_t.padtest_close changed width");
_Static_assert(offsetof(velum_strings_t, padtest_hold_exit) == 120, "velum_strings_t.padtest_hold_exit moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->padtest_hold_exit) == 8, "velum_strings_t.padtest_hold_exit changed width");
_Static_assert(offsetof(velum_strings_t, padtest_hint) == 128, "velum_strings_t.padtest_hint moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->padtest_hint) == 8, "velum_strings_t.padtest_hint changed width");
_Static_assert(offsetof(velum_strings_t, hint_detail) == 136, "velum_strings_t.hint_detail moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_detail) == 8, "velum_strings_t.hint_detail changed width");
_Static_assert(offsetof(velum_strings_t, hint_section) == 144, "velum_strings_t.hint_section moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->hint_section) == 8, "velum_strings_t.hint_section changed width");
_Static_assert(offsetof(velum_strings_t, info_close) == 152, "velum_strings_t.info_close moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->info_close) == 8, "velum_strings_t.info_close changed width");
_Static_assert(offsetof(velum_strings_t, info_scroll_hint) == 160, "velum_strings_t.info_scroll_hint moved");
_Static_assert(sizeof(((const velum_strings_t *)0)->info_scroll_hint) == 8, "velum_strings_t.info_scroll_hint changed width");

_Static_assert(offsetof(velum_config_t, struct_size) == 0, "velum_config_t.struct_size moved");
_Static_assert(sizeof(((const velum_config_t *)0)->struct_size) == 4, "velum_config_t.struct_size changed width");
_Static_assert(offsetof(velum_config_t, backend) == 4, "velum_config_t.backend moved");
_Static_assert(sizeof(((const velum_config_t *)0)->backend) == 4, "velum_config_t.backend changed width");
_Static_assert(offsetof(velum_config_t, layout_preset) == 8, "velum_config_t.layout_preset moved");
_Static_assert(sizeof(((const velum_config_t *)0)->layout_preset) == 4, "velum_config_t.layout_preset changed width");
_Static_assert(offsetof(velum_config_t, theme_preset) == 12, "velum_config_t.theme_preset moved");
_Static_assert(sizeof(((const velum_config_t *)0)->theme_preset) == 4, "velum_config_t.theme_preset changed width");
_Static_assert(offsetof(velum_config_t, custom_theme) == 16, "velum_config_t.custom_theme moved");
_Static_assert(sizeof(((const velum_config_t *)0)->custom_theme) == 8, "velum_config_t.custom_theme changed width");
_Static_assert(offsetof(velum_config_t, user_scale) == 24, "velum_config_t.user_scale moved");
_Static_assert(sizeof(((const velum_config_t *)0)->user_scale) == 4, "velum_config_t.user_scale changed width");
_Static_assert(offsetof(velum_config_t, locale) == 32, "velum_config_t.locale moved");
_Static_assert(sizeof(((const velum_config_t *)0)->locale) == 8, "velum_config_t.locale changed width");
_Static_assert(offsetof(velum_config_t, strings) == 40, "velum_config_t.strings moved");
_Static_assert(sizeof(((const velum_config_t *)0)->strings) == 8, "velum_config_t.strings changed width");
_Static_assert(offsetof(velum_config_t, on_action) == 48, "velum_config_t.on_action moved");
_Static_assert(sizeof(((const velum_config_t *)0)->on_action) == 8, "velum_config_t.on_action changed width");
_Static_assert(offsetof(velum_config_t, on_sfx) == 56, "velum_config_t.on_sfx moved");
_Static_assert(sizeof(((const velum_config_t *)0)->on_sfx) == 8, "velum_config_t.on_sfx changed width");
_Static_assert(offsetof(velum_config_t, on_closed) == 64, "velum_config_t.on_closed moved");
_Static_assert(sizeof(((const velum_config_t *)0)->on_closed) == 8, "velum_config_t.on_closed changed width");
_Static_assert(offsetof(velum_config_t, on_change) == 72, "velum_config_t.on_change moved");
_Static_assert(sizeof(((const velum_config_t *)0)->on_change) == 8, "velum_config_t.on_change changed width");
_Static_assert(offsetof(velum_config_t, user) == 80, "velum_config_t.user moved");
_Static_assert(sizeof(((const velum_config_t *)0)->user) == 8, "velum_config_t.user changed width");
_Static_assert(offsetof(velum_config_t, be) == 88, "velum_config_t.be moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be) == 64, "velum_config_t.be changed width");
_Static_assert(offsetof(velum_config_t, font_path) == 152, "velum_config_t.font_path moved");
_Static_assert(sizeof(((const velum_config_t *)0)->font_path) == 8, "velum_config_t.font_path changed width");
_Static_assert(offsetof(velum_config_t, on_log) == 160, "velum_config_t.on_log moved");
_Static_assert(sizeof(((const velum_config_t *)0)->on_log) == 8, "velum_config_t.on_log changed width");
_Static_assert(offsetof(velum_config_t, on_open) == 168, "velum_config_t.on_open moved");
_Static_assert(sizeof(((const velum_config_t *)0)->on_open) == 8, "velum_config_t.on_open changed width");
_Static_assert(offsetof(velum_config_t, disable_stick_nav) == 176, "velum_config_t.disable_stick_nav moved");
_Static_assert(sizeof(((const velum_config_t *)0)->disable_stick_nav) == 4, "velum_config_t.disable_stick_nav changed width");

_Static_assert(offsetof(velum_frame_t, struct_size) == 0, "velum_frame_t.struct_size moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->struct_size) == 4, "velum_frame_t.struct_size changed width");
_Static_assert(offsetof(velum_frame_t, width) == 4, "velum_frame_t.width moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->width) == 4, "velum_frame_t.width changed width");
_Static_assert(offsetof(velum_frame_t, height) == 8, "velum_frame_t.height moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->height) == 4, "velum_frame_t.height changed width");
_Static_assert(offsetof(velum_frame_t, dpi) == 12, "velum_frame_t.dpi moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->dpi) == 4, "velum_frame_t.dpi changed width");
_Static_assert(offsetof(velum_frame_t, safe_insets) == 16, "velum_frame_t.safe_insets moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->safe_insets) == 16, "velum_frame_t.safe_insets changed width");
_Static_assert(offsetof(velum_frame_t, pre_transform_deg) == 32, "velum_frame_t.pre_transform_deg moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->pre_transform_deg) == 4, "velum_frame_t.pre_transform_deg changed width");
_Static_assert(offsetof(velum_frame_t, target_is_srgb) == 36, "velum_frame_t.target_is_srgb moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->target_is_srgb) == 4, "velum_frame_t.target_is_srgb changed width");
_Static_assert(offsetof(velum_frame_t, backdrop_uv_rect) == 40, "velum_frame_t.backdrop_uv_rect moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->backdrop_uv_rect) == 16, "velum_frame_t.backdrop_uv_rect changed width");
_Static_assert(offsetof(velum_frame_t, backdrop_revision) == 56, "velum_frame_t.backdrop_revision moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->backdrop_revision) == 4, "velum_frame_t.backdrop_revision changed width");
_Static_assert(offsetof(velum_frame_t, be) == 64, "velum_frame_t.be moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be) == 56, "velum_frame_t.be changed width");

_Static_assert(offsetof(velum_api_t, struct_size) == 0, "velum_api_t.struct_size moved");
_Static_assert(sizeof(((const velum_api_t *)0)->struct_size) == 4, "velum_api_t.struct_size changed width");
_Static_assert(offsetof(velum_api_t, api_version) == 4, "velum_api_t.api_version moved");
_Static_assert(sizeof(((const velum_api_t *)0)->api_version) == 4, "velum_api_t.api_version changed width");
_Static_assert(offsetof(velum_api_t, create) == 8, "velum_api_t.create moved");
_Static_assert(sizeof(((const velum_api_t *)0)->create) == 8, "velum_api_t.create changed width");
_Static_assert(offsetof(velum_api_t, destroy) == 16, "velum_api_t.destroy moved");
_Static_assert(sizeof(((const velum_api_t *)0)->destroy) == 8, "velum_api_t.destroy changed width");
_Static_assert(offsetof(velum_api_t, set_schema) == 24, "velum_api_t.set_schema moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_schema) == 8, "velum_api_t.set_schema changed width");
_Static_assert(offsetof(velum_api_t, submit_gamepad) == 32, "velum_api_t.submit_gamepad moved");
_Static_assert(sizeof(((const velum_api_t *)0)->submit_gamepad) == 8, "velum_api_t.submit_gamepad changed width");
_Static_assert(offsetof(velum_api_t, submit_pointer) == 40, "velum_api_t.submit_pointer moved");
_Static_assert(sizeof(((const velum_api_t *)0)->submit_pointer) == 8, "velum_api_t.submit_pointer changed width");
_Static_assert(offsetof(velum_api_t, open) == 48, "velum_api_t.open moved");
_Static_assert(sizeof(((const velum_api_t *)0)->open) == 8, "velum_api_t.open changed width");
_Static_assert(offsetof(velum_api_t, request_close) == 56, "velum_api_t.request_close moved");
_Static_assert(sizeof(((const velum_api_t *)0)->request_close) == 8, "velum_api_t.request_close changed width");
_Static_assert(offsetof(velum_api_t, lifecycle) == 64, "velum_api_t.lifecycle moved");
_Static_assert(sizeof(((const velum_api_t *)0)->lifecycle) == 8, "velum_api_t.lifecycle changed width");
_Static_assert(offsetof(velum_api_t, is_capturing_input) == 72, "velum_api_t.is_capturing_input moved");
_Static_assert(sizeof(((const velum_api_t *)0)->is_capturing_input) == 8, "velum_api_t.is_capturing_input changed width");
_Static_assert(offsetof(velum_api_t, want_frame) == 80, "velum_api_t.want_frame moved");
_Static_assert(sizeof(((const velum_api_t *)0)->want_frame) == 8, "velum_api_t.want_frame changed width");
_Static_assert(offsetof(velum_api_t, render) == 88, "velum_api_t.render moved");
_Static_assert(sizeof(((const velum_api_t *)0)->render) == 8, "velum_api_t.render changed width");
_Static_assert(offsetof(velum_api_t, set_value) == 96, "velum_api_t.set_value moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_value) == 8, "velum_api_t.set_value changed width");
_Static_assert(offsetof(velum_api_t, get_value) == 104, "velum_api_t.get_value moved");
_Static_assert(sizeof(((const velum_api_t *)0)->get_value) == 8, "velum_api_t.get_value changed width");
_Static_assert(offsetof(velum_api_t, is_modified) == 112, "velum_api_t.is_modified moved");
_Static_assert(sizeof(((const velum_api_t *)0)->is_modified) == 8, "velum_api_t.is_modified changed width");
_Static_assert(offsetof(velum_api_t, needs_restart) == 120, "velum_api_t.needs_restart moved");
_Static_assert(sizeof(((const velum_api_t *)0)->needs_restart) == 8, "velum_api_t.needs_restart changed width");
_Static_assert(offsetof(velum_api_t, post_toast) == 128, "velum_api_t.post_toast moved");
_Static_assert(sizeof(((const velum_api_t *)0)->post_toast) == 8, "velum_api_t.post_toast changed width");
_Static_assert(offsetof(velum_api_t, set_theme) == 136, "velum_api_t.set_theme moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_theme) == 8, "velum_api_t.set_theme changed width");
_Static_assert(offsetof(velum_api_t, theme_preset) == 144, "velum_api_t.theme_preset moved");
_Static_assert(sizeof(((const velum_api_t *)0)->theme_preset) == 8, "velum_api_t.theme_preset changed width");
_Static_assert(offsetof(velum_api_t, set_gamepad_type) == 152, "velum_api_t.set_gamepad_type moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_gamepad_type) == 8, "velum_api_t.set_gamepad_type changed width");
_Static_assert(offsetof(velum_api_t, set_strings) == 160, "velum_api_t.set_strings moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_strings) == 8, "velum_api_t.set_strings changed width");
_Static_assert(offsetof(velum_api_t, open_gamepad_test) == 168, "velum_api_t.open_gamepad_test moved");
_Static_assert(sizeof(((const velum_api_t *)0)->open_gamepad_test) == 8, "velum_api_t.open_gamepad_test changed width");
_Static_assert(offsetof(velum_api_t, set_gamepad_name) == 176, "velum_api_t.set_gamepad_name moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_gamepad_name) == 8, "velum_api_t.set_gamepad_name changed width");
_Static_assert(offsetof(velum_api_t, set_on_change) == 184, "velum_api_t.set_on_change moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_on_change) == 8, "velum_api_t.set_on_change changed width");
_Static_assert(offsetof(velum_api_t, set_page) == 192, "velum_api_t.set_page moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_page) == 8, "velum_api_t.set_page changed width");
_Static_assert(offsetof(velum_api_t, set_item_state) == 200, "velum_api_t.set_item_state moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_item_state) == 8, "velum_api_t.set_item_state changed width");
_Static_assert(offsetof(velum_api_t, open_info_modal) == 208, "velum_api_t.open_info_modal moved");
_Static_assert(sizeof(((const velum_api_t *)0)->open_info_modal) == 8, "velum_api_t.open_info_modal changed width");
_Static_assert(offsetof(velum_api_t, post_toast_ex) == 216, "velum_api_t.post_toast_ex moved");
_Static_assert(sizeof(((const velum_api_t *)0)->post_toast_ex) == 8, "velum_api_t.post_toast_ex changed width");
_Static_assert(offsetof(velum_api_t, set_toast_anchor) == 224, "velum_api_t.set_toast_anchor moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_toast_anchor) == 8, "velum_api_t.set_toast_anchor changed width");
_Static_assert(offsetof(velum_api_t, set_rail_action) == 232, "velum_api_t.set_rail_action moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_rail_action) == 8, "velum_api_t.set_rail_action changed width");
_Static_assert(offsetof(velum_api_t, set_layout_preset) == 240, "velum_api_t.set_layout_preset moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_layout_preset) == 8, "velum_api_t.set_layout_preset changed width");
_Static_assert(offsetof(velum_api_t, set_user_scale) == 248, "velum_api_t.set_user_scale moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_user_scale) == 8, "velum_api_t.set_user_scale changed width");
_Static_assert(offsetof(velum_api_t, set_locale) == 256, "velum_api_t.set_locale moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_locale) == 8, "velum_api_t.set_locale changed width");
_Static_assert(offsetof(velum_api_t, open_page) == 264, "velum_api_t.open_page moved");
_Static_assert(sizeof(((const velum_api_t *)0)->open_page) == 8, "velum_api_t.open_page changed width");
_Static_assert(offsetof(velum_api_t, open_confirm_modal) == 272, "velum_api_t.open_confirm_modal moved");
_Static_assert(sizeof(((const velum_api_t *)0)->open_confirm_modal) == 8, "velum_api_t.open_confirm_modal changed width");
_Static_assert(offsetof(velum_api_t, set_item_hidden) == 280, "velum_api_t.set_item_hidden moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_item_hidden) == 8, "velum_api_t.set_item_hidden changed width");
_Static_assert(offsetof(velum_api_t, reset_all_defaults) == 288, "velum_api_t.reset_all_defaults moved");
_Static_assert(sizeof(((const velum_api_t *)0)->reset_all_defaults) == 8, "velum_api_t.reset_all_defaults changed width");
_Static_assert(offsetof(velum_api_t, for_each_value) == 296, "velum_api_t.for_each_value moved");
_Static_assert(sizeof(((const velum_api_t *)0)->for_each_value) == 8, "velum_api_t.for_each_value changed width");
_Static_assert(offsetof(velum_api_t, set_display_class) == 304, "velum_api_t.set_display_class moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_display_class) == 8, "velum_api_t.set_display_class changed width");
_Static_assert(offsetof(velum_api_t, set_languages) == 312, "velum_api_t.set_languages moved");
_Static_assert(sizeof(((const velum_api_t *)0)->set_languages) == 8, "velum_api_t.set_languages changed width");
_Static_assert(offsetof(velum_api_t, set_display_class) < offsetof(velum_api_t, set_languages),
               "velum_api_t: set_display_class must precede set_languages");

/* The tail may grow by appending; it may not shrink or be packed. */
_Static_assert(sizeof(velum_color_t) >= 16, "velum_color_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_value_t) >= 8, "velum_value_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_action_btn_t) >= 48, "velum_action_btn_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_item_t) >= 176, "velum_item_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_page_t) >= 48, "velum_page_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_schema_t) >= 40, "velum_schema_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_rail_action_t) >= 48, "velum_rail_action_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_gamepad_t) >= 32, "velum_gamepad_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_pointer_t) >= 20, "velum_pointer_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_theme_t) >= 584, "velum_theme_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_strings_t) >= 168, "velum_strings_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_translation_t) >= 24, "velum_translation_t is smaller than its baseline");
_Static_assert(sizeof(velum_language_t) >= 40, "velum_language_t is smaller than its baseline");
_Static_assert(sizeof(velum_config_t) >= 184, "velum_config_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_frame_t) >= 120, "velum_frame_t is smaller than the v1 baseline");
_Static_assert(sizeof(velum_api_t) >= 304, "velum_api_t is smaller than the v1 baseline");

/* The nested backend unions, which `offsetof(velum_config_t, be)` alone would not cover. */
_Static_assert(offsetof(velum_config_t, be.mtl) == 88, "velum_config_t.be.mtl moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.mtl) == 8, "velum_config_t.be.mtl changed width");
_Static_assert(offsetof(velum_config_t, be.vk) == 88, "velum_config_t.be.vk moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk) == 64, "velum_config_t.be.vk changed width");
_Static_assert(offsetof(velum_config_t, be.mtl.device) == 88, "velum_config_t.be.mtl.device moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.mtl.device) == 8, "velum_config_t.be.mtl.device changed width");
_Static_assert(offsetof(velum_config_t, display_class) == 180, "velum_config_t.display_class moved");
_Static_assert(sizeof(((const velum_config_t *)0)->display_class) == 4, "velum_config_t.display_class changed width");
_Static_assert(sizeof(velum_config_t) == 184, "velum_config_t must stay 184 bytes on a 64-bit target");
_Static_assert(offsetof(velum_config_t, be.vk.instance) == 88, "velum_config_t.be.vk.instance moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.instance) == 8, "velum_config_t.be.vk.instance changed width");
_Static_assert(offsetof(velum_config_t, be.vk.physical_device) == 96, "velum_config_t.be.vk.physical_device moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.physical_device) == 8, "velum_config_t.be.vk.physical_device changed width");
_Static_assert(offsetof(velum_config_t, be.vk.device) == 104, "velum_config_t.be.vk.device moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.device) == 8, "velum_config_t.be.vk.device changed width");
_Static_assert(offsetof(velum_config_t, be.vk.queue) == 112, "velum_config_t.be.vk.queue moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.queue) == 8, "velum_config_t.be.vk.queue changed width");
_Static_assert(offsetof(velum_config_t, be.vk.queue_family) == 120, "velum_config_t.be.vk.queue_family moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.queue_family) == 4, "velum_config_t.be.vk.queue_family changed width");
_Static_assert(offsetof(velum_config_t, be.vk.get_instance_proc_addr) == 128, "velum_config_t.be.vk.get_instance_proc_addr moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.get_instance_proc_addr) == 8, "velum_config_t.be.vk.get_instance_proc_addr changed width");
_Static_assert(offsetof(velum_config_t, be.vk.get_device_proc_addr) == 136, "velum_config_t.be.vk.get_device_proc_addr moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.get_device_proc_addr) == 8, "velum_config_t.be.vk.get_device_proc_addr changed width");
_Static_assert(offsetof(velum_config_t, be.vk.has_dynamic_rendering) == 144, "velum_config_t.be.vk.has_dynamic_rendering moved");
_Static_assert(sizeof(((const velum_config_t *)0)->be.vk.has_dynamic_rendering) == 4, "velum_config_t.be.vk.has_dynamic_rendering changed width");
_Static_assert(offsetof(velum_frame_t, be.mtl) == 64, "velum_frame_t.be.mtl moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.mtl) == 24, "velum_frame_t.be.mtl changed width");
_Static_assert(offsetof(velum_frame_t, be.vk) == 64, "velum_frame_t.be.vk moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk) == 56, "velum_frame_t.be.vk changed width");
_Static_assert(offsetof(velum_frame_t, be.mtl.cmd_buffer) == 64, "velum_frame_t.be.mtl.cmd_buffer moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.mtl.cmd_buffer) == 8, "velum_frame_t.be.mtl.cmd_buffer changed width");
_Static_assert(offsetof(velum_frame_t, be.mtl.target_texture) == 72, "velum_frame_t.be.mtl.target_texture moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.mtl.target_texture) == 8, "velum_frame_t.be.mtl.target_texture changed width");
_Static_assert(offsetof(velum_frame_t, be.mtl.backdrop_texture) == 80, "velum_frame_t.be.mtl.backdrop_texture moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.mtl.backdrop_texture) == 8, "velum_frame_t.be.mtl.backdrop_texture changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.cmd_buffer) == 64, "velum_frame_t.be.vk.cmd_buffer moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.cmd_buffer) == 8, "velum_frame_t.be.vk.cmd_buffer changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.target_image) == 72, "velum_frame_t.be.vk.target_image moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.target_image) == 8, "velum_frame_t.be.vk.target_image changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.target_view) == 80, "velum_frame_t.be.vk.target_view moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.target_view) == 8, "velum_frame_t.be.vk.target_view changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.target_format) == 88, "velum_frame_t.be.vk.target_format moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.target_format) == 4, "velum_frame_t.be.vk.target_format changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.target_current_layout) == 92, "velum_frame_t.be.vk.target_current_layout moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.target_current_layout) == 4, "velum_frame_t.be.vk.target_current_layout changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.target_final_layout) == 96, "velum_frame_t.be.vk.target_final_layout moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.target_final_layout) == 4, "velum_frame_t.be.vk.target_final_layout changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.backdrop_image) == 104, "velum_frame_t.be.vk.backdrop_image moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.backdrop_image) == 8, "velum_frame_t.be.vk.backdrop_image changed width");
_Static_assert(offsetof(velum_frame_t, be.vk.backdrop_view) == 112, "velum_frame_t.be.vk.backdrop_view moved");
_Static_assert(sizeof(((const velum_frame_t *)0)->be.vk.backdrop_view) == 8, "velum_frame_t.be.vk.backdrop_view changed width");

#else

/* A 32-bit target (an armeabi-v7a APK is the realistic one) cannot share the table above:
 * pointers are 4 bytes there. The guarantee that survives is ordering -- the fields are still
 * the same fields in the same sequence -- plus the fixed-width layout at the head of each
 * struct, which is where the fixed-size members live. */
_Static_assert(offsetof(velum_color_t, r) < offsetof(velum_color_t, g), "velum_color_t: r must precede g");
_Static_assert(offsetof(velum_color_t, g) < offsetof(velum_color_t, b), "velum_color_t: g must precede b");
_Static_assert(offsetof(velum_color_t, b) < offsetof(velum_color_t, a), "velum_color_t: b must precede a");
_Static_assert(offsetof(velum_value_t, i) < offsetof(velum_value_t, f), "velum_value_t: i must precede f");
_Static_assert(offsetof(velum_action_btn_t, struct_size) == 0, "velum_action_btn_t.struct_size must stay first");
_Static_assert(offsetof(velum_action_btn_t, struct_size) < offsetof(velum_action_btn_t, id), "velum_action_btn_t: struct_size must precede id");
_Static_assert(offsetof(velum_action_btn_t, id) < offsetof(velum_action_btn_t, label), "velum_action_btn_t: id must precede label");
_Static_assert(offsetof(velum_action_btn_t, label) < offsetof(velum_action_btn_t, disabled), "velum_action_btn_t: label must precede disabled");
_Static_assert(offsetof(velum_action_btn_t, disabled) < offsetof(velum_action_btn_t, destructive), "velum_action_btn_t: disabled must precede destructive");
_Static_assert(offsetof(velum_action_btn_t, destructive) < offsetof(velum_action_btn_t, confirm_title), "velum_action_btn_t: destructive must precede confirm_title");
_Static_assert(offsetof(velum_action_btn_t, confirm_title) < offsetof(velum_action_btn_t, confirm_body), "velum_action_btn_t: confirm_title must precede confirm_body");
_Static_assert(offsetof(velum_item_t, struct_size) == 0, "velum_item_t.struct_size must stay first");
_Static_assert(offsetof(velum_item_t, struct_size) < offsetof(velum_item_t, id), "velum_item_t: struct_size must precede id");
_Static_assert(offsetof(velum_item_t, id) < offsetof(velum_item_t, label), "velum_item_t: id must precede label");
_Static_assert(offsetof(velum_item_t, label) < offsetof(velum_item_t, subtitle), "velum_item_t: label must precede subtitle");
_Static_assert(offsetof(velum_item_t, subtitle) < offsetof(velum_item_t, right_badge), "velum_item_t: subtitle must precede right_badge");
_Static_assert(offsetof(velum_item_t, right_badge) < offsetof(velum_item_t, kind), "velum_item_t: right_badge must precede kind");
_Static_assert(offsetof(velum_item_t, kind) < offsetof(velum_item_t, apply_mode), "velum_item_t: kind must precede apply_mode");
_Static_assert(offsetof(velum_item_t, apply_mode) < offsetof(velum_item_t, disabled), "velum_item_t: apply_mode must precede disabled");
_Static_assert(offsetof(velum_item_t, disabled) < offsetof(velum_item_t, is_static), "velum_item_t: disabled must precede is_static");
_Static_assert(offsetof(velum_item_t, is_static) < offsetof(velum_item_t, value), "velum_item_t: is_static must precede value");
_Static_assert(offsetof(velum_item_t, value) < offsetof(velum_item_t, default_value), "velum_item_t: value must precede default_value");
_Static_assert(offsetof(velum_item_t, default_value) < offsetof(velum_item_t, has_default), "velum_item_t: default_value must precede has_default");
_Static_assert(offsetof(velum_item_t, has_default) < offsetof(velum_item_t, min_f), "velum_item_t: has_default must precede min_f");
_Static_assert(offsetof(velum_item_t, min_f) < offsetof(velum_item_t, max_f), "velum_item_t: min_f must precede max_f");
_Static_assert(offsetof(velum_item_t, max_f) < offsetof(velum_item_t, step_f), "velum_item_t: max_f must precede step_f");
_Static_assert(offsetof(velum_item_t, step_f) < offsetof(velum_item_t, options), "velum_item_t: step_f must precede options");
_Static_assert(offsetof(velum_item_t, options) < offsetof(velum_item_t, option_count), "velum_item_t: options must precede option_count");
_Static_assert(offsetof(velum_item_t, option_count) < offsetof(velum_item_t, page_size), "velum_item_t: option_count must precede page_size");
_Static_assert(offsetof(velum_item_t, page_size) < offsetof(velum_item_t, visible_if_id), "velum_item_t: page_size must precede visible_if_id");
_Static_assert(offsetof(velum_item_t, visible_if_id) < offsetof(velum_item_t, visible_if_int), "velum_item_t: visible_if_id must precede visible_if_int");
_Static_assert(offsetof(velum_item_t, visible_if_int) < offsetof(velum_item_t, confirm_title), "velum_item_t: visible_if_int must precede confirm_title");
_Static_assert(offsetof(velum_item_t, confirm_title) < offsetof(velum_item_t, confirm_body), "velum_item_t: confirm_title must precede confirm_body");
_Static_assert(offsetof(velum_item_t, confirm_body) < offsetof(velum_item_t, confirm_destructive), "velum_item_t: confirm_body must precede confirm_destructive");
_Static_assert(offsetof(velum_item_t, confirm_destructive) < offsetof(velum_item_t, static_style), "velum_item_t: confirm_destructive must precede static_style");
_Static_assert(offsetof(velum_item_t, static_style) < offsetof(velum_item_t, detail_text), "velum_item_t: static_style must precede detail_text");
_Static_assert(offsetof(velum_item_t, detail_text) < offsetof(velum_item_t, actions), "velum_item_t: detail_text must precede actions");
_Static_assert(offsetof(velum_item_t, actions) < offsetof(velum_item_t, action_count), "velum_item_t: actions must precede action_count");
_Static_assert(offsetof(velum_item_t, action_count) < offsetof(velum_item_t, value_format), "velum_item_t: action_count must precede value_format");
_Static_assert(offsetof(velum_page_t, struct_size) == 0, "velum_page_t.struct_size must stay first");
_Static_assert(offsetof(velum_page_t, struct_size) < offsetof(velum_page_t, id), "velum_page_t: struct_size must precede id");
_Static_assert(offsetof(velum_page_t, id) < offsetof(velum_page_t, title), "velum_page_t: id must precede title");
_Static_assert(offsetof(velum_page_t, title) < offsetof(velum_page_t, glyph), "velum_page_t: title must precede glyph");
_Static_assert(offsetof(velum_page_t, glyph) < offsetof(velum_page_t, items), "velum_page_t: glyph must precede items");
_Static_assert(offsetof(velum_page_t, items) < offsetof(velum_page_t, item_count), "velum_page_t: items must precede item_count");
_Static_assert(offsetof(velum_schema_t, struct_size) == 0, "velum_schema_t.struct_size must stay first");
_Static_assert(offsetof(velum_schema_t, struct_size) < offsetof(velum_schema_t, game_title), "velum_schema_t: struct_size must precede game_title");
_Static_assert(offsetof(velum_schema_t, game_title) < offsetof(velum_schema_t, subtitle), "velum_schema_t: game_title must precede subtitle");
_Static_assert(offsetof(velum_schema_t, subtitle) < offsetof(velum_schema_t, pages), "velum_schema_t: subtitle must precede pages");
_Static_assert(offsetof(velum_schema_t, pages) < offsetof(velum_schema_t, page_count), "velum_schema_t: pages must precede page_count");
_Static_assert(offsetof(velum_rail_action_t, struct_size) == 0, "velum_rail_action_t.struct_size must stay first");
_Static_assert(offsetof(velum_rail_action_t, struct_size) < offsetof(velum_rail_action_t, id), "velum_rail_action_t: struct_size must precede id");
_Static_assert(offsetof(velum_rail_action_t, id) < offsetof(velum_rail_action_t, label), "velum_rail_action_t: id must precede label");
_Static_assert(offsetof(velum_rail_action_t, label) < offsetof(velum_rail_action_t, confirm_title), "velum_rail_action_t: label must precede confirm_title");
_Static_assert(offsetof(velum_rail_action_t, confirm_title) < offsetof(velum_rail_action_t, confirm_body), "velum_rail_action_t: confirm_title must precede confirm_body");
_Static_assert(offsetof(velum_rail_action_t, confirm_body) < offsetof(velum_rail_action_t, destructive), "velum_rail_action_t: confirm_body must precede destructive");
_Static_assert(offsetof(velum_rail_action_t, destructive) < offsetof(velum_rail_action_t, icon), "velum_rail_action_t: destructive must precede icon");
_Static_assert(offsetof(velum_gamepad_t, struct_size) == 0, "velum_gamepad_t.struct_size must stay first");
_Static_assert(offsetof(velum_gamepad_t, struct_size) < offsetof(velum_gamepad_t, buttons), "velum_gamepad_t: struct_size must precede buttons");
_Static_assert(offsetof(velum_gamepad_t, buttons) < offsetof(velum_gamepad_t, lx), "velum_gamepad_t: buttons must precede lx");
_Static_assert(offsetof(velum_gamepad_t, lx) < offsetof(velum_gamepad_t, ly), "velum_gamepad_t: lx must precede ly");
_Static_assert(offsetof(velum_gamepad_t, ly) < offsetof(velum_gamepad_t, rx), "velum_gamepad_t: ly must precede rx");
_Static_assert(offsetof(velum_gamepad_t, rx) < offsetof(velum_gamepad_t, ry), "velum_gamepad_t: rx must precede ry");
_Static_assert(offsetof(velum_gamepad_t, ry) < offsetof(velum_gamepad_t, lt), "velum_gamepad_t: ry must precede lt");
_Static_assert(offsetof(velum_gamepad_t, lt) < offsetof(velum_gamepad_t, rt), "velum_gamepad_t: lt must precede rt");
_Static_assert(offsetof(velum_pointer_t, struct_size) == 0, "velum_pointer_t.struct_size must stay first");
_Static_assert(offsetof(velum_pointer_t, struct_size) < offsetof(velum_pointer_t, kind), "velum_pointer_t: struct_size must precede kind");
_Static_assert(offsetof(velum_pointer_t, kind) < offsetof(velum_pointer_t, x), "velum_pointer_t: kind must precede x");
_Static_assert(offsetof(velum_pointer_t, x) < offsetof(velum_pointer_t, y), "velum_pointer_t: x must precede y");
_Static_assert(offsetof(velum_pointer_t, y) < offsetof(velum_pointer_t, scroll_dy), "velum_pointer_t: y must precede scroll_dy");
_Static_assert(offsetof(velum_theme_t, struct_size) == 0, "velum_theme_t.struct_size must stay first");
_Static_assert(offsetof(velum_theme_t, struct_size) < offsetof(velum_theme_t, bg_dim), "velum_theme_t: struct_size must precede bg_dim");
_Static_assert(offsetof(velum_theme_t, bg_dim) < offsetof(velum_theme_t, bg_vignette), "velum_theme_t: bg_dim must precede bg_vignette");
_Static_assert(offsetof(velum_theme_t, bg_vignette) < offsetof(velum_theme_t, surface), "velum_theme_t: bg_vignette must precede surface");
_Static_assert(offsetof(velum_theme_t, surface) < offsetof(velum_theme_t, surface_raised), "velum_theme_t: surface must precede surface_raised");
_Static_assert(offsetof(velum_theme_t, surface_raised) < offsetof(velum_theme_t, surface_sunken), "velum_theme_t: surface_raised must precede surface_sunken");
_Static_assert(offsetof(velum_theme_t, surface_sunken) < offsetof(velum_theme_t, hairline), "velum_theme_t: surface_sunken must precede hairline");
_Static_assert(offsetof(velum_theme_t, hairline) < offsetof(velum_theme_t, hairline_strong), "velum_theme_t: hairline must precede hairline_strong");
_Static_assert(offsetof(velum_theme_t, hairline_strong) < offsetof(velum_theme_t, text_primary), "velum_theme_t: hairline_strong must precede text_primary");
_Static_assert(offsetof(velum_theme_t, text_primary) < offsetof(velum_theme_t, text_secondary), "velum_theme_t: text_primary must precede text_secondary");
_Static_assert(offsetof(velum_theme_t, text_secondary) < offsetof(velum_theme_t, text_disabled), "velum_theme_t: text_secondary must precede text_disabled");
_Static_assert(offsetof(velum_theme_t, text_disabled) < offsetof(velum_theme_t, accent), "velum_theme_t: text_disabled must precede accent");
_Static_assert(offsetof(velum_theme_t, accent) < offsetof(velum_theme_t, accent_soft), "velum_theme_t: accent must precede accent_soft");
_Static_assert(offsetof(velum_theme_t, accent_soft) < offsetof(velum_theme_t, warn), "velum_theme_t: accent_soft must precede warn");
_Static_assert(offsetof(velum_theme_t, warn) < offsetof(velum_theme_t, danger), "velum_theme_t: warn must precede danger");
_Static_assert(offsetof(velum_theme_t, danger) < offsetof(velum_theme_t, toast_bg), "velum_theme_t: danger must precede toast_bg");
_Static_assert(offsetof(velum_theme_t, toast_bg) < offsetof(velum_theme_t, type_title), "velum_theme_t: toast_bg must precede type_title");
_Static_assert(offsetof(velum_theme_t, type_title) < offsetof(velum_theme_t, type_body), "velum_theme_t: type_title must precede type_body");
_Static_assert(offsetof(velum_theme_t, type_body) < offsetof(velum_theme_t, type_caption), "velum_theme_t: type_body must precede type_caption");
_Static_assert(offsetof(velum_theme_t, type_caption) < offsetof(velum_theme_t, line_title), "velum_theme_t: type_caption must precede line_title");
_Static_assert(offsetof(velum_theme_t, line_title) < offsetof(velum_theme_t, line_caption), "velum_theme_t: line_title must precede line_caption");
_Static_assert(offsetof(velum_theme_t, line_caption) < offsetof(velum_theme_t, radius_panel), "velum_theme_t: line_caption must precede radius_panel");
_Static_assert(offsetof(velum_theme_t, radius_panel) < offsetof(velum_theme_t, radius_row), "velum_theme_t: radius_panel must precede radius_row");
_Static_assert(offsetof(velum_theme_t, radius_row) < offsetof(velum_theme_t, radius_modal), "velum_theme_t: radius_row must precede radius_modal");
_Static_assert(offsetof(velum_theme_t, radius_modal) < offsetof(velum_theme_t, shadow_blur), "velum_theme_t: radius_modal must precede shadow_blur");
_Static_assert(offsetof(velum_theme_t, shadow_blur) < offsetof(velum_theme_t, shadow_offset_y), "velum_theme_t: shadow_blur must precede shadow_offset_y");
_Static_assert(offsetof(velum_theme_t, shadow_offset_y) < offsetof(velum_theme_t, shadow_alpha), "velum_theme_t: shadow_offset_y must precede shadow_alpha");
_Static_assert(offsetof(velum_theme_t, shadow_alpha) < offsetof(velum_theme_t, glow_width), "velum_theme_t: shadow_alpha must precede glow_width");
_Static_assert(offsetof(velum_theme_t, glow_width) < offsetof(velum_theme_t, pad_x), "velum_theme_t: glow_width must precede pad_x");
_Static_assert(offsetof(velum_theme_t, pad_x) < offsetof(velum_theme_t, pad_y), "velum_theme_t: pad_x must precede pad_y");
_Static_assert(offsetof(velum_theme_t, pad_y) < offsetof(velum_theme_t, row_height), "velum_theme_t: pad_y must precede row_height");
_Static_assert(offsetof(velum_theme_t, row_height) < offsetof(velum_theme_t, row_gap), "velum_theme_t: row_height must precede row_gap");
_Static_assert(offsetof(velum_theme_t, row_gap) < offsetof(velum_theme_t, rail_width), "velum_theme_t: row_gap must precede rail_width");
_Static_assert(offsetof(velum_theme_t, rail_width) < offsetof(velum_theme_t, max_card_w), "velum_theme_t: rail_width must precede max_card_w");
_Static_assert(offsetof(velum_theme_t, max_card_w) < offsetof(velum_theme_t, max_card_h), "velum_theme_t: max_card_w must precede max_card_h");
_Static_assert(offsetof(velum_theme_t, max_card_h) < offsetof(velum_theme_t, drawer_w), "velum_theme_t: max_card_h must precede drawer_w");
_Static_assert(offsetof(velum_theme_t, drawer_w) < offsetof(velum_theme_t, drawer_max_h), "velum_theme_t: drawer_w must precede drawer_max_h");
_Static_assert(offsetof(velum_theme_t, drawer_max_h) < offsetof(velum_theme_t, rail_row_h), "velum_theme_t: drawer_max_h must precede rail_row_h");
_Static_assert(offsetof(velum_theme_t, rail_row_h) < offsetof(velum_theme_t, card_side_w), "velum_theme_t: rail_row_h must precede card_side_w");
_Static_assert(offsetof(velum_theme_t, card_side_w) < offsetof(velum_theme_t, card_side_row_h), "velum_theme_t: card_side_w must precede card_side_row_h");
_Static_assert(offsetof(velum_theme_t, card_side_row_h) < offsetof(velum_theme_t, switch_h), "velum_theme_t: card_side_row_h must precede switch_h");
_Static_assert(offsetof(velum_theme_t, switch_h) < offsetof(velum_theme_t, switch_aspect), "velum_theme_t: switch_h must precede switch_aspect");
_Static_assert(offsetof(velum_theme_t, switch_aspect) < offsetof(velum_theme_t, segmented_h), "velum_theme_t: switch_aspect must precede segmented_h");
_Static_assert(offsetof(velum_theme_t, segmented_h) < offsetof(velum_theme_t, slider_value_w), "velum_theme_t: segmented_h must precede slider_value_w");
_Static_assert(offsetof(velum_theme_t, slider_value_w) < offsetof(velum_theme_t, slider_track_h), "velum_theme_t: slider_value_w must precede slider_track_h");
_Static_assert(offsetof(velum_theme_t, slider_track_h) < offsetof(velum_theme_t, slider_knob), "velum_theme_t: slider_track_h must precede slider_knob");
_Static_assert(offsetof(velum_theme_t, slider_knob) < offsetof(velum_theme_t, modal_w), "velum_theme_t: slider_knob must precede modal_w");
_Static_assert(offsetof(velum_theme_t, modal_w) < offsetof(velum_theme_t, modal_h), "velum_theme_t: modal_w must precede modal_h");
_Static_assert(offsetof(velum_theme_t, modal_h) < offsetof(velum_theme_t, overlay_w), "velum_theme_t: modal_h must precede overlay_w");
_Static_assert(offsetof(velum_theme_t, overlay_w) < offsetof(velum_theme_t, overlay_row_h), "velum_theme_t: overlay_w must precede overlay_row_h");
_Static_assert(offsetof(velum_theme_t, overlay_row_h) < offsetof(velum_theme_t, button_h), "velum_theme_t: overlay_row_h must precede button_h");
_Static_assert(offsetof(velum_theme_t, button_h) < offsetof(velum_theme_t, button_gap), "velum_theme_t: button_h must precede button_gap");
_Static_assert(offsetof(velum_theme_t, button_gap) < offsetof(velum_theme_t, focus_pad_x), "velum_theme_t: button_gap must precede focus_pad_x");
_Static_assert(offsetof(velum_theme_t, focus_pad_x) < offsetof(velum_theme_t, focus_pad_y), "velum_theme_t: focus_pad_x must precede focus_pad_y");
_Static_assert(offsetof(velum_theme_t, focus_pad_y) < offsetof(velum_theme_t, badge_pad_x), "velum_theme_t: focus_pad_y must precede badge_pad_x");
_Static_assert(offsetof(velum_theme_t, badge_pad_x) < offsetof(velum_theme_t, omega_panel), "velum_theme_t: badge_pad_x must precede omega_panel");
_Static_assert(offsetof(velum_theme_t, omega_panel) < offsetof(velum_theme_t, zeta_panel), "velum_theme_t: omega_panel must precede zeta_panel");
_Static_assert(offsetof(velum_theme_t, zeta_panel) < offsetof(velum_theme_t, omega_focus), "velum_theme_t: zeta_panel must precede omega_focus");
_Static_assert(offsetof(velum_theme_t, omega_focus) < offsetof(velum_theme_t, zeta_focus), "velum_theme_t: omega_focus must precede zeta_focus");
_Static_assert(offsetof(velum_theme_t, zeta_focus) < offsetof(velum_theme_t, omega_scroll), "velum_theme_t: zeta_focus must precede omega_scroll");
_Static_assert(offsetof(velum_theme_t, omega_scroll) < offsetof(velum_theme_t, zeta_scroll), "velum_theme_t: omega_scroll must precede zeta_scroll");
_Static_assert(offsetof(velum_theme_t, zeta_scroll) < offsetof(velum_theme_t, omega_widget), "velum_theme_t: zeta_scroll must precede omega_widget");
_Static_assert(offsetof(velum_theme_t, omega_widget) < offsetof(velum_theme_t, zeta_widget), "velum_theme_t: omega_widget must precede zeta_widget");
_Static_assert(offsetof(velum_theme_t, zeta_widget) < offsetof(velum_theme_t, ticker_delay), "velum_theme_t: zeta_widget must precede ticker_delay");
_Static_assert(offsetof(velum_theme_t, ticker_delay) < offsetof(velum_theme_t, ticker_speed), "velum_theme_t: ticker_delay must precede ticker_speed");
_Static_assert(offsetof(velum_theme_t, ticker_speed) < offsetof(velum_theme_t, ticker_gap), "velum_theme_t: ticker_speed must precede ticker_gap");
_Static_assert(offsetof(velum_theme_t, ticker_gap) < offsetof(velum_theme_t, scroll_over), "velum_theme_t: ticker_gap must precede scroll_over");
_Static_assert(offsetof(velum_theme_t, scroll_over) < offsetof(velum_theme_t, scroll_resist), "velum_theme_t: scroll_over must precede scroll_resist");
_Static_assert(offsetof(velum_theme_t, scroll_resist) < offsetof(velum_theme_t, scroll_over_delay), "velum_theme_t: scroll_resist must precede scroll_over_delay");
_Static_assert(offsetof(velum_theme_t, scroll_over_delay) < offsetof(velum_theme_t, omega_scroll_band), "velum_theme_t: scroll_over_delay must precede omega_scroll_band");
_Static_assert(offsetof(velum_theme_t, omega_scroll_band) < offsetof(velum_theme_t, zeta_scroll_band), "velum_theme_t: omega_scroll_band must precede zeta_scroll_band");
_Static_assert(offsetof(velum_theme_t, zeta_scroll_band) < offsetof(velum_theme_t, omega_toast), "velum_theme_t: zeta_scroll_band must precede omega_toast");
_Static_assert(offsetof(velum_theme_t, omega_toast) < offsetof(velum_theme_t, zeta_toast), "velum_theme_t: omega_toast must precede zeta_toast");
_Static_assert(offsetof(velum_theme_t, zeta_toast) < offsetof(velum_theme_t, omega_modal), "velum_theme_t: zeta_toast must precede omega_modal");
_Static_assert(offsetof(velum_theme_t, omega_modal) < offsetof(velum_theme_t, zeta_modal), "velum_theme_t: omega_modal must precede zeta_modal");
_Static_assert(offsetof(velum_theme_t, zeta_modal) < offsetof(velum_theme_t, padtest_w), "velum_theme_t: zeta_modal must precede padtest_w");
_Static_assert(offsetof(velum_theme_t, padtest_w) < offsetof(velum_theme_t, padtest_h), "velum_theme_t: padtest_w must precede padtest_h");
_Static_assert(offsetof(velum_theme_t, padtest_h) < offsetof(velum_theme_t, padtest_exit_hold), "velum_theme_t: padtest_h must precede padtest_exit_hold");
_Static_assert(offsetof(velum_theme_t, padtest_exit_hold) < offsetof(velum_theme_t, info_modal_w), "velum_theme_t: padtest_exit_hold must precede info_modal_w");
_Static_assert(offsetof(velum_theme_t, info_modal_w) < offsetof(velum_theme_t, info_modal_max_h), "velum_theme_t: info_modal_w must precede info_modal_max_h");
_Static_assert(offsetof(velum_theme_t, info_modal_max_h) < offsetof(velum_theme_t, section_h), "velum_theme_t: info_modal_max_h must precede section_h");
_Static_assert(offsetof(velum_theme_t, section_h) < offsetof(velum_theme_t, surface_bottom), "velum_theme_t: section_h must precede surface_bottom");
_Static_assert(offsetof(velum_theme_t, surface_bottom) < offsetof(velum_theme_t, text_on_accent), "velum_theme_t: surface_bottom must precede text_on_accent");
_Static_assert(offsetof(velum_theme_t, text_on_accent) < offsetof(velum_theme_t, control_thumb), "velum_theme_t: text_on_accent must precede control_thumb");
_Static_assert(offsetof(velum_theme_t, control_thumb) < offsetof(velum_theme_t, panel_grain), "velum_theme_t: control_thumb must precede panel_grain");
_Static_assert(offsetof(velum_theme_t, panel_grain) < offsetof(velum_theme_t, panel_vignette), "velum_theme_t: panel_grain must precede panel_vignette");
_Static_assert(offsetof(velum_theme_t, panel_vignette) < offsetof(velum_theme_t, panel_inner_border), "velum_theme_t: panel_vignette must precede panel_inner_border");
_Static_assert(offsetof(velum_theme_t, panel_inner_border) < offsetof(velum_theme_t, font_style), "velum_theme_t: panel_inner_border must precede font_style");
_Static_assert(offsetof(velum_theme_t, font_style) < offsetof(velum_theme_t, flags), "velum_theme_t: font_style must precede flags");
_Static_assert(offsetof(velum_theme_t, flags) < offsetof(velum_theme_t, backdrop_blur), "velum_theme_t: flags must precede backdrop_blur");
_Static_assert(offsetof(velum_theme_t, backdrop_blur) < offsetof(velum_theme_t, rail_dim), "velum_theme_t: backdrop_blur must precede rail_dim");
_Static_assert(offsetof(velum_theme_t, rail_dim) < offsetof(velum_theme_t, rail_tab_dim), "velum_theme_t: rail_dim must precede rail_tab_dim");
_Static_assert(offsetof(velum_strings_t, struct_size) == 0, "velum_strings_t.struct_size must stay first");
_Static_assert(offsetof(velum_strings_t, struct_size) < offsetof(velum_strings_t, hint_select), "velum_strings_t: struct_size must precede hint_select");
_Static_assert(offsetof(velum_strings_t, hint_select) < offsetof(velum_strings_t, hint_back), "velum_strings_t: hint_select must precede hint_back");
_Static_assert(offsetof(velum_strings_t, hint_back) < offsetof(velum_strings_t, hint_reset), "velum_strings_t: hint_back must precede hint_reset");
_Static_assert(offsetof(velum_strings_t, hint_reset) < offsetof(velum_strings_t, hint_category), "velum_strings_t: hint_reset must precede hint_category");
_Static_assert(offsetof(velum_strings_t, hint_category) < offsetof(velum_strings_t, cancel), "velum_strings_t: hint_category must precede cancel");
_Static_assert(offsetof(velum_strings_t, cancel) < offsetof(velum_strings_t, confirm), "velum_strings_t: cancel must precede confirm");
_Static_assert(offsetof(velum_strings_t, confirm) < offsetof(velum_strings_t, restart_badge), "velum_strings_t: confirm must precede restart_badge");
_Static_assert(offsetof(velum_strings_t, restart_badge) < offsetof(velum_strings_t, settings_title), "velum_strings_t: restart_badge must precede settings_title");
_Static_assert(offsetof(velum_strings_t, settings_title) < offsetof(velum_strings_t, confirm_title), "velum_strings_t: settings_title must precede confirm_title");
_Static_assert(offsetof(velum_strings_t, confirm_title) < offsetof(velum_strings_t, reset_to_default), "velum_strings_t: confirm_title must precede reset_to_default");
_Static_assert(offsetof(velum_strings_t, reset_to_default) < offsetof(velum_strings_t, page_counter_format), "velum_strings_t: reset_to_default must precede page_counter_format");
_Static_assert(offsetof(velum_strings_t, page_counter_format) < offsetof(velum_strings_t, hint_page), "velum_strings_t: page_counter_format must precede hint_page");
_Static_assert(offsetof(velum_strings_t, hint_page) < offsetof(velum_strings_t, padtest_title), "velum_strings_t: hint_page must precede padtest_title");
_Static_assert(offsetof(velum_strings_t, padtest_title) < offsetof(velum_strings_t, padtest_close), "velum_strings_t: padtest_title must precede padtest_close");
_Static_assert(offsetof(velum_strings_t, padtest_close) < offsetof(velum_strings_t, padtest_hold_exit), "velum_strings_t: padtest_close must precede padtest_hold_exit");
_Static_assert(offsetof(velum_strings_t, padtest_hold_exit) < offsetof(velum_strings_t, padtest_hint), "velum_strings_t: padtest_hold_exit must precede padtest_hint");
_Static_assert(offsetof(velum_strings_t, padtest_hint) < offsetof(velum_strings_t, hint_detail), "velum_strings_t: padtest_hint must precede hint_detail");
_Static_assert(offsetof(velum_strings_t, hint_detail) < offsetof(velum_strings_t, hint_section), "velum_strings_t: hint_detail must precede hint_section");
_Static_assert(offsetof(velum_strings_t, hint_section) < offsetof(velum_strings_t, info_close), "velum_strings_t: hint_section must precede info_close");
_Static_assert(offsetof(velum_strings_t, info_close) < offsetof(velum_strings_t, info_scroll_hint), "velum_strings_t: info_close must precede info_scroll_hint");
_Static_assert(offsetof(velum_config_t, struct_size) == 0, "velum_config_t.struct_size must stay first");
_Static_assert(offsetof(velum_config_t, struct_size) < offsetof(velum_config_t, backend), "velum_config_t: struct_size must precede backend");
_Static_assert(offsetof(velum_config_t, backend) < offsetof(velum_config_t, layout_preset), "velum_config_t: backend must precede layout_preset");
_Static_assert(offsetof(velum_config_t, layout_preset) < offsetof(velum_config_t, theme_preset), "velum_config_t: layout_preset must precede theme_preset");
_Static_assert(offsetof(velum_config_t, theme_preset) < offsetof(velum_config_t, custom_theme), "velum_config_t: theme_preset must precede custom_theme");
_Static_assert(offsetof(velum_config_t, custom_theme) < offsetof(velum_config_t, user_scale), "velum_config_t: custom_theme must precede user_scale");
_Static_assert(offsetof(velum_config_t, user_scale) < offsetof(velum_config_t, locale), "velum_config_t: user_scale must precede locale");
_Static_assert(offsetof(velum_config_t, locale) < offsetof(velum_config_t, strings), "velum_config_t: locale must precede strings");
_Static_assert(offsetof(velum_config_t, strings) < offsetof(velum_config_t, on_action), "velum_config_t: strings must precede on_action");
_Static_assert(offsetof(velum_config_t, on_action) < offsetof(velum_config_t, on_sfx), "velum_config_t: on_action must precede on_sfx");
_Static_assert(offsetof(velum_config_t, on_sfx) < offsetof(velum_config_t, on_closed), "velum_config_t: on_sfx must precede on_closed");
_Static_assert(offsetof(velum_config_t, on_closed) < offsetof(velum_config_t, on_change), "velum_config_t: on_closed must precede on_change");
_Static_assert(offsetof(velum_config_t, on_change) < offsetof(velum_config_t, user), "velum_config_t: on_change must precede user");
_Static_assert(offsetof(velum_config_t, user) < offsetof(velum_config_t, be), "velum_config_t: user must precede be");
_Static_assert(offsetof(velum_config_t, be) < offsetof(velum_config_t, font_path), "velum_config_t: be must precede font_path");
_Static_assert(offsetof(velum_config_t, font_path) < offsetof(velum_config_t, on_log), "velum_config_t: font_path must precede on_log");
_Static_assert(offsetof(velum_config_t, on_log) < offsetof(velum_config_t, on_open), "velum_config_t: on_log must precede on_open");
_Static_assert(offsetof(velum_config_t, on_open) < offsetof(velum_config_t, disable_stick_nav), "velum_config_t: on_open must precede disable_stick_nav");
_Static_assert(offsetof(velum_frame_t, struct_size) == 0, "velum_frame_t.struct_size must stay first");
_Static_assert(offsetof(velum_frame_t, struct_size) < offsetof(velum_frame_t, width), "velum_frame_t: struct_size must precede width");
_Static_assert(offsetof(velum_frame_t, width) < offsetof(velum_frame_t, height), "velum_frame_t: width must precede height");
_Static_assert(offsetof(velum_frame_t, height) < offsetof(velum_frame_t, dpi), "velum_frame_t: height must precede dpi");
_Static_assert(offsetof(velum_frame_t, dpi) < offsetof(velum_frame_t, safe_insets), "velum_frame_t: dpi must precede safe_insets");
_Static_assert(offsetof(velum_frame_t, safe_insets) < offsetof(velum_frame_t, pre_transform_deg), "velum_frame_t: safe_insets must precede pre_transform_deg");
_Static_assert(offsetof(velum_frame_t, pre_transform_deg) < offsetof(velum_frame_t, target_is_srgb), "velum_frame_t: pre_transform_deg must precede target_is_srgb");
_Static_assert(offsetof(velum_frame_t, target_is_srgb) < offsetof(velum_frame_t, backdrop_uv_rect), "velum_frame_t: target_is_srgb must precede backdrop_uv_rect");
_Static_assert(offsetof(velum_frame_t, backdrop_uv_rect) < offsetof(velum_frame_t, backdrop_revision), "velum_frame_t: backdrop_uv_rect must precede backdrop_revision");
_Static_assert(offsetof(velum_frame_t, backdrop_revision) < offsetof(velum_frame_t, be), "velum_frame_t: backdrop_revision must precede be");
_Static_assert(offsetof(velum_api_t, struct_size) == 0, "velum_api_t.struct_size must stay first");
_Static_assert(offsetof(velum_api_t, struct_size) < offsetof(velum_api_t, api_version), "velum_api_t: struct_size must precede api_version");
_Static_assert(offsetof(velum_api_t, api_version) < offsetof(velum_api_t, create), "velum_api_t: api_version must precede create");
_Static_assert(offsetof(velum_api_t, create) < offsetof(velum_api_t, destroy), "velum_api_t: create must precede destroy");
_Static_assert(offsetof(velum_api_t, destroy) < offsetof(velum_api_t, set_schema), "velum_api_t: destroy must precede set_schema");
_Static_assert(offsetof(velum_api_t, set_schema) < offsetof(velum_api_t, submit_gamepad), "velum_api_t: set_schema must precede submit_gamepad");
_Static_assert(offsetof(velum_api_t, submit_gamepad) < offsetof(velum_api_t, submit_pointer), "velum_api_t: submit_gamepad must precede submit_pointer");
_Static_assert(offsetof(velum_api_t, submit_pointer) < offsetof(velum_api_t, open), "velum_api_t: submit_pointer must precede open");
_Static_assert(offsetof(velum_api_t, open) < offsetof(velum_api_t, request_close), "velum_api_t: open must precede request_close");
_Static_assert(offsetof(velum_api_t, request_close) < offsetof(velum_api_t, lifecycle), "velum_api_t: request_close must precede lifecycle");
_Static_assert(offsetof(velum_api_t, lifecycle) < offsetof(velum_api_t, is_capturing_input), "velum_api_t: lifecycle must precede is_capturing_input");
_Static_assert(offsetof(velum_api_t, is_capturing_input) < offsetof(velum_api_t, want_frame), "velum_api_t: is_capturing_input must precede want_frame");
_Static_assert(offsetof(velum_api_t, want_frame) < offsetof(velum_api_t, render), "velum_api_t: want_frame must precede render");
_Static_assert(offsetof(velum_api_t, render) < offsetof(velum_api_t, set_value), "velum_api_t: render must precede set_value");
_Static_assert(offsetof(velum_api_t, set_value) < offsetof(velum_api_t, get_value), "velum_api_t: set_value must precede get_value");
_Static_assert(offsetof(velum_api_t, get_value) < offsetof(velum_api_t, is_modified), "velum_api_t: get_value must precede is_modified");
_Static_assert(offsetof(velum_api_t, is_modified) < offsetof(velum_api_t, needs_restart), "velum_api_t: is_modified must precede needs_restart");
_Static_assert(offsetof(velum_api_t, needs_restart) < offsetof(velum_api_t, post_toast), "velum_api_t: needs_restart must precede post_toast");
_Static_assert(offsetof(velum_api_t, post_toast) < offsetof(velum_api_t, set_theme), "velum_api_t: post_toast must precede set_theme");
_Static_assert(offsetof(velum_api_t, set_theme) < offsetof(velum_api_t, theme_preset), "velum_api_t: set_theme must precede theme_preset");
_Static_assert(offsetof(velum_api_t, theme_preset) < offsetof(velum_api_t, set_gamepad_type), "velum_api_t: theme_preset must precede set_gamepad_type");
_Static_assert(offsetof(velum_api_t, set_gamepad_type) < offsetof(velum_api_t, set_strings), "velum_api_t: set_gamepad_type must precede set_strings");
_Static_assert(offsetof(velum_api_t, set_strings) < offsetof(velum_api_t, open_gamepad_test), "velum_api_t: set_strings must precede open_gamepad_test");
_Static_assert(offsetof(velum_api_t, open_gamepad_test) < offsetof(velum_api_t, set_gamepad_name), "velum_api_t: open_gamepad_test must precede set_gamepad_name");
_Static_assert(offsetof(velum_api_t, set_gamepad_name) < offsetof(velum_api_t, set_on_change), "velum_api_t: set_gamepad_name must precede set_on_change");
_Static_assert(offsetof(velum_api_t, set_on_change) < offsetof(velum_api_t, set_page), "velum_api_t: set_on_change must precede set_page");
_Static_assert(offsetof(velum_api_t, set_page) < offsetof(velum_api_t, set_item_state), "velum_api_t: set_page must precede set_item_state");
_Static_assert(offsetof(velum_api_t, set_item_state) < offsetof(velum_api_t, open_info_modal), "velum_api_t: set_item_state must precede open_info_modal");
_Static_assert(offsetof(velum_api_t, open_info_modal) < offsetof(velum_api_t, post_toast_ex), "velum_api_t: open_info_modal must precede post_toast_ex");
_Static_assert(offsetof(velum_api_t, post_toast_ex) < offsetof(velum_api_t, set_toast_anchor), "velum_api_t: post_toast_ex must precede set_toast_anchor");
_Static_assert(offsetof(velum_api_t, set_toast_anchor) < offsetof(velum_api_t, set_rail_action), "velum_api_t: set_toast_anchor must precede set_rail_action");
_Static_assert(offsetof(velum_api_t, set_rail_action) < offsetof(velum_api_t, set_layout_preset), "velum_api_t: set_rail_action must precede set_layout_preset");
_Static_assert(offsetof(velum_api_t, set_layout_preset) < offsetof(velum_api_t, set_user_scale), "velum_api_t: set_layout_preset must precede set_user_scale");
_Static_assert(offsetof(velum_api_t, set_user_scale) < offsetof(velum_api_t, set_locale), "velum_api_t: set_user_scale must precede set_locale");
_Static_assert(offsetof(velum_api_t, set_locale) < offsetof(velum_api_t, open_page), "velum_api_t: set_locale must precede open_page");
_Static_assert(offsetof(velum_api_t, open_page) < offsetof(velum_api_t, open_confirm_modal), "velum_api_t: open_page must precede open_confirm_modal");
_Static_assert(offsetof(velum_api_t, open_confirm_modal) < offsetof(velum_api_t, set_item_hidden), "velum_api_t: open_confirm_modal must precede set_item_hidden");
_Static_assert(offsetof(velum_api_t, set_item_hidden) < offsetof(velum_api_t, reset_all_defaults), "velum_api_t: set_item_hidden must precede reset_all_defaults");
_Static_assert(offsetof(velum_api_t, reset_all_defaults) < offsetof(velum_api_t, for_each_value), "velum_api_t: reset_all_defaults must precede for_each_value");

#endif

/* ------------------------------------------------------------------------------------------ */
/* The Vulkan backend must refuse an incomplete host cleanly, not crash on the way out.
 *
 * This is the one path that cannot be exercised against a real device in a unit test, and it is
 * also the path a host takes when it forgets a field: attach runs partway down a 40-entry function
 * table, hits a NULL, and unwinds through vk_impl_destroy() with half the Destroy* pointers still
 * unresolved. A segfault there would reach the user as "the menu crashes on startup", so each
 * stage of that unwind is exercised here. */

static PFN_vkVoidFunction fake_gipa_null(VkInstance i, const char *name) {
    (void)i; (void)name;
    return NULL;
}

static PFN_vkVoidFunction fake_gdpa_partial(VkDevice d, const char *name) {
    (void)d;
    if (!name) return NULL;
    /* Only the very first Create* resolves, so VK_LOAD_DEV fails on the second one and the
     * cleanup path runs with one entry point set and almost everything else NULL. */
    if (strcmp(name, "vkCreateBuffer") == 0) return (PFN_vkVoidFunction)fake_gipa_null;
    return NULL;
}

static PFN_vkVoidFunction fake_gipa_partial(VkInstance i, const char *name) {
    (void)i;
    if (!name) return NULL;
    if (strcmp(name, "vkGetDeviceProcAddr") == 0) return (PFN_vkVoidFunction)fake_gdpa_partial;
    if (strcmp(name, "vkGetPhysicalDeviceMemoryProperties") == 0)
        return (PFN_vkVoidFunction)fake_gipa_null;   /* only resolved, never called */
    if (strcmp(name, "vkGetPhysicalDeviceFormatProperties") == 0)
        return (PFN_vkVoidFunction)fake_gipa_null;
    return NULL;
}

/* Fills the four handles a Vulkan attach needs, so each case below varies one thing only. */
static void vk_cfg_with_handles(velum_config_t *cfg, PFN_vkGetInstanceProcAddr gipa) {
    VELUM_INIT_STRUCT(cfg);
    cfg->backend = VELUM_BACKEND_VULKAN;
    cfg->be.vk.instance = (void *)(uintptr_t)1;
    cfg->be.vk.physical_device = (void *)(uintptr_t)1;
    cfg->be.vk.device = (void *)(uintptr_t)1;
    cfg->be.vk.get_instance_proc_addr = (void *)gipa;
}

/* Moves focus to `id` from wherever it is. Up clamps at the top and Down at the bottom, so the
 * walk first rewinds to the first row and then steps forward; the target is always found whatever
 * the starting focus. */
static void focus_id(velum_context_t *c, const char *id) {
    for (int i = 0; i < 64 && c->item > 0; ++i) { pad(c, VELUM_BTN_UP); pad(c, 0); }
    for (int i = 0; i < 64; ++i) {
        const velum_item_t *f = velum_focused_item(c);
        if (f && f->id && strcmp(f->id, id) == 0) return;
        pad(c, VELUM_BTN_DOWN); pad(c, 0);
    }
}

/* on_change reports user-driven value changes and nothing else, and survives a callback that
 * replaces the page or patches a row from underneath it. */
static int g_chg_n = 0;

static char g_chg_id[32];

static velum_value_t g_chg_val;

static velum_context_t *g_chg_ctx = NULL;

static int g_chg_hook = 0;

static velum_page_t g_chg_page;

static velum_item_t g_chg_pitems[1];

static void change_cb(void *user, const char *id, velum_value_t value) {
    (void)user;
    ++g_chg_n;
    snprintf(g_chg_id, sizeof g_chg_id, "%s", (id && *id) ? id : "");
    g_chg_val = value;
    if (!g_chg_ctx) return;
    if (g_chg_hook == 1) {
        API()->set_item_state(g_chg_ctx, "fps", 1, "hooked");
    } else if (g_chg_hook == 2) {
        API()->set_page(g_chg_ctx, "graphics", &g_chg_page);
    }
}

/* Create, replace and destroy a context carrying every owned kind of schema data: item strings,
 * option arrays, action buttons, page headers and a host font path. Leaks here would show up as
 * unbounded growth in a host that swaps language or pages at runtime; the ASan build of this
 * suite is what proves the teardown, this test proves it also stays coherent. */
static void test_schema_lifecycle_cleanup(void) {
    static const char *const k_a[] = { "Alpha", "Bravo", "Charlie" };
    static const char *const k_b[] = { "One", "Two" };
    static velum_action_btn_t btns[2];
    static velum_item_t items[3];
    static velum_page_t pages[2];
    static velum_schema_t sc;

    memset(btns, 0, sizeof btns);
    for (int32_t b = 0; b < 2; ++b) {
        btns[b].struct_size = (uint32_t)sizeof btns[b];
        btns[b].id = b == 0 ? "act_a" : "act_b";
        btns[b].label = b == 0 ? "Apply" : "Discard";
        btns[b].confirm_title = b == 1 ? "Discard changes?" : NULL;
        btns[b].confirm_body = b == 1 ? "Every edit is lost." : NULL;
    }

    memset(items, 0, sizeof items);
    item(&items[0], "opt", "Option", VELUM_ITEM_DROPDOWN);
    items[0].options = k_a; items[0].option_count = 3;
    item(&items[1], "bar", "Actions", VELUM_ITEM_ACTION_BAR);
    items[1].actions = btns; items[1].action_count = 2;
    item(&items[2], "opt2", "Other", VELUM_ITEM_PAGED_LIST);
    items[2].options = k_b; items[2].option_count = 2; items[2].page_size = 1;

    memset(pages, 0, sizeof pages);
    pages[0].struct_size = (uint32_t)sizeof pages[0];
    pages[0].id = "alpha"; pages[0].title = "Alpha"; pages[0].glyph = "A";
    pages[0].items = &items[0]; pages[0].item_count = 2;
    pages[1].struct_size = (uint32_t)sizeof pages[1];
    pages[1].id = "beta"; pages[1].title = "Beta"; pages[1].glyph = "B";
    pages[1].items = &items[2]; pages[1].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "Lifecycle";
    sc.subtitle = "owned copies";
    sc.pages = pages; sc.page_count = 2;

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.font_path = "/nonexistent/velum-lifecycle.ttf";
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "a config with a font path must still create a context");
    if (!c) return;
    CHECK(c->font_path != NULL && strcmp(c->font_path, cfg.font_path) == 0,
          "the host font path must be copied into the context");

    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    CHECK(c->page_count == 2 && c->item_total == 3,
          "the full schema must copy every page and item (%u pages, %u items)",
          c->page_count, c->item_total);
    CHECK(c->items[0].options != k_a && c->items[0].options[0] != k_a[0],
          "option strings must be owned copies, not the host's pointers");
    CHECK(c->items[1].actions != NULL && c->items[1].action_count == 2,
          "action buttons must survive the copy");
    CHECK(c->items[1].actions[1].confirm_title != NULL,
          "a per-button confirmation must survive the copy");
    CHECK(c->pages[0].id != pages[0].id && strcmp(c->pages[0].id, "alpha") == 0,
          "a page id must be an owned copy");

    /* Replacing the schema releases the whole previous copy and takes the new one. */
    API()->set_schema(c, &sc);
    CHECK(c->item_total == 3 && c->page_count == 2, "a schema swap must rebuild the copy");

    /* Replacing one page in place shifts the flat item array and keeps the other page. */
    API()->set_page(c, "beta", &pages[1]);
    CHECK(c->item_total == 3, "a page swap must keep the total item count");
    CHECK(c->pages[1].id != pages[1].id && strcmp(c->pages[1].id, "beta") == 0,
          "the replaced page must own its id");

    /* A patch only touches the named row. */
    API()->set_item_state(c, "opt", 1, "paused");
    CHECK(c->items[0].disabled == 1, "set_item_state must patch the row");

    API()->destroy(c);
}

/* Switching the schema is how a host changes language; values the user already edited must
 * survive it, matched by item id. */
static void test_language_switch_keeps_values(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 400);

    velum_value_t v = { .i = 0, .f = 0.0f };
    v.i = 0;                                   /* fps default is 2 */
    API()->set_value(c, "fps", &v);
    v.i = 0;
    CHECK(API()->get_value(c, "fps", &v) && v.i == 0, "the value must be applied before the switch");
    CHECK(API()->is_modified(c, "fps"), "the edited value must read as modified");

    /* Same ids, different strings: a translation, not a different schema. */
    static velum_item_t tr[4];
    static velum_page_t tpage[2];
    static velum_schema_t sch;
    memcpy(tr, &g_items[0], sizeof tr);
    tr[2].label = "Bildwiederholungsrate";
    memcpy(tpage, g_pages, sizeof tpage);
    tpage[0].items = tr;
    memset(&sch, 0, sizeof sch);
    sch.struct_size = (uint32_t)sizeof sch;
    sch.game_title = "Testspiel";
    sch.pages = tpage;
    sch.page_count = 2;

    API()->set_schema(c, &sch);
    v.i = -1;
    CHECK(API()->get_value(c, "fps", &v) && v.i == 0,
          "the edited value must survive a language switch, got %d", v.i);
    CHECK(API()->is_modified(c, "fps"), "the row must still read as modified after the switch");

    API()->destroy(c);
}

/* Chrome strings: defaults when unset, per-field override when set. */
static void test_chrome_strings(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0, "default cancel string");
    CHECK(strcmp(velum_str(c, VELUM_STR_COUNTER_FMT), "%d / %d") == 0, "default counter format");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_PAGE), "← / →  Page") == 0, "default page hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0, "default detail hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0, "default jump hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_INFO_CLOSE), "Close") == 0, "default info close label");
    CHECK(strcmp(velum_str(c, VELUM_STR_INFO_SCROLL), "↑ / ↓  Scroll") == 0,
          "default info scroll hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_PICK), "Choose") == 0, "default picker verb");
    API()->destroy(c);

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    velum_strings_t cs;
    VELUM_INIT_STRUCT(&cs);
    cs.cancel = "取消";
    cs.settings_title = "设置";
    cs.hint_page = "翻页";
    cs.hint_detail = "说明";
    cs.info_close = "关闭";
    cs.pick = "挑选";
    cfg.strings = &cs;
    /* Everything else left NULL must fall back individually, not wholesale. */

    velum_context_t *z = API()->create(&cfg);
    CHECK(z != NULL, "create with partial strings must succeed");
    if (!z) return;
    CHECK(strcmp(velum_str(z, VELUM_STR_CANCEL), "取消") == 0, "an overridden string is used");
    CHECK(strcmp(velum_str(z, VELUM_STR_SETTINGS), "设置") == 0, "a second override is used");
    CHECK(strcmp(velum_str(z, VELUM_STR_CONFIRM), "Confirm") == 0,
          "an unset string keeps its default, got %s", velum_str(z, VELUM_STR_CONFIRM));
    CHECK(strcmp(velum_str(z, VELUM_STR_HINT_PAGE), "翻页") == 0,
          "a per-field hint_page override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_HINT_DETAIL), "说明") == 0,
          "a per-field hint_detail override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_INFO_CLOSE), "关闭") == 0,
          "a per-field info_close override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_PICK), "挑选") == 0,
          "a per-field pick override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0,
          "an unset hint_section keeps its default, got %s", velum_str(z, VELUM_STR_HINT_SECTION));
    API()->destroy(z);
}

/* Gamepad type selects chrome labels only. GENERIC keeps the historical strings and every
 * face-button family uses position semantics (bottom confirm, right back, left reset). */
static void test_gamepad_type_labels(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
          "GENERIC select keeps the existing default");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "B  Back") == 0, "GENERIC back");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "X  Reset") == 0, "GENERIC reset");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L1 / R1  Category") == 0,
          "GENERIC category");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_PAGE), "← / →  Page") == 0, "GENERIC page");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0, "GENERIC detail");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0, "GENERIC jump");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_XBOX);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0, "XBOX select");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "X  Reset") == 0, "XBOX reset");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "LB / RB  Category") == 0,
          "XBOX category labels the bumpers");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0, "XBOX detail is Y");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "LT / RT  Jump") == 0,
          "XBOX jump labels the analog triggers");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_PLAYSTATION);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "✕  Select") == 0, "PS select is cross");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "○  Back") == 0, "PS back is circle");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "□  Reset") == 0, "PS reset is square");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L1 / R1  Category") == 0, "PS category");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "△  Details") == 0,
          "PS detail is triangle");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0,
          "PS jump keeps the L2 / R2 labels");
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0,
          "non-hint strings are unchanged by the type");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "B  Select") == 0,
          "Switch confirm is the bottom physical B");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "A  Back") == 0,
          "Switch back is the right physical A");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "Y  Reset") == 0,
          "Switch reset is the left physical Y");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L / R  Category") == 0,
          "Switch category labels the shoulders");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "X  Details") == 0,
          "Switch detail is the left physical X");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "ZL / ZR  Jump") == 0,
          "Switch jump labels ZL / ZR");

    /* An unknown type is GENERIC, not a crash and not a leftover value. */
    API()->set_gamepad_type(c, (velum_gamepad_type_t)99);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
          "an out-of-range type falls back to GENERIC");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0,
          "the detail hint follows the same fallback");
    API()->destroy(c);
}

/* A type or string swap while the menu is open keeps page, focus, overlay and lifecycle, and
 * asks for exactly one repaint even when every spring is at rest. */
static void test_gamepad_type_preserves_state(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_DOWN);
    pad(c, 0);
    pad(c, VELUM_BTN_DOWN);
    pad(c, 0);
    pad(c, VELUM_BTN_DOWN);
    pad(c, 0);
    pad(c, VELUM_BTN_A);   /* open the Filter dropdown */
    pad(c, 0);
    advance_ms(c, 650);   /* three focus moves plus the overlay enter must settle */
    render_null(c, 1920, 1080);
    CHECK(c->overlay == 1, "the dropdown must be open before the swap, overlay=%d", c->overlay);

    int32_t page = c->page, item = c->item, sel = c->overlay_sel;
    velum_lifecycle_t st = API()->lifecycle(c);
    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(c->page == page && c->item == item && c->overlay_sel == sel,
          "a type swap must preserve page/focus/overlay selection");
    CHECK(API()->lifecycle(c) == st, "a type swap must not change the lifecycle");

    int32_t frames = 0;
    for (int i = 0; i < 4; ++i)
        frames += API()->want_frame(c, g_now) ? 1 : 0;
    CHECK(frames == 1, "a type swap must request exactly one extra frame, got %d", frames);

    /* The same setter value is a no-op: no frame is requested. */
    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(API()->want_frame(c, g_now) == 0, "setting the same type must not dirty the chrome");

    /* set_strings follows the same contract: state survives and one frame is requested. */
    velum_strings_t s;
    VELUM_INIT_STRUCT(&s);
    s.cancel = "Zurück";
    API()->set_strings(c, &s);
    CHECK(c->page == page && c->item == item && c->overlay_sel == sel,
          "a string swap must preserve page/focus/overlay selection");
    CHECK(API()->want_frame(c, g_now) == 1 && API()->want_frame(c, g_now) == 0,
          "a string swap must request exactly one frame");

    API()->destroy(c);
}

/* Host strings win field by field; a NULL field falls back to the family default, and an
 * incomplete strings struct is ignored entirely instead of hiding the family labels. */
static void test_gamepad_strings_priority(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    velum_strings_t ps;
    VELUM_INIT_STRUCT(&ps);
    ps.cancel = "取消";
    ps.hint_select = "Enter  选择";   /* host wins over the type default */
    ps.hint_back = NULL;              /* NULL falls back to the type default */
    cfg.strings = &ps;

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with partial strings must succeed");
    if (!c) return;

    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "Enter  选择") == 0,
          "a provided hint wins over the family default");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "A  Back") == 0,
          "a NULL hint falls back to the family default, got %s",
          velum_str(c, VELUM_STR_HINT_BACK));
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0, "a non-hint override survives");

    /* A full replacement, then NULL restores the built-in type default. */
    velum_strings_t s;
    VELUM_INIT_STRUCT(&s);
    s.cancel = "Abbrechen";
    s.hint_reset = "Zurücksetzen";
    API()->set_strings(c, &s);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Abbrechen") == 0, "set_strings overrides");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "Zurücksetzen") == 0,
          "set_strings replaces the whole struct, so the host field wins");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "B  Select") == 0,
          "a field dropped by set_strings falls back to the family default");
    API()->set_strings(c, NULL);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0,
          "set_strings(NULL) restores the built-in defaults");
    API()->set_gamepad_type(c, VELUM_GAMEPAD_XBOX);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
          "and the restored chrome still follows the current family");
    API()->destroy(c);

    /* An old host: a strings struct whose struct_size stops before the fields it does not know.
     * Everything below the cut is used and everything past it falls back, per field. */
    velum_strings_t old_s;
    memset(&old_s, 0, sizeof old_s);
    old_s.struct_size = (uint32_t)offsetof(velum_strings_t, confirm);
    old_s.cancel = "legacy";
    old_s.hint_select = NULL;   /* NULL still means "use the family default" */
    old_s.confirm = "OOB";

    velum_config_t old;
    VELUM_INIT_STRUCT(&old);
    old.backend = VELUM_BACKEND_NULL;
    old.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    old.strings = &old_s;
    velum_context_t *o = API()->create(&old);
    CHECK(o != NULL, "create with an old strings struct must succeed");
    if (!o) return;
    API()->set_gamepad_type(o, VELUM_GAMEPAD_PLAYSTATION);
    CHECK(strcmp(velum_str(o, VELUM_STR_CANCEL), "legacy") == 0,
          "a field the old host did declare must be used, got %s",
          velum_str(o, VELUM_STR_CANCEL));
    CHECK(strcmp(velum_str(o, VELUM_STR_HINT_SELECT), "✕  Select") == 0,
          "a NULL field still falls back to the family label, got %s",
          velum_str(o, VELUM_STR_HINT_SELECT));
    CHECK(strcmp(velum_str(o, VELUM_STR_CONFIRM), "Confirm") == 0,
          "a field past its declared end must not be read, got %s",
          velum_str(o, VELUM_STR_CONFIRM));
    API()->destroy(o);
}

/* Every public descriptor is copied with struct_size: a host built against an older header must
 * never have bytes past its declared end read, and everything it did not declare must fall back
 * to the built-in value. Each case poisons the truncated tail so a stray read would be visible. */
static void test_abi_short_structs(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c != NULL, "create for the ABI cases");
    if (!c) return;

    /* 1. A strings struct that ends before the controller-test chrome keeps `cancel` and falls
     * back for the field past its end. */
    velum_strings_t s;
    memset(&s, 0, sizeof s);
    s.struct_size = (uint32_t)offsetof(velum_strings_t, padtest_title);
    s.cancel = "取消";
    s.padtest_title = "OOB";
    API()->set_strings(c, &s);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0,
          "a declared string must survive, got %s", velum_str(c, VELUM_STR_CANCEL));
    CHECK(strcmp(velum_str(c, VELUM_STR_PADTEST_TITLE), "Controller Test") == 0,
          "a field past struct_size must fall back, got %s",
          velum_str(c, VELUM_STR_PADTEST_TITLE));
    API()->destroy(c);

    /* 1b. A strings struct that ends exactly at the detail chrome keeps everything before it and
     * falls back for both the detail hint and the info-modal labels. */
    memset(&s, 0, sizeof s);
    s.struct_size = (uint32_t)offsetof(velum_strings_t, hint_detail);
    s.hint_section = "OOB";
    s.info_close = "OOB";
    s.hint_page = "Seite";
    velum_context_t *sd = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_strings(sd, &s);
    CHECK(strcmp(velum_str(sd, VELUM_STR_HINT_PAGE), "Seite") == 0,
          "a declared string before the cut must survive, got %s",
          velum_str(sd, VELUM_STR_HINT_PAGE));
    CHECK(strcmp(velum_str(sd, VELUM_STR_HINT_DETAIL), "Y  Details") == 0,
          "hint_detail past struct_size must fall back, got %s",
          velum_str(sd, VELUM_STR_HINT_DETAIL));
    CHECK(strcmp(velum_str(sd, VELUM_STR_INFO_CLOSE), "Close") == 0,
          "info_close past struct_size must fall back, got %s",
          velum_str(sd, VELUM_STR_INFO_CLOSE));
    API()->destroy(sd);

    /* 2a. A config that ends at `strings` cannot even address the pointer, so it provides no
     * chrome at all -- the whole block falls back to the family defaults. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    velum_strings_t cs;
    VELUM_INIT_STRUCT(&cs);
    cs.cancel = "OOB";
    cs.hint_select = "OOB";
    cfg.strings = &cs;
    cfg.struct_size = (uint32_t)offsetof(velum_config_t, strings);
    velum_context_t *a = API()->create(&cfg);
    CHECK(a != NULL, "create with a config ending at strings");
    if (a) {
        CHECK(strcmp(velum_str(a, VELUM_STR_CANCEL), "Cancel") == 0,
              "an undeclared strings pointer must fall back entirely");
        CHECK(strcmp(velum_str(a, VELUM_STR_HINT_SELECT), "A  Select") == 0,
              "and the family labels stay reachable");
        API()->destroy(a);
    }

    /* 2b. A config that ends *inside* the pointer declares nothing either: a half pointer is not
     * an address. The chrome must not be read through it. */
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.strings = &cs;
    cfg.struct_size = (uint32_t)(offsetof(velum_config_t, strings) + 2);
    velum_context_t *b = API()->create(&cfg);
    CHECK(b != NULL, "create with a config ending inside strings");
    if (b) {
        CHECK(strcmp(velum_str(b, VELUM_STR_CANCEL), "Cancel") == 0,
              "a partially declared pointer must not be dereferenced, got %s",
              velum_str(b, VELUM_STR_CANCEL));
        API()->destroy(b);
    }

    /* 3. A custom theme that ends before the controller-test tokens: the palette it did declare
     * is kept and every missing token is completed, never read as garbage. */
    velum_theme_t def;
    API()->theme_preset(&def, VELUM_THEME_CONSOLE_OBSIDIAN);

    velum_theme_t short_t = def;
    short_t.struct_size = (uint32_t)offsetof(velum_theme_t, padtest_w);
    short_t.accent = (velum_color_t){ 0.9f, 0.2f, 0.4f, 1.0f };
    short_t.padtest_w = 999.0f;
    short_t.padtest_h = 999.0f;
    short_t.padtest_exit_hold = 99.0f;

    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &short_t;
    velum_context_t *t = API()->create(&cfg);
    CHECK(t != NULL, "create with a short custom theme");
    if (t) {
        CHECK(t->theme.accent.r == 0.9f, "the declared accent must be kept, got %.2f",
              (double)t->theme.accent.r);
        CHECK(t->theme.padtest_w == def.padtest_w && t->theme.padtest_h == def.padtest_h &&
              t->theme.padtest_exit_hold == def.padtest_exit_hold,
              "the truncated tokens must be completed, got %.1f/%.1f/%.2f",
              (double)t->theme.padtest_w, (double)t->theme.padtest_h,
              (double)t->theme.padtest_exit_hold);

        /* A runtime swap of the same shape completes the same way... */
        velum_theme_t other = def;
        other.struct_size = (uint32_t)offsetof(velum_theme_t, padtest_w);
        other.accent = (velum_color_t){ 0.1f, 0.2f, 0.9f, 1.0f };
        other.padtest_w = 999.0f;
        other.padtest_h = 999.0f;
        other.padtest_exit_hold = 99.0f;
        API()->set_theme(t, &other);
        CHECK(t->theme.accent.b == 0.9f, "set_theme must adopt the short theme's palette");
        CHECK(t->theme.padtest_w == def.padtest_w && t->theme.padtest_h == def.padtest_h &&
              t->theme.padtest_exit_hold == def.padtest_exit_hold,
              "set_theme must complete the truncated tokens");

        /* ...and NULL goes back to the theme the host configured, still complete. */
        API()->set_theme(t, NULL);
        CHECK(t->theme.accent.r == 0.9f, "set_theme(NULL) restores the custom theme");
        CHECK(t->theme.padtest_w == def.padtest_w && t->theme.padtest_exit_hold == def.padtest_exit_hold,
              "the restored custom theme must still be complete");
        API()->destroy(t);
    }

    /* 3b. A theme that ends at the info-modal tokens: the three appended geometry values are
     * completed from the defaults, never read as garbage past the host's struct. */
    velum_theme_t info_t = def;
    info_t.struct_size = (uint32_t)offsetof(velum_theme_t, info_modal_w);
    info_t.accent = (velum_color_t){ 0.2f, 0.8f, 0.3f, 1.0f };
    info_t.info_modal_w = 9999.0f;
    info_t.info_modal_max_h = 9999.0f;
    info_t.section_h = 9999.0f;

    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &info_t;
    velum_context_t *it2 = API()->create(&cfg);
    CHECK(it2 != NULL, "create with a theme that ends at the info tokens");
    if (it2) {
        CHECK(it2->theme.accent.g == 0.8f, "the declared palette must be kept");
        CHECK(it2->theme.info_modal_w == def.info_modal_w &&
              it2->theme.info_modal_max_h == def.info_modal_max_h &&
              it2->theme.section_h == def.section_h,
              "the info-modal tokens must be completed, got %.0f/%.0f/%.0f",
              (double)it2->theme.info_modal_w, (double)it2->theme.info_modal_max_h,
              (double)it2->theme.section_h);
        API()->destroy(it2);
    }

    /* 4. A pointer event that ends before `scroll_dy` is a no-op, not a huge scroll. */
    static velum_item_t rows[20];
    static velum_page_t rpage[1];
    static velum_schema_t rschema;
    static char rids[20][16], rlabels[20][16];
    for (int i = 0; i < 20; ++i) {
        snprintf(rids[i], sizeof rids[i], "r%d", i);
        snprintf(rlabels[i], sizeof rlabels[i], "Row %d", i);
        item(&rows[i], rids[i], rlabels[i], VELUM_ITEM_SWITCH);
    }
    memset(rpage, 0, sizeof rpage);
    rpage[0].struct_size = (uint32_t)sizeof rpage[0];
    rpage[0].id = "long"; rpage[0].title = "Long";
    rpage[0].items = rows; rpage[0].item_count = 20;
    memset(&rschema, 0, sizeof rschema);
    rschema.struct_size = (uint32_t)sizeof rschema;
    rschema.game_title = "G"; rschema.pages = rpage; rschema.page_count = 1;

    velum_context_t *p = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(p, &rschema);
    API()->open(p, g_now);
    advance_ms(p, 600);
    render_null(p, 1920, 1080);
    CHECK(p->scroll_max > 0.0f, "the pointer case needs a scrollable list");

    velum_pointer_t sp;
    memset(&sp, 0, sizeof sp);
    sp.struct_size = (uint32_t)offsetof(velum_pointer_t, scroll_dy);
    sp.kind = VELUM_POINTER_SCROLL;
    sp.x = 600.0f; sp.y = 300.0f;
    sp.scroll_dy = 99.0f;
    API()->submit_pointer(p, &sp, g_now);
    (void)API()->want_frame(p, g_now);
    CHECK(p->scroll_target == 0.0f && p->scroll_band == 0.0f,
          "an unscrollable descriptor must not scroll: target=%.2f band=%.2f",
          (double)p->scroll_target, (double)p->scroll_band);
    CHECK(!p->wheel_mode, "an undeclared scroll_dy must not start a wheel gesture");
    API()->destroy(p);

    /* 5. A schema item that ends before the appended confirm fields reads as "not provided". */
    static velum_item_t short_item;
    static velum_page_t ipage[1];
    static velum_schema_t ischema;
    memset(&short_item, 0, sizeof short_item);
    short_item.struct_size = (uint32_t)offsetof(velum_item_t, confirm_title);
    short_item.id = "only";
    short_item.label = "Only";
    short_item.kind = VELUM_ITEM_ROW;
    short_item.is_static = 0;
    short_item.confirm_title = "OOB";
    short_item.confirm_body = "OOB";
    memset(ipage, 0, sizeof ipage);
    ipage[0].struct_size = (uint32_t)sizeof ipage[0];
    ipage[0].id = "p"; ipage[0].title = "P";
    ipage[0].items = &short_item; ipage[0].item_count = 1;
    memset(&ischema, 0, sizeof ischema);
    ischema.struct_size = (uint32_t)sizeof ischema;
    ischema.game_title = "G"; ischema.pages = ipage; ischema.page_count = 1;

    velum_context_t *it = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(it, &ischema);
    CHECK(it->item_total == 1, "the short item must still be adopted");
    CHECK(it->items[0].confirm_title == NULL && it->items[0].confirm_body == NULL,
          "fields past a short item's struct_size must read as absent");
    CHECK(it->items[0].id && strcmp(it->items[0].id, "only") == 0,
          "the fields inside struct_size must be copied");
    API()->destroy(it);

    /* 6. An item that ends before the appended static presentation fields reads as "not
     * provided": a section style of 0 and no detail text, never garbage. */
    static velum_item_t static_item_short;
    static velum_page_t spage[1];
    static velum_schema_t sschema;
    memset(&static_item_short, 0, sizeof static_item_short);
    static_item_short.struct_size = (uint32_t)offsetof(velum_item_t, static_style);
    static_item_short.id = "s";
    static_item_short.label = "S";
    static_item_short.kind = VELUM_ITEM_ROW;
    static_item_short.is_static = 0;
    static_item_short.static_style = VELUM_STATIC_NOTE_WARN;   /* past the declared end */
    static_item_short.detail_text = "OOB";
    memset(spage, 0, sizeof spage);
    spage[0].struct_size = (uint32_t)sizeof spage[0];
    spage[0].id = "p"; spage[0].title = "P";
    spage[0].items = &static_item_short; spage[0].item_count = 1;
    memset(&sschema, 0, sizeof sschema);
    sschema.struct_size = (uint32_t)sizeof sschema;
    sschema.game_title = "G"; sschema.pages = spage; sschema.page_count = 1;

    velum_context_t *sc_ctx = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(sc_ctx, &sschema);
    CHECK(sc_ctx->item_total == 1, "the short static item must still be adopted");
    CHECK(sc_ctx->items[0].static_style == VELUM_STATIC_SECTION,
          "a static_style past struct_size must read as the first enum value, got %d",
          (int)sc_ctx->items[0].static_style);
    CHECK(sc_ctx->items[0].detail_text == NULL,
          "a detail_text past struct_size must read as absent");
    API()->destroy(sc_ctx);

    /* 7. An item that ends before the appended action-strip fields reads as "no buttons": the
     * array pointer is NULL and the count is zero, so a short descriptor can never be walked as
     * a strip of garbage. */
    static velum_item_t bar_short;
    static velum_action_btn_t bar_btns[2];
    static velum_page_t bpage[1];
    static velum_schema_t bschema;
    memset(bar_btns, 0, sizeof bar_btns);
    bar_btns[0].struct_size = (uint32_t)sizeof bar_btns[0];
    bar_btns[0].id = "b0"; bar_btns[0].label = "Zero";
    bar_btns[1].struct_size = (uint32_t)sizeof bar_btns[1];
    bar_btns[1].id = "b1"; bar_btns[1].label = "One";
    memset(&bar_short, 0, sizeof bar_short);
    bar_short.struct_size = (uint32_t)offsetof(velum_item_t, actions);
    bar_short.id = "bar";
    bar_short.label = "Bar";
    bar_short.kind = VELUM_ITEM_ACTION_BAR;
    bar_short.is_static = 0;
    bar_short.actions = bar_btns;      /* past the declared end */
    bar_short.action_count = 2;
    memset(bpage, 0, sizeof bpage);
    bpage[0].struct_size = (uint32_t)sizeof bpage[0];
    bpage[0].id = "p"; bpage[0].title = "P";
    bpage[0].items = &bar_short; bpage[0].item_count = 1;
    memset(&bschema, 0, sizeof bschema);
    bschema.struct_size = (uint32_t)sizeof bschema;
    bschema.game_title = "G"; bschema.pages = bpage; bschema.page_count = 1;

    velum_context_t *bc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(bc, &bschema);
    CHECK(bc->item_total == 1, "the short strip must still be adopted");
    CHECK(bc->items[0].actions == NULL,
          "an actions pointer past struct_size must read as absent");
    CHECK(bc->items[0].action_count == 0,
          "an action_count past struct_size must read as zero, got %u",
          bc->items[0].action_count);
    API()->destroy(bc);
}

static void test_vk_attach_guards(void) {
    const velum_api_t *api = API();

    /* 1. Nothing provided at all. */
    {
        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_VULKAN;
        CHECK(api->create(&cfg) == NULL, "a Vulkan config with no handles must be refused");
    }

    /* 2. Handles present, but the loader resolves nothing. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_null);
        CHECK(api->create(&cfg) == NULL,
              "a Vulkan loader that resolves nothing must be refused");
    }

    /* 3. A loader that answers the device queries and exactly one entry point, so attach fails
     *    inside VK_LOAD_DEV with a partly-built table to unwind. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_partial);
        CHECK(api->create(&cfg) == NULL,
              "a half-resolved entry-point table must be refused, not crash on cleanup");
    }

    /* 4. No get_device_proc_addr, and an instance loader that cannot supply one. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_null);
        cfg.be.vk.get_device_proc_addr = NULL;
        CHECK(api->create(&cfg) == NULL,
              "a Vulkan config without vkGetDeviceProcAddr must be refused");
    }

    /* A NULL-backend context must still work afterwards: a failed attach may not leave anything
     * global behind. */
    {
        velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
        CHECK(c != NULL, "a NULL-backend context must still be creatable after failed attaches");
        if (c) api->destroy(c);
    }
}

/* The built artifact's name differs by platform; both tests below load the real library, so
 * they share one spelling of it. Under MSVC the DLL lives in the build_windows.py output directory,
 * not in build/ next to the test binary. */
#ifndef VELUM_TEST_SHLIB
#if defined(__APPLE__)
#define VELUM_TEST_SHLIB "build/libvelum.dylib"
#elif defined(_WIN32)
#define VELUM_TEST_SHLIB "build/windows/velum.dll"
#else
#define VELUM_TEST_SHLIB "build/libvelum.so"
#endif
#endif

static void test_dlopen(void) {
#if defined(_WIN32)
    HMODULE h = LoadLibraryA(VELUM_TEST_SHLIB);
    if (!h) {
        fprintf(stderr, "note: dlopen check skipped (%s, error %lu)\n",
                VELUM_TEST_SHLIB, (unsigned long)GetLastError());
        return;
    }
    typedef const velum_api_t *(*get_api_fn)(uint32_t);
    FARPROC raw = GetProcAddress(h, "velum_get_api");
    CHECK(raw != NULL, "velum_get_api must be exported");
    get_api_fn get = NULL;
    if (raw) memcpy(&get, &raw, sizeof get);
#else
    void *h = dlopen(VELUM_TEST_SHLIB, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "note: dlopen check skipped (%s)\n", dlerror());
        return;
    }
    typedef const velum_api_t *(*get_api_fn)(uint32_t);
    get_api_fn get = (get_api_fn)dlsym(h, "velum_get_api");
    CHECK(get != NULL, "velum_get_api must be exported");
#endif
    if (get) {
        const velum_api_t *api = get(VELUM_API_VERSION);
        CHECK(api != NULL, "the exported table must answer the current version");
        if (api) {
            CHECK(api->api_version == VELUM_API_VERSION, "the table must report its version");
            CHECK(api->create && api->render && api->want_frame, "the table must be populated");
            CHECK(api->set_gamepad_type && api->set_strings,
                  "the appended chrome setters must be populated");
            CHECK(api->open_gamepad_test && api->set_gamepad_name,
                  "the appended controller-test entry points must be populated");
            CHECK(api->post_toast_ex, "the appended typed toast entry point must be populated");
            CHECK(api->set_toast_anchor,
                  "the appended toast-anchor setter must be populated");
        }
        CHECK(get(VELUM_API_VERSION + 7) == NULL, "an unknown version must return NULL");
    }
#if defined(_WIN32)
    FreeLibrary(h);
#else
    dlclose(h);
#endif
}

/* set_page replaces one page in place: other pages keep their values and restart baselines, the
 * page's own title survives a NULL, focus is restored by id, and a stale overlay is dropped. */
static void test_set_page_preserves_other_pages(void) {
    static velum_item_t g_items2[4];
    static velum_page_t g_pages2[2];
    static velum_schema_t g_scope;
    static const char *const k_opts3[] = { "A", "B", "C" };

    item(&g_items2[0], "sr", "Super Resolution", VELUM_ITEM_SWITCH);
    g_items2[0].has_default = 1;
    item(&g_items2[1], "fps", "Frame Rate", VELUM_ITEM_SEGMENTED);
    g_items2[1].value.i = 2; g_items2[1].default_value.i = 2; g_items2[1].has_default = 1;
    g_items2[1].options = k_fps; g_items2[1].option_count = 5;
    g_items2[1].apply_mode = VELUM_APPLY_RESTART_REQUIRED;
    item(&g_items2[2], "c1", "First code", VELUM_ITEM_SWITCH);
    item(&g_items2[3], "c2", "Second code", VELUM_ITEM_PAGED_LIST);
    g_items2[3].options = k_opts3; g_items2[3].option_count = 3; g_items2[3].page_size = 2;

    memset(g_pages2, 0, sizeof g_pages2);
    g_pages2[0].struct_size = (uint32_t)sizeof g_pages2[0];
    g_pages2[0].id = "graphics"; g_pages2[0].title = "Graphics"; g_pages2[0].glyph = "G";
    g_pages2[0].items = &g_items2[0]; g_pages2[0].item_count = 2;
    g_pages2[1].struct_size = (uint32_t)sizeof g_pages2[1];
    g_pages2[1].id = "cheats"; g_pages2[1].title = "Cheats"; g_pages2[1].glyph = "C";
    g_pages2[1].items = &g_items2[2]; g_pages2[1].item_count = 2;

    memset(&g_scope, 0, sizeof g_scope);
    g_scope.struct_size = (uint32_t)sizeof g_scope;
    g_scope.game_title = "G"; g_scope.pages = g_pages2; g_scope.page_count = 2;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_scope);
    API()->open(c, g_now);
    advance_ms(c, 700);

    /* Leave a restart-pending edit on the page we are not replacing. */
    velum_value_t v;
    memset(&v, 0, sizeof v);
    v.i = 4;
    API()->set_value(c, "fps", &v);
    CHECK(API()->needs_restart(c), "the fixture needs a restart-pending value");

    pad(c, VELUM_BTN_R1); pad(c, 0);
    render_null(c, 1920, 1080);
    focus_id(c, "c2");
    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "c2") == 0, "focus must be on c2 before the swap");

    /* Replace the cheats page: c2 survives at a new index, a row is added, title/glyph NULL. */
    static velum_item_t n_items[3];
    static velum_page_t n_page;
    item(&n_items[0], "c0new", "Brand new", VELUM_ITEM_SWITCH);
    item(&n_items[1], "c2", "Second code", VELUM_ITEM_PAGED_LIST);
    n_items[1].options = k_opts3; n_items[1].option_count = 3; n_items[1].page_size = 2;
    n_items[1].value.i = 1;
    item(&n_items[2], "c3", "Third code", VELUM_ITEM_SWITCH);
    memset(&n_page, 0, sizeof n_page);
    n_page.struct_size = (uint32_t)sizeof n_page;
    n_page.id = "cheats";
    n_page.title = NULL;         /* keep the existing title */
    n_page.glyph = NULL;         /* and the existing glyph */
    n_page.items = n_items; n_page.item_count = 3;

    API()->set_page(c, "cheats", &n_page);
    CHECK(c->page_count == 2, "set_page must not add or remove pages");
    CHECK(c->pages[1].title && strcmp(c->pages[1].title, "Cheats") == 0,
          "a NULL title must keep the page's own, got %s",
          c->pages[1].title ? c->pages[1].title : "(null)");
    CHECK(c->pages[1].glyph && strcmp(c->pages[1].glyph, "C") == 0,
          "a NULL glyph must keep the page's own");
    CHECK(c->pages[1].item_count == 3, "the page must carry the new count");
    CHECK(c->item_total == 5, "the flat array must be resized, got %u", c->item_total);

    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "c2") == 0,
          "focus must follow the row's id, got %s", f && f->id ? f->id : "(none)");
    CHECK(c->item == 1, "c2 now sits at focus index 1, got %d", c->item);
    CHECK(API()->get_value(c, "c2", &v) && v.i == 1,
          "a surviving row keeps the value the host passed, got %d", v.i);

    /* The other page is untouched: value and restart baseline both survived. */
    CHECK(API()->get_value(c, "fps", &v) && v.i == 4,
          "the untouched page must keep its value, got %d", v.i);
    CHECK(API()->needs_restart(c), "the untouched page must keep its restart baseline");

    /* Replacing again with a page that no longer contains the focused id: focus resets. */
    render_null(c, 1920, 1080);
    c->scroll_target = 40.0f;      /* give the reset something to clear */
    static velum_page_t e_page;
    item(&n_items[0], "only", "Only row", VELUM_ITEM_SWITCH);
    memset(&e_page, 0, sizeof e_page);
    e_page.struct_size = (uint32_t)sizeof e_page;
    e_page.id = "cheats";
    e_page.items = n_items; e_page.item_count = 1;
    API()->set_page(c, "cheats", &e_page);
    CHECK(c->item == 0, "a missing focused id must reset focus to the top, got %d", c->item);
    CHECK(c->scroll_target == 0.0f, "a reset focus must also reset the scroll, got %.1f",
          (double)c->scroll_target);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "only") == 0, "focus must land on the new first row");

    /* A stale option overlay cannot outlive the page it was built from. */
    static velum_item_t o_items[1];
    static velum_page_t o_page;
    item(&o_items[0], "pick", "Pick", VELUM_ITEM_PAGED_LIST);
    o_items[0].options = k_opts3; o_items[0].option_count = 3; o_items[0].page_size = 2;
    memset(&o_page, 0, sizeof o_page);
    o_page.struct_size = (uint32_t)sizeof o_page;
    o_page.id = "cheats";
    o_page.items = o_items; o_page.item_count = 1;
    API()->set_page(c, "cheats", &o_page);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "the fixture must open the option list");
    API()->set_page(c, "cheats", &e_page);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "set_page must drop a stale overlay, got %d",
          c->overlay);
    API()->destroy(c);
}

/* set_item_state patches one row's runtime chrome without moving focus or rebuilding a page. */
static void test_set_item_state(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus must be on the second row, got %d", c->item);

    const velum_item_t *sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr != NULL, "the fixture must contain sr");
    if (!sr) { API()->destroy(c); return; }

    API()->set_item_state(c, "sr", 1, "2 / 6");
    sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr && sr->disabled == 1, "set_item_state must disable the row");
    CHECK(sr && sr->right_badge && strcmp(sr->right_badge, "2 / 6") == 0,
          "set_item_state must set the badge, got %s",
          sr && sr->right_badge ? sr->right_badge : "(null)");
    CHECK(c->item == 1, "patching a row must not move focus, got %d", c->item);

    /* -1 and NULL mean "leave it alone". */
    API()->set_item_state(c, "sr", -1, NULL);
    sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr && sr->disabled == 1, "-1 must leave the disabled flag alone");
    CHECK(sr && sr->right_badge && strcmp(sr->right_badge, "2 / 6") == 0,
          "NULL must leave the badge alone");

    /* An empty string clears the badge. */
    API()->set_item_state(c, "sr", 0, "");
    sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr && sr->disabled == 0, "0 must re-enable the row");
    CHECK(sr && sr->right_badge == NULL, "an empty badge must be freed, got %s",
          sr && sr->right_badge ? sr->right_badge : "(null)");

    /* An unknown id is a no-op, not a crash. */
    int32_t before = c->item;
    API()->set_item_state(c, "nope", 1, "x");
    CHECK(c->item == before, "an unknown id must change nothing");

    /* The badge draws in the row, in the control column. Only a ROW draws its right_badge, so
     * the draw half of this test uses the ROW on the second page. */
    pad(c, VELUM_BTN_R1); pad(c, 0);      /* page 1: "resetall" is a ROW */
    render_null(c, 1920, 1080);
    API()->set_item_state(c, "resetall", -1, "2 / 6");
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "2 / 6", 1) != NULL, "a ROW's right badge must be drawn");
    API()->destroy(c);
}

static void test_on_change_callback(void) {
    static const char *const k_hook_opts[] = { "Off", "On" };

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 700);
    API()->set_on_change(c, change_cb);
    g_chg_ctx = c;
    g_chg_hook = 0;

    /* A switch toggle. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "sr");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 1, "a switch toggle must report once, got %d", g_chg_n);
    CHECK(strcmp(g_chg_id, "sr") == 0, "the reported id must be the row's, got %s", g_chg_id);
    CHECK(g_chg_val.i == 1, "the reported value must be the new one, got %d", g_chg_val.i);

    /* A slider step. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "sharp");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "sharp") == 0,
          "a slider step must report once (n=%d id=%s)", g_chg_n, g_chg_id);
    CHECK(g_chg_val.f > 60.0f, "the slider value must have stepped, got %.1f",
          (double)g_chg_val.f);

    /* A segmented step, and the same key at the boundary: no change, no report. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "fps");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "fps") == 0,
          "a segmented step must report once (n=%d)", g_chg_n);
    CHECK(g_chg_val.i == 3, "the value must have stepped from 2 to 3, got %d", g_chg_val.i);

    velum_value_t v;
    memset(&v, 0, sizeof v);
    v.i = 4;
    API()->set_value(c, "fps", &v);
    g_chg_n = 0; g_chg_id[0] = 0;
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 0, "a step that clamps to the same value must not report, got %d", g_chg_n);

    /* A host set_value is not a user change. */
    g_chg_n = 0;
    API()->set_value(c, "fps", &v);
    CHECK(g_chg_n == 0, "set_value must never report, got %d", g_chg_n);

    /* X resets to the default and reports it. */
    g_chg_n = 0; g_chg_id[0] = 0;
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "fps") == 0, "X must report the reset");
    CHECK(g_chg_val.i == 2, "the reset must report the default, got %d", g_chg_val.i);

    /* Committing an option list reports once. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "filter");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "the fixture must open the filter list");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "filter") == 0,
          "committing a list must report once (n=%d id=%s)", g_chg_n, g_chg_id);

    /* A callback that patches a row from inside the report is safe. */
    g_chg_hook = 1;
    g_chg_n = 0;
    focus_id(c, "sr");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    const velum_item_t *fps = velum_find_item(c, "fps", NULL, NULL);
    CHECK(g_chg_n == 1, "the hooked change must still report once");
    CHECK(fps && fps->disabled == 1, "the callback's patch must have landed");
    CHECK(fps && fps->right_badge && strcmp(fps->right_badge, "hooked") == 0,
          "the callback's badge must have landed");
    CHECK(API()->lifecycle(c) != VELUM_STATE_CLOSING_WAIT_RELEASE,
          "the menu must still be open after a re-entrant patch");
    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the layout must still run after a re-entrant patch");

    /* Detaching stops the reporting. */
    API()->set_on_change(c, NULL);
    g_chg_hook = 0;
    g_chg_n = 0;
    focus_id(c, "sr");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 0, "a detached callback must not fire, got %d", g_chg_n);
    API()->destroy(c);

    /* A callback that replaces the whole page from inside the report must not crash. */
    g_chg_page.struct_size = (uint32_t)sizeof g_chg_page;
    memset(&g_chg_page, 0, sizeof g_chg_page);
    g_chg_page.struct_size = (uint32_t)sizeof g_chg_page;
    g_chg_page.id = "graphics";
    g_chg_page.title = "Replaced";
    g_chg_page.items = g_chg_pitems; g_chg_page.item_count = 1;
    memset(&g_chg_pitems[0], 0, sizeof g_chg_pitems[0]);
    g_chg_pitems[0].struct_size = (uint32_t)sizeof g_chg_pitems[0];
    g_chg_pitems[0].id = "only";
    g_chg_pitems[0].label = "Only";
    g_chg_pitems[0].kind = VELUM_ITEM_SEGMENTED;
    g_chg_pitems[0].is_static = 0;
    g_chg_pitems[0].options = k_hook_opts; g_chg_pitems[0].option_count = 2;

    velum_context_t *rc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(rc, &g_schema);
    API()->open(rc, g_now);
    advance_ms(rc, 700);
    API()->set_on_change(rc, change_cb);
    g_chg_ctx = rc;
    g_chg_hook = 2;
    g_chg_n = 0;
    pad(rc, VELUM_BTN_RIGHT); pad(rc, 0);      /* toggles sr, callback replaces page 0 */
    CHECK(g_chg_n == 1, "the replacing change must report once, got %d", g_chg_n);
    CHECK(rc->pages[0].item_count == 1, "the callback's page must have landed");
    CHECK(rc->item_total >= 2, "the flat array must have been rebuilt, got %u", rc->item_total);
    render_null(rc, 1920, 1080);
    CHECK(rc->cmd_n > 0, "the layout must still run after a re-entrant set_page");
    g_chg_hook = 0;
    g_chg_ctx = NULL;
    API()->destroy(rc);
}

/* The host owns its memory, the context owns its own: a chrome struct, a locale and every schema
 * string are copied on the way in, so a host may free or reuse them the moment the call returns.
 * Each case poisons the caller's buffer afterwards and asserts the library kept the original. */
static void test_owned_copies(void) {
    /* A chrome struct built from mutable stack storage: overwrite it after create(). */
    char cancel[16], hint[32], locale[16];
    strcpy(cancel, "Abbrechen");
    strcpy(hint, "B  Zurück");
    strcpy(locale, "de-DE");

    velum_strings_t s;
    VELUM_INIT_STRUCT(&s);
    s.cancel = cancel;
    s.hint_back = hint;

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.strings = &s;
    cfg.locale = locale;

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with borrowed strings must succeed");
    if (!c) return;

    /* The host's buffers are now garbage; the context must not be reading through them. */
    memset(cancel, 'X', sizeof cancel - 1);
    cancel[sizeof cancel - 1] = '\0';
    memset(hint, 'X', sizeof hint - 1);
    hint[sizeof hint - 1] = '\0';
    memset(locale, 'X', sizeof locale - 1);
    locale[sizeof locale - 1] = '\0';

    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Abbrechen") == 0,
          "the chrome must be deep-copied, got %s", velum_str(c, VELUM_STR_CANCEL));
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "B  Zurück") == 0,
          "every provided hint must be deep-copied, got %s", velum_str(c, VELUM_STR_HINT_BACK));
    CHECK(c->locale && strcmp(c->locale, "de-DE") == 0,
          "the locale must be deep-copied, got %s", c->locale ? c->locale : "(null)");
    CHECK(c->cfg.locale == c->locale,
          "the context must point cfg.locale at its own copy, not at the host's buffer");
    CHECK(c->cfg.strings == NULL, "the context must never retain the host's own struct");

    /* set_strings follows the same contract. */
    char later[16];
    strcpy(later, "Zurück");
    velum_strings_t s2;
    VELUM_INIT_STRUCT(&s2);
    s2.cancel = later;
    API()->set_strings(c, &s2);
    memset(later, 'Y', sizeof later - 1);
    later[sizeof later - 1] = '\0';
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Zurück") == 0,
          "set_strings must deep-copy too, got %s", velum_str(c, VELUM_STR_CANCEL));

    /* A schema string is copied the same way: poison the id/label after set_schema. */
    velum_item_t it;
    memset(&it, 0, sizeof it);
    it.struct_size = (uint32_t)sizeof it;
    char item_id[16], item_label[24];
    strcpy(item_id, "motion");
    strcpy(item_label, "Motion Blur");
    it.id = item_id;
    it.label = item_label;
    it.kind = VELUM_ITEM_SWITCH;

    velum_page_t page;
    memset(&page, 0, sizeof page);
    page.struct_size = (uint32_t)sizeof page;
    page.id = "p";
    page.items = &it;
    page.item_count = 1;

    velum_schema_t schema;
    memset(&schema, 0, sizeof schema);
    schema.struct_size = (uint32_t)sizeof schema;
    schema.pages = &page;
    schema.page_count = 1;
    API()->set_schema(c, &schema);

    memset(item_id, 'Z', sizeof item_id - 1);
    item_id[sizeof item_id - 1] = '\0';
    memset(item_label, 'Z', sizeof item_label - 1);
    item_label[sizeof item_label - 1] = '\0';

    CHECK(c->item_total == 1, "the schema must have landed, got %u", c->item_total);
    CHECK(strcmp(c->items[0].id, "motion") == 0, "the item id must be deep-copied, got %s",
          c->items[0].id);
    CHECK(strcmp(c->items[0].label, "Motion Blur") == 0,
          "the item label must be deep-copied, got %s", c->items[0].label);

    API()->destroy(c);
}

/* A host built against an older header hands a shorter velum_item_t. The array must be stepped by
 * that descriptor's own struct_size, so element 1 is read where it actually starts, and every
 * appended field of a truncated element must read as zero, never as the neighbouring bytes. */
static void test_packed_truncated_items(void) {
    enum { N = 2 };
    const size_t stride = offsetof(velum_item_t, static_style);   /* ends before the appended tail */

    /* A raw byte buffer holding two elements packed at `stride`. The elements themselves are
     * zero-initialised (an unset pointer in a descriptor is legal), and the tail past the last
     * element is poisoned: a read that steps by the header's size instead of the declared one
     * lands in that guard and copies 0xA5 bytes as a pointer. */
    const size_t guard = sizeof(velum_item_t);
    unsigned char *buf = (unsigned char *)calloc(N * stride + guard, 1);
    CHECK(buf != NULL, "the packed buffer must allocate");
    if (!buf) return;
    memset(buf + (size_t)N * stride, 0xA5, guard);

    static const char *k_ids[N] = { "first", "second" };
    static const char *k_labels[N] = { "First row", "Second row" };
    for (int i = 0; i < N; ++i) {
        velum_item_t tmp;
        memset(&tmp, 0, sizeof tmp);
        tmp.struct_size = (uint32_t)stride;
        tmp.id = k_ids[i];
        tmp.label = k_labels[i];
        tmp.kind = VELUM_ITEM_SWITCH;
        memcpy(buf + (size_t)i * stride, &tmp, stride);
    }

    velum_page_t page;
    memset(&page, 0, sizeof page);
    page.struct_size = (uint32_t)sizeof page;
    page.id = "packed";
    page.items = (const velum_item_t *)buf;
    page.item_count = N;

    velum_schema_t schema;
    memset(&schema, 0, sizeof schema);
    schema.struct_size = (uint32_t)sizeof schema;
    schema.pages = &page;
    schema.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &schema);

    CHECK(c->item_total == N, "both packed items must clone, got %u", c->item_total);
    if (c->item_total == N) {
        for (int i = 0; i < N; ++i) {
            CHECK(strcmp(c->items[i].id, k_ids[i]) == 0,
                  "item %d must be read at its own stride, got %s", i, c->items[i].id);
            CHECK(strcmp(c->items[i].label, k_labels[i]) == 0,
                  "item %d label must be read at its own stride, got %s", i, c->items[i].label);
            CHECK(c->items[i].kind == VELUM_ITEM_SWITCH, "item %d kind must survive", i);
            CHECK(c->items[i].static_style == VELUM_STATIC_SECTION,
                  "a truncated item's appended fields must read as zero, got %d",
                  (int)c->items[i].static_style);
            CHECK(c->items[i].detail_text == NULL,
                  "a truncated item's detail_text must read as NULL");
            CHECK(c->items[i].actions == NULL && c->items[i].action_count == 0,
                  "a truncated item's action strip must read as empty");
        }
    }
    API()->destroy(c);
    free(buf);
}

/* The function table's own struct_size answers "does the loaded library have this entry point",
 * so a host that loads an older library never calls through a pointer it does not have. */
static void test_api_has(void) {
    const velum_api_t *api = API();
    CHECK(VELUM_API_HAS(api, create), "the real table must have the first entry point");
    CHECK(VELUM_API_HAS(api, set_rail_action),
          "the real table must have every entry point this header declares");

    /* A copy that declares nothing past `set_rail_action`: the earlier entries answer yes, the
     * later ones no. This is exactly the shape of a table from an older library. */
    velum_api_t old = *api;
    old.struct_size = (uint32_t)offsetof(velum_api_t, set_rail_action);
    CHECK(VELUM_API_HAS(&old, create), "an older table still has the entry points it declared");
    CHECK(!VELUM_API_HAS(&old, set_rail_action),
          "an entry point past the table's struct_size must answer no");
    CHECK(!VELUM_API_HAS((const velum_api_t *)NULL, create), "a NULL table must answer no");
}

/* A change callback configured at create() time actually fires, and `cfg.user` reaches it; the
 * runtime setter is only an alternative, not a prerequisite. */
static int g_user_seen = 0;

static void config_change_cb(void *user, const char *item_id, velum_value_t value) {
    (void)item_id; (void)value;
    ++g_chg_n;
    if (user == &g_user_seen) g_user_seen = 1;
}

static void test_config_on_change(void) {
    /* Attach through the config: the only way to do that is at create() time. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.on_change = config_change_cb;
    cfg.user = &g_user_seen;
    velum_context_t *n = API()->create(&cfg);
    CHECK(n != NULL, "create with cfg.on_change must succeed");
    if (!n) return;

    API()->set_schema(n, &g_schema);
    API()->open(n, g_now);
    advance_ms(n, 700);
    render_null(n, 1920, 1080);

    g_chg_n = 0;
    g_user_seen = 0;
    pad(n, VELUM_BTN_A);   /* the first row is a switch: toggling it is a user change */
    pad(n, 0);
    CHECK(g_chg_n >= 1, "cfg.on_change must fire without set_on_change, got %d", g_chg_n);
    CHECK(g_user_seen == 1, "cfg.user must reach the callback");

    API()->destroy(n);
}

/* Diagnostics: the library reports a host mistake instead of failing silently, but only when the
 * host asked for it, and it never changes what the schema does. Each case checks both halves --
 * that the right level and text arrive, and that the same call is silent with no callback. */

enum { LOG_CAP = 32 };

static struct {
    int32_t n;
    velum_log_level_t level[LOG_CAP];
    char msg[LOG_CAP][192];
    int32_t user_ok;
    void *expect_user;
} g_log;

static void log_sink(void *user, velum_log_level_t level, const char *message) {
    if (user != g_log.expect_user) g_log.user_ok = 0;
    if (g_log.n < LOG_CAP) {
        g_log.level[g_log.n] = level;
        snprintf(g_log.msg[g_log.n], sizeof g_log.msg[0], "%s", message ? message : "");
    }
    ++g_log.n;
}

static void log_reset(void *expect_user) {
    g_log.n = 0;
    g_log.user_ok = 1;
    g_log.expect_user = expect_user;
}

/* How many captured messages contain `needle`. */
static int32_t log_count(const char *needle) {
    int32_t hits = 0;
    for (int32_t i = 0; i < g_log.n && i < LOG_CAP; ++i)
        if (strstr(g_log.msg[i], needle) != NULL) ++hits;
    return hits;
}

static int32_t log_count_level(velum_log_level_t level) {
    int32_t hits = 0;
    for (int32_t i = 0; i < g_log.n && i < LOG_CAP; ++i)
        if (g_log.level[i] == level) ++hits;
    return hits;
}

static void test_log_diagnostics(void) {
    /* 1. A backend that cannot attach reports an error through the callback, with `user`. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_null);
        cfg.on_log = log_sink;
        cfg.user = &g_log;
        log_reset(&g_log);
        CHECK(API()->create(&cfg) == NULL, "the attach must still fail");
        CHECK(log_count_level(VELUM_LOG_ERROR) >= 1,
              "an attach failure must report an error, got %d messages", g_log.n);
        CHECK(log_count("vkGetDeviceProcAddr") >= 1,
              "the error must name what the host did not supply, got '%s'",
              g_log.n > 0 ? g_log.msg[0] : "");
        CHECK(g_log.user_ok == 1, "the log callback must receive cfg.user");
    }

    /* 2. An unreadable font path warns but still creates the context: the platform cascade
     * follows it, so this is a warning and not a failure. */
    {
        log_reset(&g_log);
        velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
        CHECK(c != NULL, "a NULL-backend context for the font case");
        if (c) API()->destroy(c);
    }
    {
        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_NULL;
        cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
        cfg.on_log = log_sink;
        cfg.user = &g_log;
        cfg.font_path = "/nonexistent/velum-test-face.ttf";
        log_reset(&g_log);
        velum_context_t *c = API()->create(&cfg);
        CHECK(c != NULL, "an unreadable font_path must not fail create");
        CHECK(log_count("font_path") == 1, "an unreadable font_path must warn once, got %d",
              log_count("font_path"));
        CHECK(log_count_level(VELUM_LOG_WARN) == 1, "and it must be a warning");
        if (c) API()->destroy(c);
    }

    /* 3. A schema full of the mistakes a host actually makes. Each one is accepted (the context
     * still builds and still draws) and reported once. */
    {
        static velum_item_t bad[7];
        static velum_page_t bad_page[1];
        static velum_schema_t bad_schema;

        memset(bad, 0, sizeof bad);
        for (int i = 0; i < 7; ++i) bad[i].struct_size = (uint32_t)sizeof bad[i];

        /* duplicate id */
        bad[0].id = "dup"; bad[0].label = "First"; bad[0].kind = VELUM_ITEM_SWITCH;
        bad[1].id = "dup"; bad[1].label = "Second"; bad[1].kind = VELUM_ITEM_SWITCH;
        /* dangling visible_if_id */
        bad[2].id = "orphan"; bad[2].label = "Orphan"; bad[2].kind = VELUM_ITEM_SWITCH;
        bad[2].visible_if_id = "nothing-defines-this";
        /* inverted slider range */
        bad[3].id = "range"; bad[3].label = "Range"; bad[3].kind = VELUM_ITEM_SLIDER;
        bad[3].min_f = 10.0f; bad[3].max_f = 0.0f; bad[3].step_f = 1.0f;
        /* a chooser with nothing to choose */
        bad[4].id = "empty"; bad[4].label = "Empty"; bad[4].kind = VELUM_ITEM_DROPDOWN;
        /* an action bar with no verbs */
        bad[5].id = "verbs"; bad[5].label = "Verbs"; bad[5].kind = VELUM_ITEM_ACTION_BAR;
        /* a picker with no verbs */
        bad[6].id = "pick"; bad[6].label = "Pick"; bad[6].kind = VELUM_ITEM_PICKER;

        memset(bad_page, 0, sizeof bad_page);
        bad_page[0].struct_size = (uint32_t)sizeof bad_page[0];
        bad_page[0].id = "bad"; bad_page[0].title = "Bad";
        bad_page[0].items = bad; bad_page[0].item_count = 7;
        memset(&bad_schema, 0, sizeof bad_schema);
        bad_schema.struct_size = (uint32_t)sizeof bad_schema;
        bad_schema.pages = bad_page; bad_schema.page_count = 1;

        velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
        CHECK(c != NULL, "a NULL-backend context for the validation case");
        if (c) {
            /* No callback: validation must not run at all, and nothing may reach stderr. */
            log_reset(&g_log);
            API()->set_schema(c, &bad_schema);
            CHECK(g_log.n == 0, "validation must not run without on_log, got %d", g_log.n);
            CHECK(c->item_total == 7, "a bad schema is still accepted, got %u", c->item_total);
            API()->destroy(c);
        }

        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_NULL;
        cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
        cfg.on_log = log_sink;
        cfg.user = &g_log;
        log_reset(&g_log);
        velum_context_t *v = API()->create(&cfg);
        CHECK(v != NULL, "create with on_log must succeed");
        if (v) {
            log_reset(&g_log);
            API()->set_schema(v, &bad_schema);
            CHECK(log_count("duplicate id") >= 1, "a duplicate id must be reported");
            CHECK(log_count("visible_if_id") == 1, "a dangling visible_if_id must be reported");
            CHECK(log_count("slider max") == 1, "an inverted slider range must be reported");
            CHECK(log_count("no options") == 1, "an empty option list must be reported");
            CHECK(log_count("no buttons") == 1, "an empty action bar must be reported");
            CHECK(log_count("picker has no verbs") == 1, "an empty picker must be reported");
            CHECK(log_count_level(VELUM_LOG_ERROR) == 0,
                  "a bad schema is a warning, not an error, got %d errors",
                  log_count_level(VELUM_LOG_ERROR));

            /* The same context, a good schema: nothing to say. */
            log_reset(&g_log);
            API()->set_schema(v, &g_schema);
            CHECK(g_log.n == 0, "a valid schema must be silent, got %d messages", g_log.n);

            /* 4. Unknown ids in the incremental calls. */
            velum_value_t val;
            memset(&val, 0, sizeof val);
            val.i = 0;
            log_reset(&g_log);
            API()->set_page(v, "no-such-page", &bad_page[0]);
            API()->set_value(v, "no-such-item", &val);
            API()->set_item_state(v, "no-such-item", 1, NULL);
            CHECK(log_count("set_page") == 1, "an unknown page id must be reported");
            CHECK(log_count("set_value") == 1, "an unknown item id in set_value must be reported");
            CHECK(log_count("set_item_state") == 1,
                  "an unknown item id in set_item_state must be reported");
            CHECK(log_count_level(VELUM_LOG_WARN) == 3, "all three are warnings, got %d",
                  log_count_level(VELUM_LOG_WARN));
            API()->destroy(v);
        }
    }

    /* 5. A page that is all static is a dead page: accepted, reported. */
    {
        static velum_item_t dead[2];
        static velum_page_t dead_page[1];
        static velum_schema_t dead_schema;
        memset(dead, 0, sizeof dead);
        for (int i = 0; i < 2; ++i) dead[i].struct_size = (uint32_t)sizeof dead[i];
        dead[0].id = "h"; dead[0].label = "Heading"; dead[0].kind = VELUM_ITEM_ROW;
        dead[0].is_static = 1; dead[0].static_style = VELUM_STATIC_SECTION;
        dead[1].id = "n"; dead[1].label = "Note"; dead[1].kind = VELUM_ITEM_ROW;
        dead[1].is_static = 1; dead[1].static_style = VELUM_STATIC_NOTE;
        memset(dead_page, 0, sizeof dead_page);
        dead_page[0].struct_size = (uint32_t)sizeof dead_page[0];
        dead_page[0].id = "dead"; dead_page[0].title = "Deadly";
        dead_page[0].items = dead; dead_page[0].item_count = 2;
        memset(&dead_schema, 0, sizeof dead_schema);
        dead_schema.struct_size = (uint32_t)sizeof dead_schema;
        dead_schema.pages = dead_page; dead_schema.page_count = 1;

        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_NULL;
        cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
        cfg.on_log = log_sink;
        cfg.user = &g_log;
        log_reset(&g_log);
        velum_context_t *v = API()->create(&cfg);
        if (v) {
            log_reset(&g_log);
            API()->set_schema(v, &dead_schema);
            CHECK(log_count("every item is static") == 1,
                  "a page with no focusable row must be reported, got %d", g_log.n);
            API()->destroy(v);
        }
    }
}

/* The helper macros expand to plain initializers, so the proof is that the descriptors they build
 * are the same ones a hand-written schema would produce: same kinds, same defaults, same static
 * flags, and nothing the library has to warn about. */
static void test_helpers_macros(void) {
    static const char *const k_modes[] = { "720p", "1080p", "1440p" };
    static const char *const k_maps[] = { "Ash Canyon", "Dust Bowl", "Neon Mile" };

    static const velum_action_btn_t k_btns[] = {
        VELUM_ACTION_BTN("cheats.import", "Import"),
        VELUM_ACTION_BTN_EX("cheats.clear", "Clear",
                            .destructive = 1, .confirm_title = "Clear all cheats?"),
    };

    static const velum_item_t k_items[] = {
        VELUM_SECTION("h.video", "Video"),
        VELUM_SEGMENTED("mode", "Graphics Mode", k_modes, VELUM_ARRAY_COUNT(k_modes), 1),
        VELUM_SLIDER("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f),
        VELUM_SWITCH_EX("sr", "Super Resolution", 1,
                        .apply_mode = VELUM_APPLY_RESTART_REQUIRED,
                        .detail_text = "Upscales the frame before the UI is composited."),
        VELUM_DROPDOWN("map", "Map", k_maps, VELUM_ARRAY_COUNT(k_maps), 0),
        VELUM_PAGED_LIST("cheat", "Active cheat", k_maps, VELUM_ARRAY_COUNT(k_maps), 2, 0),
        VELUM_ACTION_BAR("verbs", k_btns, VELUM_ARRAY_COUNT(k_btns)),
        VELUM_PICKER("import_save", "Import Save", k_btns, VELUM_ARRAY_COUNT(k_btns)),
        VELUM_NOTE("hint", "Tip", "Sharpness is applied after upscaling."),
        VELUM_NOTE_WARN("warn", "Heads up", "Restart required for this one."),
        VELUM_SUMMARY("ver", "Version", "2026.12"),
        VELUM_ROW("quitrow", "Quit to title"),
    };

    static const velum_item_t k_more[] = {
        VELUM_ROW("about", "About this build"),
    };

    static const velum_page_t k_pages[] = {
        VELUM_PAGE("video", "Video", "V", k_items, VELUM_ARRAY_COUNT(k_items)),
        VELUM_PAGE("more", "More", "M", k_more, VELUM_ARRAY_COUNT(k_more)),
    };

    static const velum_schema_t k_schema = VELUM_SCHEMA(
        "Aetherfall", "1080p · 60 fps", k_pages, VELUM_ARRAY_COUNT(k_pages));

    CHECK(VELUM_ARRAY_COUNT(k_items) == 12, "the count macro must count elements");
    CHECK(k_schema.struct_size == sizeof(velum_schema_t), "the schema macro must fill struct_size");
    CHECK(k_pages[0].item_count == 12 && k_pages[0].items == k_items,
          "the page macro must take the array and its count verbatim");
    CHECK(k_pages[1].glyph != NULL && strcmp(k_pages[1].glyph, "M") == 0,
          "a page keeps the glyph it was given");
    CHECK(k_pages[1].item_count == 1 && k_pages[1].items == k_more,
          "a page may name its own item array");

    /* Each widget's own contract, stated once. */
    CHECK(k_items[1].kind == VELUM_ITEM_SEGMENTED && k_items[1].option_count == 3 &&
          k_items[1].value.i == 1 && k_items[1].default_value.i == 1 && k_items[1].has_default,
          "the segmented macro must set options, both values and the default flag");
    CHECK(k_items[2].kind == VELUM_ITEM_SLIDER && k_items[2].min_f == 0.0f &&
          k_items[2].max_f == 100.0f && k_items[2].step_f == 5.0f && k_items[2].value.f == 60.0f,
          "the slider macro must set the range and the value");
    CHECK(k_items[3].apply_mode == VELUM_APPLY_RESTART_REQUIRED &&
          k_items[3].detail_text != NULL && k_items[3].value.i == 1,
          "an _EX tail must add fields without disturbing the short form");
    CHECK(k_items[6].kind == VELUM_ITEM_ACTION_BAR && k_items[6].action_count == 2,
          "the action bar macro must set the strip");
    CHECK(k_items[7].kind == VELUM_ITEM_PICKER && k_items[7].action_count == 2 &&
          k_items[7].actions == k_btns,
          "the picker macro must set the verb list and its count");
    CHECK(k_btns[1].destructive && k_btns[1].confirm_title != NULL,
          "an action button _EX tail must add the confirmation");
    CHECK(k_items[8].is_static && k_items[8].static_style == VELUM_STATIC_NOTE &&
          k_items[8].subtitle != NULL, "the note macro must be a static note with a body");
    CHECK(k_items[9].static_style == VELUM_STATIC_NOTE_WARN, "the warn note must say so");
    CHECK(k_items[10].static_style == VELUM_STATIC_SUMMARY && k_items[10].right_badge != NULL,
          "the summary macro must carry the badge");
    CHECK(k_items[11].kind == VELUM_ITEM_ROW && k_items[11].is_static == 0,
          "a plain row must stay focusable");

    /* The rail action. */
    velum_rail_action_t rail = VELUM_RAIL_ACTION("quit", "Quit", VELUM_RAIL_ICON_POWER, 1);
    CHECK(rail.destructive == 1 && rail.icon == VELUM_RAIL_ICON_POWER,
          "the rail macro must be destructive and carry the icon");
    velum_rail_action_t soft = VELUM_RAIL_ACTION("info", "Info", VELUM_RAIL_ICON_EXIT, 0);
    CHECK(soft.destructive == 0, "a non-destructive rail action must stay non-destructive");

    /* And the whole thing through a real context: the macros must be accepted with nothing to
     * report, which is the strongest statement that they produce a valid schema. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.on_log = log_sink;
    cfg.user = &g_log;
    log_reset(&g_log);
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create for the helper schema");
    if (c) {
        log_reset(&g_log);
        API()->set_schema(c, &k_schema);
        CHECK(g_log.n == 0, "a schema built from the helpers must be valid, got %d: %s",
              g_log.n, g_log.n > 0 ? g_log.msg[0] : "");
        CHECK(c->item_total == 13, "both pages must be walked, got %u", c->item_total);
        API()->destroy(c);
    }
}

/* The optional loader is the other half of "easy to adopt": a host that ships the library beside
 * its binary resolves it with one call instead of a per-platform block of dlopen/LoadLibrary. */
static void test_helpers_loader(void) {
    velum_library_t lib;
    memset(&lib, 0xA5, sizeof lib);

const char *lib_path = VELUM_TEST_SHLIB;

    int ok = velum_load_library(lib_path, &lib);
    if (!ok) {
        fprintf(stderr, "note: loader check skipped (%s not found)\n", lib_path);
    } else {
        CHECK(lib.handle != NULL, "a successful load must keep the handle");
        CHECK(lib.api != NULL, "a successful load must resolve the table");
        if (lib.api) {
            CHECK(lib.api->api_version == VELUM_API_VERSION,
                  "the loaded table must answer this header's version");
            CHECK(VELUM_API_HAS(lib.api, create), "the loaded table must be callable");
        }
        velum_unload_library(&lib);
        CHECK(lib.handle == NULL && lib.api == NULL, "unload must clear the struct");
        velum_unload_library(&lib);   /* idempotent by contract */
        CHECK(lib.handle == NULL, "a second unload must be a no-op");
    }

    /* A path that is not there, an empty path and a NULL out-pointer all fail cleanly. */
    velum_library_t bad;
    memset(&bad, 0xA5, sizeof bad);
    CHECK(velum_load_library("/nonexistent/velum-test-library", &bad) == 0,
          "a missing library must be refused");
    CHECK(bad.handle == NULL && bad.api == NULL, "a failed load must zero the struct");
    CHECK(velum_load_library("", &bad) == 0, "an empty path must be refused");
    CHECK(velum_load_library(NULL, &bad) == 0, "a NULL path must be refused");
    CHECK(velum_load_library(lib_path, NULL) == 0, "a NULL out-pointer must be refused");

    /* The diagnostic variant says why, and says nothing when it works. A host's startup log is
     * the only place a missing library shows up, so "it did not load" is not enough. */
    char err[512];
    memset(err, 'Z', sizeof err);
    err[0] = '\0';
    CHECK(velum_load_library_err(lib_path, &bad, err, sizeof err) == 1,
          "the diagnostic loader must load the real library");
    CHECK(err[0] == '\0', "a successful load must leave the error buffer empty, got %s", err);
    velum_unload_library(&bad);

    err[0] = '\0';
    CHECK(velum_load_library_err("/nonexistent/velum-test-library", &bad, err, sizeof err) == 0,
          "a missing library must be refused");
    CHECK(err[0] != '\0', "a missing library must explain itself");
    CHECK(strstr(err, "dlopen") != NULL || strstr(err, "LoadLibrary") != NULL,
          "the reason must name the failing call, got %s", err);

    err[0] = '\0';
    CHECK(velum_load_library_err("", &bad, err, sizeof err) == 0, "an empty path must be refused");
    CHECK(strstr(err, "empty") != NULL, "and say the path was empty, got %s", err);

    err[0] = '\0';
    CHECK(velum_load_library_err(NULL, &bad, err, sizeof err) == 0, "a NULL path must be refused");
    CHECK(err[0] != '\0', "and explain that too");

    err[0] = '\0';
    CHECK(velum_load_library_err(lib_path, NULL, err, sizeof err) == 0,
          "a NULL out-pointer must be refused");
    CHECK(err[0] != '\0', "and explain that too");

    /* And it tolerates having no buffer at all, which is what velum_load_library does. */
    CHECK(velum_load_library_err("/nonexistent/velum-test-library", &bad, NULL, 0) == 0,
          "a NULL error buffer must be allowed");

    /* velum_load_beside: the library sits in build/ beside the test binary, so the default
     * filename and both anchor forms must find it. This is the call an APK or a payload-directory
     * host makes instead of hand-writing dladdr + a path join. */
    static const int k_anchor = 0;
    memset(&lib, 0xA5, sizeof lib);
    err[0] = '\0';
    if (velum_load_beside(&k_anchor, NULL, &lib, err, sizeof err)) {
        CHECK(lib.handle != NULL && lib.api != NULL, "load_beside must fill the struct");
        CHECK(VELUM_API_HAS(lib.api, create), "and resolve a callable table");
        velum_unload_library(&lib);
    } else {
        /* The test binary is linked against the static archive, so it may not sit in build/ on
         * every runner. A skip is honest; a silent pass is not. */
        fprintf(stderr, "note: load_beside(anchor) skipped (%s)\n", err);
    }

    memset(&lib, 0xA5, sizeof lib);
    err[0] = '\0';
    if (velum_load_beside(NULL, NULL, &lib, err, sizeof err)) {
        CHECK(lib.handle != NULL && lib.api != NULL, "load_beside(NULL) must fill the struct");
        velum_unload_library(&lib);
    } else {
        fprintf(stderr, "note: load_beside(NULL) skipped (%s)\n", err);
    }

    /* A name that is not there must fail and say so, with the directory intact in the message. */
    err[0] = '\0';
    CHECK(velum_load_beside(&k_anchor, "libvelum-not-here", &bad, err, sizeof err) == 0,
          "a missing file beside the module must be refused");
    CHECK(err[0] != '\0', "and explain itself");
    CHECK(bad.handle == NULL && bad.api == NULL, "a failed load_beside must zero the struct");

    err[0] = '\0';
    CHECK(velum_load_beside(&k_anchor, NULL, NULL, err, sizeof err) == 0,
          "a NULL out-pointer must be refused");
}

/* One context per (locale, family) is the composition the presets exist for: the words come from
 * the language, the glyphs from the controller, and neither table knows about the other. */
static velum_context_t *locale_ctx(const char *locale, velum_gamepad_type_t type) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.locale = locale;
    velum_context_t *c = API()->create(&cfg);
    if (c) API()->set_gamepad_type(c, type);
    return c;
}

/* Language packs: content is data selected by locale at runtime. Adding a language is one
 * table; switching is live and keeps page, focus, values and an open list where they were. */
static void test_language_packs(void) {
#define TR(src_, dst_) { .struct_size = (uint32_t)sizeof(velum_translation_t), \
                         .source = (src_), .localized = (dst_) }
    static const velum_translation_t k_zh[] = {
        TR("Aetherfall", "苍岚纪行"),
        TR("Super Resolution", "超分辨率"),
        TR("Filter", "滤镜"),
        TR("Low", "低"),
        TR("High", "高"),
        TR("Wipe", "清除"),
        TR("Wipe everything?", "清除全部？"),
        TR("Cannot be undone.", "无法撤销。"),
        TR("Import Save", "导入存档"),
        TR("Slot A", "存档 A"),
        TR("Fastest", "最快"),
        TR("Sharpest", "最锐利"),
        TR("12 h 04 m", "12 小时 04 分"),
        TR("Graphics", "画面"),
        TR("Sharpness", "锐度"),
        TR("Removes every cheat.", "删除所有金手指。"),
        /* "build 1" is deliberately absent: a missing pair must keep the source. */
    };
    static const velum_translation_t k_hant[] = {
        TR("Super Resolution", "超解析度"),
    };
#undef TR
    static const velum_strings_t k_ko_strings = {
        .struct_size = (uint32_t)sizeof(velum_strings_t),
        .cancel = "취소",
    };
    static const velum_language_t k_langs[] = {
        { .struct_size = (uint32_t)sizeof(velum_language_t), .locale = "zh-Hans",
          .pairs = k_zh, .pair_count = (uint32_t)(sizeof k_zh / sizeof k_zh[0]) },
        { .struct_size = (uint32_t)sizeof(velum_language_t), .locale = "zh-Hant",
          .pairs = k_hant, .pair_count = (uint32_t)(sizeof k_hant / sizeof k_hant[0]) },
        { .struct_size = (uint32_t)sizeof(velum_language_t), .locale = "ko",
          .strings = &k_ko_strings },
    };
    static const char *const k_filter_opts[] = { "Low", "High" };
    static const char *const k_filter_subs[] = { "Fastest", "Sharpest" };
    static velum_action_btn_t btns[1];
    static velum_item_t it[4];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    CHECK(VELUM_API_HAS(API(), set_languages), "the loaded library must expose set_languages");

    memset(btns, 0, sizeof btns);
    btns[0].struct_size = (uint32_t)sizeof btns[0];
    btns[0].id = "slot_a"; btns[0].label = "Slot A"; btns[0].subtitle = "12 h 04 m";

    memset(it, 0, sizeof it);
    item(&it[0], "sr", "Super Resolution", VELUM_ITEM_SWITCH);
    it[0].has_default = 1;
    item(&it[1], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    it[1].options = k_filter_opts; it[1].option_count = 2;
    it[1].option_subtitles = k_filter_subs;
    it[1].has_default = 1;
    item(&it[2], "wipe", "Wipe", VELUM_ITEM_ROW);
    it[2].confirm_title = "Wipe everything?";
    it[2].confirm_body = "Cannot be undone.";
    it[2].detail_text = "Removes every cheat.";
    item(&it[3], "import", "Import Save", VELUM_ITEM_PICKER);
    it[3].actions = btns; it[3].action_count = 1;

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "graphics"; pg[0].title = "Graphics";
    pg[0].items = it; pg[0].item_count = 4;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "Aetherfall"; sc.subtitle = "build 1";
    sc.pages = pg; sc.page_count = 1;

    /* Register the packs, then install the (source-language) schema: the active locale resolves
     * every content string during the clone itself. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.locale = "zh-Hans";
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "a context with a locale must create");
    if (!c) return;
    API()->set_languages(c, k_langs, (uint32_t)(sizeof k_langs / sizeof k_langs[0]));
    API()->set_schema(c, &sc);

    CHECK(strcmp(c->title, "苍岚纪行") == 0, "the schema title must resolve, got %s", c->title);
    CHECK(strcmp(c->items[0].label, "超分辨率") == 0, "an item label must resolve, got %s",
          c->items[0].label);
    CHECK(strcmp(c->items[1].options[0], "低") == 0, "an option must resolve, got %s",
          c->items[1].options[0]);
    CHECK(strcmp(c->items[1].option_subtitles[0], "最快") == 0,
          "an option subtitle must resolve, got %s", c->items[1].option_subtitles[0]);
    CHECK(strcmp(c->items[2].confirm_title, "清除全部？") == 0,
          "a confirm title must resolve, got %s", c->items[2].confirm_title);
    CHECK(strcmp(c->items[3].actions[0].label, "存档 A") == 0,
          "a picker verb must resolve, got %s", c->items[3].actions[0].label);
    CHECK(strcmp(c->items[3].actions[0].subtitle, "12 小时 04 分") == 0,
          "a picker verb subtitle must resolve, got %s", c->items[3].actions[0].subtitle);
    CHECK(strcmp(c->pages[0].title, "画面") == 0, "a page title must resolve, got %s",
          c->pages[0].title);
    CHECK(strcmp(c->subtitle, "build 1") == 0,
          "a missing pair must keep the source, got %s", c->subtitle);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0,
          "with no pack chrome the built-in preset still answers");

    /* A live switch keeps the menu where it is: same page, focus, value and open list. */
    API()->open(c, g_now);
    advance_ms(c, 700);
    velum_value_t one; memset(&one, 0, sizeof one); one.i = 1;
    API()->set_value(c, "sr", &one);
    c->item = 1;
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "the filter list must open");
    API()->set_locale(c, "ko");
    CHECK(c->overlay == VELUM_OVERLAY_LIST && c->item == 1 && c->page == 0,
          "a language switch must keep the open list, focus and page (overlay=%d item=%d)",
          c->overlay, c->item);
    CHECK(c->items[0].value.i == 1, "a language switch must keep the user's value");
    CHECK(strcmp(c->items[0].label, "Super Resolution") == 0,
          "a locale with no pairs must show the source, got %s", c->items[0].label);
    CHECK(strcmp(c->items[1].options[0], "Low") == 0, "the open list must follow the switch");
    CHECK(strcmp(c->items[1].option_subtitles[0], "Fastest") == 0,
          "an option subtitle must follow the switch, got %s", c->items[1].option_subtitles[0]);
    CHECK(strcmp(c->items[3].actions[0].subtitle, "12 h 04 m") == 0,
          "a picker verb subtitle must follow the switch, got %s",
          c->items[3].actions[0].subtitle);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "취소") == 0,
          "a pack's chrome must be used, got %s", velum_str(c, VELUM_STR_CANCEL));

    /* Back to Chinese: the list is still open and its options resolve again. */
    API()->set_locale(c, "zh-Hans");
    CHECK(c->overlay == VELUM_OVERLAY_LIST && strcmp(c->items[1].options[1], "高") == 0,
          "the open list must resolve on the way back");
    advance_ms(c, 500);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "高", 1) != NULL,
          "the open list must draw the translated option");
    CHECK(find_text_cmd(c, "High", 1) == NULL,
          "the source option must be gone from the draw list after the switch");

    /* A row-opened reading pane follows the switch too. */
    pad(c, VELUM_BTN_B); pad(c, 0);          /* close the filter list */
    c->item = 2;
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must open the row's detail");
    CHECK(c->info.body && strcmp(c->info.body, "删除所有金手指。") == 0,
          "the reading pane must open in the active language, got %s",
          c->info.body ? c->info.body : "(null)");
    API()->set_locale(c, "ko");
    CHECK(c->overlay == VELUM_OVERLAY_INFO && c->info.body &&
              strcmp(c->info.body, "Removes every cheat.") == 0,
          "a row's reading pane must follow the switch, got %s",
          c->info.body ? c->info.body : "(null)");
    pad(c, VELUM_BTN_B); pad(c, 0);

    /* Traditional Chinese is a different pack, not a fallback of Simplified. */
    API()->set_locale(c, "zh-TW");
    CHECK(strcmp(c->items[0].label, "超解析度") == 0,
          "zh-TW must select the Hant pack, got %s", c->items[0].label);
    API()->set_locale(c, "zh-Hans");
    CHECK(strcmp(c->items[0].label, "超分辨率") == 0,
          "zh-Hans must select the Hans pack, got %s", c->items[0].label);

    /* A runtime badge is state, not content: it must not be translated or reset. */
    API()->set_item_state(c, "sr", -1, "5 / 9");
    API()->set_locale(c, "zh-Hant");
    CHECK(c->items[0].right_badge && strcmp(c->items[0].right_badge, "5 / 9") == 0,
          "a runtime badge must survive a language switch");

    /* A host string still wins over the pack's chrome. */
    velum_strings_t host;
    VELUM_INIT_STRUCT(&host);
    host.cancel = "HostCancel";
    API()->set_strings(c, &host);
    API()->set_locale(c, "ko");
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "HostCancel") == 0,
          "set_strings must win over the pack, got %s", velum_str(c, VELUM_STR_CANCEL));

    /* set_page resolves the new rows too, and their sources survive the next switch. */
    static velum_item_t new_items[1];
    static velum_page_t new_page;
    item(&new_items[0], "sharp", "Sharpness", VELUM_ITEM_SWITCH);
    memset(&new_page, 0, sizeof new_page);
    new_page.struct_size = (uint32_t)sizeof new_page;
    new_page.id = "graphics"; new_page.title = "Graphics";
    new_page.items = new_items; new_page.item_count = 1;
    API()->set_locale(c, "zh-Hans");
    API()->set_page(c, "graphics", &new_page);
    CHECK(strcmp(c->items[0].label, "锐度") == 0,
          "set_page must resolve through the active pack, got %s", c->items[0].label);
    API()->set_locale(c, "en");
    CHECK(strcmp(c->items[0].label, "Sharpness") == 0,
          "a replaced page's source must survive the next switch, got %s", c->items[0].label);

    /* Dropping the packs returns the menu to its source strings. */
    API()->set_languages(c, NULL, 0);
    CHECK(c->lang_count == 0 && strcmp(c->items[0].label, "Sharpness") == 0,
          "clearing the packs must return to the source strings");

    API()->destroy(c);
}

static void test_locale_chrome(void) {
    /* Primary subtag, region and script must all land on the right preset. The boundary cases
     * matter: "zha" is Zhuang, not Chinese, and must not steal a preset. */
    CHECK(velum_parse_lang(NULL) == VELUM_LANG_EN, "no locale means English");
    CHECK(velum_parse_lang("") == VELUM_LANG_EN, "an empty locale means English");
    CHECK(velum_parse_lang("en") == VELUM_LANG_EN, "en");
    CHECK(velum_parse_lang("en-US") == VELUM_LANG_EN, "en-US");
    CHECK(velum_parse_lang("de-DE") == VELUM_LANG_EN, "an unlocalized language falls back to English");
    CHECK(velum_parse_lang("zha") == VELUM_LANG_EN, "zha is Zhuang, not Chinese");
    CHECK(velum_parse_lang("zh") == VELUM_LANG_ZH_HANS, "bare zh means Simplified");
    CHECK(velum_parse_lang("zh-Hans") == VELUM_LANG_ZH_HANS, "zh-Hans");
    CHECK(velum_parse_lang("zh_CN") == VELUM_LANG_ZH_HANS, "zh_CN");
    CHECK(velum_parse_lang("zh-Hant") == VELUM_LANG_ZH_HANT, "zh-Hant");
    CHECK(velum_parse_lang("zh-TW") == VELUM_LANG_ZH_HANT, "zh-TW");
    CHECK(velum_parse_lang("zh-HK") == VELUM_LANG_ZH_HANT, "zh-HK");
    CHECK(velum_parse_lang("zh-MO") == VELUM_LANG_ZH_HANT, "zh-MO");
    CHECK(velum_parse_lang("ja") == VELUM_LANG_JA, "ja");
    CHECK(velum_parse_lang("ja-JP") == VELUM_LANG_JA, "ja-JP");
    CHECK(velum_parse_lang("JA-jp") == VELUM_LANG_JA, "the tag is case-insensitive");

    /* Simplified on a generic pad: words and glyphs both from the preset. */
    velum_context_t *c = locale_ctx("zh-Hans", VELUM_GAMEPAD_GENERIC);
    CHECK(c != NULL, "create with a zh-Hans locale");
    if (c) {
        CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0,
              "zh-Hans cancel, got %s", velum_str(c, VELUM_STR_CANCEL));
        CHECK(strcmp(velum_str(c, VELUM_STR_SETTINGS), "设置") == 0, "zh-Hans settings");
        CHECK(strcmp(velum_str(c, VELUM_STR_RESTART_BADGE), "需重启") == 0, "zh-Hans badge");
        CHECK(strcmp(velum_str(c, VELUM_STR_PICK), "选择") == 0, "zh-Hans picker verb");
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  选择") == 0,
              "zh-Hans select keeps the generic glyph, got %s",
              velum_str(c, VELUM_STR_HINT_SELECT));
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L1 / R1  分类") == 0,
              "zh-Hans category");
        /* Switching family localizes the glyph, never the word. */
        API()->set_gamepad_type(c, VELUM_GAMEPAD_PLAYSTATION);
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "✕  选择") == 0,
              "a PlayStation pad prints its own glyph, got %s",
              velum_str(c, VELUM_STR_HINT_SELECT));
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  跳转") == 0,
              "the section hint follows the family");
        CHECK(strcmp(velum_str(c, VELUM_STR_PADTEST_HOLD_EXIT), "按住 ○ 退出") == 0,
              "the hold-to-exit hint names the pad's own button");
        API()->destroy(c);
    }

    /* Traditional is a different vocabulary, not a transliteration of the same one. */
    c = locale_ctx("zh-TW", VELUM_GAMEPAD_XBOX);
    if (c) {
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "X  重設") == 0,
              "zh-Hant reset, got %s", velum_str(c, VELUM_STR_HINT_RESET));
        CHECK(strcmp(velum_str(c, VELUM_STR_SETTINGS), "設定") == 0, "zh-Hant settings");
        CHECK(strcmp(velum_str(c, VELUM_STR_RESET_TOAST), "已重設為預設值") == 0,
              "zh-Hant reset toast");
        CHECK(strcmp(velum_str(c, VELUM_STR_PADTEST_TITLE), "手把測試") == 0,
              "zh-Hant padtest title");
        CHECK(strcmp(velum_str(c, VELUM_STR_PICK), "選擇") == 0, "zh-Hant picker verb");
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "LB / RB  分類") == 0,
              "zh-Hant category on an Xbox pad");
        API()->destroy(c);
    }

    c = locale_ctx("ja-JP", VELUM_GAMEPAD_SWITCH);
    if (c) {
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "B  決定") == 0,
              "ja select on a Switch pad, got %s", velum_str(c, VELUM_STR_HINT_SELECT));
        CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "キャンセル") == 0, "ja cancel");
        CHECK(strcmp(velum_str(c, VELUM_STR_CONFIRM), "決定") == 0, "ja confirm");
        CHECK(strcmp(velum_str(c, VELUM_STR_PICK), "選択") == 0, "ja picker verb");
        CHECK(strcmp(velum_str(c, VELUM_STR_PADTEST_HOLD_EXIT), "A 長押しで終了") == 0,
              "ja hold-to-exit names the Switch button");
        API()->destroy(c);
    }

    /* English must be untouched by all of this: the preset is additive. */
    c = locale_ctx("en-US", VELUM_GAMEPAD_XBOX);
    if (c) {
        CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0, "en cancel is unchanged");
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
              "en select is unchanged");
        CHECK(strcmp(velum_str(c, VELUM_STR_PICK), "Choose") == 0, "en picker verb is unchanged");
        API()->destroy(c);
    }

    /* A host field wins over the preset; an unset field still gets the preset, which is what makes
     * a single override (a brand word, a longer translation) cheap. */
    velum_strings_t over;
    VELUM_INIT_STRUCT(&over);
    over.cancel = "Abbrechen";
    over.confirm = "OK";
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.locale = "zh-Hans";
    cfg.strings = &over;
    c = API()->create(&cfg);
    if (c) {
        CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Abbrechen") == 0,
              "a host field must beat the preset");
        CHECK(strcmp(velum_str(c, VELUM_STR_CONFIRM), "OK") == 0, "a second host field");
        CHECK(strcmp(velum_str(c, VELUM_STR_SETTINGS), "设置") == 0,
              "an unset field must keep the locale preset, got %s",
              velum_str(c, VELUM_STR_SETTINGS));
        CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  选择") == 0,
              "an unset hint must keep the locale preset");
        API()->destroy(c);
    }
}

/* ---- Commit 6: runtime symmetry, on_open, page targeting, confirm modal, value helpers ---- */

/* A context whose log sink is the shared one above, so the warning paths can be asserted. */
static velum_context_t *logged_ctx(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    cfg.on_log = log_sink;
    cfg.user = &g_log;
    log_reset(&g_log);
    return API()->create(&cfg);
}

static int g_open_n = 0;
static velum_context_t *g_open_ctx = NULL;
static int g_open_value_set = 0;

static void open_cb(void *user) {
    (void)user;
    ++g_open_n;
    /* A host is allowed to push a value from inside the callback: the open setup has already
     * finished, so nothing it does here is overwritten. */
    if (g_open_ctx && !g_open_value_set) {
        velum_value_t v;
        memset(&v, 0, sizeof v);
        v.i = 1;
        API()->set_value(g_open_ctx, "sr", &v);
        g_open_value_set = 1;
    }
}

static void layout_user_scale_test(void) {
    /* Both config fields have a runtime twin, and both must actually reach the layout. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create for the runtime symmetry checks");
    if (!c) return;
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    float drawer_x = c->panel_x, drawer_w = c->panel_w;

    CHECK(VELUM_API_HAS(API(), set_layout_preset), "set_layout_preset must be exported");
    CHECK(VELUM_API_HAS(API(), set_user_scale), "set_user_scale must be exported");
    CHECK(VELUM_API_HAS(API(), set_locale), "set_locale must be exported");
    CHECK(VELUM_API_HAS(API(), open_page), "open_page must be exported");
    CHECK(VELUM_API_HAS(API(), open_confirm_modal), "open_confirm_modal must be exported");
    CHECK(VELUM_API_HAS(API(), set_item_hidden), "set_item_hidden must be exported");
    CHECK(VELUM_API_HAS(API(), reset_all_defaults), "reset_all_defaults must be exported");
    CHECK(VELUM_API_HAS(API(), for_each_value), "for_each_value must be exported");

    API()->set_layout_preset(c, VELUM_LAYOUT_CARD_CENTER);
    CHECK(c->layout == VELUM_LAYOUT_CARD_CENTER, "the preset must land on the context");
    CHECK(c->cfg.layout_preset == VELUM_LAYOUT_CARD_CENTER, "and on the stored config");
    render_null(c, 1920, 1080);
    CHECK(fabsf(c->panel_x - drawer_x) > 1.0f || fabsf(c->panel_w - drawer_w) > 1.0f,
          "the card layout must move the panel, got x %.1f w %.1f", (double)c->panel_x,
          (double)c->panel_w);
    CHECK(c->item_total == 6, "a layout change must not touch the schema");

    /* An out-of-range preset is not a crash: it is the drawer. */
    API()->set_layout_preset(c, (velum_layout_preset_t)99);
    CHECK(c->layout == VELUM_LAYOUT_DRAWER_LEFT, "an unknown preset must select the drawer");

    float before_scale = c->ui_scale;
    API()->set_user_scale(c, 1.5f);
    render_null(c, 1920, 1080);
    CHECK(c->ui_scale > before_scale, "user_scale must raise the layout scale, got %.2f -> %.2f",
          (double)before_scale, (double)c->ui_scale);
    /* Non-finite and <= 0 are the documented "back to 1.0", not a degenerate layout. The NaN
     * comes from a volatile so MSVC does not reject it as a constant 0/0 (C2124). */
    volatile float vzero = 0.0f;
    API()->set_user_scale(c, -2.0f);
    CHECK(c->cfg.user_scale == 0.0f, "a negative scale must fall back to the default");
    API()->set_user_scale(c, vzero / vzero);
    CHECK(c->cfg.user_scale == 0.0f, "a NaN scale must fall back to the default");
    API()->destroy(c);
}

static void locale_runtime_test(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0, "English to start");
    g_open_ctx = NULL;

    char buf[16];
    strcpy(buf, "zh-Hans");
    API()->set_locale(c, buf);
    /* Copied: the caller's buffer is now garbage, the chrome must not be. */
    memset(buf, 'Q', sizeof buf - 1);
    buf[sizeof buf - 1] = '\0';
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0,
          "set_locale must switch the chrome words, got %s", velum_str(c, VELUM_STR_CANCEL));
    CHECK(c->lang == VELUM_LANG_ZH_HANS, "and the parsed language");
    CHECK(c->locale && strcmp(c->locale, "zh-Hans") == 0,
          "the locale must be deep-copied, got %s", c->locale ? c->locale : "(null)");

    API()->set_locale(c, "ja");
    CHECK(c->lang == VELUM_LANG_JA, "a second switch must land on Japanese");
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "キャンセル") == 0, "ja cancel");

    /* NULL is English, and switching back must be total, not additive. */
    API()->set_locale(c, NULL);
    CHECK(c->locale == NULL && c->lang == VELUM_LANG_EN, "NULL restores English");
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0, "English cancel again");
    API()->destroy(c);
}

static void on_open_test(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.on_open = open_cb;
    cfg.on_action = on_action;
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with on_open");
    if (!c) return;
    g_open_ctx = c;
    g_open_n = 0;
    g_open_value_set = 0;
    API()->set_schema(c, &g_schema);

    API()->open(c, g_now);
    CHECK(g_open_n == 1, "open must fire on_open once, got %d", g_open_n);
    CHECK(g_open_value_set == 1, "the callback must have been able to write a value");
    velum_value_t v;
    memset(&v, 0, sizeof v);
    CHECK(API()->get_value(c, "sr", &v) && v.i == 1,
          "a value written from on_open must survive the open");
    API()->open(c, g_now);
    CHECK(g_open_n == 1, "a second open on an already-open menu must not fire again, got %d",
          g_open_n);

    advance_ms(c, 600);
    API()->request_close(c, g_now);
    advance_ms(c, 900);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "the menu must have closed");

    /* A closed menu opens again from open_page, and that is an open: one more callback. */
    API()->open_page(c, "cheats", g_now);
    CHECK(g_open_n == 2, "open_page on a closed menu must fire on_open, got %d", g_open_n);
    CHECK(c->page == 1, "and it must land on the named page, got %d", c->page);
    g_open_ctx = NULL;
    API()->destroy(c);
}

static void open_page_test(void) {
    velum_context_t *c = logged_ctx();
    if (!c) { CHECK(0, "create for open_page"); return; }
    API()->set_schema(c, &g_schema);
    API()->open_page(c, "cheats", g_now);
    CHECK(c->page == 1, "a closed menu must open directly on the named page, got %d", c->page);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(c->tab_n >= 2, "the rail must have drawn both pages");

    /* Already open: a navigation, not an open, and it must not stack overlays. */
    API()->open_page(c, "graphics", g_now);
    CHECK(c->page == 0, "an open menu must navigate to the named page, got %d", c->page);
    CHECK(c->item == 0, "and land focus on its first row, got %d", c->item);

    /* An unknown id says so and falls back to the first page rather than opening nothing. */
    log_reset(&g_log);
    API()->open_page(c, "no-such-page", g_now);
    CHECK(c->page == 0, "an unknown page must fall back to the first, got %d", c->page);
    CHECK(log_count("open_page") >= 1, "an unknown page must be reported");

    /* A NULL id is the first page, with no warning: it is the documented "just open". */
    API()->open_page(c, NULL, g_now);
    CHECK(c->page == 0, "a NULL page id means the first page");
    API()->destroy(c);
}

static void host_confirm_test(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    g_actions = 0;

    /* Ignored while the menu is closed. */
    API()->request_close(c, g_now);
    advance_ms(c, 900);
    API()->open_confirm_modal(c, "shop.buy", "Buy", "Spend 500?", 1, g_now);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "a closed menu must ignore open_confirm_modal");

    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    char title[16];
    strcpy(title, "Erase save?");
    API()->open_confirm_modal(c, "save.erase", title, "This cannot be undone.", 1, g_now);
    memset(title, 'Z', sizeof title - 1);
    title[sizeof title - 1] = '\0';
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "the modal must be up");
    CHECK(c->host_confirm == 1, "and marked as the host's");
    CHECK(c->host_confirm_title && strcmp(c->host_confirm_title, "Erase save?") == 0,
          "the title must be deep-copied, got %s",
          c->host_confirm_title ? c->host_confirm_title : "(null)");
    CHECK(c->overlay_sel == 0, "a destructive verb must start on Cancel, got %d", c->overlay_sel);

    /* Cancel: closes, reports nothing. */
    pad(c, VELUM_BTN_B);
    pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Cancel must close the modal");
    CHECK(g_actions == 0, "Cancel must not report an action, got %d", g_actions);
    advance_ms(c, 600);

    /* A non-destructive verb starts on Confirm and fires its own id. */
    API()->open_confirm_modal(c, "shop.buy", "Buy", "Spend 500?", 0, g_now);
    CHECK(c->overlay_sel == 1, "a non-destructive verb must start on Confirm, got %d",
          c->overlay_sel);
    pad(c, VELUM_BTN_A);
    pad(c, 0);
    CHECK(g_actions == 1, "Confirm must report exactly one action, got %d", g_actions);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "and close the modal");
    API()->destroy(c);
}

static void host_confirm_survives_set_page_test(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    API()->open_confirm_modal(c, "shop.buy", "Buy", "Spend?", 0, g_now);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "the modal must be open");

    /* Replacing an unrelated page must not tear down a verb that belongs to no page. */
    velum_page_t p;
    memset(&p, 0, sizeof p);
    p.struct_size = (uint32_t)sizeof p;
    p.id = "cheats";
    p.title = "Cheats";
    p.items = &g_items[4];
    p.item_count = 1;
    API()->set_page(c, "cheats", &p);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM,
          "the host's confirmation must survive set_page on another page");
    API()->destroy(c);
}

static void item_hidden_test(void) {
    velum_context_t *c = logged_ctx();
    if (!c) { CHECK(0, "create for set_item_hidden"); return; }
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    /* `sharp` is visible only while `sr` is 1, so the fixture starts with three focusable rows;
     * hiding is the independent, imperative axis and composes with that condition. */
    CHECK(velum_page_visible_focusable(c, 0) == 3, "three rows are focusable to start");
    set_i(c, "sr", 1);
    CHECK(velum_page_visible_focusable(c, 0) == 4, "enabling sr reveals sharp");
    API()->set_item_hidden(c, "filter", 1);
    CHECK(velum_page_visible_focusable(c, 0) == 3, "a hidden row must leave the focus order");
    render_null(c, 1920, 1080);
    const velum_zone_t *z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 3, -1);
    CHECK(z == NULL, "a hidden row must register no hit zone");

    /* Showing it again restores it, and the value it had is untouched. */
    velum_value_t v;
    memset(&v, 0, sizeof v);
    CHECK(API()->get_value(c, "filter", &v) && v.i == 1, "a hidden row keeps its value");
    API()->set_item_hidden(c, "filter", 0);
    CHECK(velum_page_visible_focusable(c, 0) == 4, "showing it again restores the row");

    /* Focus the last row, then hide it: focus must clamp down instead of pointing past the end. */
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 3, "focus must reach the fourth row, got %d", c->item);
    API()->set_item_hidden(c, "filter", 1);
    render_null(c, 1920, 1080);
    CHECK(velum_page_visible_focusable(c, 0) == 3, "the hidden row leaves the list");
    CHECK(c->item == 2, "hiding the focused row must clamp focus to the new last row, got %d",
          c->item);

    log_reset(&g_log);
    API()->set_item_hidden(c, "no-such-item", 1);
    CHECK(log_count("set_item_hidden") >= 1, "an unknown id must be reported");
    API()->destroy(c);
}

static void hidden_survives_set_page_test(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    set_i(c, "sr", 1);              /* `sharp` is gated on it; page 0 now has four rows */
    API()->set_item_hidden(c, "filter", 1);
    CHECK(velum_page_visible_focusable(c, 0) == 3, "one row hidden");

    /* Replace page 1, which comes after page 0: page 0's flags must be copied to the prefix. */
    velum_page_t p;
    memset(&p, 0, sizeof p);
    p.struct_size = (uint32_t)sizeof p;
    p.id = "cheats";
    p.title = "Cheats";
    p.items = &g_items[4];
    p.item_count = 2;
    API()->set_page(c, "cheats", &p);
    CHECK(velum_page_visible_focusable(c, 0) == 3,
          "a hidden row on another page must survive set_page");

    /* The replaced page starts fully visible, which is the honest reading of "new content". */
    CHECK(velum_page_visible_focusable(c, 1) == 2, "the replacement page starts unhidden");
    API()->destroy(c);
}

/* The display class is a config field with a runtime twin. Three things must hold: an old host
 * that never declares the field gets the historical rule, an out-of-range value is not a crash,
 * and switching on a live menu is a geometry change only. */
static void display_class_abi_test(void) {
    CHECK(VELUM_API_HAS(API(), set_display_class), "set_display_class must be exported");

    /* A host built against the pre-field header declares a struct that ends at the field. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.struct_size = (uint32_t)offsetof(velum_config_t, display_class);
    velum_context_t *shortc = API()->create(&cfg);
    CHECK(shortc != NULL, "create with a short config must succeed");
    if (shortc) {
        CHECK(shortc->cfg.display_class == VELUM_DISPLAY_AUTO,
              "an undeclared display_class must default to AUTO, got %d",
              (int)shortc->cfg.display_class);
        API()->destroy(shortc);
    }

    /* Out of range, from either direction, is the historical rule rather than a guess. */
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    cfg.display_class = (velum_display_class_t)99;
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with an unknown display_class must succeed");
    if (!c) return;
    CHECK(c->cfg.display_class == VELUM_DISPLAY_AUTO,
          "an unknown display_class must clamp to AUTO, got %d", (int)c->cfg.display_class);

    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    /* Put the menu in a non-default state so "preserved" means something. */
    set_i(c, "sr", 1);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    velum_value_t before_v;
    memset(&before_v, 0, sizeof before_v);
    CHECK(API()->get_value(c, "sr", &before_v), "sr must be readable");
    int32_t before_page = c->page, before_item = c->item, before_restart = API()->needs_restart(c);
    float before_scale = c->ui_scale;

    API()->set_display_class(c, VELUM_DISPLAY_DESKTOP);
    CHECK(c->cfg.display_class == VELUM_DISPLAY_DESKTOP, "the class must land on the context");
    CHECK(c->chrome_dirty == 1, "a class change must want a repaint");
    CHECK(c->focus_valid == 0, "the pill has no meaningful previous position after a rescale");
    CHECK(c->page == before_page && c->item == before_item,
          "a class change must keep page/focus, got page %d item %d",
          c->page, c->item);
    velum_value_t after_v;
    memset(&after_v, 0, sizeof after_v);
    CHECK(API()->get_value(c, "sr", &after_v) && after_v.i == before_v.i,
          "a class change must keep values");
    CHECK(API()->needs_restart(c) == before_restart,
          "a class change must not touch the restart baseline");

    /* The scale is the thing that actually changed, and the frame is the thing that applies it. */
    render_null(c, 1920, 1080);
    CHECK(fabsf(c->ui_scale - before_scale) > 0.01f,
          "1920x1080 must rescale between AUTO and DESKTOP, got %.2f -> %.2f",
          (double)before_scale, (double)c->ui_scale);

    /* Out-of-range through the runtime twin lands on AUTO, not on a stale class. */
    API()->set_display_class(c, (velum_display_class_t)-3);
    CHECK(c->cfg.display_class == VELUM_DISPLAY_AUTO,
          "an unknown runtime class must clamp to AUTO, got %d", (int)c->cfg.display_class);

    /* Switching to the class it is already on is a no-op, not a repaint loop. */
    c->chrome_dirty = 0;
    API()->set_display_class(c, VELUM_DISPLAY_AUTO);
    CHECK(c->chrome_dirty == 0, "setting the current class must not dirty the chrome");

    /* A NULL context is inert, the same as every other runtime setter. */
    API()->set_display_class(NULL, VELUM_DISPLAY_TV);
    API()->destroy(c);
}

static void reset_all_defaults_test(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    API()->set_on_change(c, NULL);

    CHECK(API()->reset_all_defaults(c) == 0, "an untouched menu needs no reset");

    velum_value_t v;
    memset(&v, 0, sizeof v);
    v.f = 15.0f;
    API()->set_value(c, "sharp", &v);
    v.i = 0;
    API()->set_value(c, "fps", &v);

    uint32_t n = API()->reset_all_defaults(c);
    CHECK(n == 2, "two rows changed, so two must be restored, got %u", n);
    memset(&v, 0, sizeof v);
    CHECK(API()->get_value(c, "sharp", &v) && fabsf(v.f - 60.0f) < 0.01f,
          "the slider must be back at its default, got %.1f", (double)v.f);
    CHECK(API()->get_value(c, "fps", &v) && v.i == 2, "the segmented row too, got %d", v.i);
    CHECK(API()->reset_all_defaults(c) == 0, "and the second call must find nothing to do");
    API()->destroy(c);
}

/* A visitor that records what it saw, in order. The harness schema has five value-bearing rows
 * and one ROW, so the count and the order both say whether the filter is right. */
static int g_visit_n = 0;
static char g_visit[8][16];
static velum_item_kind_t g_visit_kind[8];

static void visit_cb(void *user, const char *item_id, velum_item_kind_t kind,
                     const velum_value_t *value) {
    (void)user;
    if (g_visit_n >= 8) return;
    snprintf(g_visit[g_visit_n], sizeof g_visit[0], "%s", item_id ? item_id : "");
    g_visit_kind[g_visit_n] = kind;
    CHECK(value != NULL, "the visitor must receive the value of %s", item_id);
    ++g_visit_n;
}

static void for_each_value_test(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    g_visit_n = 0;
    API()->for_each_value(c, visit_cb, NULL);
    CHECK(g_visit_n == 5, "five value-bearing rows must be visited, got %d", g_visit_n);
    if (g_visit_n == 5) {
        CHECK(strcmp(g_visit[0], "sr") == 0, "the first must be sr, got %s", g_visit[0]);
        CHECK(strcmp(g_visit[4], "cheat") == 0, "the last must be cheat, got %s", g_visit[4]);
        CHECK(g_visit_kind[0] == VELUM_ITEM_SWITCH, "and its kind comes along");
        CHECK(g_visit_kind[1] == VELUM_ITEM_SLIDER, "slider second");
    }
    for (int i = 0; i < g_visit_n; ++i) {
        CHECK(strcmp(g_visit[i], "resetall") != 0, "a ROW must be skipped, saw %s", g_visit[i]);
    }

    /* A NULL visitor is a no-op, not a crash. */
    API()->for_each_value(c, NULL, NULL);
    API()->destroy(c);
}

/* ------------------------------------------------------------------------------------------ */
/* Re-entering the library from a callback.
 *
 * velum.h documents that a callback may call back in: replace the schema, replace a page, patch a
 * row, post a toast, open a surface, close the menu -- everything except destroy(). Each of those
 * lands while the library is still iterating over the data it is about to free, so each one is a
 * plausible use-after-free that a host following the documented contract would hit on its own
 * machine rather than here. This block is the contract's other half: the paths a host is told it
 * may take, executed with the sanitizer watching.
 *
 * The cases are deliberately separate contexts. Sharing one would make a failure in an early case
 * look like a failure in a later one. */

static const velum_item_t k_re_items_a[] = {
    VELUM_SWITCH("a.s", "A switch", 0),
    VELUM_ROW("a.go", "A row"),
};

static const velum_page_t k_re_pages_a[] = {
    VELUM_PAGE("a", "Page A", "A", k_re_items_a, 2),
};

static const velum_schema_t k_re_schema_a =
    VELUM_SCHEMA("Reenter", "a", k_re_pages_a, 1);

/* Pushed from on_open: a schema with entirely different ids, so a value written against the new
 * one can only be found if the replacement really took effect. */
static const velum_item_t k_re_items_b[] = {
    VELUM_SWITCH("b.s", "B switch", 0),
};

static const velum_page_t k_re_pages_b[] = {
    VELUM_PAGE("b", "Page B", "B", k_re_items_b, 1),
};

static const velum_schema_t k_re_schema_b =
    VELUM_SCHEMA("Replaced", "b", k_re_pages_b, 1);

/* Committed with set_page from on_change: same page id, different items, so the old slice is
 * released while the change that fired the callback is still unwinding. */
static const velum_item_t k_re_items_p[] = {
    VELUM_SWITCH("p.s", "P switch", 0),
    VELUM_ROW("p.r", "P row"),
};

static const velum_page_t k_re_page_p = VELUM_PAGE("a", "Page A", "A", k_re_items_p, 2);

typedef struct reenter_state_t {
    velum_context_t *ctx;
    int open_n, chg_n, act_n, closed_n;
    int swap_schema_on_open;    /* on_open:      set_schema(B) + set_value + toast */
    int swap_page_on_change;    /* on_change:    set_page + set_item_hidden + set_item_state + toast */
    int swap_schema_on_change;  /* on_change:    set_schema(B) + request_close */
    int info_on_action;         /* on_action:    open_info_modal */
    int swap_schema_on_action;  /* on_action:    set_schema(B) + request_close */
    int reopen_on_close;        /* on_closed:    set_schema(B) + open, once */
    int value_written;
} reenter_state_t;

static void reenter_open_cb(void *user) {
    reenter_state_t *st = (reenter_state_t *)user;
    ++st->open_n;
    if (!st->swap_schema_on_open || !st->ctx) return;
    API()->set_schema(st->ctx, &k_re_schema_b);
    set_i(st->ctx, "b.s", 1);
    API()->post_toast_ex(st->ctx, "pushed from on_open", VELUM_TOAST_ICON_INFO, 4000);
    st->value_written = 1;
}

static void reenter_change_cb(void *user, const char *id, velum_value_t value) {
    reenter_state_t *st = (reenter_state_t *)user;
    (void)id;
    (void)value;
    ++st->chg_n;
    if (!st->ctx) return;
    if (st->swap_page_on_change) {
        /* The page slice this item lives in is released here, mid-report. */
        API()->set_page(st->ctx, "a", &k_re_page_p);
        API()->set_item_hidden(st->ctx, "p.r", 1);
        API()->set_item_state(st->ctx, "p.s", 1, "patched");
        API()->post_toast_ex(st->ctx, "patched from on_change", VELUM_TOAST_ICON_SUCCESS, 4000);
    } else if (st->swap_schema_on_change) {
        API()->set_schema(st->ctx, &k_re_schema_b);
        API()->request_close(st->ctx, g_now);
    }
}

static void reenter_action_cb(void *user, const char *id) {
    reenter_state_t *st = (reenter_state_t *)user;
    (void)id;
    ++st->act_n;
    if (!st->ctx) return;
    if (st->info_on_action) {
        API()->open_info_modal(st->ctx, "Detail", "A long body the host pushed from on_action.",
                               g_now);
    } else if (st->swap_schema_on_action) {
        API()->set_schema(st->ctx, &k_re_schema_b);
        API()->request_close(st->ctx, g_now);
    }
}

static void reenter_closed_cb(void *user) {
    reenter_state_t *st = (reenter_state_t *)user;
    ++st->closed_n;
    if (!st->reopen_on_close || !st->ctx || st->closed_n > 1) return;
    API()->set_schema(st->ctx, &k_re_schema_b);
    API()->open(st->ctx, g_now);
}

static velum_context_t *reenter_ctx(reenter_state_t *st) {
    memset(st, 0, sizeof *st);
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_open = reenter_open_cb;
    cfg.on_change = reenter_change_cb;
    cfg.on_action = reenter_action_cb;
    cfg.on_closed = reenter_closed_cb;
    cfg.user = st;
    velum_context_t *c = API()->create(&cfg);
    if (c) {
        API()->set_schema(c, &k_re_schema_a);
        st->ctx = c;
    }
    return c;
}

/* on_open may hand over a whole new schema and write into it. The open setup has already
 * finished, so nothing the callback does is overwritten. */
static void reenter_on_open_test(void) {
    reenter_state_t st;
    velum_context_t *c = reenter_ctx(&st);
    CHECK(c != NULL, "create with a re-entrant on_open");
    if (!c) return;
    st.swap_schema_on_open = 1;

    API()->open(c, g_now);
    CHECK(st.open_n == 1, "on_open must fire once, got %d", st.open_n);
    CHECK(st.value_written == 1, "the callback must have reached its writes");

    velum_value_t v;
    memset(&v, 0, sizeof v);
    CHECK(API()->get_value(c, "b.s", &v) && v.i == 1,
          "the value written into the replaced schema must survive the open");
    memset(&v, 0, sizeof v);
    CHECK(API()->get_value(c, "a.s", &v) == 0,
          "an item from the old schema must be gone, not shadowed");
    CHECK(c->toast_q.count >= 1, "the toast posted from on_open must be queued, got %u",
          (unsigned)c->toast_q.count);
    CHECK(c->page_count == 1 && c->items[0].id && strcmp(c->items[0].id, "b.s") == 0,
          "the catalog must be the replacement, not a merge");

    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the replaced schema must still lay out");
    render_null(c, 2400, 1080);
    API()->destroy(c);
}

/* on_change may replace the page its own item lives in, hide a row, patch another and post a
 * toast. This is the case with the real hazard: the slice the reporting item points into is
 * released before the report returns. */
static void reenter_on_change_page_test(void) {
    reenter_state_t st;
    velum_context_t *c = reenter_ctx(&st);
    CHECK(c != NULL, "create with a re-entrant on_change");
    if (!c) return;
    API()->open(c, g_now);
    advance_ms(c, 600);
    st.swap_page_on_change = 1;

    focus_id(c, "a.s");
    pad(c, VELUM_BTN_RIGHT);   /* toggles the switch; the callback swaps the page under it */
    pad(c, 0);

    CHECK(st.chg_n == 1, "the change must report once, got %d", st.chg_n);
    CHECK(c->item_total == 2, "the replacement page must have landed, item_total=%u",
          (unsigned)c->item_total);
    const velum_item_t *ps = velum_find_item(c, "p.s", NULL, NULL);
    const velum_item_t *pr = velum_find_item(c, "p.r", NULL, NULL);
    CHECK(ps != NULL && ps->disabled == 1,
          "set_item_state from the callback must have patched the new row");
    CHECK(ps && ps->right_badge && strcmp(ps->right_badge, "patched") == 0,
          "and its badge, got %s", (ps && ps->right_badge) ? ps->right_badge : "(null)");
    CHECK(pr == NULL || velum_item_visible(c, pr) == 0,
          "set_item_hidden from the callback must have hidden the row");
    CHECK(c->toast_q.count >= 1, "the toast posted from on_change must be queued");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "the menu must still be open after a re-entrant page swap");

    /* The frame after the swap is where a stale pointer would be read. */
    advance_ms(c, 200);
    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the replaced page must still lay out");
    CHECK(c->item >= 0, "focus must land somewhere in the replacement");
    API()->destroy(c);
}

/* on_change may also replace the entire catalog and ask to close: the input step that fired it
 * is still unwinding when the menu starts leaving. */
static void reenter_on_change_schema_test(void) {
    reenter_state_t st;
    velum_context_t *c = reenter_ctx(&st);
    CHECK(c != NULL, "create for the schema-swap change case");
    if (!c) return;
    API()->open(c, g_now);
    advance_ms(c, 600);
    st.swap_schema_on_change = 1;

    focus_id(c, "a.s");
    pad(c, VELUM_BTN_RIGHT);
    pad(c, 0);

    CHECK(st.chg_n == 1, "the change must report once, got %d", st.chg_n);
    CHECK(API()->lifecycle(c) != VELUM_STATE_OPEN,
          "request_close from the callback must have started the close");
    advance_ms(c, 1200);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED,
          "the menu must finish closing after a re-entrant close, got %d",
          (int)API()->lifecycle(c));
    CHECK(c->page_count == 1 && c->items[0].id && strcmp(c->items[0].id, "b.s") == 0,
          "the replacement catalog must be what closed");
    API()->destroy(c);
}

/* on_action may push the read-only info modal, and may also swap the schema and close. */
static void reenter_on_action_test(void) {
    reenter_state_t st;
    velum_context_t *c = reenter_ctx(&st);
    CHECK(c != NULL, "create with a re-entrant on_action");
    if (!c) return;

    /* A verb the host owns, with no schema row: confirming it reports through on_action. */
    API()->open(c, g_now);
    advance_ms(c, 600);
    st.info_on_action = 1;
    API()->open_confirm_modal(c, "buy", "Buy", "Spend 500?", 0, g_now);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "the host confirmation must be up");
    pad(c, VELUM_BTN_A);
    pad(c, 0);
    CHECK(st.act_n == 1, "on_action must fire once, got %d", st.act_n);
    CHECK(c->overlay == VELUM_OVERLAY_INFO,
          "open_info_modal from on_action must leave the info surface up, got %d", c->overlay);
    advance_ms(c, 300);
    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the info modal pushed from on_action must lay out");

    /* Dismiss it, then let a second action replace the catalog and close the menu. */
    pad(c, VELUM_BTN_B);
    pad(c, 0);
    advance_ms(c, 400);
    st.info_on_action = 0;
    st.swap_schema_on_action = 1;

    API()->open_confirm_modal(c, "wipe", "Wipe", "Everything goes.", 0, g_now);
    pad(c, VELUM_BTN_A);
    pad(c, 0);
    CHECK(st.act_n == 2, "the second action must report, got %d", st.act_n);
    advance_ms(c, 1200);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED,
          "the menu must close after the re-entrant close from on_action, got %d",
          (int)API()->lifecycle(c));
    API()->destroy(c);
}

/* on_closed may reopen the menu: the host that immediately reopens after a "restart required"
 * prompt is a real case, and the close path has just finished tearing its surfaces down. */
static void reenter_on_closed_test(void) {
    reenter_state_t st;
    velum_context_t *c = reenter_ctx(&st);
    CHECK(c != NULL, "create with a re-entrant on_closed");
    if (!c) return;
    st.reopen_on_close = 1;

    API()->open(c, g_now);
    advance_ms(c, 600);
    API()->request_close(c, g_now);
    advance_ms(c, 1200);

    CHECK(st.closed_n >= 1, "on_closed must have fired, got %d", st.closed_n);
    CHECK(API()->lifecycle(c) != VELUM_STATE_CLOSED,
          "a reopen from on_closed must leave the menu opening, not closed, got %d",
          (int)API()->lifecycle(c));
    CHECK(c->page_count == 1 && c->items[0].id && strcmp(c->items[0].id, "b.s") == 0,
          "the schema pushed from on_closed must be the live one");

    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the reopened menu must lay out");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "and settle open, got %d", (int)API()->lifecycle(c));
    API()->destroy(c);
}

static void test_callback_reentrancy(void) {
    reenter_on_open_test();
    reenter_on_change_page_test();
    reenter_on_change_schema_test();
    reenter_on_action_test();
    reenter_on_closed_test();
}
/* A strip is capped at four buttons; a picker is paged, so the same copy path must keep every
 * verb its host supplies. */
static void test_picker_keeps_every_verb(void) {
    static velum_action_btn_t btns[6];
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    static const char *const ids[] = { "s0", "s1", "s2", "s3", "s4", "s5" };

    memset(btns, 0, sizeof btns);
    for (int i = 0; i < 6; ++i) {
        btns[i].struct_size = (uint32_t)sizeof btns[i];
        btns[i].id = ids[i];
        btns[i].label = ids[i];
    }
    memset(it, 0, sizeof it);
    item(&it[0], "pick", "Import save", VELUM_ITEM_PICKER);
    it[0].actions = btns; it[0].action_count = 6;

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "P"; pg[0].items = it; pg[0].item_count = 1;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c != NULL, "a context for the picker copy");
    if (!c) return;
    API()->set_schema(c, &sc);
    CHECK(c->items[0].action_count == 6,
          "a picker must keep every verb, got %u", c->items[0].action_count);
    CHECK(c->items[0].actions != btns && c->items[0].actions[5].id != ids[5],
          "picker verbs must be owned copies, not the host's pointers");
    CHECK(c->items[0].actions[4].label != NULL && c->items[0].actions[5].label != NULL,
          "the fifth and sixth picker verbs must survive the copy");
    API()->destroy(c);
}

void run_suite_schema_abi(void) {
    test_schema_lifecycle_cleanup();
    test_language_switch_keeps_values();
    test_chrome_strings();
    test_gamepad_type_labels();
    test_gamepad_type_preserves_state();
    test_gamepad_strings_priority();
    test_abi_short_structs();
    test_set_page_preserves_other_pages();
    test_set_item_state();
    test_on_change_callback();
    test_owned_copies();
    test_packed_truncated_items();
    test_api_has();
    test_config_on_change();
    test_log_diagnostics();
    test_helpers_macros();
    test_picker_keeps_every_verb();
    test_helpers_loader();
    test_language_packs();
    test_locale_chrome();
    layout_user_scale_test();
    locale_runtime_test();
    on_open_test();
    open_page_test();
    host_confirm_test();
    host_confirm_survives_set_page_test();
    item_hidden_test();
    display_class_abi_test();
    hidden_survives_set_page_test();
    reset_all_defaults_test();
    for_each_value_test();
    test_callback_reentrancy();
    test_vk_attach_guards();
    test_dlopen();
}
