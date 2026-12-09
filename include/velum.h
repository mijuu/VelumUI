/* VelumUI — a native, console-grade overlay menu library for ported games.
 *
 * This header is the entire public surface. It is versioned, dlopen-able, and depends on nothing
 * but the C standard library types. Hosts never need to include a graphics header first: GPU
 * handles cross the boundary as opaque pointers and integers.
 *
 *   velum_api_t const *api = velum_get_api(VELUM_API_VERSION);
 *
 * The library owns the pause settings menu, confirmation modals and toasts. It never owns the
 * present path, never reads host state, and never links the platform graphics loader.
 */
#ifndef VELUM_H
#define VELUM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Canonical v1 ABI. No v1 binary has shipped, so the pre-1.0 draft was allowed to change its
 * shape once; this is the frozen result of that: `velum_item_t::is_static` (not `focusable`),
 * `velum_config_t::strings` as a pointer (not an embedded struct), `velum_config_t::on_change`,
 * and `pages`/`items`/`actions` arrays strided by each element's own `struct_size`.
 *
 * From here v1 is strictly append-only. A new field goes at the end of its struct, a new entry
 * point goes at the end of `velum_api_t`, and nothing before it moves or changes meaning, so
 * `VELUM_API_VERSION` stays 1 and a host built against this header keeps working against every
 * later v1 library. A change that cannot be expressed that way needs version 2, not a renumber. */
#define VELUM_API_VERSION 1u

/* A Windows host that builds its own DLL must not re-export the entry point; define
 * VELUM_BUILD only in the library's own build. Consumers leave VELUM_EXPORT empty, so a
 * LoadLibrary + GetProcAddress host needs no import library. */
#if defined(_WIN32)
#  if defined(VELUM_BUILD)
#    define VELUM_EXPORT __declspec(dllexport)
#  else
#    define VELUM_EXPORT
#  endif
#else
#  define VELUM_EXPORT __attribute__((visibility("default")))
#endif

/* Fills .struct_size and zeroes the rest. Always the first line after declaring a descriptor. */
#define VELUM_INIT_STRUCT(p) do { memset((p), 0, sizeof *(p)); (p)->struct_size = (uint32_t)sizeof *(p); } while (0)

/* Capability probe for the function table (defined below). A host that loads an older library
 * must not call an entry point its own header declares but the loaded table does not have; this
 * answers that with the table's own struct_size instead of guessing. */
#define VELUM_API_HAS(api, field) \
    ((api) != NULL && (api)->struct_size >= \
     (uint32_t)(offsetof(velum_api_t, field) + sizeof((api)->field)))

/* ---------------------------------------------------------------------------------------------
 * Backends
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_backend_t {
    VELUM_BACKEND_NULL   = 0,  /* no rendering: layout and input only (tests, headless hosts) */
    VELUM_BACKEND_METAL  = 1,
    VELUM_BACKEND_VULKAN = 2
} velum_backend_t;

/* ---------------------------------------------------------------------------------------------
 * Themes and layout presets
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_theme_preset_t {
    VELUM_THEME_CONSOLE_OBSIDIAN = 0,  /* default: deep glass, cyan accent */
    VELUM_THEME_HORIZON_SLATE    = 1,  /* lighter graphite glass, mint accent */
    VELUM_THEME_CUSTOM           = 2,  /* use velum_config_t::custom_theme */
    /* Opaque warm parchment with dark sepia ink, burnished bronze accent, near-square
     * corners, a subtle paper grain and a concentric inner rule: a classical tactical-RPG
     * menu. Serif type by default (see font_style). */
    VELUM_THEME_PARCHMENT        = 3,
    /* Opaque near-black slab: square corners, no shadow, a sharp frozen frame and a signal
     * yellow accent. The anti-glass preset, and the one that exercises the literal-zero flags. */
    VELUM_THEME_BLACKOUT         = 4,
    /* Opaque graphite metal: a top-lit surface gradient, fine grain, a hard shadow and an
     * amber accent. Warm, dry and matte next to the two glass presets. */
    VELUM_THEME_GUNMETAL         = 5,
    /* Near-black terminal: square corners, no shadow, phosphor green and the platform
     * fixed-pitch face. Mono type by default (see font_style). */
    VELUM_THEME_PHOSPHOR         = 6
} velum_theme_preset_t;

typedef enum velum_layout_preset_t {
    VELUM_LAYOUT_DRAWER_LEFT = 0,  /* floating left drawer + category rail (console control center) */
    VELUM_LAYOUT_CARD_CENTER = 1   /* centered two-column card (console settings app) */
} velum_layout_preset_t;

/* Which kind of screen the menu is being drawn on. The theme stays in dp; this only decides how
 * a dp becomes a pixel, because the same 1080p panel is a 6-inch handheld at 30 cm and a 65-inch
 * television at 3 m.
 *
 *   AUTO      the historical rule: scale with the viewport height and nothing else. Keeps a
 *             host that never sets this field byte-identical to the pre-field library.
 *   HANDHELD  a phone or a handheld console, ~30 cm. Uses dpi when the host reports it, so type
 *             keeps a constant physical size across a 720p and a 1080p panel.
 *   TABLET    a tablet at ~40 cm: the same physical type as a handheld, but it may sit a little
 *             further away, so it is scaled up slightly.
 *   DESKTOP   a monitor at ~60 cm. dpi here is the platform's logical density (see
 *             velum_frame_t::dpi), not the physical panel ppi, so a Retina display is not
 *             over-scaled.
 *   TV        a television at ~3 m, the 10-foot case. Always viewport-driven: a TV's dpi is
 *             meaningless from across a room, and its scan-out may overscan.
 *
 * Every class except AUTO is additionally capped so the panel fits the safe area: a host that
 * relocates the window at runtime (a phone docked to a monitor, a console switching handheld to
 * docked) can simply call api->set_display_class and the next frame re-lays out. No surface or
 * swapchain state is owned by the library, so the switch costs one layout pass. */
typedef enum velum_display_class_t {
    VELUM_DISPLAY_AUTO     = 0,  /* viewport height only (historical default) */
    VELUM_DISPLAY_HANDHELD = 1,  /* phone / handheld console, ~30 cm */
    VELUM_DISPLAY_TABLET   = 2,  /* tablet, ~40 cm */
    VELUM_DISPLAY_DESKTOP  = 3,  /* monitor, ~60 cm */
    VELUM_DISPLAY_TV       = 4   /* television, ~3 m, 10-foot UI */
} velum_display_class_t;

/* A color authored in sRGB, straight (non-premultiplied) alpha. */
typedef struct velum_color_t { float r, g, b, a; } velum_color_t;

/* Typeface family hint. The library still owns glyph selection and the fallback chain: this
 * only switches the platform family (a UI sans, the platform's serif/Mincho/Songti, or the
 * platform's fixed-pitch face), so a host never ships a font file to get a classical or terminal
 * look. An explicit font_path overrides it. */
typedef enum velum_font_style_t {
    VELUM_FONT_SANS  = 0,   /* platform UI sans (default) */
    VELUM_FONT_SERIF = 1,   /* platform serif: Palatino/Songti/Hiragino Mincho on Apple, Noto Serif elsewhere */
    VELUM_FONT_MONO  = 2    /* platform fixed-pitch: Menlo on macOS, Noto Sans Mono elsewhere;
                             * CJK and controller glyphs follow the sans cascade, because no
                             * platform ships a fixed-pitch Han face */
} velum_font_style_t;

/* Appended zero-literal opt-ins. A custom theme keeps the historical "0 means unset" rule for
 * every numeric token unless it sets the matching bit here; then that group accepts 0 as a real
 * value. The bits are separate so a theme can ask for hard corners without losing its shadow.
 * Type sizes, springs, speeds and aspect ratios are never zero-literal: 0 there is invalid, so
 * they always take the built-in default. */
typedef enum velum_theme_flag_t {
    VELUM_THEME_LITERAL_RADIUS = 1u << 0,  /* radius_panel/row/modal: 0 = square corners */
    VELUM_THEME_LITERAL_SHADOW = 1u << 1,  /* shadow_blur: 0 = no shadow */
    VELUM_THEME_LITERAL_GLOW   = 1u << 2,  /* glow_width: 0 = no focus rim */
    VELUM_THEME_LITERAL_BACKDROP = 1u << 3 /* backdrop_blur: 0 = sharp frozen frame */
} velum_theme_flag_t;

/* Every visual value the library uses. No other source of visual constants exists; see
 * docs/DESIGN_SPEC.md for the meaning and the default theme's values. Sizes are in dp. */
typedef struct velum_theme_t {
    uint32_t struct_size;

    velum_color_t bg_dim, bg_vignette;
    velum_color_t surface, surface_raised, surface_sunken;
    velum_color_t hairline, hairline_strong;
    velum_color_t text_primary, text_secondary, text_disabled;
    velum_color_t accent, accent_soft;
    velum_color_t warn, danger;
    velum_color_t toast_bg;

    float type_title, type_body, type_caption;      /* dp */
    float line_title, line_caption;                 /* dp: baseline-to-baseline advance */
    float radius_panel, radius_row, radius_modal;
    float shadow_blur, shadow_offset_y, shadow_alpha;
    float glow_width;
    float pad_x, pad_y, row_height, row_gap, rail_width;
    float max_card_w, max_card_h;

    /* Widget geometry. Every widget dimension is a token, so a theme can change the shape of
     * the controls and not only the palette. A custom theme may leave any of these 0, in which
     * case the built-in default applies (see docs/DESIGN_SPEC.md, section 3b). */
    float drawer_w;                                 /* drawer body width */
    float drawer_max_h;
    float rail_row_h;                               /* drawer category rail row */
    float card_side_w;                              /* card preset left column */
    float card_side_row_h;
    float switch_h;                                 /* switch pill height cap */
    float switch_aspect;                            /* switch pill width / height */
    float segmented_h;                              /* segmented control height cap */
    float slider_value_w;                           /* slider numeric readout */
    float slider_track_h;
    float slider_knob;
    float modal_w, modal_h;
    float overlay_w;
    float overlay_row_h;
    float button_h, button_gap;                     /* modal buttons */
    float focus_pad_x, focus_pad_y;                 /* focus pill inset around a row */
    float badge_pad_x;                              /* restart badge horizontal padding */

    float omega_panel, zeta_panel;                  /* springs */
    float omega_focus, zeta_focus;
    float omega_scroll, zeta_scroll;
    float omega_widget, zeta_widget;

    /* Long-option ticker inside a list overlay (appended: hosts must recompile).
     * delay in seconds, speed in dp/s, gap between repeats in dp. */
    float ticker_delay, ticker_speed, ticker_gap;

    /* Scroll-end rubber band (appended: hosts must recompile).
     * over: maximum pull in dp; resist: fraction of the travel beyond the end;
     * delay: wheel idle time in seconds before the band springs back.
     * The band release has its own spring so it can settle slowly (iOS-like) without
     * making ordinary list following sluggish. */
    float scroll_over, scroll_resist, scroll_over_delay;
    float omega_scroll_band, zeta_scroll_band;

    /* Toast and overlay/modal enter/exit springs (appended: hosts must recompile). */
    float omega_toast, zeta_toast;
    float omega_modal, zeta_modal;

    /* Controller-test surface (appended: hosts must recompile). The dialog's settled size in dp,
     * and how long the back button must be held to leave it. The test surface captures every
     * button, so Back cannot pop it on a tap; a hold cannot be mistaken for game input. */
    float padtest_w, padtest_h;
    float padtest_exit_hold;                        /* seconds */

    /* Read-only info modal and the static list item (appended: hosts must recompile).
     * info_modal_w is the settled width; info_modal_max_h caps the box when a long body would
     * otherwise reach the safe rect. section_h is the height of a non-focusable section header. */
    float info_modal_w;
    float info_modal_max_h;
    float section_h;

    /* Surface finish and type family (appended: hosts must recompile). Every one of these is
     * inert at its zero value, so an older theme struct renders exactly as before. */
    velum_color_t surface_bottom;   /* panel vertical gradient bottom; a == 0 = flat `surface` */
    velum_color_t text_on_accent;   /* ink over a solid accent/warn/danger fill; a == 0 = `toast_bg` */
    velum_color_t control_thumb;    /* switch/slider knob; a == 0 = `text_primary` */
    float panel_grain;              /* 0..1 procedural paper grain on panels */
    float panel_vignette;           /* 0..1 inner edge darkening on panels */
    float panel_inner_border;       /* dp inset of a concentric inner hairline; 0 = off */
    int32_t font_style;             /* velum_font_style_t */

    /* Appended: velum_theme_flag_t bits. Zero keeps the historical zero-is-unset rule for the
     * whole struct, so an older host's theme completes exactly as before. */
    uint32_t flags;

    /* Appended: 0..1 weight of the softened frozen frame behind the menu. 1 = the historical
     * fully softened backdrop; 0 = sharp wherever a sharp frame exists. The chain that produces
     * the soft sample is fixed and cached per backdrop_revision; this only mixes the sharp frame
     * back in, so the pillarbox stays soft at any value. 0 reads as "unset" unless
     * VELUM_THEME_LITERAL_BACKDROP is set. */
    float backdrop_blur;

    /* Appended: the rail action's focus hierarchy (hosts must recompile). While the action at
     * the foot of the category column holds focus, the active page's content fades to
     * `rail_dim` and its tab/page indicator to `rail_tab_dim`, so the action is the only full
     * focus at a time. 0 reads as unset and takes the defaults (0.50 and 0.28). */
    float rail_dim, rail_tab_dim;
} velum_theme_t;

/* ---------------------------------------------------------------------------------------------
 * Content: the settings schema
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_item_kind_t {
    VELUM_ITEM_ROW        = 0,  /* an action or a sub-page opener */
    VELUM_ITEM_SWITCH     = 1,
    VELUM_ITEM_SEGMENTED  = 2,  /* a few inline choices */
    VELUM_ITEM_SLIDER     = 3,
    VELUM_ITEM_DROPDOWN   = 4,  /* many choices, in a pushed overlay */
    VELUM_ITEM_PAGED_LIST = 5,  /* many choices, paged, committed on open */
    VELUM_ITEM_ACTION_BAR = 6,  /* a horizontal strip of 1-4 action buttons */
    /* A list of verbs behind a button row. The row is the command: it draws only its label (and
     * a `right_badge` when the host sets one), A or a tap anywhere on the row opens the verbs in
     * the overlay, and the chosen verb fires on_action with its own id (after its own
     * confirmation, when it declares one). It holds no value: nothing is written and on_change
     * never fires. Use it when a strip would be too narrow and a list-backed value would lie
     * about state (import a save, overwrite a file). */
    VELUM_ITEM_PICKER     = 7
} velum_item_kind_t;

/* How a static item (`is_static == 1`) is drawn. This is presentation, not behavior: a static
 * item is never focused, never edited and never a hit target. It lets a host group a long dynamic
 * list (imported cheats, mods, patches) with headings and read-only notes while the whole page
 * stays one declarative schema.
 *
 * The flag is named for what the item is, not for what it is missing, because a zero-initialized
 * descriptor must mean "an ordinary, usable control". */
typedef enum velum_static_style_t {
    VELUM_STATIC_SECTION   = 0,  /* heading + hairline rule; `label` is the heading */
    VELUM_STATIC_NOTE      = 1,  /* read-only tip, `accent` bar on the left; `subtitle` body */
    VELUM_STATIC_NOTE_WARN = 2,  /* the same tip tinted `warn`: a risk or compatibility notice */
    VELUM_STATIC_SUMMARY   = 3   /* one metadata line: `label` left, `right_badge` pill right */
} velum_static_style_t;

typedef enum velum_apply_mode_t {
    VELUM_APPLY_LIVE             = 0,
    VELUM_APPLY_RESTART_REQUIRED = 1
} velum_apply_mode_t;

typedef struct velum_value_t {
    int32_t i;   /* SWITCH: 0/1 · SEGMENTED/DROPDOWN/PAGED_LIST: option index · SLIDER: scaled */
    float   f;   /* SLIDER: the value itself */
} velum_value_t;

/* One verb inside a VELUM_ITEM_ACTION_BAR strip or a VELUM_ITEM_PICKER list. A strip is a
 * single focus stop (Left/Right move between its buttons, A fires the selected one); a picker
 * lays the same verbs out as a paged list in the option overlay. Each button can carry its own
 * confirmation. */
typedef struct velum_action_btn_t {
    uint32_t struct_size;
    const char *id;            /* reported to on_action; also the key for set_item_state */
    const char *label;
    int32_t disabled;
    int32_t destructive;       /* tints the button `danger` */
    const char *confirm_title; /* non-NULL = confirm before on_action fires */
    const char *confirm_body;
    /* PICKER: optional second line under the verb in its list, e.g. a save's playtime and
     * chapter. Ignored by an ACTION_BAR strip, whose buttons are one line by design. Appended:
     * hosts must recompile. */
    const char *subtitle;
} velum_action_btn_t;

typedef struct velum_item_t {
    uint32_t struct_size;
    const char *id;            /* stable key, matched by host callbacks and visibility rules */
    const char *label;
    const char *subtitle;      /* optional, one line under the label */
    const char *right_badge;   /* optional state text for ROW (never editable) */
    velum_item_kind_t kind;
    velum_apply_mode_t apply_mode;
    int32_t disabled;
    /* 0 = an ordinary focusable control (the default, so a zeroed descriptor is usable).
     * 1 = a read-only presentation item, drawn per `static_style` and skipped by focus and
     * hit testing. */
    int32_t is_static;

    velum_value_t value;
    velum_value_t default_value;
    int32_t has_default;       /* X resets to default_value */

    /* SLIDER */
    float min_f, max_f, step_f;

    /* SEGMENTED / DROPDOWN / PAGED_LIST */
    const char *const *options;
    uint32_t option_count;
    uint32_t page_size;        /* PAGED_LIST/PICKER rows per page; 0 = a sane default */

    /* Declarative visibility: hidden unless item [visible_if_id] has integer value
     * [visible_if_int]. id NULL = always visible. */
    const char *visible_if_id;
    int32_t visible_if_int;

    /* ROW: a confirmation before on_action fires. */
    const char *confirm_title;
    const char *confirm_body;
    int32_t confirm_destructive;

    /* Presentation when `is_static` is 1. Ignored on a focusable row. A static item draws its
     * label as a heading and, for a note, its subtitle as a wrapped body; it registers no hit
     * zone, so it can never take focus or a tap. */
    velum_static_style_t static_style;

    /* Optional long read-only explanation for a focusable row.
     * A non-empty string draws an info marker in the row, advertises the detail hint while the
     * row is focused, and opens the read-only info modal on Y or a tap of the marker. */
    const char *detail_text;

    /* VELUM_ITEM_ACTION_BAR buttons, or the options of a VELUM_ITEM_PICKER: `action_count`
     * descriptors starting at `actions`, strided by the first button's own struct_size, so a host
     * may append fields to a button without upgrading the whole array. On a strip the item owns
     * the focus stop and `value.i` is the selected button index; a strip holds at most four
     * buttons, while a picker is paged and may hold as many as its host supplies. `label` is
     * optional on a strip and is not drawn by it (use a static heading or summary above it); a
     * picker always draws it. Ignored on every other kind. */
    const velum_action_btn_t *actions;
    uint32_t action_count;

    /* SLIDER: how the read-out to the right of the track is written. NULL, empty or rejected
     * means "auto from step_f": zero decimals for an integer step, one for a half step, two
     * otherwise, always rounded rather than truncated and never printing "-0".
     *
     * The accepted syntax is literal text with exactly one numeric conversion,
     *   %[flags][width][.precision](f|F|g|G)
     * where the flags are any of `-`, `+`, space, `0` and `#`. A literal `%%` prints one `%`.
     * Examples: "%.0f%%" -> "85%", "%+.1f dB" -> "+3.5 dB", "%.2fx" -> "1.50x".
     * A format with a second conversion, a non-float conversion ("%s", "%n", "%d") or no
     * conversion at all is rejected as a whole and falls back to auto, so a host typo can never
     * reach printf. Anything appended to this struct must stay after this field. */
    const char *value_format;

    /* DROPDOWN / PAGED_LIST: optional second line under each option, one entry per option
     * (`option_count` entries, parallel to `options`). A NULL or empty entry leaves that line
     * blank; when any entry is non-empty every option row on that list reserves the line, so the
     * rows stay even. Ignored on SEGMENTED (pills are one line) and every other kind. Appended:
     * hosts must recompile. */
    const char *const *option_subtitles;
} velum_item_t;

typedef struct velum_page_t {
    uint32_t struct_size;
    const char *id;
    const char *title;
    const char *glyph;         /* optional short rail glyph or 1-2 character tag */
    /* `item_count` descriptors starting at `items`. They are `struct_size` bytes apart, derived
     * from the first one, so a host built against an older, shorter velum_item_t is read with
     * the right stride instead of being mis-indexed. */
    const velum_item_t *items;
    uint32_t item_count;
} velum_page_t;

typedef struct velum_schema_t {
    uint32_t struct_size;
    const char *game_title;    /* shown in the header */
    const char *subtitle;      /* optional, e.g. build or frame-rate line */
    /* `page_count` descriptors starting at `pages`, strided by the first one's struct_size (see
     * velum_page_t::items). Every string a page or item points at is copied. */
    const velum_page_t *pages;
    uint32_t page_count;
} velum_schema_t;

/* The category column's top-level action (appended: hosts must recompile): one top-level
 * action at its foot, apart from the categories, that opens the confirmation modal and reports
 * its id to on_action. Most hosts want exactly one (quit the game, usually destructive). The card sidebar draws the
 * icon and label as a left-aligned row; the narrow drawer rail draws the icon alone and names
 * the label in the hint bar while focused. The icon is drawn from theme primitives, so no font
 * or asset is involved. The action joins the gamepad focus order after the page's last row;
 * while it holds focus the active page stays visible but recedes, and L1/R1 leave it for the
 * previous/next category. Left/Right are inert there: a rail action has no second level. */
typedef enum velum_rail_icon_t {
    VELUM_RAIL_ICON_POWER = 0,  /* a power ring and stem */
    VELUM_RAIL_ICON_EXIT  = 1   /* a door with an outward arrow: a game quit */
} velum_rail_icon_t;

typedef struct velum_rail_action_t {
    uint32_t struct_size;
    const char *id;            /* reported to on_action once the confirmation is accepted */
    const char *label;         /* the card row label; named in the drawer hint bar */
    const char *confirm_title; /* NULL: the chrome's confirmation title */
    const char *confirm_body;  /* NULL: no body */
    int32_t destructive;       /* Cancel-first confirmation and the destructive focus colour */
    velum_rail_icon_t icon;
} velum_rail_action_t;

/* ---------------------------------------------------------------------------------------------
 * Input
 * ------------------------------------------------------------------------------------------- */

enum {
    VELUM_BTN_UP    = 1u << 0,
    VELUM_BTN_DOWN  = 1u << 1,
    VELUM_BTN_LEFT  = 1u << 2,
    VELUM_BTN_RIGHT = 1u << 3,
    VELUM_BTN_A     = 1u << 4,   /* confirm */
    VELUM_BTN_B     = 1u << 5,   /* back */
    VELUM_BTN_X     = 1u << 6,   /* reset to default */
    VELUM_BTN_Y     = 1u << 7,   /* details: open the focused row's detail_text if it has one */
    VELUM_BTN_L1    = 1u << 8,   /* previous category */
    VELUM_BTN_R1    = 1u << 9,   /* next category */
    VELUM_BTN_L2    = 1u << 10,  /* previous page in a PAGED_LIST */
    VELUM_BTN_R2    = 1u << 11,  /* next page in a PAGED_LIST */
    VELUM_BTN_MENU  = 1u << 12,  /* toggle open/close */
    /* The three below mean nothing to navigation; they exist so the controller test can show
     * them. A host that does not report them may leave the bits clear. */
    VELUM_BTN_L3     = 1u << 13, /* left stick click */
    VELUM_BTN_R3     = 1u << 14, /* right stick click */
    VELUM_BTN_SELECT = 1u << 15  /* View / Share / Minus */
};

typedef struct velum_gamepad_t {
    uint32_t struct_size;
    uint32_t buttons;   /* VELUM_BTN_* bitmask, current held state */
    float lx, ly;       /* left stick, -1..1, y down positive */
    float rx, ry;       /* right stick */
    /* Analog triggers, 0..1 (appended: hosts must recompile). Only the controller test reads
     * them; a host that reports L2/R2 as plain buttons may leave both at 0. */
    float lt, rt;
} velum_gamepad_t;

/* Which controller family the host is describing, used only to label the hint bar
 * ("A  Select" vs. "B  Select" vs. "✕  Select"). It never changes semantics: the host still
 * maps its physical buttons to VELUM_BTN_* and the library always treats A as confirm. */
typedef enum velum_gamepad_type_t {
    VELUM_GAMEPAD_GENERIC     = 0,
    VELUM_GAMEPAD_XBOX        = 1,
    VELUM_GAMEPAD_PLAYSTATION = 2,
    VELUM_GAMEPAD_SWITCH      = 3
} velum_gamepad_type_t;

typedef enum velum_pointer_kind_t {
    VELUM_POINTER_DOWN   = 0,
    VELUM_POINTER_MOVE   = 1,
    VELUM_POINTER_UP     = 2,
    VELUM_POINTER_SCROLL = 3
} velum_pointer_kind_t;

typedef struct velum_pointer_t {
    uint32_t struct_size;
    velum_pointer_kind_t kind;
    float x, y;         /* display pixels, origin top-left */
    float scroll_dy;    /* SCROLL only, positive = content down */
} velum_pointer_t;

/* ---------------------------------------------------------------------------------------------
 * Sound cues (the host plays them; the library never touches audio)
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_sfx_t {
    VELUM_SFX_MOVE    = 0,
    VELUM_SFX_TICK    = 1,
    VELUM_SFX_CONFIRM = 2,
    VELUM_SFX_BACK    = 3,
    VELUM_SFX_ERROR   = 4
} velum_sfx_t;

/* ---------------------------------------------------------------------------------------------
 * Host callbacks
 * ------------------------------------------------------------------------------------------- */

/* Threading, locking and re-entrancy -- the contract every callback below obeys.
 *
 * Synchronous, on the caller's thread. A callback runs before the API call that caused it
 * returns, on that same thread. Nothing is ever queued or delivered later, so there is no
 * callback thread to synchronize with.
 *
 * Which calls can fire one: want_frame drains input and advances lifecycle, so it can fire
 * on_open, on_closed, on_action, on_change, on_sfx and on_log; open and open_page can fire
 * on_open; create, set_schema, set_page, set_value, set_item_state and set_item_hidden can fire
 * on_log; for_each_value drives the visitor, once per value-bearing item, in schema order.
 *
 * Locking. Never hold a non-recursive lock across want_frame (or any other call that can fire a
 * callback) if your callback can take that same lock: it re-enters on the same thread and
 * deadlocks immediately, with no diagnostic and no timeout. Either release the lock around the
 * call, or have the callback record its work and act on it after the call returns. This is the
 * single most common way to hang a host.
 *
 * Re-entrancy. A callback may call back into the library. Replacing the schema (set_schema,
 * set_page), patching a value or a row (set_value, set_item_state, set_item_hidden), posting a
 * toast, opening or closing (open, open_page, request_close), and changing chrome
 * (set_strings, set_locale, set_theme, set_gamepad_type) are all safe from inside a callback.
 * destroy is NOT: the call that fired the callback is still using the context. Defer it to
 * after the API call returns. */

/* An action fired (after any confirmation): a ROW's id, an ACTION_BAR button's id, or a PICKER
 * option's id. */
typedef void (*velum_action_fn)(void *user, const char *item_id);

/* User input changed a control's value. `id` and `value` describe the settled new state, and the
 * schema already holds it, so a host that mirrors the value elsewhere does not need to read it
 * back. Never fires from a host call to set_value(); only from a press, a step, a drag or a
 * reset. The host may replace the page from inside the callback. */
typedef void (*velum_change_fn)(void *user, const char *item_id, velum_value_t value);
typedef void (*velum_sfx_fn)(void *user, velum_sfx_t cue);
typedef void (*velum_close_fn)(void *user);   /* the menu finished closing; unfreeze the game */

/* Diagnostics. The library reports what a host got wrong instead of failing silently: an unknown
 * id, an invalid slider range, an empty option list, a backend that could not attach. `level`
 * orders them; `message` is a short, already formatted, NUL-terminated line with no trailing
 * newline. It is only valid for the duration of the call -- copy it if you keep it.
 *
 * The callback is optional and off by default: a shipped build stays silent unless a host asks.
 * Hosts should print these in their own log rather than shipping them to players. */
typedef enum velum_log_level_t {
    VELUM_LOG_ERROR = 0,   /* something the host asked for did not happen */
    VELUM_LOG_WARN  = 1,   /* accepted, but almost certainly not what was meant */
    VELUM_LOG_INFO  = 2    /* a fact worth knowing while integrating */
} velum_log_level_t;

typedef void (*velum_log_fn)(void *user, velum_log_level_t level, const char *message);

/* The menu began opening, from any path: api->open, api->open_page on a closed menu, or the
 * library's own Menu-button toggle. Fires once per transition, at the end of the open setup, so a
 * host may push fresh values or a fresh schema from inside it. Never fires for a page change on
 * an already-open menu: that is a navigation, not an open. */
typedef void (*velum_open_fn)(void *user);

/* Reads one value-bearing item, for api->for_each_value: a host that mirrors or saves the whole
 * menu needs one loop instead of a list of known ids. Called in schema order. `item_id` and
 * `value` are borrowed and only valid for the duration of the call. */
typedef void (*velum_visit_value_fn)(void *user, const char *item_id,
                                     velum_item_kind_t kind, const velum_value_t *value);

/* ---------------------------------------------------------------------------------------------
 * Localized chrome
 * ------------------------------------------------------------------------------------------- */

/* Every string the library draws that is not game content. Leave a field NULL for the built-in
 * English default. `page_counter_format` is a printf-style format with two ints (page, pages).
 * Content strings (labels, options, badges) are never here: they come from the schema. */
typedef struct velum_strings_t {
    uint32_t struct_size;
    const char *hint_select;      /* "A  Select" */
    const char *hint_back;        /* "B  Back" */
    const char *hint_reset;       /* "X  Reset" */
    const char *hint_category;    /* "L1 / R1  Category" */
    const char *cancel;           /* "Cancel" */
    const char *confirm;          /* "Confirm" */
    const char *restart_badge;    /* "RESTART" */
    const char *settings_title;   /* fallback when the schema has no game title */
    const char *confirm_title;    /* fallback when an item has no confirm_title */
    const char *reset_to_default; /* toast after X resets a row */
    const char *page_counter_format;  /* "%d / %d" */
    const char *hint_page;        /* "← / →  Page" — paging hint inside a >1 page overlay */

    /* Controller-test chrome (appended: hosts must recompile). `padtest_hold_exit` follows the
     * controller family when NULL, because the button that leaves the surface is the one
     * moulded on that family's back position. */
    const char *padtest_title;      /* "Controller Test" */
    const char *padtest_close;      /* "Close" */
    const char *padtest_hold_exit;  /* "Hold B to exit" */
    const char *padtest_hint;       /* "Press any button or move a stick" */

    /* Static items, the detail surface and long-list jumping (appended: hosts must recompile).
     * `hint_detail` and `hint_section` follow the controller family when NULL, so a host that only
     * sets `gamepad_type` gets the right glyph. `info_close` and `info_scroll_hint` belong to the
     * read-only info modal. */
    const char *hint_detail;        /* "Y  Details" */
    const char *hint_section;       /* "L2 / R2  Jump" */
    const char *info_close;         /* "Close" */
    const char *info_scroll_hint;   /* "↑ / ↓  Scroll" */

    /* Reserved (appended: hosts must recompile). A picker row is a plain button and no longer
     * draws a "Choose" verb; the field stays for ABI, so an older host keeps its layout. */
    const char *pick;
} velum_strings_t;

/* ---------------------------------------------------------------------------------------------
 * Language packs
 * ------------------------------------------------------------------------------------------- */

/* One translated content string. `source` is the exact string the schema uses: it is the lookup
 * key and the fallback when the active language does not carry this string. `localized` is what
 * the menu draws; NULL or empty keeps the source. */
typedef struct velum_translation_t {
    uint32_t struct_size;
    const char *source;
    const char *localized;
} velum_translation_t;

/* One language: its content pairs, plus optional chrome for a language the built-in presets do
 * not cover. Register every language once with api->set_languages; the context copies all
 * strings. `locale` is what cfg.locale / api->set_locale selects, matched by primary subtag
 * ("ko-KR" finds "ko"), with Simplified and Traditional Chinese kept distinct. `strings` fields
 * a pack leaves NULL fall back to the built-in preset, and a host string set through
 * api->set_strings still wins over both. Adding a language is one data file, never a code path
 * in the menu. */
typedef struct velum_language_t {
    uint32_t struct_size;
    const char *locale;
    const velum_translation_t *pairs;  /* `pair_count` descriptors, strided by the first one */
    uint32_t pair_count;
    const velum_strings_t *strings;    /* optional chrome; NULL = the built-in preset */
} velum_language_t;

/* ---------------------------------------------------------------------------------------------
 * Configuration
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_config_t {
    uint32_t struct_size;
    velum_backend_t backend;
    velum_layout_preset_t layout_preset;
    velum_theme_preset_t theme_preset;
    const velum_theme_t *custom_theme;    /* when theme_preset == VELUM_THEME_CUSTOM */
    float user_scale;                     /* multiplies ui_scale; 0 = 1.0 */
    /* BCP 47 hint for glyph fallback, the built-in chrome and the language pack that localizes
     * content, e.g. "zh-Hans". A pack registered with set_languages that matches this tag
     * supplies the menu's strings; with none, content stays as the schema wrote it. NULL = the
     * platform default (source content, English chrome). Copied. */
    const char *locale;

    /* Localized chrome, or NULL for the built-in defaults. Copied, so the struct and every
     * string may be released as soon as create() returns. A pointer rather than an embedded
     * struct on purpose: growing velum_strings_t then cannot shift the callbacks below it. */
    const velum_strings_t *strings;

    velum_action_fn on_action;
    velum_sfx_fn on_sfx;
    velum_close_fn on_closed;
    /* Reports user-driven value changes. May also be attached at runtime with
     * api->set_on_change. */
    velum_change_fn on_change;
    void *user;

    union {
        struct { void *device; } mtl;     /* id<MTLDevice>, as an opaque pointer */
        struct {
            void *instance;
            void *physical_device;
            void *device;
            void *queue;
            uint32_t queue_family;
            void *get_instance_proc_addr;  /* PFN_vkGetInstanceProcAddr */
            void *get_device_proc_addr;    /* PFN_vkGetDeviceProcAddr */
            int32_t has_dynamic_rendering;
        } vk;
    } be;

    /* Optional first face of the glyph chain (appended: hosts must recompile). A path to a
     * .ttf/.otf/.ttc on the device; the platform cascade still follows it, so a partial face
     * never turns CJK or the controller glyphs into boxes. NULL = platform fonts only. The
     * string is copied. */
    const char *font_path;

    /* Optional diagnostics sink, reported through `user`. NULL (the default) keeps the library
     * silent except for backend attach errors, which still reach stderr so a broken integration is
     * not a mystery. See velum_log_fn for the contract. */
    velum_log_fn on_log;

    /* The menu opened (appended: hosts must recompile). Optional; see velum_open_fn. Reported
     * through `user`. */
    velum_open_fn on_open;

    /* Opt out of the built-in left-stick navigation (appended: hosts must recompile). 0 (the
     * default) folds the left stick into the directional bits: a dominant axis past an enter
     * threshold becomes Up/Down/Left/Right, it stays held until the axis falls below a lower
     * release threshold, and it repeats exactly like a held D-pad. 1 leaves the stick entirely to
     * the host, for a game that binds it to something else. The stick never navigates the
     * controller test surface, because that surface's whole job is to display it raw. */
    int32_t disable_stick_nav;

    /* Which kind of screen this is (appended: hosts must recompile). See
     * velum_display_class_t. VELUM_DISPLAY_AUTO (0, the default) keeps the historical
     * viewport-height scaling, so an old host is unaffected. Changeable at runtime with
     * api->set_display_class. */
    velum_display_class_t display_class;
} velum_config_t;

/* ---------------------------------------------------------------------------------------------
 * Per-frame descriptor
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_frame_t {
    uint32_t struct_size;
    uint32_t width, height;      /* target pixels */
    /* Logical density in dpi, with one meaning across platforms: 160 = the design baseline,
     * where one dp is one pixel. Report the platform's *logical* value, not the physical panel
     * ppi:
     *   Android  DisplayMetrics.densityDpi
     *   Apple    160 * UIScreen/backing scale factor (so Retina reports 320, not 460)
     *   Windows  GetDpiForWindow() * (160 / 96)
     *   SDL/GLFW 160 * content scale
     * 0 means unspecified: each display class then falls back to a viewport-based rule. Only
     * HANDHELD, TABLET and DESKTOP read it; AUTO and TV are viewport-driven by design. */
    float dpi;
    float safe_insets[4];        /* left, top, right, bottom, in pixels */
    uint32_t pre_transform_deg;  /* 0/90/180/270: content is drawn upright, host rotates */
    int32_t target_is_srgb;      /* 1 = the target format encodes sRGB */
    float backdrop_uv_rect[4];   /* u0, v0, u1, v1 into the game frame; v0 > v1 = bottom-up */
    uint32_t backdrop_revision;  /* changes only when the game frame changed */

    union {
        struct {
            void *cmd_buffer;        /* id<MTLCommandBuffer> */
            void *target_texture;    /* id<MTLTexture> */
            void *backdrop_texture;  /* id<MTLTexture> or NULL */
        } mtl;
        struct {
            void *cmd_buffer;        /* VkCommandBuffer */
            uint64_t target_image;   /* VkImage */
            uint64_t target_view;    /* VkImageView */
            uint32_t target_format;  /* VkFormat */
            uint32_t target_current_layout;
            uint32_t target_final_layout;
            uint64_t backdrop_image;
            uint64_t backdrop_view;
        } vk;
    } be;
} velum_frame_t;

/* ---------------------------------------------------------------------------------------------
 * Opaque context and the dlopen-able function table
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_context_t velum_context_t;  /* opaque */

typedef enum velum_lifecycle_t {
    VELUM_STATE_CLOSED              = 0,
    VELUM_STATE_OPENING             = 1,
    VELUM_STATE_OPEN                = 2,
    VELUM_STATE_CLOSING_WAIT_RELEASE = 3
} velum_lifecycle_t;

/* Tone of a toast's leading badge. INFO is the neutral announcement and SUCCESS the applied
 * change; neither implies a failure. ERROR is what the legacy `is_error` path produces and WARN
 * flags an applied change that needs attention. Appended: hosts must recompile. */
typedef enum velum_toast_icon_t {
    VELUM_TOAST_ICON_INFO    = 0,  /* neutral announcement: `i` on the accent-soft tint */
    VELUM_TOAST_ICON_SUCCESS = 1,  /* a change was applied: a check on the accent disc */
    VELUM_TOAST_ICON_WARN    = 2,  /* applied, but something needs attention: `!` on warn */
    VELUM_TOAST_ICON_ERROR   = 3   /* rejected or failed: `!` on danger */
} velum_toast_icon_t;

/* Where the toast stack sits on screen. TOP_CENTER is the default because a phone player holds
 * the bottom corners: a notice there would sit under a thumb, and on the left it would cover a
 * drawer. Top anchors stack downward from the top margin (newest row first) and bottom anchors
 * stack upward from the bottom margin. Appended: hosts must recompile. */
typedef enum velum_toast_anchor_t {
    VELUM_TOAST_ANCHOR_TOP_CENTER    = 0,  /* default: horizontally centred, below the top inset */
    VELUM_TOAST_ANCHOR_TOP_LEFT      = 1,
    VELUM_TOAST_ANCHOR_TOP_RIGHT     = 2,
    VELUM_TOAST_ANCHOR_BOTTOM_CENTER = 3,
    VELUM_TOAST_ANCHOR_BOTTOM_LEFT   = 4,
    VELUM_TOAST_ANCHOR_BOTTOM_RIGHT  = 5
} velum_toast_anchor_t;

typedef struct velum_api_t {
    uint32_t struct_size;
    uint32_t api_version;

    velum_context_t *(*create)(const velum_config_t *cfg);
    void (*destroy)(velum_context_t *ctx);

    void (*set_schema)(velum_context_t *ctx, const velum_schema_t *schema);

    void (*submit_gamepad)(velum_context_t *ctx, const velum_gamepad_t *pad, int64_t now_ns);
    void (*submit_pointer)(velum_context_t *ctx, const velum_pointer_t *ptr, int64_t now_ns);

    void (*open)(velum_context_t *ctx, int64_t now_ns);
    void (*request_close)(velum_context_t *ctx, int64_t now_ns);
    velum_lifecycle_t (*lifecycle)(velum_context_t *ctx);
    int32_t (*is_capturing_input)(velum_context_t *ctx);
    int32_t (*want_frame)(velum_context_t *ctx, int64_t now_ns);

    void (*render)(velum_context_t *ctx, int64_t now_ns, const velum_frame_t *frame);

    /* Schema mutation from the host (asynchronous actions, imports, resets). */
    void (*set_value)(velum_context_t *ctx, const char *item_id, const velum_value_t *value);
    int32_t (*get_value)(velum_context_t *ctx, const char *item_id, velum_value_t *out);
    int32_t (*is_modified)(velum_context_t *ctx, const char *item_id);
    int32_t (*needs_restart)(velum_context_t *ctx);
    void (*post_toast)(velum_context_t *ctx, const char *message, int32_t is_error, uint32_t duration_ms);

    /* Replace the theme at runtime. Colors apply on the next frame with no spring; the current
     * page, focus, overlay and toast are preserved. Pass NULL to restore the configured preset. */
    void (*set_theme)(velum_context_t *ctx, const velum_theme_t *theme);

    /* Fill `out` with a built-in preset in dp units. A host that wants to build its own theme
     * should start from a preset and override fields, rather than zeroing the struct. */
    void (*theme_preset)(velum_theme_t *out, velum_theme_preset_t preset);

    /* Pick the hint-bar labels for a controller family. Only the chrome text changes: the
     * physical-to-semantic mapping stays entirely in the host, and A is still confirm. An
     * out-of-range value selects VELUM_GAMEPAD_GENERIC. Call from the render thread, like
     * set_theme. */
    void (*set_gamepad_type)(velum_context_t *ctx, velum_gamepad_type_t type);

    /* Replace the localized chrome at runtime; the context copies the struct but keeps the
     * host's string pointers, so they must stay alive until the next call. NULL restores the
     * built-in defaults. A struct_size smaller than the current struct is read field by field:
     * the strings the host did declare are kept and every other field falls back to its built-in
     * default, so an old host never causes an out-of-bounds read and never loses chrome it did
     * provide. Call from the render thread, like set_theme. */
    void (*set_strings)(velum_context_t *ctx, const velum_strings_t *strings);

    /* Open the built-in controller test as a modal surface over the menu (appended: hosts must
     * recompile). It shows every input the host reports, drawn from the theme and the controller
     * family, and captures all gamepad input until it is closed; the menu stays open behind it.
     * A closed or closing menu ignores the call. Call from the render thread, like set_theme. */
    void (*open_gamepad_test)(velum_context_t *ctx, int64_t now_ns);

    /* Optional device name for the test surface's header, e.g. "DualSense Wireless Controller".
     * Detection stays in the host: this only labels what the host already identified. NULL or an
     * empty string falls back to the family name. The string is copied. Call from the render
     * thread, like set_theme. */
    void (*set_gamepad_name)(velum_context_t *ctx, const char *name);

    /* Report every user-driven value change (appended: hosts must recompile). NULL detaches.
     * Call from the render thread. */
    void (*set_on_change)(velum_context_t *ctx, velum_change_fn on_change);

    /* Replace one page in place, matched by `page_id` (append: hosts must recompile). Every other
     * page keeps its items, its widget animation and its restart baseline. Values of items that
     * survive (matched by id) are kept; the focus row is kept by id when it survives, dropped on
     * a structural swap instead of stranding the cursor. Call from the render thread. */
    void (*set_page)(velum_context_t *ctx, const char *page_id, const velum_page_t *page);

    /* Patch one item's runtime state in place (appended: hosts must recompile): pass `disabled`
     * -1 to leave it alone, and `right_badge` NULL to leave it alone (an empty string clears it).
     * Cheaper than set_page and it never touches focus, so a host can update a "3 / 12 enabled"
     * badge from on_change without rebuilding the page it is drawing. Call from the render thread. */
    void (*set_item_state)(velum_context_t *ctx, const char *item_id, int32_t disabled,
                           const char *right_badge);

    /* Open the read-only info modal (appended: hosts must recompile). `body` is wrapped and
     * scrolled; any of Up/Down, L2/R2, the wheel, A, B or the Close button dismisses it and the
     * menu stays open. A closed or closing menu ignores the call. The strings are copied. Call
     * from the render thread, like set_theme. */
    void (*open_info_modal)(velum_context_t *ctx, const char *title, const char *body,
                            int64_t now_ns);

    /* Post one toast onto the non-blocking channel (appended: hosts must recompile). Toasts
     * never take focus, never block input and never appear in the focus order, so they are safe
     * while the menu is closed and the player is in combat. At most four are visible at once and
     * the older ones are pushed up while a new one enters; beyond that the oldest leaves early.
     * `duration_ms` 0 means the built-in default. The string is copied and truncated on a UTF-8
     * boundary. Call from the render thread, like set_theme. `post_toast` is the same call with
     * INFO or ERROR. */
    void (*post_toast_ex)(velum_context_t *ctx, const char *message, velum_toast_icon_t icon,
                          uint32_t duration_ms);

    /* Move the toast stack (appended: hosts must recompile). An out-of-range value selects
     * VELUM_TOAST_ANCHOR_TOP_CENTER. Notices already on screen glide to the new anchor on the
     * next frame without losing their dwell, their order or their fade; nothing else about the
     * menu changes. Call from the render thread, like set_theme. */
    void (*set_toast_anchor)(velum_context_t *ctx, velum_toast_anchor_t anchor);

    /* The category rail's top-level action (appended: hosts must recompile). NULL removes it and
     * returns focus to the rows. Call from the render thread, like set_theme. */
    void (*set_rail_action)(velum_context_t *ctx, const velum_rail_action_t *action);

    /* --- Runtime symmetry (appended: hosts must recompile) -------------------------------------
     * Everything a config field asks for at create time can also be changed on a live context.
     * Each setters preserves the page, focus, values and the restart baseline; only what the
     * field actually controls changes, on the next frame. Call from the render thread. */

    /* Switch between the drawer and the card layout. An out-of-range value selects the drawer. */
    void (*set_layout_preset)(velum_context_t *ctx, velum_layout_preset_t preset);

    /* Change the dp scale of the whole menu, the same multiplier cfg.user_scale applies. Values
     * <= 0 or non-finite restore the default 1.0. */
    void (*set_user_scale)(velum_context_t *ctx, float user_scale);

    /* Change the language at runtime. This updates every half of what `locale` controls: the
     * glyph cascade (the CJK faces), the built-in chrome preset (words), the active language
     * pack's content, and that pack's chrome overrides. The switch is live: page, focus, values,
     * scroll and an open option list stay where they are. A language with no registered pack
     * keeps the schema's source strings. Chrome strings a host set through set_strings still win
     * per field. The string is copied. NULL restores the platform's default face ordering,
     * source content and English chrome. */
    void (*set_locale)(velum_context_t *ctx, const char *locale);

    /* Open the menu on a named page, in one call: no window in which the wrong page is visible.
     * On a closed menu this opens it (firing on_open once); on an open menu it is a navigation
     * and does not fire on_open. An unknown or NULL id falls back to the first page and says so
     * through on_log. Any open overlay is closed, and focus lands on the page's first row. */
    void (*open_page)(velum_context_t *ctx, const char *page_id, int64_t now_ns);

    /* Show the confirm modal for a verb the host owns, one with no schema row behind it (a
     * purchase, a destructive maintenance action). Confirming reports `action_id` through
     * on_action, cancelling reports nothing. `destructive` starts the cursor on Cancel, so a
     * stray press is harmless. The strings are copied. A closed menu ignores the call. */
    void (*open_confirm_modal)(velum_context_t *ctx, const char *action_id, const char *title,
                               const char *body, int32_t destructive, int64_t now_ns);

    /* Hide or show one item without rebuilding the page. This is the imperative counterpart of
     * `visible_if_id`: it is independent of any other item's value and survives set_page on
     * another page, so a host can hide a row for a session reason ("no controller connected").
     * Hiding the focused row moves focus to the nearest visible row; an overlay built from a row
     * that disappears is closed. A hidden item keeps its value. */
    void (*set_item_hidden)(velum_context_t *ctx, const char *item_id, int32_t hidden);

    /* Restore every item with a default to it, in one call, and return how many actually changed.
     * Reported nothing through on_change, because this is not a user edit, and the restart
     * baseline is left alone so needs_restart still answers honestly. */
    uint32_t (*reset_all_defaults)(velum_context_t *ctx);

    /* Visit every value-bearing item once, in schema order: the read side of a save, a cloud sync
     * or a "diff my menu against the defaults" check. Read-only presentation items, ROWs that hold
     * no value and action bars are skipped, because none of them can be restored with set_value. */
    void (*for_each_value)(velum_context_t *ctx, velum_visit_value_fn visit, void *user);

    /* Change the screen class at runtime (appended): a phone docked to a monitor, a handheld
     * switching to TV out, a window dragged to a projector. The next frame re-lays out at the
     * new scale; page, focus, values and the restart baseline are untouched, and scroll offsets
     * are rescaled so the list stays where the player left it. An out-of-range value is treated
     * as VELUM_DISPLAY_AUTO. */
    void (*set_display_class)(velum_context_t *ctx, velum_display_class_t display_class);

    /* Replace the registered language packs (appended: hosts must recompile). All strings are
     * copied. The current locale is re-matched at once: the menu's content and the pack's chrome
     * switch live, keeping the page, focus, values, scroll and an open option list where they
     * are; a missing pair keeps the schema's source string. NULL/0 drops every pack and returns
     * content to its source strings (chrome to the built-in preset). Pass every language the
     * game ships, once; a language is added by adding data, not a branch. Call from the render
     * thread, like set_theme. */
    void (*set_languages)(velum_context_t *ctx, const velum_language_t *languages,
                          uint32_t count);
} velum_api_t;

/* The only exported symbol needed for dlopen use. Returns NULL for an unknown version. */
VELUM_EXPORT const velum_api_t *velum_get_api(uint32_t api_version);

#ifdef __cplusplus
}
#endif
#endif /* VELUM_H */