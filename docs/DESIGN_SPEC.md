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
   disappear for lack of space. Rows with the same control width share one marker column.
3. **Options are never truncated.** A `SEGMENTED` control whose options do not fit their equal
   cells degrades to the list-backed stepper. Only labels and single values may ellipsise.
4. **Paging is explicit.** Any surface with more than one page shows its position and the input
   that changes it: `‹ n / m ›` in the footer plus a `← / →` hint (`L2 / R2` also work). No bare
   numbers.
5. **One visual grammar.** Pills mean every option is visible; `‹` / `›` mean "step to the
   previous / next option"; `▾` means "A opens the full list"; a check means "this is the
   current value"; `‹ n / m ›` means paging. A list-backed value is never edited blind: the
   focused row shows its step availability and emphasizes `▾`; an arrow that cannot be used is
   hidden but keeps its slot, so the value never shifts; `A` always opens the complete list.
6. **Token and grid discipline.** Three type sizes, a `4, 8, 12, 16, 24, 32 dp` grid, no
   half-step font sizes (no `0.82 × caption`) and no ad-hoc alphas. Derived chrome may combine
   tokens (a border is `warn` at 60% opacity); it may not invent a new ramp.
7. **Focus uses emphasis, never movement.** A focus state never moves or hides content: the list
   marker keeps its reserved slot and stays visible, turning `accent` on the focused row, while
   step arrows appear beside it. The value column is identical in every focus and boundary
   state. Colour carries the emphasis (accent = focused/actionable, secondary = at rest, disabled =
   unavailable). "State before decoration" still holds: a list entry is always true, so its
   marker is always present.
8. **Long values scroll after a dwell.** Two surfaces ticker: the focused list-backed value in
   the root list, and the selected option in a list overlay. When the text is wider than its
   column it waits `ticker_delay`, then scrolls horizontally at `ticker_speed` with `ticker_gap`
   between repeats. Focus, selection, value or page changes restart the dwell; closing the
   overlay hands it back to the focused row, and closing the menu stops it; a fitting value never
   animates. Unfocused rows stay ellipsised.
9. **Hit testing is pure geometry.** The layout registers hit zones from the same rectangles it
   draws; a hit query never changes page, focus, selection or ticker state. Input consumes the
   result.
10. **Pointer and gamepad share one semantic model.** A tap calls the same action as the gamepad;
    there is no second state machine. DOWN locates and focuses, UP on the same target activates,
    and a drag or target mismatch cancels. A vertical drag on the root list scrolls it; wheel and
    touch pass either end through the same bounded rubber band and spring back.
11. **Every invariant is enforced.** Each rule above has a unit test or a snapshot in
   `build/snapshots`; a visual change updates the matching one in the same change.
12. **Motion is spring, and it settles.** Every animated value (except the long-value ticker in
   invariant 8, which is deliberately time-parameterised) is a `velum_spring_t` channel with its own
   rest band, never `lerp(t / duration)` and never a fixed duration (§6). A spring reaches rest
   exactly, so `velum_want_frame()` returns false and an idle menu costs no frames. Opening,
   closing, retargeting mid-flight and dropped frames all behave the same, and every spring and
   ticker parameter comes from `velum_theme_t`. The one other time-parameterised channel is the
   controller test's hold-to-exit bar (§8): its linear progress is bounded by `padtest_exit_hold`
   and it exists only while the button is held.

## 1. Scale and grid

```
ui_scale = clamp(viewport_height_px / 720.0, 0.85, 2.5) * user_scale
```

A 1080p phone lands at 1.5, a 720p handheld at 1.0, a 4K desktop at the 2.5 clamp.

Grid: `4, 8, 12, 16, 24, 32 dp`. Every margin, gap and padding is one of these. Nothing between.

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
| `switch_h` | 32 dp | switch pill height cap |
| `switch_aspect` | 1.82 | switch pill width / height |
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

A custom theme may leave any geometry, spring or ticker field at 0; `velum_theme_complete()` then
fills it from the built-in default. Colors are never defaulted — what the host supplies is used
verbatim. `ticker_delay`, `ticker_speed`, `ticker_gap`, `scroll_over`, `scroll_resist`,
`scroll_over_delay`, `omega_scroll_band`, `zeta_scroll_band`, `omega_toast`, `zeta_toast`,
`omega_modal` and `zeta_modal` were appended to `velum_theme_t`; hosts must recompile against the
new header. `padtest_w`, `padtest_h` and `padtest_exit_hold` were appended later for the
controller-test surface and follow the same rule: a zero value is filled from the built-in
default.

Derived chrome composes the tokens above; it adds no geometry fields:

| Element | Composition |
|---|---|
| restart badge | height `line_caption + 8 dp`; width `measure(badge) + badge_pad_x`; right edge at the label column's right edge; label capped at `slot - button_gap`; transparent fill, 1 dp `warn` border at 60% opacity, `warn` caption text |
| overlay check | size `type_body`; right edge `pad_x` inside the overlay border; option text stops `8 dp` before the check |
| overlay pager | height `line_caption + 16 dp`; `‹`, counter, `›` separated by `8 dp`, centred; the first/last arrow is `text_disabled`, the rest `accent` |
| list-backed value (`DROPDOWN`, `PAGED_LIST`, collapsed `SEGMENTED`) | `42%` column: `[‹ 16] [4] [value] [4] [› 16] [4] [▾ 16]`; value `type_body`, glyphs `type_title`; every slot is always reserved; `▾` is always visible (focused `accent`, unfocused `text_secondary`, disabled `text_disabled`); a focused row also shows `‹`/`›`, omitting a boundary arrow |
| controller test | device pill: `surface_sunken` + 1 dp `accent` at 55% opacity, `accent` caption; Close: `surface_sunken` + 1 dp `hairline_strong`, `text_primary` body; hold bar: `surface_sunken` track + `accent` fill at `slider_track_h`, drawn **only while holding**; diagram: `surface_sunken` body with `surface_raised` controls that turn `accent` when active, stick wells with a `hairline` rest crosshair and an `accent` thumb on motion/click, `lt`/`rt` analog bars with a percentage read-out |

`modal_h` is a *minimum*: the dialog grows when the wrapped confirm body would otherwise reach
the button row, and is clamped to the safe rect. A theme cannot make a body collide with its own
buttons.

## 3c. Localized chrome

Strings the library draws itself (not game content) come from `velum_strings_t` in the config.
Each field is independent: a NULL field falls back to its English default, so a locale may translate
only the hint bar or only the modal buttons. The full set is: the four hint-bar slots, `cancel`,
`confirm`, `restart_badge`, `settings_title`, `confirm_title`, `reset_to_default`,
`page_counter_format` (a two-int printf format), and `hint_page` (the `← / →` paging slot shown
only inside a multi-page overlay; `L2 / R2` still page). `padtest_title`, `padtest_close`,
`padtest_hold_exit` and `padtest_hint` belong to the controller test; `padtest_hold_exit` is
family-aware when left NULL (`Hold ○ to exit` on PlayStation, `Hold A to exit` on Switch,
`Hold B to exit` otherwise) so a host that only sets `gamepad_type` still gets the right glyph.
Content strings — labels, subtitles, badges, option names —
are never in this table; they are the host's schema. The controller-test fields and `hint_page`
were appended to `velum_strings_t`, so a host must recompile against the new header; a config
built from the old struct falls back to English chrome rather than reading past its end.


## 3. Color (Console Obsidian — default)

Authored as sRGB hex; converted to linear at load. Alpha is straight (non-premultiplied) in the
theme struct; the renderer premultiplies.

| Token | Value | Use |
|---|---|---|
| `bg_dim` | `#080A10` @ 0.56 | darkening over the frozen frame |
| `bg_vignette` | `#000000` @ 0.35 | radial vignette at the frame edge |
| `surface` | `#181C26` @ 0.90 | panel glass |
| `surface_raised` | `#222736` @ 0.92 | modal, dropdown popup, focused row |
| `surface_sunken` | `#0E1118` @ 0.55 | slider track, inset wells |
| `hairline` | `#FFFFFF` @ 0.11 | 1 dp top-lit border |
| `hairline_strong` | `#FFFFFF` @ 0.22 | 1 dp border on raised surfaces |
| `text_primary` | `#F2F5FA` @ 1.00 | labels, titles |
| `text_secondary` | `#9AA4B8` @ 1.00 | subtitles, values at rest, hints |
| `text_disabled` | `#5C6478` @ 1.00 | disabled rows |
| `accent` | `#4CC2FF` @ 1.00 | focus ring, active tab, slider fill, switch on |
| `accent_soft` | `#4CC2FF` @ 0.18 | focus pill background |
| `warn` | `#FFB84D` @ 1.00 | "restart required" badge |
| `danger` | `#FF5C6C` @ 1.00 | destructive action, error toast |
| `toast_bg` | `#0B0E14` @ 0.94 | toast surface |

`Horizon Slate` differs only in `surface` `#2A3340` @ 0.92, `accent` `#2EE59D`, `accent_soft`
`#2EE59D` @ 0.16, and a lighter `bg_dim` `#0A0E14` @ 0.45.

Both panel alphas are set by the contrast floor in §10, not by taste: at 0.76 a pure-white game
frame left too much luminance under the glass and `text_primary` fell to 4.8:1. The 0.90 / 0.92
values are the smallest alphas that clear 7:1 over a white frame while keeping the panel
translucent.

## 4. Elevation

| Token | Value |
|---|---|
| `shadow_blur` | 28 dp |
| `shadow_offset_y` | 8 dp |
| `shadow_alpha` | 0.45 |
| `glow_width` | 2 dp (focus ring) |
| `glass_blur` | Dual-Kawase, 2 levels, half resolution |
| `glass_samples` | 4 taps (bilinear, offset by 0.5 texel) |

Shadows are analytic: a Gaussian of `shadow_blur` evaluated from the SDF, not a blurred bitmap.

## 5. Layout presets

### `VELUM_LAYOUT_DRAWER_LEFT` (PS5 Control Center)

```
┌──────────────────────────────────────────────────────────┐
│ ┌──── rail 56 ────┐┌──────── drawer 440 ────────┐        │
│ │  ◉  ⟳          ││  Graphics                  │        │
│ │  ◉              ││  ──────────────────────    │        │
│ │  ◉              ││  Super Resolution    [On]  │        │
│ │  ◉              ││  Sharpness  ────●────      │        │
│ │                 ││  FPS Target    ‹ 60 ›      │        │
│ └─────────────────┘└────────────────────────────┘        │
│  [A] Select   [B] Back   [X] Reset   [L1/R1] Category     │
└──────────────────────────────────────────────────────────┘
```

- Drawer is inset `24 dp` from the top/left/bottom safe insets; width `440 dp`.
- Category rail: `56 dp`, pill indicator `3 dp` wide, accent colored, spring-followed.
- Rows: `56 dp` tall, `8 dp` vertical gap, focus pill fills the row.
- Button hint bar: bottom, `type_caption`, `text_secondary` for the whole line, glyphs included.
  There is no separate glyph layer and no accent emphasis in the hint bar.

### `VELUM_LAYOUT_CARD_CENTER` (Switch Settings)

```
┌──────────────────────────────────────────────────────┐
│ ┌── sidebar 200 ──┐ ┌──────── content ─────────────┐ │
│ │ ▸ Graphics      │ │  Graphics                    │ │
│ │   Performance   │ │  Super Resolution     [On]   │ │
│ │   Cheats        │ │  Sharpness   ───●─────       │ │
│ └─────────────────┘ └──────────────────────────────┘ │
│   [A] Confirm   [B] Back                            │
└──────────────────────────────────────────────────────┘
```

- Card `760 x 480 dp`, centered, clamped to the safe area minus `24 dp`.
- Sidebar `200 dp`; selected entry gets `surface_raised` + `accent` left bar `3 dp`.
- Content scrolls under a `24 dp` fade mask at top and bottom.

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
| normalized 0..1 or index (`panel`, `tab_anim`, `page_anim`, `overlay_anim`, `overlay_sel_anim`, `overlay_page_anim`, `toast_y`, widget springs) | `< 0.002` | `< 0.02 /s` |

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
| toast enter/exit | 26 | 0.95 | scale `0.96 → 1.0`, vertical rise, alpha |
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

Analog stick: engage at `|axis| > 0.45`, release at `< 0.25`, direction re-engage requires
returning below `0.25`. This hysteresis stops a resting thumb from scrolling forever.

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
  pending. At rest it returns false and the host may stop presenting entirely (0 fps idle).
- Every animated value is snapped, not started from zero, on the first open and after a schema
  swap, so a freshly opened menu does not fly in from a stale position. `velum_request_close()`
  likewise clears the toast and ticker immediately and snaps the toast offset to rest.
- An overlay or modal that is still entering is **interactive**: its close is a retarget of the same
  spring, not a restart.
- The baseline used by the restart badge and `needs_restart()` is captured on the **first** open
  of a schema and re-captured when the host swaps the schema while the menu is open. Closing and
  reopening the menu keeps it; a game restart is a new context and a new baseline.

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

Pointer/touch is implemented and shares these semantic actions. A press locates, a release on the
same target activates, a drag or a target mismatch cancels. Hover is not implemented.

### Root list (no overlay open)

| Input | Effect |
|---|---|
| `Up` / `Down` | move focus to previous/next **visible** item, with repeat |
| `Left` / `Right` | adjust the focused item (`SWITCH` toggles, `SEGMENTED`/`DROPDOWN` step, `SLIDER` steps by `step_f`, `PAGED_LIST` pages) |
| `A` | `ROW` with confirm → push modal; `ROW` without → fire action; `DROPDOWN`/`PAGED_LIST` → push overlay; a `SEGMENTED` row drawn as a stepper → push overlay; a full pill strip → no-op |
| `B` | at root → request close; with a non-root page → no-op (there is no page stack in v1) |
| `X` | focused item back to `default_val` if `has_default`; toast "Reset to default" |
| `Y` | reserved (no-op in v1, must not steal focus) |
| `L1` / `R1` | previous/next category, focus resets to first visible item |
| `L2` / `R2` | page the focused `PAGED_LIST`, otherwise no-op |
| `Menu` | request close |

Left-stick navigation is **not implemented**: `velum_gamepad_t` carries `lx/ly/rx/ry`, but the
core and the previewer do not read them yet. A host that wants stick navigation must quantize
the axis to the directional bits itself; a core-side deadzone/hysteresis contract is a separate
design decision.

### Per widget

| Widget | `Left` / `Right` | `A` | Notes |
|---|---|---|---|
| `ROW` | no-op | action / push modal | `right_badge` shows state text, never editable |
| `SWITCH` | toggle (spring animates thumb) | toggle | `Left`/`Right` both toggle, never depend on order |
| `SEGMENTED` | previous / next option, clamped at ends (no wraparound) | no-op as pills; push overlay when collapsed | emits `VELUM_SFX_TICK` per step |
| `SLIDER` | −/+ `step_f`, clamped, `VELUM_SFX_TICK` on change | no-op | holding accelerates after 8 steps |
| `DROPDOWN` | previous / next option while closed | push overlay | overlay captures all input |
| `PAGED_LIST` | previous / next option while closed | push overlay | `L2`/`R2` page in place |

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

### `DROPDOWN` / `PAGED_LIST` / collapsed `SEGMENTED` overlay (pushed)

| Input | Effect |
|---|---|
| `Up` / `Down` | move selection inside the overlay; the page follows the selection, so it is always visible |
| `Left` / `Right` or `L2` / `R2` | page a multi-page overlay; the selection moves to that page's first row |
| `A` | commit selection, pop overlay |
| `B` | pop overlay, **keep the menu open**, value unchanged |
| anything else | no-op — the overlay must not leak input to the root list |

An overlay opens on the page of its current value. Every overlay with more than one page (a
`DROPDOWN` over eight options auto-pages) draws `‹ n / m ›` and adds `hint_page` to the hint bar;
the hint says `← / →`, while `L2`/`R2` keep working as an alternative. A selected option wider
than its column dwells and then scrolls (§6); changing selection or page restarts the dwell.

### `CONFIRM_MODAL` (pushed)

| Input | Effect |
|---|---|
| `Left` / `Right` / `Up` / `Down` | move between the two buttons |
| `A` | fire the focused button, pop modal (`on_action` for confirm) |
| `B` | pop modal, keep menu open, **no action** |
| open focus | **Cancel** when `confirm_destructive`, otherwise **Confirm** |

The hint bar advertises only actions that work on the current surface: four slots at the root,
select/back (plus `hint_page` when paged) in a list overlay, select/back in a modal, and the
read-only hint plus the hold-to-exit hint in the controller test.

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

### `TOAST`

Non-modal. Never takes focus, never blocks input, never appears in the focus order. Duration is
the caller's `duration_ms`, default `2200 ms`, exits on its own.

### `CLOSING_WAIT_RELEASE`

Captures **everything** and drops it. Exits when no button is held (plus spring settled), or at the
`500 ms` timeout. Nothing from this window may reach the game or the next menu open.

### Pointer and touch

Coordinates are display pixels. A press remembers `surface + part + item + index`; activation
requires the UP to resolve to the same tuple. DOWN focuses the root row it hits; it never
activates. A drag or a target mismatch cancels.

| Event | Root | Overlay | Modal |
|---|---|---|---|
| DOWN | tab: record; row/control: record + focus; slider track/knob: focus, begin drag, set value | row: select; pager/blank: record | button: select; blank: record |
| MOVE | slider drag updates the value (clamped, quantized by `step_f`); a vertical drag on the list scrolls it | ignored | ignored |
| UP, same target | activate (below) | row: commit; pager: page | button: confirm / cancel |
| UP, mismatched target | cancel | cancel | cancel |
| UP outside (DOWN also outside) | close menu | close overlay, keep menu | close modal, keep menu |
| SCROLL | move the root list | ignored | ignored |

In the controller test, only two pointer targets exist: the Close button pops the surface, and an
outside tap pops it as well. Every other point inside the panel is inert, because the diagram is a
read-out rather than a set of controls.

An UP outside with no preceding press also closes the current surface.

SCROLL and a vertical root drag own the list until the next gamepad press or pointer DOWN, and
focus-follow is suspended so the list can reach either end without the spring fighting the
focused row. The focused row may therefore leave the viewport during the gesture; the next focus
input re-centres it.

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
| row label | the row's `A` semantics, except `SLIDER` is inert and a pill strip is Left/Right-only |
| switch pill | toggle |
| segmented cell | select that option |
| stepper left / right | step one option |
| stepper value / list opener | open the overlay on the current value |
| slider track / knob | nothing (DOWN/MOVE already set the value) |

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
  with its value/list-opener as the primary pointer target (see §8).
- No layout may place content inside `safe_insets`. A test asserts the drawer/card rect lies
  within the safe rect for a set of aspect ratios and insets.

## 11. Text and localization

Content and chrome strings are UTF-8 and owned by the host; the core stores no locale. Glyphs are
rasterized on demand through the platform font cascade, so the library ships no font and no
pre-baked atlas. A `locale` hint (BCP 47) in the config selects the right CJK variant for shared
Han characters; leaving it NULL uses the platform default.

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

A `confirm_body` is the only multi-line run. It is broken on spaces, and — because Chinese,
Japanese and Korean have none — on every CJK codepoint boundary as well, honouring explicit `\n`.
A body is clamped to 3 lines; the last line is handed to the single-line path, so it fills the
column and ends in U+2026 when the text continues. The dialog grows to hold the lines it actually
needs (§3b). A line is measured *before* it is committed, so no glyph ever overflows its column.

Wrapped lines are copied into a per-frame text arena on the context (8 KiB), not into per-command
storage: a 588 px caption line in Cyrillic is ~290 bytes, and the backend walks the command list
after layout returns.

Non-goals, deliberately: no shaping or bidi reordering (Arabic and Hebrew read in logical order,
not visual), no pluralization, no numeric or date localization, and no IME or text input. The menu
is controller-driven by design.