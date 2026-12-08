# VelumUI — macOS / Linux-C build.
#
#   make                libvelum.dylib, libvelum.a, the previewer
#   make test           headless logic tests + a dlopen check of the real artifact
#   make snapshot       offscreen Metal PNGs in build/snapshots/
#   make snapshot-vk    the same frames through the Vulkan backend (MoltenVK) in build/snapshots_vk/
#   make snapshot-vk-ft the Vulkan snapshots again with FreeType instead of CoreText
#   make shaders        regenerate src/vk/velum_vk_spv.h from src/vk/shaders/
#   make check-shaders  fail when the checked-in SPIR-V header is stale
#   make preview        run the interactive previewer
#   make clean
#
# The core is strict C11 with -Werror. Objective-C is confined to the Metal backend and the
# previewer, and is compiled without ARC because both use manual retain/release.
#
# Two facts about this file are load-bearing:
#   * nothing links libvulkan — the Vulkan backend resolves every entry point through the host;
#   * libvelum.dylib carries the CoreText rasterizer, while the static archive and the test binary
#     take the FreeType-free stub so `make test` needs no font framework at all.

CC      ?= clang
BUILD   := build

CORE_SRC := src/velum_spring.c src/velum_theme.c src/velum_core.c src/velum_input.c \
            src/velum_layout.c src/velum_widgets.c src/velum_overlay.c src/velum_toast.c \
            src/velum_padtest.c src/velum_info.c src/velum_atlas.c \
            src/velum_schema.c src/velum_canvas.c
CORE_OBJ := $(patsubst src/%.c,$(BUILD)/%.o,$(CORE_SRC))
VK_OBJ      := $(BUILD)/velum_vk.o $(BUILD)/velum_vk_res.o $(BUILD)/velum_vk_pipe.o
FONT_CT     := $(BUILD)/velum_font_ct.o
FONT_NUL    := $(BUILD)/velum_font_null.o
VK_HOST_OBJ := $(BUILD)/vk_host.o
FRAME_OBJ   := $(BUILD)/frame.o
MTL_OBJ     := $(BUILD)/velum_metal.o
# The previewer's scenario tree is plain C11, so it builds without any framework.
SCENARIOS_OBJ := $(BUILD)/scenarios.o

# The headless suite: shared harness plus one file per concern, and the Metal stub that lets
# the backend-attach cases run with no GPU.
TEST_SRC := tests/test_harness.c tests/test_motion.c tests/test_input.c tests/test_layout.c \
            tests/test_surfaces.c tests/test_schema_abi.c tests/test_main.c tests/stub_metal.c
TEST_OBJ := $(patsubst tests/%.c,$(BUILD)/tests/%.o,$(TEST_SRC))

CSTD   := -std=c11
WARN   := -Wall -Wextra -Werror
INC    := -Iinclude -Isrc
CFLAGS := $(CSTD) $(WARN) -O2 -g -fPIC -fvisibility=hidden $(INC) -D_GNU_SOURCE
OBJCFLAGS := $(WARN) -O2 -g -fPIC -fvisibility=hidden -fno-objc-arc $(INC)

DYLIB := $(BUILD)/libvelum.dylib
STLIB := $(BUILD)/libvelum.a
PREVIEW := $(BUILD)/velum_preview
TESTBIN := $(BUILD)/test_core

METAL_FW := -framework Metal -framework Foundation -framework CoreFoundation \
            -framework CoreText -framework CoreGraphics
FRAMEWORKS := $(METAL_FW) -lpthread

SNAPDIR    := $(BUILD)/snapshots
SNAPDIR_VK := $(BUILD)/snapshots_vk
SNAPDIR_FT := $(BUILD)/snapshots_vk_ft

# FreeType prefix for `make snapshot-vk-ft`; override to point at another build.
FT_PREFIX ?= /opt/homebrew/opt/freetype

.PHONY: all test snapshot snapshot-vk snapshot-vk-ft shaders check-shaders \
        preview preview-edge preview-case clean

all: $(DYLIB) $(STLIB) $(PREVIEW)

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_vk.o: src/vk/velum_vk.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_vk_res.o: src/vk/velum_vk_res.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_vk_pipe.o: src/vk/velum_vk_pipe.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(FONT_CT): src/velum_font.c | $(BUILD)
	$(CC) $(CFLAGS) -DVELUM_FONT_CORETEXT -MMD -MP -c $< -o $@

$(FONT_NUL): src/velum_font.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(VK_HOST_OBJ): preview/vk_host.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(SCENARIOS_OBJ): preview/scenarios.c preview/scenarios.h | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(FRAME_OBJ): preview/frame.c preview/frame.h | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/tests:
	@mkdir -p $(BUILD)/tests

$(BUILD)/tests/%.o: tests/%.c tests/test_harness.h | $(BUILD)/tests
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_metal.o: src/metal/velum_metal.m | $(BUILD)
	$(CC) $(OBJCFLAGS) -MMD -MP -c $< -o $@

# Header dependencies, so a struct change in velum_internal.h rebuilds every consumer.
-include $(wildcard $(BUILD)/*.d)
-include $(wildcard $(BUILD)/tests/*.d) $(wildcard $(BUILD)/ft/*.d)

$(DYLIB): $(CORE_OBJ) $(VK_OBJ) $(FONT_CT) $(MTL_OBJ)
	$(CC) -dynamiclib -install_name @rpath/libvelum.dylib -o $@ $^ $(FRAMEWORKS)

$(STLIB): $(CORE_OBJ) $(VK_OBJ) $(FONT_NUL)
	@rm -f $@
	ar rcs $@ $^

$(TESTBIN): $(TEST_OBJ) $(CORE_OBJ) $(VK_OBJ) $(FONT_NUL) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(TEST_OBJ) $(CORE_OBJ) $(VK_OBJ) $(FONT_NUL) -lpthread

$(PREVIEW): preview/mac_preview.m $(SCENARIOS_OBJ) $(VK_HOST_OBJ) $(FRAME_OBJ) $(DYLIB)
	$(CC) $(OBJCFLAGS) -MMD -MP -MF $(BUILD)/velum_preview.d -o $@ preview/mac_preview.m \
		$(SCENARIOS_OBJ) $(VK_HOST_OBJ) $(FRAME_OBJ) -L$(BUILD) -lvelum -Wl,-rpath,@loader_path \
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
	$(PREVIEW) --headless --out $(SNAPDIR)/36_toast_stack_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --toast-stack --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/37_toast_combat_closed_en.png \
		--preset drawer --theme obsidian --lang en --toast-combat --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/38_toast_bottom_right_card_en.png \
		--preset card --theme slate --lang en --toast-stack --toast-anchor bottom-right \
		--srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/39_parchment_drawer_zh.png \
		--preset drawer --theme parchment --lang zh --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/40_parchment_card_en.png \
		--preset card --theme parchment --lang en --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/41_parchment_modal_toast_zh.png \
		--preset drawer --theme parchment --lang zh --modal --toast --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/42_parchment_overlay_card_zh.png \
		--preset card --theme parchment --lang zh --paged --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/43_blackout_drawer_zh.png \
		--preset drawer --theme blackout --lang zh --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/44_gunmetal_card_en.png \
		--preset card --theme gunmetal --lang en --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/45_phosphor_drawer_en.png \
		--preset drawer --theme phosphor --lang en --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/46_rail_action_card_zh.png \
		--preset card --theme obsidian --lang zh --rail-action --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --out $(SNAPDIR)/47_rail_action_focus_drawer_en.png \
		--preset drawer --theme slate --lang en --rail-action --case rail-focus --srgb 1 --size 2400x1080

# The same scenarios, recorded by the Vulkan backend through MoltenVK. The flags are identical to
# `snapshot` above, plus --backend vulkan, so a pixel diff measures the two renderers and nothing
# else. 01 is rendered twice: once with dynamic rendering and once through a classic render pass,
# because the two paths must agree with each other as well as with Metal.
snapshot-vk: $(PREVIEW)
	@mkdir -p $(SNAPDIR_VK)
	$(PREVIEW) --headless --backend vulkan --vk-dynamic 1 --out $(SNAPDIR_VK)/01_ps5_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --vk-dynamic 0 --out $(SNAPDIR_VK)/01_ps5_drawer_zh_rp.png \
		--preset drawer --theme obsidian --lang zh --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/02_switch_card_en.png \
		--preset card --theme slate --lang en --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/03_confirm_modal_toast.png \
		--preset drawer --theme obsidian --lang zh --modal --toast --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/04_unorm_gamma_check.png \
		--preset drawer --theme obsidian --lang zh --srgb 0 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/06_restart_badge_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --changed --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/08_overlay_paged_card.png \
		--preset card --theme obsidian --lang zh --paged --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/26_long_value_ticker_phone_zh.png \
		--preset drawer --theme obsidian --lang zh --case long-value-ticker --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/29_padtest_xbox_en.png \
		--preset drawer --theme obsidian --lang en --type xbox --pad-test --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/33_cheats_loaded_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --cheats-loaded --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/35_info_modal_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --cheats-detail --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/36_toast_stack_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --toast-stack --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/37_toast_combat_closed_en.png \
		--preset drawer --theme obsidian --lang en --toast-combat --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/38_toast_bottom_right_card_en.png \
		--preset card --theme slate --lang en --toast-stack --toast-anchor bottom-right \
		--srgb 1 --size 1920x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/39_parchment_drawer_zh.png \
		--preset drawer --theme parchment --lang zh --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/40_parchment_card_en.png \
		--preset card --theme parchment --lang en --srgb 1 --size 1920x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/46_rail_action_card_zh.png \
		--preset card --theme obsidian --lang zh --rail-action --srgb 1 --size 2400x1080
	$(PREVIEW) --headless --backend vulkan --out $(SNAPDIR_VK)/47_rail_action_focus_drawer_en.png \
		--preset drawer --theme slate --lang en --rail-action --case rail-focus --srgb 1 --size 2400x1080

# The Android text path on a Mac: a second libvelum.dylib whose only difference is the FreeType
# rasterizer, plus a previewer binary that lives beside it so @loader_path picks it up. This is
# what proves the FreeType branch draws the same glyphs at the same baseline as CoreText.
$(BUILD)/ft:
	@mkdir -p $(BUILD)/ft

$(BUILD)/ft/velum_font_ft.o: src/velum_font.c | $(BUILD)/ft
	$(CC) $(CFLAGS) -DVELUM_FONT_FREETYPE -I$(FT_PREFIX)/include/freetype2 -MMD -MP -c $< -o $@

$(BUILD)/ft/vk_host.o: preview/vk_host.c | $(BUILD)/ft
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/ft/libvelum.dylib: $(CORE_OBJ) $(VK_OBJ) $(BUILD)/ft/velum_font_ft.o $(MTL_OBJ)
	$(CC) -dynamiclib -install_name @rpath/libvelum.dylib -o $@ $^ $(FRAMEWORKS) \
		-L$(FT_PREFIX)/lib -lfreetype -Wl,-rpath,$(FT_PREFIX)/lib

$(BUILD)/ft/scenarios.o: preview/scenarios.c preview/scenarios.h | $(BUILD)/ft
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/ft/frame.o: preview/frame.c preview/frame.h | $(BUILD)/ft
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/ft/velum_preview: preview/mac_preview.m $(BUILD)/ft/scenarios.o $(BUILD)/ft/vk_host.o $(BUILD)/ft/frame.o $(BUILD)/ft/libvelum.dylib
	$(CC) $(OBJCFLAGS) -o $@ preview/mac_preview.m $(BUILD)/ft/scenarios.o $(BUILD)/ft/vk_host.o $(BUILD)/ft/frame.o \
		-L$(BUILD)/ft -lvelum -Wl,-rpath,@loader_path \
		-framework Cocoa -framework Metal -framework QuartzCore -framework ImageIO \
		-framework CoreGraphics -framework CoreText -framework CoreVideo \
		-framework GameController

snapshot-vk-ft: $(BUILD)/ft/velum_preview
	@mkdir -p $(SNAPDIR_FT)
	$(BUILD)/ft/velum_preview --headless --backend vulkan --out $(SNAPDIR_FT)/01_ps5_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --srgb 1 --size 2400x1080
	$(BUILD)/ft/velum_preview --headless --backend vulkan --out $(SNAPDIR_FT)/02_switch_card_en.png \
		--preset card --theme slate --lang en --srgb 1 --size 1920x1080
	$(BUILD)/ft/velum_preview --headless --backend vulkan --out $(SNAPDIR_FT)/29_padtest_xbox_en.png \
		--preset drawer --theme obsidian --lang en --type xbox --pad-test --srgb 1 --size 2400x1080
	$(BUILD)/ft/velum_preview --headless --backend vulkan --out $(SNAPDIR_FT)/35_info_modal_drawer_zh.png \
		--preset drawer --theme obsidian --lang zh --cheats-detail --srgb 1 --size 2400x1080
	$(BUILD)/ft/velum_preview --headless --backend vulkan --out $(SNAPDIR_FT)/39_parchment_drawer_zh.png \
		--preset drawer --theme parchment --lang zh --srgb 1 --size 2400x1080
	$(BUILD)/ft/velum_preview --headless --backend vulkan --out $(SNAPDIR_FT)/40_parchment_card_en.png \
		--preset card --theme parchment --lang en --srgb 1 --size 1920x1080

# The embedded SPIR-V is generated from src/vk/shaders/; these targets keep it honest.
shaders:
	python3 tools/compile_vk_shaders.py

check-shaders:
	python3 tools/compile_vk_shaders.py --check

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