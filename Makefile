# VelumUI — macOS / Linux-C build.
#
#   make            libvelum.dylib, libvelum.a, the previewer
#   make test       headless logic tests + a dlopen check of the real artifact
#   make snapshot   offscreen Metal PNGs in build/snapshots/
#   make preview    run the interactive previewer
#   make clean
#
# The core is strict C11 with -Werror. Objective-C is confined to the Metal backend and the
# previewer, and is compiled without ARC because both use manual retain/release.

CC      ?= clang
BUILD   := build

CORE_SRC := src/velum_spring.c src/velum_theme.c src/velum_core.c src/velum_input.c \
            src/velum_layout.c src/velum_widgets.c src/velum_overlay.c src/velum_padtest.c \
            src/velum_info.c
CORE_OBJ := $(patsubst src/%.c,$(BUILD)/%.o,$(CORE_SRC))
VK_OBJ   := $(BUILD)/velum_vk_stub.o
MTL_OBJ  := $(BUILD)/velum_metal.o

CSTD   := -std=c11
WARN   := -Wall -Wextra -Werror
INC    := -Iinclude -Isrc
CFLAGS := $(CSTD) $(WARN) -O2 -g -fPIC -fvisibility=hidden $(INC) -D_GNU_SOURCE
OBJCFLAGS := $(WARN) -O2 -g -fPIC -fvisibility=hidden -fno-objc-arc $(INC)

DYLIB := $(BUILD)/libvelum.dylib
STLIB := $(BUILD)/libvelum.a
PREVIEW := $(BUILD)/velum_preview
TESTBIN := $(BUILD)/test_core

METAL_FW := -framework Metal -framework Foundation -framework CoreText -framework CoreGraphics
FRAMEWORKS := $(METAL_FW) -lpthread

SNAPDIR := $(BUILD)/snapshots

.PHONY: all test snapshot preview preview-edge preview-case clean run-snapshot
all: $(DYLIB) $(STLIB) $(PREVIEW)

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_vk_stub.o: src/vk/velum_vk_stub.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_metal.o: src/metal/velum_metal.m | $(BUILD)
	$(CC) $(OBJCFLAGS) -MMD -MP -c $< -o $@

# Header dependencies, so a struct change in velum_internal.h rebuilds every consumer.
-include $(wildcard $(BUILD)/*.d)

$(DYLIB): $(CORE_OBJ) $(VK_OBJ) $(MTL_OBJ)
	$(CC) -dynamiclib -install_name @rpath/libvelum.dylib -o $@ $^ $(FRAMEWORKS)

$(STLIB): $(CORE_OBJ) $(VK_OBJ)
	@rm -f $@
	ar rcs $@ $^

$(TESTBIN): tests/test_core.c tests/stub_metal.c $(CORE_OBJ) $(VK_OBJ) | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -MF $(BUILD)/test_core.d -o $@ tests/test_core.c tests/stub_metal.c $(CORE_OBJ) $(VK_OBJ) -lpthread

$(PREVIEW): preview/mac_preview.m $(DYLIB)
	$(CC) $(OBJCFLAGS) -MMD -MP -MF $(BUILD)/velum_preview.d -o $@ $< -L$(BUILD) -lvelum -Wl,-rpath,@loader_path \
		-framework Cocoa -framework Metal -framework QuartzCore -framework ImageIO \
		-framework CoreGraphics -framework CoreText -framework CoreVideo \
		-framework GameController

test: $(TESTBIN) $(DYLIB)
	@$(TESTBIN)

snapshot: $(PREVIEW)
	@mkdir -p $(SNAPDIR)
	$(PREVIEW) --headless --out $(SNAPDIR)/01_ps5_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/02_switch_card_en.png \
		--preset card --theme slate --lang en --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/03_confirm_modal_toast.png \
		--preset drawer --theme obsidian --lang zh --modal --toast --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/04_unorm_gamma_check.png \
		--preset drawer --theme obsidian --lang zh --srgb 0 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/05_long_label_de.png \
		--preset drawer --theme obsidian --lang en --long --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/06_restart_badge_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --changed --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/06_restart_badge_tablet_en.png \
		--preset card --theme slate --lang en --changed --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/07_segmented_collapse_phone.png \
		--preset drawer --theme obsidian --lang zh --long-segmented --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/08_overlay_paged_card.png \
		--preset card --theme obsidian --lang zh --paged --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/09_overlay_dropdown_card.png \
		--preset card --theme slate --lang en --dropdown --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/10_select_stepper_drawer.png \
		--preset drawer --theme obsidian --lang zh --stepper --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/11_select_stepper_last.png \
		--preset drawer --theme obsidian --lang zh --stepper-last --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/12_select_stepper_card.png \
		--preset card --theme slate --lang en --stepper --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/13_paged_mid_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case paged-mid --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/14_paged_last_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case paged-last --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/15_autopage_first_card_en.png \
		--preset card --theme slate --lang en --case autopage-first --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/16_autopage_last_card_en.png \
		--preset card --theme slate --lang en --case autopage-last --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/17_long_value_stepper_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case long-value --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/18_long_option_overlay_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case long-overlay --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/19_long_label_card_de.png \
		--preset card --theme slate --lang en --long --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/20_long_confirm_modal_phone_en.png \
		--preset drawer --theme obsidian --lang en --long --modal --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/21_single_option_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case single --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/22_disabled_rows_card_en.png \
		--preset card --theme slate --lang en --case disabled --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/23_long_subtitle_badge_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case long-label --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/24_long_segmented_card_en.png \
		--preset card --theme slate --lang en --long-segmented --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/25_long_option_ticker_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case long-ticker --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/26_long_value_ticker_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case long-value-ticker --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/27_switch_hint_zh.png \
		--preset drawer --theme obsidian --lang zh --type switch --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/28_ps_hint_zh.png \
		--preset drawer --theme obsidian --lang zh --type playstation --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/29_padtest_xbox_en.png \
		--preset drawer --theme obsidian --lang en --type xbox --pad-test --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/30_padtest_ps_zh.png \
		--preset drawer --theme obsidian --lang zh --type playstation --pad-test --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/31_padtest_switch_card_en.png \
		--preset card --theme slate --lang en --type switch --pad-test --pad-test-hold --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/32_cheats_empty_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --cheats-empty --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/33_cheats_loaded_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --cheats-loaded --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/34_cheats_loaded_card_en.png \
		--preset card --theme slate --lang en --cheats-jump --srgb 1 --size 2560x1600
	$(PREVIEW) --headless --out $(SNAPDIR)/35_info_modal_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --cheats-detail --srgb 1 --size 2400x1080

preview: $(PREVIEW)
	$(PREVIEW)

# The interactive Edge page, and a shortcut into one named scenario.
preview-edge: $(PREVIEW)
	$(PREVIEW) --edge

preview-case: $(PREVIEW)
	@test -n "$(CASE)" || { echo "usage: make preview-case CASE=paged-mid"; exit 1; }
	$(PREVIEW) --case $(CASE)

clean:
	rm -rf $(BUILD)