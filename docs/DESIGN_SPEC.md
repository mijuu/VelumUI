# VelumUI design specification

Normative. Code that disagrees with this file is a bug — or this file must change in the same
commit. Values here are in **dp** (density-independent pixels) unless stated otherwise; multiply by
`ui_scale` at layout time.

## 0. Design invariants

These are normative and each one is backed by a test or a snapshot. A visual change that breaks
one is a bug, not a style opinion.

1. **State before decoration.** A badge, a check or a page counter exists only while its state is
   true: the row is changed and waiting for a restart, the option is the current value, the
   surface has more than one page, the back button is being held in the controller test. No
   always-on chips, no decorative ticks.
2. **Fixed state slots.** A state marker keeps a slot that is reserved from the measured text of
   the current language: the right edge of the label column for a badge, the right border gutter
   for a check. Content may truncate; the marker may not move with its content and may not
   disappear for lack of space. Rows with the same control width share one marker column. A row
   that carries a `detail_text` shows a detail cue **on its own label line**, `8 dp` after the
   title: it is a shortcut legend, not a control, so it is never docked at the right edge beside
   the widget. The cue is a rounded-square keycap (`radius 4 dp`, height `line_caption`) holding
   only the key — a quiet `i` in that same square when the row is not focused, and the key
   (`Y`, `X`, `△`) while the row is focused or while the detail it opened is on screen — with the
   verb (`Details`) as borderless caption text beside it. Its focused width is reserved even at
   rest, so a label's truncation point never moves when focus arrives. It is drawn even when the
   row is disabled (reading is always allowed), and its touch target is the platform minimum,
   anchored at the cue and stopped at the control column.
3. **Options are never truncated.** A `SEGMENTED` control whose options do not fit their equal
   cells degrades to the list-backed stepper. Only labels and single values may ellipsise.
4. **Paging is explicit.** Any surface with more than one page shows its position and the input
   that changes it: `‹ n / m ›` in the footer plus a `← / →` hint (`L2 / R2` also work). No bare
   numbers. A root page with sections, or one taller than its viewport, additionally advertises
   `L2 / R2` as a jump; both hints appear only when the action would do something.
5. **One visual grammar.** Pills mean every option is visible; `‹` / `›` mean "step to the
   previous / next option"; `▾` means "A opens the full list"; a check means "this is the
   current value"; `‹ n / m ›` means paging. A list-backed value is never edited blind: the
   focused row shows its step availability and emphasizes `▾`; an arrow that cannot be used is
   hidden but keeps its slot, so the value never shifts; `A` always opens the complete list.
   A `VELUM_ITEM_PICKER` row is the exception that proves the grammar: it is a plain button
   that draws only its label, has no `‹`/`›`, no `▾` and no value, and `Left`/`Right` and
   `L2`/`R2` are inert. Its list is a command list: `A` fires the chosen verb's own action and
   never writes a value.
6. **Token and grid discipline.** Three type sizes, a `4, 8, 12, 16, 24, 32 dp` grid, no
   half-step font sizes (no `0.82 × caption`) and no ad-hoc alphas. Derived chrome may combine
   tokens (a border is `warn` at 60% opacity); it may not invent a new ramp.
7. **Focus uses emphasis, never movement.** A focus state never moves or hides content: the list
   marker keeps its reserved slot and stays visible, turning `accent` on the focused row, while
   step arrows appear beside it. The value column is identical in every focus and boundary
   state. Colour carries the emphasis (accent = focused/actionable, secondary = at rest, disabled =
   unavailable). "State before decoration" still holds: a list entry is always true, so its
   marker is always present. The emphasis is the **gamepad's cursor**: while a pointer drives
   the menu, the same focus state exists but none of its emphasis is drawn, and the next gamepad
   press draws it on the row the pointer left focused (§Pointer and touch).
8. **Long values scroll after a dwell.** Two surfaces ticker: the focused list-backed value in
   the root list, and the selected option in a list overlay. When the text is wider than its
   column it waits `ticker_delay`, then scrolls horizontally at `ticker_speed` with `ticker_gap`
   between repeats. Focus, selection, value or page changes restart the dwell; closing the
   overlay hands it back to the focused row, and closing the menu stops it; a fitting value never
   animates. Unfocused rows stay ellipsised.
9. **Hit testing is pure geometry.** The layout registers hit zones from the same rectangles it
   draws; a hit query never changes page, focus, selection or ticker state. Input consumes the
   result.
10. **Pointer and gamepad share one semantic model.** A tap on a control calls the same action as
    the gamepad; there is no second state machine. DOWN locates and records, and a release on the
    same target focuses the row and activates; a drag or target mismatch cancels. Focus lands on
    release, never on the press, so a press that turns into a swipe leaves the pill on the row it
    had before the gesture. A slider is the one exception: its press begins the drag, so it
    focuses at DOWN. A tap on a row label only focuses the row:
    it never changes a value, so a touch meant to focus or scroll cannot hit a switch. A pointer
    draws no focus emphasis, because that emphasis is the gamepad's cursor; the shared focus
    still moves with a completed tap. A vertical
    drag on the root list scrolls it; wheel and touch pass either end through the same bounded
    rubber band and spring back.
11. **Every invariant is enforced.** Each rule above has a unit test or a snapshot in
   `build/snapshots`; a visual change updates the matching one in the same change.
12. **Motion is spring, and it settles.** Every animated value (except the long-value ticker in
   invariant 8, which is deliberately time-parameterised) is a `velum_spring_t` channel with its own
   rest band, never `lerp(t / duration)` and never a fixed duration (§6). A spring reaches rest
   exactly, so `velum_want_frame()` returns false and an idle menu costs no frames. Opening,
   closing, retargeting mid-flight and dropped frames all behave the same, and every spring and
   ticker parameter comes from `velum_theme_t`. The one other time-parameterised channel is the
   controller test's hold-to-exit bar (§8): its linear progress is bounded by `padtest_exit_hold`
   and it exists only while the button is held. The info modal's body is not a spring: it is a
   clipped reading pane whose offset is the `info_scroll` channel, so it settles and stops asking
   for frames exactly like every other spring.
13. **Static items are presentation, not a widget.** A `VELUM_ITEM_ROW` with `is_static == 1` draws
   one of three bands: a section heading (`VELUM_STATIC_SECTION`), a read-only tip
   (`VELUM_STATIC_NOTE`, told apart as `VELUM_STATIC_NOTE_WARN` by a thicker `warn` bar and a
   `warn` heading), or a one-line metadata summary (`VELUM_STATIC_SUMMARY`: `label` on the left,
   an `accent` pill on the right). A tip is **not a box**: it is a 2 dp left bar (`accent` at 55%,
   or 2.5 dp `warn`) with the text inset beside it, and **neither form paints a background** —
   not a bordered panel and not a tinted band. A bordered panel reads as a control, and a
   full-width tint reads as a selected row; on a translucent glass panel a low-alpha tint also
   composites in linear light to a much heavier block than its nominal value, which is why the
   tone lives in the bar and the heading and nowhere else.
   A static item takes vertical space in the page, is revealed with the focused row below it, and
   registers no hit zone: `Up`/`Down` step over it and a tap can never land on it. The widget set
   stays closed at eight (§3b); a page that is mostly structure is still one declarative schema,
   not a second layout engine.

14. **A button strip is one focus stop, and its verbs are not values.**
   `VELUM_ITEM_ACTION_BAR` holds 1–4 `velum_action_btn_t` buttons in one row. It is a single focus
   stop; `Left`/`Right` move a cursor inside it, `A` fires the selected button, and the strip
   never leaves its row. The cursor is `value.i` and it is **not** a setting: no path through a
   strip calls `on_change`, and `X` is inert because there is nothing to reset. A disabled button
   is skipped by `Left`/`Right` and never selected, but keeps its cell and its hit zone so the row
   has no dead holes. Emphasis lives inside the button (accent/danger fill and a border that
   thickens with the same progress) rather than in the root focus pill, which is suppressed for a
   strip: a ring around the row would say the strip is a value being chosen. A button with a
   `confirm_title` opens the same confirmation surface a `ROW` uses, on Cancel when destructive,
   and the confirmation reports that button's own id.

15. **Notices do not take the menu, the focus or the input.** `TOAST` is not a surface: it owns a
   ring queue of at most four visible pills, adds **no hit zone**, never appears in the focus
   order and never changes page, focus, overlay or selection. It is therefore legal — and the
   normal case — for a toast to be posted and drawn while the menu is `CLOSED` and the player is
   in combat, so a host can confirm "frame generation on" without interrupting anything. The
   channel has its own springs and its own dwell clock; it survives `velum_request_close()` and
   keeps asking for frames until the last pill has faded. See §8.

16. **The rail action is chrome, not a page.** A host's `set_rail_action` puts one top-level
    action (usually a destructive quit) at the foot of the category column, separated from the
    categories by a gap and a hairline. It is a top-level action, not a round button: the wide
    card sidebar draws its icon and label left-aligned with the categories and always visible;
    the narrow drawer rail draws the icon alone and names the action in the hint bar while
    focused. The icon is built from rects (a door and an outward arrow for `EXIT`; a ring with a
    top gap and a stem for `POWER`), never a font glyph or an image asset. Its tap target keeps
    the platform minimum and never moves the row focus.
    It is the root focus order's last stop (`Down` past the last row; `Up` returns, `Down` there
    wraps to the first row), and it **always** opens the confirmation surface before reporting
    its id: one step away, and still impossible to mis-fire.

    The active page and the focus are separate state. Focusing the action never changes `page`,
    and the page stays drawn behind it instead of blanking, so there is no flash and no
    host-supplied placeholder. While the action holds focus the page recedes: its title and rows
    fade to `rail_dim` (0.50) and its internal focus pill is hidden, while the product header
    and the category column stay at full strength. The selected category's bar fades to
    `rail_tab_dim` (0.28), so it remains a weak anchor rather than a second focus.

    Focus chrome is one language with the categories:
    - **Card**: the same faint `surface_raised` row as the selected category, with no border and
      no tinted slab, plus a 3 dp focus bar at the categories' leading edge.
    - **Drawer**: no fill at all, because a selected drawer icon has none; only the icon
      brightens and the 3 dp bar appears at the page indicator's exact X and height.

    The destructive colour lives only in the icon, the label and the bar: `danger` for a
    destructive action, `accent` otherwise. At rest the icon and label use `text_secondary`
    mixed toward `text_disabled`; on focus they use the focus colour directly. While focused
    the hint bar replaces the localized select verb with `A <rail_label>` and drops the inert
    X/category hints. Shoulders switch category from the action and pull focus back into the
    new page's first row; `Left`/`Right` are inert because a top-level action has no second
    level. The action takes no place in a page, registers no row and changes no value, so the
    widget set stays closed at eight.

17. **A picker is a command list, not a value.**
    `VELUM_ITEM_PICKER` is the eighth widget: a row of verbs that is opened deliberately. The
    row is a plain button that draws only its label; `A` (or a tap anywhere on the row) pushes
    the same option overlay a `DROPDOWN` uses; and choosing an option fires `on_action` with that
    option's own id. It holds no value: no path calls `on_change`, there is no current-value
    check in its list, `X` is inert because there is nothing to reset, and nothing enters the
    restart baseline or `for_each_value`. A `destructive` option is tinted `danger` in the list,
    a disabled option stays visible but is skipped by `Up`/`Down` and inert to `A` and taps, and
    an option with a `confirm_title` opens the confirmation surface a strip button uses, with
    Cancel first when the option is destructive. Use it when a strip is too narrow and a
    list-backed value would lie about state: importing a save, choosing a file to overwrite.

18. **An option's second line is data, and the row reserves it.**
    `velum_item_t::option_subtitles` adds one optional line under each `DROPDOWN` / `PAGED_LIST`
    option, and `velum_action_btn_t::subtitle` does the same for a `PICKER` verb. A `SEGMENTED`
    pill strip ignores both: pills are one line, so a subtitle there would be data the row could
    never show when the pills fit. When any option on a list carries a subtitle, every option
    row on that list takes the second line, whether or not that particular entry has one: the
    list stays even, the check gutter and the pager math are unchanged, and a row never changes
    height as the selection moves. The line is `type_caption` in `text_secondary`
    (`text_disabled` when the option is disabled), starts in the label column, and stops at the
    same check gutter as the label. The long-option ticker still moves only the label; the
    subtitle truncates in place. Both strings resolve through the active language pack like every
    other content string.

## 1. Scale and grid

The theme is authored entirely in dp, and dp becomes a pixel in exactly one place
(`scale_for` in `src/velum_layout.c`). That single step is where the class of screen enters,
because dp alone cannot answer it: the same 1080p panel is a 6-inch phone at 30 cm and a 65-inch
television at 3 m.

### Display class (`velum_display_class_t`)

`velum_config_t::display_class` (or `api->set_display_class` at runtime) selects the viewing
condition. `VELUM_DISPLAY_AUTO` is the compatibility default: it ignores `dpi`, scales from the
short viewport edge and takes no fit cap, so declaring no class keeps an existing host's scale
unchanged.

```
short_px = min(width, height)
safe_w   = width  - ins_l - ins_r      (falls back to width  if < 1)
safe_h   = height - ins_t - ins_b      (falls back to height if < 1)
density  = dpi > 0 ? dpi / 160 : 0     (160 = the design baseline)
```

| Class | Base scale | Clamp |
|---|---|---|
| `AUTO` | `short_px / 720` | `[0.85, 2.5]` |
| `HANDHELD` | `density × 0.70`, else `short_px / 720 × 1.12` | `[0.85, 3.0]` |
| `TABLET` | `density × 0.85`, else `short_px / 720 × 0.80` | `[0.85, 3.0]` |
| `DESKTOP` | `density`, else `short_px / 1080` | `[0.85, 3.5]` |
| `TV` | `short_px / 720 × 1.20` | `[0.85, 4.0]` |

The `0.70` and `0.85` factors exist because dp here is a 720-baseline virtual unit, not Android's
physical dp: a literal `dpi / 160` would give a 420 dpi phone 2.63 and leave it a ~360 dp virtual
screen, where the drawer's 640 dp max height and the eight-row overlay no longer fit.

### The two caps

Every class **except** `AUTO` adds a viewport-fit cap to the base, before `user_scale`:

```
fit_cap = max(0.5, min(safe_h / 560, safe_w / 460))
base    = min(base, fit_cap)
```

460 × 560 dp is the slimmest honest layout: the two-column card plus its hint bar. After
`user_scale`, every class (including `AUTO`) takes a survival cap, so a host asking for 3× on a
small window cannot size the panel off the screen:

```
scale = max(0.5, min(base × user_scale, max(0.5, min(safe_h / 400, safe_w / 320))))
```

`AUTO` deliberately skips the fit cap: it is the compatibility default, and changing it would
move every existing frame.

### `dpi` is the logical density, not the panel ppi

One meaning across platforms, 160 = one dp is one pixel: Android
`DisplayMetrics.densityDpi`; Apple `160 × backing scale factor` (a Retina panel reports 320, not
460); Windows `GetDpiForWindow() × 160/96`; SDL/GLFW `160 × content scale`. `0` means
unspecified, and each class then takes its viewport fallback. Only `HANDHELD`, `TABLET` and
`DESKTOP` read it — `AUTO` and `TV` are viewport-driven by design.

### Runtime switching

`api->set_display_class` changes the class on a live menu: page, focus, values and the restart
baseline are untouched. Scroll offsets are stored in pixels, so `velum_layout_frame` rescales
`scroll`, `scroll_target`, `scroll_band`, `scroll_band_s` and the info modal's scroll by
`new_scale / old_scale` whenever the scale changes, keeping the list at the same dp position. The
focus pill is placed rather than glided for that frame (`focus_valid = 0`).

A crowded 2048² glyph atlas is not a dead end: when the shelf or the glyph table cannot take a
glyph, `velum_atlas_warm_cmds` resets the cache, re-warms the frame once and returns 1, and the
backend repaints (`chrome_dirty`) because every uv moved.

### Hint-bar clearance

The hint bar is painted last and owns the bottom edge of the safe area, so no panel may run
under it:

```
reserve  = type_caption × scale × 2.4 + pad_y × scale × 0.9
hint_top = height - ins_b - reserve
```

The drawer caps its height at `hint_top`, and the card's height budget and placement both stop
there. The bar itself drops trailing hints that would leave `width - ins_r`, and clips a single
over-wide hint with one balanced push/pop rather than painting past the safe area.

Grid: `4, 8, 12, 16, 24, 32 dp`. Every margin, gap and padding is one of these. Nothing between.

| Snapshot | Screen | Class | Scale |
|---|---|---|---|
| `52_display_handheld_phone_zh.png` | 2400 × 1080 | `HANDHELD` @ 420 | 1.84 |
| `53_display_portrait_phone_zh.png` | 1080 × 2400 | `HANDHELD` @ 420 | 1.84 |
| `54_display_tablet_card_en.png` | 2560 × 1600 | `TABLET` @ 320 | 1.70 |
| `55_display_desktop_1440p_en.png` | 2560 × 1440 | `DESKTOP` @ 200 | 1.25 |
| `56_display_desktop_21x9_zh.png` | 3440 × 1440 | `DESKTOP` @ 160 | 1.00 |
| `57_display_tv_4k_card_zh.png` | 3840 × 2160 | `TV`, 5% overscan | 3.47 |

Type ramp — exactly three sizes:

| Token | Size | Line | Weight | Use |
|---|---|---|---|---|
| `type_title` | 21 dp | 27 dp (`line_title`) | semibold | page title, modal title |
| `type_body` | 15.5 dp | 22 dp | regular | row labels, values |
| `type_caption` | 12.5 dp | 17 dp (`line_caption`) | regular | subtitles, hints, badges |

`line_title` and `line_caption` are theme tokens rather than multipliers in the layout, so a theme
that changes the type ramp can change the leading with it. Body text never needs a leading token:
it is laid out inside `row_height`.

## 2. Shape

| Token | Value | Use |
|---|---|---|
| `radius_panel` | 18 dp | drawer, card, modal |
| `radius_row` | 10 dp | row background, focus pill |
| `radius_modal` | 20 dp | confirmation dialog |
| `radius_full` | half of height | switches, segmented cells, badges |

## 3b. Widget geometry

Every widget dimension is a theme token, so a theme can change the shape of the controls and not
only the palette. Sizes are in dp and are multiplied by `ui_scale` at layout time.

| Token | Value | Use |
|---|---|---|
| `drawer_w` | 400 dp | drawer body width (rail excluded) |
| `drawer_max_h` | 640 dp | drawer height cap |
| `rail_row_h` | 44 dp | drawer category rail row |
| `card_side_w` | 190 dp | card preset left column |
| `card_side_row_h` | 42 dp | card preset category row |
| `switch_h` | 24 dp | switch pill height cap |
| `switch_aspect` | 1.75 | switch pill width / height |
| `segmented_h` | 36 dp | segmented control height cap |
| `slider_value_w` | 44 dp | slider numeric readout column |
| `slider_track_h` | 6 dp | slider track thickness |
| `slider_knob` | 10 dp | slider knob radius |
| `modal_w` / `modal_h` | 440 / 240 dp | confirmation dialog (grows, see below) |
| `overlay_w` | 400 dp | list overlay width |
| `overlay_row_h` | 44 dp | list overlay row |
| `button_h` / `button_gap` | 44 / 12 dp | modal buttons |
| `focus_pad_x` / `focus_pad_y` | 8 / 3 dp | focus pill inset around a row |
| `badge_pad_x` | 14 dp | restart badge horizontal padding |
| `section_h` | 32 dp | section heading band (grows for a wrapped note body) |
| `info_modal_w` / `info_modal_max_h` | 480 / 420 dp | read-only info modal (clamped to the safe rect) |
| `ticker_delay` | 0.7 s | dwell before a long focused value or overlay option scrolls |
| `ticker_speed` | 32 dp/s | horizontal ticker speed |
| `ticker_gap` | 24 dp | gap between ticker repeats |
| `scroll_over` | 48 dp | maximum wheel or touch rubber band beyond either list end |
| `scroll_resist` | 0.25 | fraction of the travel beyond the end that becomes band |
| `scroll_over_delay` | 0.15 s | wheel idle time before the band springs back |
| `omega_scroll_band` / `zeta_scroll_band` | 14 / 0.90 | slow band return (see §6) |
| `omega_toast` / `zeta_toast` | 26 / 0.95 | toast enter/exit spring (see §6) |
| `omega_modal` / `zeta_modal` | 28 / 0.95 | list overlay and confirmation modal surface enter/exit (see §6) |
| `padtest_w` / `padtest_h` | 560 / 396 dp | controller-test box (clamped to the safe rect) |
| `padtest_exit_hold` | 1.0 s | how long `B` must be held to leave the controller test |
| `rail_dim` | 0.50 | opacity of the active page's title and rows while the rail action holds focus |
| `rail_tab_dim` | 0.28 | opacity of the active tab/page indicator at the same time |

A custom theme may leave any geometry, spring or ticker field at 0; `velum_theme_complete()` then
fills it from the built-in default. Colors are never defaulted — what the host supplies is used
verbatim. Every token in this table belongs to the append-only `velum_theme_t`: a host built
against an older header leaves the newer fields zero and gets the built-in values, and it opts
into them by rebuilding against the current header.

### Zero semantics

`velum_theme_t::flags` (appended, bits in `velum_theme_flag_t`) splits the numeric tokens into
three groups. The split is the contract: a token's zero is one of these, never "whatever the
call site happens to do".

| Group | 0 means | Opt-in |
|---|---|---|
| Colors, `panel_grain`, `panel_vignette`, `panel_inner_border`, `shadow_alpha` | the literal zero: no tint, no grain, no rule, no shadow | none needed |
| Shape and elevation: `radius_panel/row/modal`, `shadow_blur`, `glow_width` | unset, filled from the built-in default (the compatibility default) | `VELUM_THEME_LITERAL_RADIUS`, `_SHADOW`, `_GLOW` makes 0 literal for that group |
| `backdrop_blur` | unset, filled from the built-in default 1.0 (fully softened) | `VELUM_THEME_LITERAL_BACKDROP` makes 0 literal (sharp frame) |
| Type sizes, line heights, springs, speeds, aspect ratios | unset, filled from the built-in default | never literal: 0 is invalid there (an unstable spring or invisible text) |

The three shape bits are separate so a theme can ask for hard corners without losing its shadow.
A theme that opts into one should start from `velum_theme_builtin()` and override, because the
flag only changes that group's zeros, not the other fields in the group. `shadow_blur` 0 and
`glow_width` 0 mean *no* shadow and *no* focus rim: the rect shader skips a shadow whose blur is
0, and the rim width is derived from `glow_width`. A theme that sets no flags is completed from
the built-in defaults, so it keeps the default shape, shadow and blur.

Derived chrome composes the tokens above; it adds no geometry fields:

| Element | Composition |
|---|---|
| focus pill | the focused row's rect grown by `focus_pad_x` / `focus_pad_y`, `radius_row` corners; **`surface_raised` fill with `accent` at 60% on a `glow_width * 0.55` border** — focus is elevation plus a calm rim, never a wash of `accent_soft`, which reads as a second brighter panel wedged into the list. Muted for the source row while its info modal is up: `surface_raised` at 55% and the border at 30% |
| switch (`VELUM_ITEM_SWITCH`) | a `42 × 24 dp` pill on its single-line and two-line rows alike: height `min(row_h * 0.5, switch_h)`, width `height * switch_aspect`; 1 dp border from `hairline_strong` to `accent` with the same progress as the fill; the ON fill is `accent` mixed `82%` over `surface_sunken`, so a saturated solid pill never outweighs its own label; knob inset `height * 0.125`, `control_thumb` fill (falling back to `text_primary`), and a contact shadow of `4 dp` blur at `1 dp` offset, `shadow_alpha * 0.75`; when `control_thumb` is explicitly set the knob also takes a 1.5 dp `accent` rim, so a cream knob on a bronze track keeps an edge at small sizes; the touch target stays 44 dp |
| restart badge | height `line_caption + 8 dp`; width `measure(badge) + badge_pad_x`; right edge at the label column's right edge; label capped at `slot - button_gap`; transparent fill, 1 dp `warn` border at 60% opacity, `warn` caption text |
| overlay check | size `type_body`; right edge `pad_x` inside the overlay border; option text stops `8 dp` before the check |
| overlay option with a subtitle | the row is `overlay_row_h + type_caption * 1.5` tall; the label and its `type_caption` subtitle are centred as one block, exactly like a two-line page row; an entry without a subtitle keeps the same height with a blank second line |
| overlay pager | height `line_caption + 16 dp`; `‹`, counter, `›` separated by `8 dp`, centred; the first/last arrow is `text_disabled`, the rest `accent` |
| list-backed value (`DROPDOWN`, `PAGED_LIST`, collapsed `SEGMENTED`) | `42%` column: `[‹ 16] [4] [value] [4] [› 16] [4] [▾ 16]`; value `type_body`, glyphs `type_title`; every slot is always reserved; `▾` is always visible (focused `accent`, unfocused `text_secondary`, disabled `text_disabled`); a focused row also shows `‹`/`›`, omitting a boundary arrow |
| picker (`VELUM_ITEM_PICKER`) | a plain button row: the label only, no control column and no value (a `right_badge`, when a host sets one, uses the `ROW` column). Nothing can truncate into a lie because there is nothing to show |
| controller test | device pill: `surface_sunken` + 1 dp `accent` at 55% opacity, `accent` caption; Close: `surface_sunken` + 1 dp `hairline_strong`, `text_primary` body; hold bar: `surface_sunken` track + `accent` fill at `slider_track_h`, drawn **only while holding**; diagram: `surface_sunken` body with `surface_raised` controls that turn `accent` when active, stick wells with a `hairline` rest crosshair and an `accent` thumb on motion/click, `lt`/`rt` analog bars with a percentage read-out |
| slider read-out (`VELUM_ITEM_SLIDER`) | `type_caption`, `text_secondary`, right-aligned in a column that starts at `slider_value_w` and grows to fit the formatted value, capped at 42% of the control width with the track held at 40 dp minimum. The number is **rounded half away from zero** and never prints `-0`. Decimals come from `step_f` unless the item names a `value_format`: none for a whole or zero step, one for a 0.1 multiple, two otherwise (`1.5` at step `0.5`, `1.25` at step `0.25`). `value_format` accepts literal text around exactly one `%[flags][width][.precision](f\|F\|g\|G)` conversion, with `%%` for a literal percent (`"%.0f%%"` → `85%`, `"%+.1f dB"` → `+3.5 dB`); any other conversion, a second conversion or no conversion rejects the whole format and the auto form is used, so a host typo can never reach `printf` |
| section header (`VELUM_STATIC_SECTION`) | height `section_h`; `text_secondary` caption baseline sitting on a 1 dp `hairline` rule at the band's bottom edge; no box, no background |
| metadata summary (`VELUM_STATIC_SUMMARY`) | height `section_h`; `text_secondary` label centred on the band's left; optional `accent_soft` pill on the right at `radius` half its height, width `measure(badge) + badge_pad_x`, height `line_caption + 6 dp`, 1 dp `accent` at 50% border, `accent` caption; the label stops one `button_gap` before the pill |
| static tip (`VELUM_STATIC_NOTE`, `VELUM_STATIC_NOTE_WARN`) | **no box, no background.** Left bar 2 dp wide (`accent` at 55%) or 2.5 dp (`warn`), inset `row_gap` top and bottom, radius half the bar width; text starts `button_gap` to the right of the bar and stops `row_gap` from the column's right edge; optional heading (when both `label` and `subtitle` exist) in `text_primary` (`warn` for the warn form) above a `text_secondary` wrapped body capped at 6 lines; height never below `section_h` |
| detail cue, unfocused | the label line, `8 dp` after the title: rounded square `line_caption` on a side, radius `4 dp` (never `h/2`); transparent fill; 1 dp `hairline_strong` border (`hairline` when disabled); `text_secondary` `i` at `type_caption` (`text_disabled` when disabled) |
| detail cue, focused or its modal on screen | the same square becomes a keycap holding only the key: width `measure(key) + 8 dp` (never below the square), capped with its verb at 45% of the label column; `surface_sunken` fill, 1 dp `hairline_strong` border (`accent` while its modal is open, `hairline` when disabled), key in `text_primary` (`accent` while the modal is open); the verb follows `4 dp` later as borderless `text_secondary` caption (`accent` while the modal is open); vertically centred on the label's first line, and the row's detail modal keeps it lit behind the muted pill |
| button strip (`VELUM_ITEM_ACTION_BAR`) | height `button_h`; `n` equal cells sharing the content width with `button_gap` between them; `radius_row` corners; one `VELUM_ZONE_ACTION_BTN` per cell at part priority. Rest (non-destructive): `surface_raised` fill, 1 dp `hairline_strong` border, `text_primary` label. Rest (destructive): `surface_sunken`/`danger` mix at 10%, `danger`-mixed border at 55%, `danger` label. Cursor proximity mixes toward `accent_soft` fill + `accent` border (or 24% `danger` fill + `danger` border) and thickens the border to 1.5 dp; the destructive label moves to `text_primary`. Disabled: `surface_sunken`, `hairline`, `text_disabled`, and it keeps its cell. Label tier is `type_body` for a single button and `type_caption` for two to four. No root focus pill is drawn for a strip |
| info modal (`VELUM_OVERLAY_INFO`) | width `info_modal_w` clamped to the safe rect; height `clamp(header + body + footer, modal_h, info_modal_max_h)`; `pad_x` inner padding; title at `type_title` over a 1 dp `hairline` rule; body clipped to its own rect and scrolled (2 dp `accent` scrollbar, `hairline` track, only while overflowing); one centred Close button `pad_x * 6` wide, `accent_soft` fill + 1 dp `accent` border |

`modal_h` is a *minimum*: the dialog grows when the wrapped confirm body would otherwise reach
the button row, and is clamped to the safe rect. A theme cannot make a body collide with its own
buttons.

## 3c. Localized chrome

Strings the library draws itself (not game content) come from `velum_strings_t` in the config.
Each field is independent: a NULL field falls back to its English default, so a locale may translate
only the hint bar or only the modal buttons. The full set is: the four hint-bar slots, `cancel`,
`confirm`, `restart_badge`, `settings_title`, `confirm_title`, `reset_to_default`,
`page_counter_format` (a two-int printf format), `hint_page` (the `← / →` paging slot shown
only inside a multi-page overlay; `L2 / R2` still page), and `pick` (reserved: a
`PICKER` row draws only its label). `padtest_title`, `padtest_close`,
`padtest_hold_exit` and `padtest_hint` belong to the controller test; `padtest_hold_exit` is
family-aware when left NULL (`Hold ○ to exit` on PlayStation, `Hold A to exit` on Switch,
`Hold B to exit` otherwise) so a host that only sets `gamepad_type` still gets the right glyph.
Content strings — labels, subtitles, badges, option names — are never in this table; they are the
host's schema, localized by a `velum_language_t` pack that maps each source string to the selected
language. A missing pair draws the source; switching is live (no page, focus, value, scroll or open
list moves; only text widths re-lay out); and adding a language is one data table, never a
per-feature branch. Pack chrome sits under the host's `set_strings` and over the built-in preset.
Fields appended after a host's header version are read as NULL, so a config built
from an old struct falls back to the built-in preset rather than reading past its end.

The detail path and the section jump add four more fields:

| Field | Default | Family-aware |
|---|---|---|
| `hint_detail` | `Y  Details` | yes: `△  Details` on PlayStation, `X  Details` on Switch (the left face button) |
| `hint_section` | `L2 / R2  Jump` | yes: `LT / RT  Jump` on Xbox, `ZL / ZR  Jump` on Switch |
| `info_close` | `Close` | no |
| `info_scroll_hint` | `↑ / ↓  Scroll` | no |

`hint_detail` and `hint_section` follow `gamepad_type` when left NULL, so a host that only calls
`set_gamepad_type` still gets the right glyph; an explicit string always wins over the family
default. The hint bar shows `hint_detail` only while a focused row has a `detail_text`, and
`hint_section` only while the page has sections or overflows its viewport, so neither hint ever
claims an action that would do nothing. `hint_detail` is also the source of the focused row's own
detail cue (§3b): the row splits it at the first run of whitespace and draws the key part as its
keycap and the rest as the borderless verb, so the bar and the row always advertise the same key
in the same words. A host that localizes only the verb therefore localizes both places at once.

### Built-in locale presets

`cfg.locale` (BCP 47) also selects a **built-in chrome preset**, so a host that localizes nothing
still gets a menu whose words are in the player's language:

| Preset | Selected by | Notes |
|---|---|---|
| English | `en`, anything unrecognized, `NULL` | the compatibility defaults, so nothing changes for an existing host |
| Simplified Chinese | `zh`, `zh-Hans`, `zh-CN`, `zh-SG` | bare `zh` means Simplified; the larger audience |
| Traditional Chinese | `zh-Hant`, `zh-TW`, `zh-HK`, `zh-MO` | a different vocabulary (`重設`, `設定`), not a transliteration |
| Japanese | `ja`, `ja-JP` | |

Only the primary subtag plus the script or region that decides Chinese is read; the match is
case-insensitive and requires a subtag boundary, so `zha` (Zhuang) is English, not Chinese. The
parser is allocation-free and total, and a locale this library cannot localize costs one `strcmp`
worth of work rather than a table.

The presets hold **words only**, never glyphs. Every controller hint is composed at lookup time
from the language's word and the active `gamepad_type`, so Simplified Chinese on a PlayStation pad
prints `✕  选择` while the same language on a Switch pad prints `B  选择` — the word follows the
locale, the printed button follows the pad actually in the player's hands. This composition is the
point of the presets: a host that translated the hints itself had to keep four variants of every
hint in sync with `set_gamepad_type`, which nobody does correctly.

Precedence is per field, not per struct: a non-NULL field in `cfg.strings` or `set_strings` wins,
and a NULL field falls back to the **active locale preset** rather than to English. A host can
therefore override one word (`confirm`, a brand term) and still inherit the rest of the
translation. An explicit English string is the way to force English chrome inside a localized
context.

Two snapshots keep the Japanese and Traditional Chinese presets honest, because prose about a
translation is not evidence that it renders: `50_preset_ja_drawer.png` (Japanese chrome on a
PlayStation-family hint bar) and `51_preset_zh_hant_card.png` (Traditional Chinese chrome on a
Switch hint bar), both in `preview/shots.txt`. Both frames deliberately keep the scenario's
**English** content: the host passes only a locale tag and contributes no translated string at
all, so every localized word on screen can only have come from the built-in preset. That split is
also why the two Chinese presets have different vocabulary rather than a transliteration — the
words are authored per preset, not converted at runtime.


## 3. Color (Console Obsidian — default)

Authored as sRGB hex; converted to linear at load. Alpha is straight (non-premultiplied) in the
theme struct; the renderer premultiplies.

| Token | Value | Use |
|---|---|---|
| `bg_dim` | `#080A10` @ 0.56 | darkening over the frozen frame |
| `bg_vignette` | `#000000` @ 0.35 | radial vignette at the frame edge |
| `surface` | `#181C26` @ 0.90 | panel glass |
| `surface_raised` | `#222736` @ 0.92 | modal, dropdown popup, focused row, active sidebar tab |
| `surface_sunken` | `#0E1118` @ 0.55 | slider track, inset wells |
| `hairline` | `#FFFFFF` @ 0.11 | 1 dp top-lit border |
| `hairline_strong` | `#FFFFFF` @ 0.22 | 1 dp border on raised surfaces |
| `text_primary` | `#F2F5FA` @ 1.00 | labels, titles |
| `text_secondary` | `#9AA4B8` @ 1.00 | subtitles, values at rest, hints |
| `text_disabled` | `#5C6478` @ 1.00 | disabled rows |
| `accent` | `#4CC2FF` @ 1.00 | focus ring, active tab, slider fill, switch on |
| `accent_soft` | `#4CC2FF` @ 0.18 | tinted fill on small controls: summary pill, info-modal Close, overlay selection |
| `warn` | `#FFB84D` @ 1.00 | "restart required" badge |
| `danger` | `#FF5C6C` @ 1.00 | destructive action, error toast |
| `toast_bg` | `#0B0E14` @ 0.94 | toast surface |

`Horizon Slate` differs only in `surface` `#2A3340` @ 0.92, `accent` `#2EE59D`, `accent_soft`
`#2EE59D` @ 0.16, and a lighter `bg_dim` `#0A0E14` @ 0.45.

Both panel alphas are set by the contrast floor in §10, not by taste: at 0.76 a pure-white game
frame left too much luminance under the glass and `text_primary` fell to 4.8:1. The 0.90 / 0.92
values are the smallest alphas that clear 7:1 over a white frame while keeping the panel
translucent.

### Parchment (light, print-inspired)

`VELUM_THEME_PARCHMENT` is the one *light* preset. It is not a recolour of the dark glass: it
paints an opaque paper panel, so the game frame never glows through, and it is the only preset
that sets the surface finish and the serif family. It exists because a tactical-RPG menu idiom
(aged paper, sepia ink, bronze rules, restrained rounded corners) cannot be reached by moving three
hues.

| Token | Value | Use |
|---|---|---|
| `bg_dim` | `#120D08` @ 0.58 | darkening over the frozen frame |
| `bg_vignette` | `#0E0905` @ 0.45 | frame-edge vignette |
| `surface` | `#EEE6D3` @ 0.98 | paper, top of the gradient |
| `surface_raised` | `#F8F2E4` @ 0.99 | modal, dropdown popup, focused row |
| `surface_sunken` | `#CFC1A5` @ 0.90 | slider track, inset wells, wells behind the switch pill |
| `hairline` | `#5C4830` @ 0.24 | 1 dp rule |
| `hairline_strong` | `#5C4830` @ 0.48 | 1 dp rule on raised surfaces |
| `text_primary` | `#2B2118` @ 1.00 | sepia ink |
| `text_secondary` | `#5E4D3A` @ 1.00 | subtitles, hints |
| `text_disabled` | `#968670` @ 1.00 | disabled rows |
| `accent` | `#8E5F20` @ 1.00 | antique bronze: focus ring, active tab, switch on |
| `accent_soft` | `#9C6C28` @ 0.18 | tinted fill on small controls |
| `warn` | `#A05810` @ 1.00 | restart badge |
| `danger` | `#A6332E` @ 1.00 | destructive action, error toast |
| `toast_bg` | `#F2EAD7` @ 0.96 | toast surface |
| `surface_bottom` | `#DED1B5` @ 0.98 | bottom stop of the panel gradient |
| `text_on_accent` | `#FBF6EA` @ 1.00 | cream ink on a bronze-filled button or badge |
| `control_thumb` | `#FBF6EA` @ 1.00 | switch knob, slider knob |
| `panel_grain` | 0.045 | two-octave paper noise |
| `panel_vignette` | 0.13 | inner edge darkening |
| `panel_inner_border` | 3 dp | concentric inner rule, inset from the panel edge |
| `font_style` | `VELUM_FONT_SERIF` | Palatino / Songti / Hiragino Mincho |
| `radius_panel` / `radius_row` / `radius_modal` | 12 / 8 / 14 dp | restrained rounded corners: softer than the battle-card idiom, tighter than the glass presets, and close to the pill controls inside the panel |
| `shadow_blur` / `shadow_offset_y` / `shadow_alpha` | 24 / 6 / 0.42 | tighter, drier shadow than the glass presets |

The panel alphas are high on purpose: 0.98 opaque paper is what makes the gradient, grain and
inner rule read as a *material* instead of a wash over live game pixels.

### Opaque and terminal presets

Three presets fill the holes the two glass themes leave. All three are opaque on purpose: the
frame must not glow through a slab.

| Token | Blackout | Gunmetal | Phosphor |
|---|---|---|---|
| `surface` | `#050607` @ 0.98 | `#262B32` @ 0.97 | `#050806` @ 0.99 |
| `surface_bottom` | — | `#0E1115` @ 0.97 | — |
| `accent` | `#FFD60A` | `#FF9E3D` | `#39FF88` |
| `radius_panel/row/modal` | 0 / 0 / 0 | 6 / 4 / 8 | 0 / 0 / 0 |
| `shadow_blur` / `offset` / `alpha` | 0 (none) | 12 / 4 / 0.60 | 0 (none) |
| `glow_width` | 2 | 2 | 3 |
| `backdrop_blur` | 0.35 | 1.0 | 0.70 |
| `panel_grain` / `panel_vignette` | — | 0.02 / 0.25 | 0.025 / 0.30 |
| `font_style` | sans | sans | mono |
| flags | radius, shadow, backdrop | — | radius, shadow |

Blackout and Phosphor are the two presets that set `VELUM_THEME_LITERAL_*`: their 0 dp corners
and absent shadow are real values, not unset ones. Blackout keeps the 2 dp focus rim because a
near-black raised surface still needs a cue; Phosphor thickens it to 3 dp so the rim reads as
phosphor bloom. Gunmetal is the only opaque preset with a gradient, and it deliberately has no
finish flags: every value it uses is non-zero.

### Surface finish and ink tokens (appended to `velum_theme_t`)

The seven surface-finish fields below belong to the same append-only theme. **Every one is inert
at its zero value**, so the two glass presets leave them zero and their frames are unchanged:

| Field | Zero means | Non-zero means |
|---|---|---|
| `surface_bottom` | flat fill (`fill2 == fill`) | vertical gradient from `surface` / `surface_raised` down to this stop |
| `text_on_accent` | derived ink is `toast_bg` (the default) | explicit ink for accent-filled chrome: confirm-modal primary button, toast badges, lit controller-test buttons |
| `control_thumb` | derived thumb is `text_primary` (the default) | explicit switch and slider knob, plus a 1.5 dp `accent` rim and a contact shadow |
| `panel_grain` | no grain | 0..1 paper noise, two octaves, scaled in dp so its optical size is scale-invariant |
| `panel_vignette` | no inner darkening | 0..1 darkening toward the panel's inner edge (squared falloff) |
| `panel_inner_border` | no inner rule | inset in dp of a concentric hairline drawn just inside the panel edge |
| `font_style` | `VELUM_FONT_SANS` | `VELUM_FONT_SERIF` or `VELUM_FONT_MONO`; see §11 |

Unrelated to them, the derived-ink helpers are the only places that read `text_on_accent` and
`control_thumb`. `velum_ink_on_accent()` returns `text_on_accent` when it has alpha, else
`toast_bg` forced opaque; `velum_control_thumb()` returns `control_thumb` when it has alpha, else
`text_primary`. A host theme that sets neither token therefore gets the default ink and thumb,
which is the compatibility promise for the whole group.

Because `velum_theme_complete()` treats `0` as "unset" for the geometry tokens, a true 0 dp corner
needs the `VELUM_THEME_LITERAL_RADIUS` flag (see §3b). Parchment keeps 12 / 8 / 14 dp: it wants
restrained corners, not square ones, and the inner rule curves concentrically along them.

## 4. Elevation

| Token | Value |
|---|---|
| `shadow_blur` | 28 dp |
| `shadow_offset_y` | 8 dp |
| `shadow_alpha` | 0.45 |
| `glow_width` | 2 dp (focus ring) |
| `backdrop_blur` | 1.0; theme token, see below |
| `glass_blur` | Dual-Kawase, 2 levels, half resolution |
| `glass_samples` | 4 taps (bilinear, offset by 0.5 texel) |

Shadows are analytic: a Gaussian of `shadow_blur` evaluated from the SDF, not a blurred bitmap.

`backdrop_blur` is the only themeable part of the glass: it scales the backdrop command's mix
between the sharp frozen frame and the cached blur, so it changes how softened the visible frame
looks without touching the chain. The sharp frame and the blur use the same aspect-cover geometry,
so changing the mix never scales or shifts the image; the pillarbox is filled by that same sample.
1.0 is the fully softened default and completes from an unset 0; a literal 0 asks for a
sharp frame and needs `VELUM_THEME_LITERAL_BACKDROP`. The chain itself — two Kawase levels,
half resolution, four bilinear taps — stays fixed so both backends remain pixel-identical and the
blur still runs once per `backdrop_revision`.

## 5. Layout presets

### `VELUM_LAYOUT_DRAWER_LEFT` (PS5 Control Center)

```
┌──────────────────────────────────────────────────────────┐
│ ┌──── rail 56 ────┐┌──────── drawer 400 ────────┐        │
│ │  ◉  ⟳          ││  Graphics                  │        │
│ │  ◉              ││  ──────────────────────    │        │
│ │  ◉              ││  Super Resolution    [On]  │        │
│ │  ◉              ││  Sharpness  ────●────      │        │
│ │                 ││  FPS Target    ‹ 60 ›      │        │
│ └─────────────────┘└────────────────────────────┘        │
│  [A] Select   [B] Back   [X] Reset   [L1/R1] Category     │
└──────────────────────────────────────────────────────────┘
```

- Drawer is inset `pad_x × 0.6` from the top/left safe insets and stops above the hint bar; its
  total width is `rail_width + drawer_w` (56 + 400 dp by default).
- Category rail: `rail_width` (56 dp), pill indicator `3 dp` wide, accent colored, spring-followed.
- Rail action: an icon-only action at the rail's foot, a `hairline` a `row_gap` above it. Focus
  has no fill: the icon brightens and a 3 dp `danger` bar appears at the page indicator's X and
  height (a non-destructive action uses `accent`). The page content recedes to `rail_dim` and
  the page indicator to `rail_tab_dim`. The label is not drawn in the rail.
- Rows: `row_height` (56 dp) tall, `row_gap` (8 dp) between them, focus pill fills the row.
- Button hint bar: bottom, `type_caption`, `text_secondary` for the whole line, glyphs included.
  There is no separate glyph layer and no accent emphasis in the hint bar. While the rail action
  has focus the bar contains only `A <rail label>` and `B Back`; X/category are inert there.

### `VELUM_LAYOUT_CARD_CENTER` (Switch Settings)

```
┌──────────────────────────────────────────────────────┐
│ ┌── sidebar 190 ──┐ ┌──────── content ─────────────┐ │
│ │ ▸ Graphics      │ │  Graphics                    │ │
│ │   Performance   │ │  Super Resolution     [On]   │ │
│ │   Cheats        │ │  Sharpness   ───●─────       │ │
│ └─────────────────┘ └──────────────────────────────┘ │
│   [A] Confirm   [B] Back                            │
└──────────────────────────────────────────────────────┘
```

- Card `max_card_w × max_card_h` (760 × 480 dp), centred in the safe rect and clamped above the
  hint bar; content inset `pad_x × 0.8`.
- Sidebar `card_side_w` (190 dp), capped at 40% of the card width; selected entry gets
  `surface_raised` + `accent` left bar `3 dp`.
- Rail action: an icon + label row at the sidebar's foot, left-aligned with the categories and
  always visible. Focus adds the same `surface_raised` row as the selected entry (no border, no
  tint) plus a 3 dp `danger` bar on the selected tab's focus cursor; a non-destructive action
  uses `accent`. The label is `text_secondary` at rest and the focus colour when focused.
- Content scrolls under a `24 dp` fade mask at top and bottom; while the rail action holds
  focus its title and rows recede to `rail_dim` and the selected bar to `rail_tab_dim`.

### Row chrome (both presets)

- A row is `label column | control column`. The label column's right edge is fixed by the
  control's width, not by the label's length; labels that do not fit are ellipsised.
- A restart badge sits in a fixed slot at the right edge of the label column, on the first
  line's centre, for any widget kind. It is drawn only while the item's value differs from the
  baseline captured at first open (§7 lifecycle), and never hidden for lack of room.
- A `SEGMENTED` row uses pills only when every option fits its cell. Otherwise it joins the
  list-backed stepper in the same `42%` control column.
- A list-backed value renders as a stepper: the focused row shows `‹ value › ▾`, the unfocused row
  shows `value ▾`. `‹`/`›` step to the previous/next option and `▾` opens the full list with `A`.
  The thin title-tier glyphs sit in 16 dp slots with 4 dp gaps; every slot is always reserved,
  and a boundary arrow is omitted. `▾` never hides or moves: it is `accent` on the focused row,
  `text_secondary` at rest and `text_disabled` on a disabled row; only the actionable step arrows
  are `accent` too. `Left`/`Right` still step the value, and the overlay keeps its check, pager
  and current-page opening.
- A `PICKER` row is a plain button: the label only, no control column and no value. It is a
  command, so its whole row is the button: `A` or a tap anywhere on it opens the list, whose
  verbs have no check.

### Toast chrome

A toast is a pill inside the safe insets, above every other layer, positioned by one of six
anchors (`velum_toast_anchor_t`). The default is **`TOP_CENTER`**: a phone player holds the two
bottom corners, so a notice there would sit under a thumb, and the bottom-left also collides with
the drawer preset. Every number is derived from an existing token; there is no toast-only geometry
token.

| Part | Derived from |
|---|---|
| pill height | `type_body × 2.3` |
| pill radius | half the pill height (a full pill) |
| row stride (stack spacing) | pill height + `row_gap` |
| badge diameter | `line_caption + 4` |
| pill left padding | `pad_x × 0.55` |
| pill right padding | `pad_x × 0.75` |
| badge-to-text gap | `row_gap × 1.25` |
| horizontal band | `ins_l + pad_x` .. `W − ins_r − pad_x` |
| max pill width | `min(info_modal_w, band width)`; the message ellipsises |
| top margin (`TOP_*`) | `ins_t + pad_y × 0.75`, stack grows **downward** |
| bottom margin (`BOTTOM_*`) | `ins_b + pad_y × 0.75`, stack grows **upward** |
| pill fill | `toast_bg`, with the standard shadow at strength `1.0` |

Horizontal placement follows the anchor: `_LEFT` puts the pill's left edge at the band start,
`_RIGHT` puts its right edge at the band end, and `_CENTER` centres the pill in the band. In every
case the newest notice sits nearest the anchor edge and older notices are one stride further into
the stack.

The anchor is a runtime property, not a build-time one: `set_toast_anchor(ctx, anchor)` moves a
live stack on the next frame and leaves every notice's dwell, order and fade alone. Out-of-range
values fall back to `TOP_CENTER`.

Four tones, one badge each. The tone changes the badge and the pill's rim, never the geometry:

| Tone | Badge | Glyph | Pill rim | Ink |
|---|---|---|---|---|
| `INFO` | `accent_soft` fill, `accent` rim `1 dp` | `i` | `hairline_strong` | `text_primary` |
| `SUCCESS` | solid `accent` disc | `✓` | `hairline_strong` mixed 55% toward `accent` | `text_primary` |
| `WARN` | solid `warn` disc | `!` | `hairline_strong` mixed 55% toward `warn` | `text_primary` |
| `ERROR` | solid `danger` disc | `!` | `danger` | `danger` |

The badge glyph is `toast_bg` on a solid disc and `accent` on the `INFO` tint, so it always reads
against its own fill. The message is `type_body` / `text_primary` (or `danger`), left-aligned;
one line, ellipsised, never wrapped. The pill is centred *by the anchor*, not by the message
length: a short notice is a short pill placed at the anchor's horizontal rule, not a full-width
bar with the text centred inside it.

## 6. Motion

All motion is a damped spring, integrated with the implicit step:

```
omega: angular frequency (rad/s)   zeta: damping ratio   (zeta = 1 is critical)
x' = (f*x + dt*v + hhoo*target) / (f + hhoo)    f = 1 + 2*dt*zeta*omega, hhoo = dt*dt*omega^2
v' = (v + hoo*(target - x)) / (f + hhoo)        hoo  = dt*omega^2
```

Rest: a channel snaps and zeroes its velocity when it is inside its band. The band depends on what
the channel measures:

| Channel kind | Position band | Velocity band |
|---|---|---|
| layout, measured in dp (`focus_y`, `focus_h`, `scroll`, `scroll_band_s`) | `< 0.25 dp` | `< 0.05 dp/s` |
| normalized 0..1 or index (`panel`, `tab_anim`, `page_anim`, `overlay_anim`, `overlay_sel_anim`, `overlay_page_anim`, `toast alpha`, widget springs) | `< 0.002` | `< 0.02 /s` |
| toast row offset in dp (`offset_y`) | `< 0.25 dp` | `< 0.05 dp/s` |

The band has to match the units. A single dp band applied to a 0..1 channel would call it settled
the moment it moved less than a quarter of its whole travel, so a slider would teleport instead of
glide; the normalized band is what makes `0 → 1` springs actually animate.

| Channel | omega | zeta | Notes |
|---|---|---|---|
| panel open/close | 24 | 1.00 | backdrop blur mix, `bg_dim` and vignette alpha; drawer slides in from its edge and fades; card scales `0.96 → 1.0` about its centre, rises slightly and fades; hint bar rises and fades |
| focus pill | 28 | 1.00 | position and size together; the one root pill, never a per-row copy |
| tab indicator | 28 | 1.00 | rail bar (drawer) or sidebar pill + bar (card) plus label cross-fade |
| page transition | 28 | 1.00 | incoming page title and rows slide in along the travel direction and fade from `0.15` to `1.0` |
| scroll position | 26 | 1.00 | follows focus, clamped to content |
| scroll band return | 14 | 0.90 | slow, iOS-like release of the wheel/touch overscroll |
| widget value | 32 | 0.92 | switch thumb travel + track colour mix, slider fill + knob, segmented pill + adjacent label cross-fade |
| toast enter / push-up / exit | 26 | 0.95 | two channels per pill: `alpha` (`0 → 1`, with scale `0.96 → 1.0`) and `offset_y` (a dp offset away from the anchor edge). A new notice enters from `−pad_y × 0.67` outside the anchor edge — above its row on `TOP_*`, below it on `BOTTOM_*` — and fades in; every older live notice is retargeted one row stride further into the stack (downward on `TOP_*`, upward on `BOTTOM_*`) and glides there. On exit the pill fades out and drifts `pad_y × 0.5` further into the stack; the remaining rows close up toward the anchor edge |
| overlay selection | 28 | 1.00 | one highlight sliding between rows; modal buttons cross-fade instead of moving |
| overlay page flip | 28 | 1.00 | rows slide horizontally with a fade, direction from the pressed pager key |
| overlay + modal surface | 28 | 0.95 | the list overlay and the confirmation dialog share this channel: scale `0.94 → 1.0`, vertical offset, scrim and surface alpha |

The rubber band has its own return channel (`omega_scroll_band`, `zeta_scroll_band`), so it can
settle slowly without making ordinary list following sluggish. The toast and the overlay/modal
surfaces have their own `omega_toast`/`zeta_toast` and `omega_modal`/`zeta_modal` tokens for the
same reason: both are short-lived surfaces that need a slightly softer landing than the panel.

Text inside a scaling surface (card, overlay, toast) is drawn with affine glyph scaling: the glyph
run is measured and its ellipsis resolved at layout time, then only the emitted quads and advances
are scaled. A surface never re-measures or re-runs elision mid-flight, so the glyph atlas does not
churn while it moves.

### Entrance grammar

The preset decides how the menu surface arrives; the two grammars are deliberately different and
must not be unified:

| Preset | Entrance |
|---|---|
| `VELUM_LAYOUT_DRAWER_LEFT` | the panel is laid out at its settled position, then drawn with `dx = -(1 - t) * total_w * 0.35` and alpha `t`, i.e. it slides in from its own edge. |
| `VELUM_LAYOUT_CARD_CENTER` | the card is laid out at its settled position, then drawn scaled by `0.96 + 0.04 * t` about its centre with `dy = (1 - t) * pad * 0.75` and alpha `t`. |

The hint bar rises and fades in both presets, and the two surfaces share the `panel` progress, so
the backdrop blur mix, dim and vignette stay locked to the panel's motion. Layout is always
computed at the settled rectangle and the whole frame is transformed on emit; no layout pass ever
sees a partially open panel, which is what keeps hit zones and the focus pill consistent while the
surface moves.

### Closing surfaces are visual only

When an overlay or modal closes, the menu state returns to the root **immediately** — focus, input
routing and hit zones are the root's on that same frame. The surface that was open is snapshotted
(focused item, selection, page) and drawn for the length of the closing spring as a visual-only
ghost: it keeps the `modal` channel's scale-down and alpha fade, and it registers no hit zones at
all. This is why a click during the close cannot land on a dying overlay.

A retarget mid-flight is legal everywhere: pressing `A` on a modal that is still entering continues
from its current position, and closing then reopening an overlay reverses the same spring instead
of restarting it.

Never `lerp`. Never a fixed duration. A spring is immune to dropped frames and interruption, which
is exactly what makes a menu feel like a console system rather than a web page.

### Long-value ticker — the one exception

A focused list-backed value, or the selected option in a list overlay, that is wider than its
column dwells for `ticker_delay`, then scrolls left at a constant `ticker_speed`, with
`ticker_gap` between the end of one run and the start of the next. This is deliberately **not**
a spring: the offset is a pure function of elapsed time, it never overshoots, and any focus,
selection, value or page change restarts the dwell. Only that one text run moves; every other
row keeps the ellipsis, a fitting value never animates, the overlay hands the ticker over from
the root row, and the menu closing stops it. It is the only continuous motion in the library.

### Controller test hold-to-exit

The controller test animates no button. Each frame draws the last submitted pad state directly, so
a press is visible on the very next frame with no spring in between. The one time-parameterised
value is the hold-to-exit bar: while `B` is held, `elapsed / padtest_exit_hold` is drawn linearly
as a fill, cleared the moment `B` is released, and fires exactly once at 1.0. It is bounded (it
cannot run past full) and it exists only while the button is held, so "state before decoration"
holds for it too. The surface's own enter/exit uses the shared `overlay_anim` channel with
`omega_modal` / `zeta_modal`, exactly like a list overlay.

### Input repeat

| Phase | Delay before next step |
|---|---|
| first | 320 ms |
| 2nd–8th | 65 ms |
| 9th onward | 40 ms |

Analog stick: engage at `|axis| > 0.55`, release at `< 0.35`, direction re-engage requires
returning below `0.35`. This hysteresis stops a resting thumb from scrolling forever.

## 7. Lifecycle

```
CLOSED ──open()──▶ OPENING ──spring settled──▶ OPEN
   ▲                                            │
   │                                        close() / MENU / B at root
   │                                            ▼
   └────────── release drained ◀──── CLOSING_WAIT_RELEASE
```

- `OPENING` and `CLOSING_WAIT_RELEASE` both **capture input** (`velum_is_capturing_input()` is
  true). The host keeps the game frozen.
- `CLOSING_WAIT_RELEASE` ends when **all buttons are released** and the close spring has settled,
  or after a `500 ms` safety timeout. This is what stops the `B` that closed the menu from also
  being delivered to the game as a cancel/dodge on the first unfrozen frame.
- `velum_want_frame()` returns true while any spring is moving or any timer (toast, repeat) is
  pending. At rest it returns false and the host may stop presenting entirely (0 fps idle). A
  closed menu with a toast still on screen keeps returning true, so the notice finishes its dwell
  and its fade.
- Every animated value is snapped, not started from zero, on the first open and after a schema
  swap, so a freshly opened menu does not fly in from a stale position. `velum_request_close()`
  stops the ticker immediately and snaps the panel and overlay springs to rest.
- **The toast channel is not part of this state machine.** It has its own dwell clock and its own
  springs, it is not a surface and it owns no focus or hit zones, so closing the menu does **not**
  clear it: a notice already on screen keeps its remaining dwell and keeps being drawn while the
  state is `CLOSING_WAIT_RELEASE` and after it reaches `CLOSED`. Posting a toast never opens the
  menu and never changes `velum_lifecycle()` or `velum_is_capturing_input()`; a `CLOSED` context
  with a visible notice renders it (and asks for the frames) without drawing a panel, a scrim or
  the hint bar. That is what lets a host confirm a change to a player who is in combat.
- An overlay or modal that is still entering is **interactive**: its close is a retarget of the same
  spring, not a restart.
- The baseline used by the restart badge and `needs_restart()` is captured on the **first** open
  of a schema and re-captured when the host swaps the schema while the menu is open. Closing and
  reopening the menu keeps it; a game restart is a new context and a new baseline.
- `on_open` fires once per open, at the end of the open setup and after the reset above, so a host
  may push fresh values or a fresh schema from inside it. It fires for `api->open`, for
  `api->open_page` on a closed menu, and for the library's own Menu toggle. It never fires for a
  page change on an already-open menu: that is a navigation, not an open.
- Runtime symmetry: `set_layout_preset`, `set_user_scale` and `set_locale` change what the matching
  config field controls and nothing else. Page, focus, values and the restart baseline survive, and
  the change lands on the next frame. `set_locale` swaps both halves of `locale` — the built-in
  chrome words and the glyph cascade — and a host string from `set_strings` still wins per field.
- `open_page` is one call rather than open-then-navigate, so no frame ever shows the wrong page. On
  a closed menu it opens (firing `on_open`); on an open menu it navigates, and any open overlay is
  closed first. An unknown or `NULL` id falls back to the first page and is reported through
  `on_log`. Focus lands on the target page's first visible row.
- `open_confirm_modal` raises the same confirmation surface the schema uses for a row, for a verb
  the host owns and no row describes. The `destructive` flag starts the cursor on Cancel; Cancel
  reports nothing, Confirm reports the host's `action_id` through `on_action`. The strings are
  copied, and it survives `set_page` because it belongs to no page. Closing or reopening the menu
  drops it, so a stale id can never fire into a fresh menu.
- `set_item_hidden` is the imperative counterpart of `visible_if_id`: a session reason ("no
  controller connected") rather than a value condition, so the two compose and either can hide a
  row. A hidden row keeps its value, leaves the focus order and registers no hit zone; hiding the
  focused row clamps focus to the nearest visible one, and an option list or confirmation built
  from that row is closed instead of left pointing at nothing. The flags survive `set_page` on
  another page and start clear on a page that was replaced, which is the honest reading of "new
  content".
- `reset_all_defaults` is not a user edit: it reports nothing through `on_change` and leaves the
  restart baseline alone, so `needs_restart` still answers honestly afterwards. It returns how
  many items actually changed, and skips read-only items, a `ROW` that holds no value and action
  bars.

## 8. Gamepad truth table

`A` confirm · `B` back · `X` reset to default · `Y` secondary · `L1/R1` category ·
`L2/R2` page · `Menu` toggle.

The host maps its physical buttons to these semantic bits; the library never reads a physical
layout. `set_gamepad_type` only changes the hint-bar *labels*, never the semantics:

| Type | Select | Back | Reset | Category | Page |
|---|---|---|---|---|---|
| `GENERIC` | `A  Select` | `B  Back` | `X  Reset` | `L1 / R1  Category` | `← / →  Page` |
| `XBOX` | `A  Select` | `B  Back` | `X  Reset` | `LB / RB  Category` | `← / →  Page` |
| `PLAYSTATION` | `✕  Select` | `○  Back` | `□  Reset` | `L1 / R1  Category` | `← / →  Page` |
| `SWITCH` | `B  Select` | `A  Back` | `Y  Reset` | `L / R  Category` | `← / →  Page` |

The labels follow position semantics: the bottom face button is always confirm, the right one
back and the left one reset. Xbox and PlayStation print different marks on those positions;
Switch prints B/A/Y because that is what is moulded on the bottom/right/left buttons. A host may
still override any hint string through `velum_strings_t`, which wins over the family default.

Pointer/touch is implemented and shares these semantic actions. A press locates and records; a
release on the same target focuses the row and activates; a drag or a target mismatch cancels.
Focus is applied on release so a scroll gesture never drags the pill to the finger (a slider
focuses at DOWN, where its drag starts). Hover is not implemented.

The focus emphasis is the **gamepad's cursor**. A pointer is direct manipulation - a finger
acts on what it touches, and a mouse already carries its own on-screen pointer - so any pointer
event hides the emphasis: no pill, no step arrows, and no accent marker until the next gamepad
press. The shared focus still moves with a completed tap, so that press draws the pill on the
row the pointer left focused.

### Root list (no overlay open)

| Input | Effect |
|---|---|
| `Up` / `Down` | move focus to previous/next **visible** item, with repeat. `Down` past the last item focuses the rail action when the host set one (§0.16); `Up` there returns to the last item and `Down` wraps to the first |
| `A` (rail action focused) | open its confirmation; its `page` does not change and the page recedes behind it |
| `Left` / `Right` (rail action focused) | no-op: a top-level action has no second level |
| `Left` / `Right` | adjust the focused item (`SWITCH` toggles, `SEGMENTED`/`DROPDOWN` step, `SLIDER` steps by `step_f`, `PAGED_LIST` pages); inert on a `PICKER` |
| `A` | `ROW` with confirm → push modal; `ROW` without → fire action; `DROPDOWN`/`PAGED_LIST` → push overlay; a `PICKER` → push its verb list; a `SEGMENTED` row drawn as a stepper → push overlay; a full pill strip → no-op |
| `B` | at root → request close; with a non-root page → no-op (there is no page stack in v1) |
| `X` | focused item back to `default_val` if `has_default`; toast "Reset to default". Inert on an `ACTION_BAR` and on a `PICKER`: neither holds a value |
| `Y` | open the read-only info modal for the focused row's `detail_text`, if it has one; a row with no detail text is a no-op. Works even when the row is `disabled`: reading never changes a value |
| `L1` / `R1` | previous/next category, focus resets to first visible item; from the rail action this also leaves the action and pulls focus into the new page |
| `L2` / `R2` | on a sectioned page or an overflowing flat page: jump to the previous/next section's first row, or by one viewport of rows; both clamp at the ends and never wrap. On a flat page that fits, `L2`/`R2` step/page the focused `PAGED_LIST` |
| `Menu` | request close |

Left-stick navigation is **built in**. `velum_gamepad_t` carries `lx/ly` (y down positive), and
the core folds the left stick into one of the four direction bits before anything reads them, so a
stick press is a press of `Up`/`Down`/`Left`/`Right` and every rule in the table above applies
unchanged:

- **Dominant axis.** The axis with the larger magnitude decides the direction; a diagonal push is
the direction the player meant, not whichever axis crossed first.
- **Two thresholds.** A direction is entered past `0.55` and only left below `0.35`. The band
  between them is hysteresis: a stick resting against the edge stays held instead of chattering
  between press and release, so it cannot become a burst of steps.
- **One press, then repeat.** Entering a direction is one press; holding it repeats on the D-pad's
  own clock (`320 ms`, then the accelerated steps), and sweeping from one direction to another
  without passing through centre keeps the timer the new direction was just given.
- **Inert where it is not navigation.** The stick never navigates the controller test (that surface
  displays it raw), never navigates a closed or closing menu, and is ignored entirely when
  `cfg.disable_stick_nav` is 1, for a host that binds the stick to something else.
- The stick adds no new semantic action and no new hit shape: it only ever produces those four
  bits, so a host that also quantizes the stick itself neither gains nor loses anything.
- The `stick-nav` case in the headless previewer (`--case stick-nav`) is the proof that this path
  works with no button bits at all: it moves focus twice and then steps a slider using only
  `lx`/`ly`, so a frame that shows the moved focus and the changed value cannot have come from a
  D-pad press.

### Per widget

| Widget | `Left` / `Right` | `A` | Notes |
|---|---|---|---|
| `ROW` | no-op | action / push modal | `right_badge` shows state text, never editable |
| `SWITCH` | toggle (spring animates thumb) | toggle | `Left`/`Right` both toggle, never depend on order |
| `SEGMENTED` | previous / next option, clamped at ends (no wraparound) | no-op as pills; push overlay when collapsed | emits `VELUM_SFX_TICK` per step |
| `SLIDER` | −/+ `step_f`, clamped, `VELUM_SFX_TICK` on change | no-op | holding accelerates after 8 steps |
| `DROPDOWN` | previous / next option while closed | push overlay | overlay captures all input |
| `PAGED_LIST` | previous / next option while closed | push overlay | `L2`/`R2` page in place, but only on a page that fits and has no sections: there the shoulders belong to the list jump (§8 root table) |
| `ACTION_BAR` | move the cursor to the previous/next **enabled** button; a disabled one is skipped and the ends clamp | fire the selected button (confirm first if it has `confirm_title`) | never calls `on_change`; one focus stop; no root focus pill; `Y` still opens the row's own `detail_text` |
| `PICKER` | no-op | push its verb list | holds no value and never calls `on_change`; the chosen verb fires `on_action` with its own id (confirm first if it has `confirm_title`); disabled verbs are skipped in the list; a tap anywhere on the row opens it; no root reset hint |

A `SEGMENTED` row falls back to the stepper form when its options do not fit; that decision is
made by the layout and reused by input, so the row never behaves differently from how it looks.
A list-backed row draws its stepper from the value and focus: the focused row shows `‹`/`›`
(only where a step exists, with both slots always reserved) and emphasizes `▾` in `accent`; an
unfocused row shows `value ▾` with the marker at rest in `text_secondary`. Focus changes the
marker's emphasis and reveals the step arrows; it never moves or hides the marker. The row
therefore says what `Left`/`Right` can do before the list is opened, and `A` still opens the
complete list with its check and pager. When the focused value is wider than its column it dwells
and then scrolls in place (§6); moving focus, changing the value or changing the page restarts
the dwell, and opening the overlay hands the ticker to the selected overlay row.

### `DROPDOWN` / `PAGED_LIST` / collapsed `SEGMENTED` / `PICKER` overlay (pushed)

| Input | Effect |
|---|---|
| `Up` / `Down` | move selection inside the overlay; the page follows the selection, so it is always visible; on a `PICKER` a disabled verb is skipped |
| `Left` / `Right` or `L2` / `R2` | page a multi-page overlay; the selection moves to that page's first row |
| `A` | commit selection, pop overlay; on a `PICKER`, fire that verb's own action instead (after its confirmation, when it declares one) |
| `B` | pop overlay, **keep the menu open**, value unchanged |
| anything else | no-op — the overlay must not leak input to the root list |

A value overlay opens on the page of its current value. Every overlay with more than one page (a
`DROPDOWN` over eight options auto-pages) draws `‹ n / m ›` and adds `hint_page` to the hint bar;
the hint says `← / →`, while `L2`/`R2` keep working as an alternative. A selected option wider
than its column dwells and then scrolls (§6); changing selection or page restarts the dwell.

An option may carry a second line: `option_subtitles` on a `DROPDOWN` / `PAGED_LIST`, the verb's
`subtitle` on a `PICKER`. One subtitle makes every row on that list reserve the line, so the list
stays even; the check gutter and the ticker are unchanged, and the subtitle truncates in place.
A `SEGMENTED` pill strip ignores subtitles because a pill has one line (§0.18).

A `PICKER` list holds verbs, not values, so the same surface changes three things: it opens on
its first enabled verb (there is no current choice), it draws **no check** and gives the label
the full panel width, and it never writes a value. A disabled verb stays visible but cannot take
the highlight; a destructive verb is tinted `danger`; and a verb with `confirm_title` pushes the
confirmation surface before firing.

### `CONFIRM_MODAL` (pushed)

Opened by a `ROW`, by an `ACTION_BAR` button, by a `PICKER` option, or by the rail action
(§0.16); the title, the body, the destructive flag and the id come from whichever opened it.

| Input | Effect |
|---|---|
| `Left` / `Right` / `Up` / `Down` | move between the two buttons |
| `A` | fire the focused button, pop modal (`on_action` for confirm) |
| `B` | pop modal, keep menu open, **no action** |
| open focus | **Cancel** when `confirm_destructive`, otherwise **Confirm** |

The hint bar advertises only actions that work on the current surface: four slots at the root,
plus two contextual slots that appear only when they would do something: `hint_detail` while the
focused row has a `detail_text`, and `hint_section` while the page has sections or is taller than
its viewport. In a list overlay it shows select/back (plus `hint_page` when paged), in a modal
select/back, in the controller test the read-only hint plus the hold-to-exit hint, and in the info
modal back plus `info_scroll_hint` when the body overflows.

### Controller test (pushed via `open_gamepad_test`)

A read-only surface, owned entirely by the library and pushed by the host on any row it likes.
The host identifies the hardware and calls `set_gamepad_type` / `set_gamepad_name`; the library
never reads a device. It draws whatever the last `submit_gamepad` reported, including both
sticks and both analog triggers, in the geometry of that family.

| Input | Effect |
|---|---|
| any button, D-pad, stick, trigger | drawn live (active glyph, filled bar, moving thumb); **never** reaches the list |
| `MENU` | displayed, swallowed; does not close the menu |
| `B`, short press | displayed, swallowed; nothing else happens |
| `B`, held ≥ `padtest_exit_hold` | plays `VELUM_SFX_BACK`, pops the surface, menu stays `OPEN` |
| `A` | displayed, swallowed; no activation |
| `L2` / `R2` | displayed, swallowed; not paging |
| pointer: Close button | pops the surface, `VELUM_SFX_BACK` |
| pointer: outside the panel | pops the surface, `VELUM_SFX_BACK` |
| pointer: anywhere inside the diagram | inert (a read-out, not a control) |

Releasing `B` after the hold fired is not a new press: the surface returns to the root list, so
the menu must be `OPEN` and must never enter `CLOSING_WAIT_RELEASE` from the same hold. The test
animates nothing per button; springs only run the surface's own enter/exit (`overlay_anim`,
`omega_modal` / `zeta_modal`). At rest with no input the surface asks for **zero** frames; a
changed pad state, a changed family or a changed device name each request exactly one repaint,
and a held `B` keeps the clock running until it fires or is released. Nothing is remapped,
calibrated or rumbled — the surface only reports.

### `INFO_MODAL` (pushed via `Y`, the detail cue, or `open_info_modal`)

A read-only reading pane. It belongs to no schema item — the host supplies a title and a body, or
points at a row's `detail_text` — so it holds no selection and owns no value. The menu stays open
behind it, and dismissing it returns to the same row and scroll offset.

| Input | Effect |
|---|---|
| `Up` / `Down` | scroll the body by 3 caption lines, with repeat; clamped at both ends |
| `L2` / `R2` | scroll the body by 85% of the visible height; the same clamp |
| `A` / `B` / `Y` | dismiss the surface, `VELUM_SFX_BACK`, menu stays `OPEN`; nothing else fires |
| `Menu` | request close of the whole menu |
| wheel / trackpad | scroll the body; the root list underneath never moves |
| pointer: Close button | dismiss the surface, `VELUM_SFX_BACK` |
| pointer: outside the modal | dismiss the surface, `VELUM_SFX_BACK` |
| pointer: inside the body | inert — it is text, not a control |

The surface asks for frames only while its `info_scroll` spring is moving, so an open modal that
has been read to a stop costs **zero** frames. The copied title and body survive the closing fade
and are released once it settles, and they are released immediately if the whole menu is closed
from behind the modal — no glyph may vanish mid-fade and nothing may leak. An empty title falls
back to `settings_title`; a call with neither a title nor a body is ignored, and so is a call on a
closed or closing menu.

When the modal was opened **from a root row** (`Y` or a cue tap) rather than by the host, the
source row keeps its place: its focus pill is still drawn but muted (`surface_raised` at 55%, `accent`
border at 30%) for as long as the surface is up, and its detail cue stays lit — the keycap keeps
its `accent` border and the key and verb turn `accent` — so the row still names the key that
opened it. The pill is decoration only — the root list stays non-interactive — so the pair reads as
one gesture instead of an orphaned row behind a dimmed frame. A modal opened by the host has no
source row and nothing behind it is highlighted.

### `TOAST`

The toast channel is a **display, not a surface**. It is not `velum_surface_ops_t`, it is not
entered by focus, it owns no selection, and it takes no input: `velum_toast_layout()` never calls
`velum_zone_add`, so `velum_hit_test()` can never resolve a point to a toast. A gamepad press,
a tap and a wheel event all reach whatever is underneath, before, during and after a notice.

**Queue.** A fixed-capacity ring of 8 slots holds everything alive, fading tails included. At most
**4** notices dwell at once (`VELUM_TOAST_MAX_VISIBLE`); posting a fifth retires the oldest live
one early, because it is the one the player has had longest to read. A post when the ring is
already full evicts the oldest slot outright rather than refusing the new notice. Retirement is by
compaction, so a notice posted second may leave first without leaving a hole, and the survivors
slide back toward the anchor edge to close the gap.

**Arms.** `post_toast_ex(ctx, message, icon, duration_ms)` records the tone; the legacy
`post_toast(ctx, message, is_error, duration_ms)` is the same call with `ERROR` when `is_error` is
non-zero and `INFO` otherwise. `duration_ms == 0` means `2200 ms` (`VELUM_TOAST_DEFAULT_MS`). The
string is copied, capped at 192 bytes and truncated on a UTF-8 boundary, so a long CJK message
never ends in a broken sequence. Posting never opens the menu, never changes `velum_lifecycle()`
and never changes `velum_is_capturing_input()`.

**Tones.** Four, documented with their badge, glyph, rim and ink in §3b:
`VELUM_TOAST_ICON_INFO` (`i`), `VELUM_TOAST_ICON_SUCCESS` (`✓`), `VELUM_TOAST_ICON_WARN` (`!`)
and `VELUM_TOAST_ICON_ERROR` (`!`).

**Anchor.** `velum_toast_anchor_t` names six positions: `TOP_CENTER` (the default), `TOP_LEFT`,
`TOP_RIGHT`, `BOTTOM_CENTER`, `BOTTOM_LEFT` and `BOTTOM_RIGHT`. The default is the top centre
because a phone player holds the two bottom corners: a notice there would sit under a thumb, and
the bottom-left also collides with the drawer. Top anchors stack **downward** from the top margin
and bottom anchors stack **upward** from the bottom margin, so the newest notice is always nearest
the anchor edge. `set_toast_anchor(ctx, anchor)` changes it at runtime: an out-of-range value falls
back to `TOP_CENTER`, a live notice keeps its dwell, its order and its fade and simply moves on the
next frame, and an empty channel does not ask for a frame just because the anchor moved. Call it
from the render thread, like `set_theme`.

**Order and lifecycle.** Toasts are the highest Z-order layer: they are laid out last, above the
panel, every overlay, the confirmation dialog, the info modal and the hint bar. Because the channel
is outside the lifecycle state machine, `velum_request_close()` does **not** clear it: a notice
already on screen keeps its remaining dwell, its push-up row and its fade while the menu closes.
While the state is `CLOSED` the layout draws **only** the toast layer — no panel, no `VELUM_CMD_BACKDROP`
scrim and no hint bar — and `velum_want_frame()` still asks for frames until the last pill has
faded. That is what makes a combat toast possible: the player is in the game, the menu was never
opened, and the host confirms a change without interrupting anything (§0.15, §7).

The backend half of that frame is the closed-menu path: with no backdrop command in the draw list
the target is **loaded** rather than cleared (`MTLLoadActionLoad`, `VK_ATTACHMENT_LOAD_OP_LOAD`
through `rp_load`) so the host's own render survives underneath, and the blur chain is skipped —
there is no frozen frame to blur. A host that hands over a game texture instead of a pre-rendered
target gets that texture drawn sharp and un-dimmed, for the same reason: nothing is being scrimmed.

### `CLOSING_WAIT_RELEASE`

Captures **everything** and drops it. Exits when no button is held (plus spring settled), or at the
`500 ms` timeout. Nothing from this window may reach the game or the next menu open.

### Pointer and touch

Coordinates are display pixels. A press remembers `surface + part + item + index`; activation
requires the UP to resolve to the same tuple. A release on that tuple focuses the root row it
confirmed and never moves focus earlier: the press alone does not touch the pill, so a swipe is
not a selection. A slider track/knob focuses its row at DOWN, because the press is the drag. A
drag or a target mismatch cancels.

Any pointer event hides the root focus emphasis until the next gamepad press, while still moving
the shared focus on release. Surfaces with their own selection (an overlay's row, a modal's
button) keep it: those are selection and press feedback, not the root cursor.

| Event | Root | Overlay | Modal | Info modal |
|---|---|---|---|---|
| DOWN | tab: record; row/control: record; slider track/knob: focus, begin drag, set value | row: select; pager/blank: record | button: select; blank: record | Close: record; body/blank: record |
| MOVE | slider drag updates the value (clamped, quantized by `step_f`); a vertical drag on the list scrolls it | ignored | ignored | ignored |
| UP, same target | focus the row, then activate (below) | row: commit; pager: page | button: confirm / cancel | Close: dismiss, keep menu |
| UP, mismatched target | cancel | cancel | cancel | cancel |
| UP outside (DOWN also outside) | close menu | close overlay, keep menu | close modal, keep menu | dismiss, keep menu |
| SCROLL | move the root list | ignored | ignored | scroll the body via `ops->on_scroll` |

An active surface owns the wheel: while any overlay, modal or the info surface is on top, a
`VELUM_POINTER_SCROLL` is routed to that surface's `on_scroll` and never reaches the root list. A
list overlay and the confirmation modal declare no `on_scroll`, so the wheel is a no-op there; the
info modal declares one and scrolls its body. The controller test is inert.

In the controller test, only two pointer targets exist: the Close button pops the surface, and an
outside tap pops it as well. Every other point inside the panel is inert, because the diagram is a
read-out rather than a set of controls.

An UP outside with no preceding press also closes the current surface.

SCROLL and a vertical root drag own the list until the next gamepad press or the tap that
lands a new focus, and focus-follow is suspended so the list can reach either end without the
spring fighting the focused row. A press alone never ends the gesture: since focus lands on
release, ending it at DOWN would pull the list back to the old focused row under the finger
before the tap resolved. The focused row may therefore leave the viewport during the gesture;
the next focus input re-centres it.

Both wheel and touch drags pull the same bounded rubber band past either end (`scroll_over` at
`scroll_resist`); the logical target stays clamped, so no event can overshoot it. Wheel travel
accumulates across events, so repeated notches reach the same limit as a full drag. A touch drag
follows the finger one-to-one. Both release the band to the slow band spring (§6). A wheel band
is debounced: it is held while wheel events keep arriving, released after `scroll_over_delay` of
idle, and same-direction momentum after the release stays hard-clamped instead of re-pulling it.
A pause longer than twice the delay counts as a new gesture and re-arms the band. A vertical drag
cancels the tap it started from.

Root UP activation:

| Part | Effect |
|---|---|
| tab | switch page, focus first row, scroll to top |
| row label | focus the row only. A widget with a control column (switch, segmented, slider, dropdown/paged list, `ACTION_BAR`) never activates from its label, so a tap near the text cannot change a value. A `PICKER` is the exception: it is a command, so its whole row is the button and a tap anywhere opens the verb list |
| switch pill | toggle |
| segmented cell | select that option |
| stepper left / right | step one option. These arrows are part of the gamepad cursor, so a pointer never sees them; its path is the value / list opener |
| stepper value / list opener | open the overlay on the current value |
| slider track / knob | nothing (DOWN/MOVE already set the value) |
| action button | select it on DOWN, fire it on UP; a disabled button records but never fires |
| rail action | open its confirmation; the zone is the action plus its platform touch minimum |
| detail cue (`i` / `[Y] Details`) | focus the row, then open the info modal, **even when the row is disabled** |

Every widget in the table has its own control column, so its label is a focus target and nothing
else. A plain `ROW` (a confirm or action row) has no control column: the row itself is the
button, so its label keeps the row's `A` semantics and a tap anywhere on it still activates. A
`PICKER` is a command as well, so the whole row is its button and a tap on the label opens the list instead of only focusing.

Touch targets: tabs, rows, switch pills, overlay rows, pager arrows and modal buttons reach at
least 44 dp. Segmented cells get 44 dp of height and keep their equal cell width. The dense
stepper cannot give four 44 dp targets inside its 42% column: its arrows keep 24 dp targets, and
the value window plus list opener are the primary targets. Expanded zones never overlap in a way
that changes which control a tap resolves to.

## 9. Sound cues

| ID | When |
|---|---|
| `VELUM_SFX_MOVE` | focus changes |
| `VELUM_SFX_TICK` | value steps (segmented, slider, switch) |
| `VELUM_SFX_CONFIRM` | `A` commits something |
| `VELUM_SFX_BACK` | `B` pops an overlay |
| `VELUM_SFX_ERROR` | destructive/refused action |

The library never plays audio: it calls `on_sfx` and the host decides.

## 10. Accessibility and safety floor

- Minimum contrast for `text_primary` on the **composited** panel: ≥ 7:1 over any game frame.
  The shader blurs and dims the frame, then blends the panel's translucent fill over it, then
  draws text — all in linear space. The floor is therefore asserted on the result, not on the
  raw tokens: a unit test models that pipeline and checks `text_primary` against the surface over
  both a pure-black and a pure-white frame. It is also measured on real renders by forcing a flat
  grey backdrop: at `surface` 0.92 / 0.90 both presets land at 7.8:1 and 9.2:1 over white.
- Every interactive element is reachable by gamepad alone; pointer/touch is a second path.
  Independent controls use at least 44 dp targets; the dense stepper keeps 24 dp arrow targets
  while the gamepad cursor draws them, and its value/list-opener is the pointer's target (see
  §8). A list-backed value is therefore a picker under a pointer.
- No layout may place content inside `safe_insets`. A test asserts the drawer/card rect lies
  within the safe rect for a set of aspect ratios and insets.

## 11. Text and localization

Content and chrome strings are UTF-8. Chrome is owned by the library and selected by `cfg.locale`
(the four built-in presets of §3c); content (labels, subtitles, badges, option names) is owned by
the host. Glyphs are rasterized on demand through the platform font cascade, so the library ships
no font and no pre-baked atlas. The same `locale` hint (BCP 47) selects the right CJK variant for
shared Han characters; leaving it NULL uses the platform default.

### Font family (`font_style`)

`velum_theme_t::font_style` picks the face family for a whole theme:

| Value | Family |
|---|---|
| `VELUM_FONT_SANS` (0, default) | the platform UI sans — the single-font path every theme used before the token existed |
| `VELUM_FONT_SERIF` (1) | the platform serif, with a locale-aware Han/Mincho cascade |
| `VELUM_FONT_MONO` (2) | the platform fixed-pitch face (Menlo on macOS, Consolas on Windows, Noto Sans Mono / Roboto Mono on Android), with the sans cascade underneath |

The tier decides the weight inside the family, so a heading reads as a heading without any
per-widget typography:

| Tier | Serif / mono face |
|---|---|
| title (`type_title`) | bold serif; bold mono |
| body, caption (`type_body`, `type_caption`) | regular serif; regular mono |

A serif Latin family carries no Han and no controller glyphs, so the serif path always names its
fallbacks explicitly rather than relying on an implicit cascade. On Apple platforms the chain is
Palatino (`Palatino-Roman` / `Palatino-Bold`) for Latin, Songti (`STSongti-SC-*` or
`STSongti-TC-*`, chosen by `locale`) for Han, and Hiragino Mincho (`HiraMinProN-W3` / `-W6`) for
kana; symbols (`‹ › ▾ ✕ △ ○`) resolve to the platform symbol font. The FreeType path mirrors that
intent with the faces each platform ships (Noto Serif on Android, DejaVu Serif / Noto Serif on
Linux, Palatino / Songti / Hiragino Mincho on macOS, Times New Roman with SimSun / MingLiU /
Yu Mincho / Batang on Windows), and rasterizes through five face runs —
sans, serif, bold serif, mono, bold mono — trying the requested run and falling back toward sans,
so a serif or mono theme never loses a glyph that the sans chain happens to carry.

Mono is a Latin idiom: no platform ships a fixed-pitch Han face, so Han and kana in a mono theme
resolve through the sans cascade and stay proportional. Mixed widths are deliberate; the
alternative would be a box. A host that needs uniform CJK advance can name a fixed-pitch CJK face
through `font_path`.

### Host face (`font_path`)

`velum_config_t::font_path` names an optional font file the host wants used as the primary face.
It is honoured by both backends and by every style: the host's face becomes the primary, and the
platform cascade rides underneath it, so a file that only covers Latin never turns Han or a
controller glyph into a box. A path that fails to open is not fatal — the platform chain is used
instead and no frame is lost. The field is appended at the end of `velum_config_t`, so a host
built against an older header still works.

A single-line run wider than its column is truncated at a codepoint boundary and closed with
U+2026, so a long German or Russian label stops at the column edge instead of running under the
widget beside it. Truncation is measured with the same glyph advances the renderer draws with, so
the ellipsis lands exactly on the boundary.

Chrome is measured in the current language, and only content is truncated:

- A restart badge is measured from its localized text; its right edge is anchored to the label
  column and the label's width is reduced by the slot plus one `button_gap`. A longer
  translation widens the slot leftwards and shortens the label; it never moves the slot right or
  pushes it into the control column.
- A check is measured with the body face and reserved as a gutter before the option text, so a
  long option ellipsises instead of running under the check.
- `SEGMENTED` options are never truncated. The layout measures every option against its cell;
  if any one overflows, the whole row becomes a stepper and the options live in the overlay,
  where they have the full panel width.
- A list-backed value is centred in the stepper's value column and ellipsised there; the
  title-tier step arrows and the always-present list marker keep fixed 16 dp slots, so neither
  focus nor a boundary changes the value's position. The complete option text is shown in the
  overlay, where the row has the full panel width.
- The focused list-backed value and the selected overlay option are the only texts that may lose
  their ellipsis: each dwells, then scrolls two full runs (text → `ticker_gap` → text) clipped to
  its own column (the stepper value window, or the overlay's text column). Unfocused rows and all
  other options stay ellipsised; a fitting value never arms the ticker.
- A single-option row draws only its value: there is nothing to step and nothing to open.

Three surfaces wrap text. A `confirm_body` is broken on spaces, and — because Chinese, Japanese
and Korean have none — on every CJK codepoint boundary as well, honouring explicit `\n`. A body is
clamped to 3 lines; the last line is handed to the single-line path, so it fills the column and
ends in U+2026 when the text continues. The dialog grows to hold the lines it actually needs
(§3b).

A static note wraps the same way and is clamped to 6 lines, because a note is a lead-in to the
rows under it and must not push them off the page; its band grows with the lines it drew and
never falls below `section_h`. A metadata summary is a single line and never wraps.

The info modal's body is the one run that is not clamped: it wraps the same way but every line is
drawn, clipped to the modal's body rect and scrolled through `info_scroll`, so a document of any
length is readable. An explicit `\n\n` produces a real blank line rather than being swallowed —
that is the only paragraph separator the library understands, and it applies to the wrapped
single-paragraph paths too.

A line is measured *before* it is committed, so no glyph ever overflows its column.

Wrapped lines are copied into a per-frame text arena on the context (16 KiB), not into per-command
storage: a 588 px caption line in Cyrillic is ~290 bytes, the backend walks the command list after
layout returns, and a scrolled info body can contribute several dozen lines in one frame.

Non-goals, deliberately: no shaping or bidi reordering (Arabic and Hebrew read in logical order,
not visual), no pluralization, no numeric or date localization, and no IME or text input. The menu
is controller-driven by design.