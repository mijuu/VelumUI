# VelumUI — macOS / Linux-C build.
#
#   make                libvelum.dylib, libvelum.a, the previewer (macOS)
#                       libvelum.so, libvelum.a               (Linux)
#   make test           headless logic tests + a dlopen check of the real artifact
#   make test-asan      the same suite built with ASan + UBSan, failing on any report
#   make check-vk-abi   prove src/vk/velum_vk_abi.h matches the real Vulkan headers
#   make pkgconfig      build/velum.pc for `pkg-config --cflags --libs velum`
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
#   * on macOS libvelum.dylib carries the CoreText rasterizer, while the static archive and the
#     test binary take the FreeType-free stub so `make test` needs no font framework at all.
#     On Linux the shared library takes FreeType when pkg-config finds it and the stub otherwise,
#     so a machine with no fonts still builds and still passes `make test`.
#
# The Darwin branch is the only place the previewer, the Metal backend and the snapshot sets
# exist: they are an Objective-C host, not part of the library, and Linux has no equivalent.

CC      ?= clang
BUILD   := build
UNAME_S := $(shell uname -s)

CORE_SRC := src/velum_spring.c src/velum_theme.c src/velum_core.c src/velum_input.c \
            src/velum_layout.c src/velum_widgets.c src/velum_overlay.c src/velum_toast.c \
            src/velum_padtest.c src/velum_info.c src/velum_atlas.c \
            src/velum_schema.c src/velum_canvas.c
CORE_OBJ := $(patsubst src/%.c,$(BUILD)/%.o,$(CORE_SRC))
VK_SRC      := src/vk/velum_vk.c src/vk/velum_vk_res.c src/vk/velum_vk_pipe.c
VK_OBJ      := $(BUILD)/velum_vk.o $(BUILD)/velum_vk_res.o $(BUILD)/velum_vk_pipe.o
FONT_CT     := $(BUILD)/velum_font_ct.o
FONT_NUL    := $(BUILD)/velum_font_null.o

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

STLIB := $(BUILD)/libvelum.a
TESTBIN := $(BUILD)/test_core

# What the test binary needs beyond the objects: dlopen for the ABI check on Linux, and the libm
# the springs and slider formatting use. macOS gets libSystem by default.
TEST_LIBS ?= -lpthread

# Where `make pkgconfig` points, and what version the .pc file claims. The version has one home,
# the VERSION file, so the .pc file, the release tree and a CI tag cannot disagree; `?=` keeps a
# `make VERSION=0.2.0` override available for a one-off local test.
PREFIX  ?= /usr/local
VERSION ?= $(strip $(shell cat VERSION 2>/dev/null || echo 0.1.1))

SNAPDIR    := $(BUILD)/snapshots
SNAPDIR_VK := $(BUILD)/snapshots_vk
SNAPDIR_FT := $(BUILD)/snapshots_vk_ft

.PHONY: all test test-asan check-vk-abi pkgconfig snapshot snapshot-vk snapshot-vk-ft \
        shaders check-shaders preview preview-edge preview-case clean

# `all` is defined per platform further down, after the shared object rules; naming it here keeps
# it the default goal even though `$(BUILD)` is the first rule in the file.
.DEFAULT_GOAL := all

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

$(BUILD)/tests:
	@mkdir -p $(BUILD)/tests

$(BUILD)/tests/%.o: tests/%.c tests/test_harness.h | $(BUILD)/tests
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# Header dependencies, so a struct change in velum_internal.h rebuilds every consumer.
-include $(wildcard $(BUILD)/*.d)
-include $(wildcard $(BUILD)/tests/*.d) $(wildcard $(BUILD)/ft/*.d)

# The static archive is the same everywhere: core + the Vulkan backend + the FreeType-free stub,
# so a host that only needs layout and input can link it with no font framework.
$(STLIB): $(CORE_OBJ) $(VK_OBJ) $(FONT_NUL)
	@rm -f $@
	ar rcs $@ $^

$(TESTBIN): $(TEST_OBJ) $(CORE_OBJ) $(VK_OBJ) $(FONT_NUL) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(TEST_OBJ) $(CORE_OBJ) $(VK_OBJ) $(FONT_NUL) $(TEST_LIBS)

# `velum.pc` is plain text with one variable block, so it is generated rather than kept: the paths
# and the private link line both depend on where the host installed the library and on which OS it
# built it. `Libs.private` carries what a static link needs beyond `-lvelum`.
pkgconfig: | $(BUILD)
	@printf '%s\n' \
		'prefix=$(PREFIX)' \
		'exec_prefix=$${prefix}' \
		'libdir=$${exec_prefix}/lib' \
		'includedir=$${prefix}/include' \
		'' \
		'Name: velum' \
		'Description: Native in-game pause menu, confirmation modals and toasts' \
		'Version: $(VERSION)' \
		'Libs: -L$${libdir} -lvelum' \
		'Libs.private: $(PC_PRIVATE_LIBS)' \
		'Cflags: -I$${includedir}' > $(BUILD)/velum.pc
	@echo "wrote $(BUILD)/velum.pc"

ifeq ($(UNAME_S),Darwin)

# ---------------------------------------------------------------------------------------------
# macOS: Metal backend, CoreText rasterizer, and the Objective-C previewer/snapshot renderer.
# ---------------------------------------------------------------------------------------------

VK_HOST_OBJ := $(BUILD)/vk_host.o
FRAME_OBJ   := $(BUILD)/frame.o
MTL_OBJ     := $(BUILD)/velum_metal.o
# The previewer's scenario tree and its host demo model are plain C11, so they build without any
# framework; the Android harness compiles the same two files.
SCENARIOS_OBJ := $(BUILD)/scenarios.o
DEMO_OBJ      := $(BUILD)/demo_host.o

DYLIB := $(BUILD)/libvelum.dylib
PREVIEW := $(BUILD)/velum_preview
# What `make test-asan` needs built first: the real shared library, so the loader tests exercise
# the shipped artifact instead of skipping.
SHLIB_TARGET := $(DYLIB)
# Leak checking is off because the suite deliberately keeps process-lifetime state (an API table,
# a test context) alive until exit; ASan and UBSan still run in full.
ASAN_ENV := ASAN_OPTIONS=detect_leaks=0

METAL_FW := -framework Metal -framework Foundation -framework CoreFoundation \
            -framework CoreText -framework CoreGraphics
FRAMEWORKS := $(METAL_FW) -lpthread
PC_PRIVATE_LIBS := -lpthread -framework Metal -framework Foundation -framework CoreFoundation \
                   -framework CoreText -framework CoreGraphics

# FreeType prefix for `make snapshot-vk-ft`; override to point at another build.
FT_PREFIX ?= /opt/homebrew/opt/freetype

all: $(DYLIB) $(STLIB) $(PREVIEW)

$(VK_HOST_OBJ): preview/vk_host.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(SCENARIOS_OBJ): preview/scenarios.c preview/scenarios.h | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(DEMO_OBJ): preview/demo_host.c preview/demo_host.h preview/scenarios.h | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(FRAME_OBJ): preview/frame.c preview/frame.h | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/velum_metal.o: src/metal/velum_metal.m | $(BUILD)
	$(CC) $(OBJCFLAGS) -MMD -MP -c $< -o $@

$(DYLIB): $(CORE_OBJ) $(VK_OBJ) $(FONT_CT) $(MTL_OBJ)
	$(CC) -dynamiclib -install_name @rpath/libvelum.dylib -o $@ $^ $(FRAMEWORKS)

$(PREVIEW): preview/mac_preview.m $(SCENARIOS_OBJ) $(DEMO_OBJ) $(VK_HOST_OBJ) $(FRAME_OBJ) $(DYLIB)
	$(CC) $(OBJCFLAGS) -MMD -MP -MF $(BUILD)/velum_preview.d -o $@ preview/mac_preview.m \
		$(SCENARIOS_OBJ) $(DEMO_OBJ) $(VK_HOST_OBJ) $(FRAME_OBJ) -L$(BUILD) -lvelum -Wl,-rpath,@loader_path \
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
#
# NOTE: $@ links Homebrew's libfreetype with a host-absolute rpath, so it loads only here. It is a
# parity artifact, never a deliverable: package_release.py refuses it by default.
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

$(BUILD)/ft/demo_host.o: preview/demo_host.c preview/demo_host.h preview/scenarios.h | $(BUILD)/ft
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/ft/frame.o: preview/frame.c preview/frame.h | $(BUILD)/ft
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/ft/velum_preview: preview/mac_preview.m $(BUILD)/ft/scenarios.o $(BUILD)/ft/demo_host.o $(BUILD)/ft/vk_host.o $(BUILD)/ft/frame.o $(BUILD)/ft/libvelum.dylib
	$(CC) $(OBJCFLAGS) -o $@ preview/mac_preview.m $(BUILD)/ft/scenarios.o $(BUILD)/ft/demo_host.o $(BUILD)/ft/vk_host.o $(BUILD)/ft/frame.o \
		-L$(BUILD)/ft -lvelum -Wl,-rpath,@loader_path \
		-framework Cocoa -framework Metal -framework QuartzCore -framework ImageIO \
		-framework CoreGraphics -framework CoreText -framework CoreVideo \
		-framework GameController

snapshot-vk-ft: $(BUILD)/ft/velum_preview preview/shots.txt
	@mkdir -p $(SNAPDIR_FT)
	$(BUILD)/ft/velum_preview --shots preview/shots.txt --target ft --shots-out $(SNAPDIR_FT)

preview: $(PREVIEW)
	$(PREVIEW)

# The interactive Edge page, and a shortcut into one named scenario.
preview-edge: $(PREVIEW)
	$(PREVIEW) --edge

preview-case: $(PREVIEW)
	@test -n "$(CASE)" || { echo "usage: make preview-case CASE=paged-mid"; exit 1; }
	$(PREVIEW) --case $(CASE)

else

# ---------------------------------------------------------------------------------------------
# Linux: the library only. There is no previewer (it is an Objective-C host), and no Metal.
# The Vulkan backend still links nothing: every entry point comes from the host.
# ---------------------------------------------------------------------------------------------

SHLIB := $(BUILD)/libvelum.so
SHLIB_TARGET := $(SHLIB)
ASAN_ENV :=

# FreeType gives the shared library a text path; without it the library still lays out with the
# deterministic estimator and still builds. `VELUM_NO_FREETYPE=1` forces the stub, which is what a
# minimal image or a cross build wants.
VELUM_NO_FREETYPE ?= 0
ifeq ($(VELUM_NO_FREETYPE),0)
FT_CFLAGS := $(shell pkg-config --cflags freetype2 2>/dev/null)
FT_LIBS   := $(shell pkg-config --libs freetype2 2>/dev/null)
endif

ifneq ($(strip $(FT_LIBS)),)
FONT_LINUX := $(BUILD)/velum_font_ft_linux.o
LIBS_LINUX := $(FT_LIBS)
else
FONT_LINUX := $(FONT_NUL)
LIBS_LINUX :=
endif

TEST_LIBS := -lpthread -ldl -lm

PC_PRIVATE_LIBS := -lpthread -lm $(LIBS_LINUX)

all: $(SHLIB) $(STLIB)

$(BUILD)/velum_font_ft_linux.o: src/velum_font.c | $(BUILD)
	$(CC) $(CFLAGS) -DVELUM_FONT_FREETYPE $(FT_CFLAGS) -MMD -MP -c $< -o $@

$(SHLIB): $(CORE_OBJ) $(VK_OBJ) $(FONT_LINUX)
	$(CC) -shared -Wl,-soname,libvelum.so -o $@ $^ $(LIBS_LINUX) -lpthread -lm

test: $(TESTBIN) $(SHLIB)
	@$(TESTBIN)

# The snapshot sets and the previewer are an Objective-C host, so they do not exist here. Saying
# so is better than a missing-target error that reads like a broken Makefile.
snapshot snapshot-vk snapshot-vk-ft preview preview-edge preview-case:
	@echo "make $@: the snapshot set and the previewer are macOS-only (they are an Objective-C host)"
	@exit 1

endif

# The embedded SPIR-V is generated from src/vk/shaders/; these targets keep it honest.
shaders:
	python3 tools/compile_vk_shaders.py

check-shaders:
	python3 tools/compile_vk_shaders.py --check

# The same suite under AddressSanitizer and UndefinedBehaviorSanitizer. It compiles the sources
# directly rather than reusing the objects, because the objects are built without instrumentation and
# a partially-instrumented binary would miss exactly the bugs this is for. The binary lands in
# $(BUILD) on purpose: the loader tests look for the library beside them, so an instrumented test
# sitting next to the real .so/.dylib exercises velum_load_beside instead of skipping it.
#
# `-fno-sanitize-recover=all` makes the first report a non-zero exit, so CI cannot read a pile of
# "runtime error" lines as a pass.
test-asan: $(SHLIB_TARGET) | $(BUILD)
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
		-fno-sanitize-recover=all -o $(BUILD)/test_core_asan \
		$(TEST_SRC) $(CORE_SRC) $(VK_SRC) src/velum_font.c $(TEST_LIBS)
	$(ASAN_ENV) ./$(BUILD)/test_core_asan

# Hand-written Vulkan structs are correct only if they are field-for-field identical to Khronos';
# this compiles both headers and diffs every size and offset. It needs a real vulkan_core.h, which
# is why CI runs it where libvulkan-dev is installed.
check-vk-abi:
	python3 tools/check_vk_abi.py

clean:
	rm -rf $(BUILD)