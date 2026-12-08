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

# One manifest drives the Metal, Vulkan and FreeType/Vulkan snapshot sets. Each row carries its
# scene, theme, layout, language, state and modifiers; see preview/shots.txt.
snapshot: $(PREVIEW) preview/shots.txt
	@mkdir -p $(SNAPDIR)
	$(PREVIEW) --shots preview/shots.txt --target metal --shots-out $(SNAPDIR)

# The same manifest through the Vulkan backend (MoltenVK on a development Mac). Rows tagged v
# are rendered here; the f subset is built by snapshot-vk-ft. 01 also has a classic-render-pass
# variant, so the two Vulkan paths must agree with each other as well as with Metal.
snapshot-vk: $(PREVIEW) preview/shots.txt
	@mkdir -p $(SNAPDIR_VK)
	$(PREVIEW) --shots preview/shots.txt --target vk --shots-out $(SNAPDIR_VK)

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

snapshot-vk-ft: $(BUILD)/ft/velum_preview preview/shots.txt
	@mkdir -p $(SNAPDIR_FT)
	$(BUILD)/ft/velum_preview --shots preview/shots.txt --target ft --shots-out $(SNAPDIR_FT)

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