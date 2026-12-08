/* Optional C++17 conveniences for a C++ host, in one header that is never part of the library.
 *
 * The library itself is strict C11 and stays that way: nothing in src/, include/, the Makefile or
 * tools/ knows this file exists, and it is never compiled into the library. It is here because most
 * hosts that adopt VelumUI are C++ engines, and "wrap a C handle in RAII" is the one piece of glue
 * every one of them writes anyway.
 *
 * The wrapper is deliberately thin: no vtables, no allocation, no exceptions, no RTTI, no STL
 * containers. Every method forwards to one entry point, so there is nothing to learn beyond the C
 * API, and a host may use this for part of its integration and call the C API directly elsewhere.
 *
 *   velum::Library lib;
 *   if (!lib.load("libvelum.so")) return 1;
 *
 *   velum_config_t cfg;                       // still the plain C descriptor
 *   VELUM_INIT_STRUCT(&cfg);
 *   cfg.backend = VELUM_BACKEND_VULKAN;
 *   ...
 *   auto ui = velum::Context::create(lib.api(), cfg);
 *   ui.set_schema(&schema);
 *   ui.open(now);
 *
 * Three rules are worth knowing:
 *
 *   * Every entry point is guarded: with VELUM_API_HAS, so a binary built against an older library
 *     does nothing instead of jumping through a null pointer, and with a null-context check, so an
 *     empty or moved-from Context ignores every call.
 *   * A host may therefore hold a Context before its backend is ready, and move it around, without
 *     a null check at every call site.
 *   * A Context does not own its Library. Keep the Library alive at least as long as every
 *     Context it created, exactly as with the C API.
 *
 * The header pulls in velum_helpers.h with the optional loader enabled, so `Library::load` works
 * out of the box. That costs one <dlfcn.h> (or <windows.h>) include and no code: the loader there
 * is `static inline`, so it is dropped when unused.
 */
#ifndef VELUM_HPP
#define VELUM_HPP

#ifndef VELUM_ENABLE_LOADER
#define VELUM_ENABLE_LOADER     /* the two-call dlopen/LoadLibrary helper in velum_helpers.h */
#endif

#include "velum_helpers.h"

#include <cstddef>
#include <cstdint>

namespace velum {

/* A loaded library and the versioned function table it published. Move-only: the handle is closed
 * once, by whichever object still owns it. */
class Library {
public:
    Library() noexcept = default;
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;

    Library(Library &&other) noexcept : lib_(other.lib_) {
        other.lib_.handle = nullptr;
        other.lib_.api = nullptr;
    }

    Library &operator=(Library &&other) noexcept {
        if (this != &other) {
            unload();
            lib_ = other.lib_;
            other.lib_.handle = nullptr;
            other.lib_.api = nullptr;
        }
        return *this;
    }

    ~Library() { unload(); }

    /* Loads `path` and asks for the version this header was compiled against. A failure leaves the
     * object empty, so a caller has nothing to clean up. `err` optionally receives the reason a
     * load failed (missing file, a dependency the loader could not satisfy, an ABI mismatch). */
    bool load(const char *path, char *err = nullptr, std::size_t err_cap = 0) noexcept {
        unload();
        velum_library_t lib;
        if (!velum_load_library_err(path, &lib, err, err_cap)) return false;
        lib_ = lib;
        return true;
    }

    /* Loads the library that sits beside the calling module: the Android `jniLibs` layout, a
     * game's payload directory, or any host that ships the DLL next to its own binary.
     *
     * `anchor` is the address of a static variable in the caller's own translation unit, which is
     * what identifies "my module"; nullptr asks for the running executable's directory instead.
     * `filename` nullptr selects the platform's default name (libvelum.so / libvelum.dylib /
     * velum.dll). */
    bool load_beside(const void *anchor, const char *filename = nullptr,
                     char *err = nullptr, std::size_t err_cap = 0) noexcept {
        unload();
        velum_library_t lib;
        if (!velum_load_beside(anchor, filename, &lib, err, err_cap)) return false;
        lib_ = lib;
        return true;
    }

    void unload() noexcept {
        if (!lib_.handle) return;
        velum_unload_library(&lib_);
        lib_.handle = nullptr;
        lib_.api = nullptr;
    }

    const velum_api_t *api() const noexcept { return lib_.api; }
    explicit operator bool() const noexcept { return lib_.api != nullptr; }

private:
    /* Kept as the C struct rather than a bare pointer because the handle's type differs on Windows
     * (HMODULE) and everywhere else (void *), and this is the one declaration that already knows. */
    velum_library_t lib_{};
};

/* One context, destroyed exactly once. Constructed through create(), which is the only place that
 * can fail.
 *
 * The accessors return the C handles rather than wrapping them, because a host's own frame code
 * occasionally needs to read the context directly, and a wrapper that hid everything would only be
 * in the way. */
class Context {
public:
    Context() noexcept = default;
    Context(const Context &) = delete;
    Context &operator=(const Context &) = delete;

    Context(Context &&other) noexcept : api_(other.api_), ctx_(other.ctx_) {
        other.api_ = nullptr;
        other.ctx_ = nullptr;
    }

    Context &operator=(Context &&other) noexcept {
        if (this != &other) {
            destroy();
            api_ = other.api_;
            ctx_ = other.ctx_;
            other.api_ = nullptr;
            other.ctx_ = nullptr;
        }
        return *this;
    }

    ~Context() { destroy(); }

    static Context create(const velum_api_t *api, const velum_config_t &cfg) noexcept {
        Context c;
        if (!api || !VELUM_API_HAS(api, create) || !VELUM_API_HAS(api, destroy)) return c;
        velum_context_t *ctx = api->create(&cfg);
        if (!ctx) return c;
        c.api_ = api;
        c.ctx_ = ctx;
        return c;
    }

    void destroy() noexcept {
        if (api_ && ctx_ && VELUM_API_HAS(api_, destroy)) api_->destroy(ctx_);
        api_ = nullptr;
        ctx_ = nullptr;
    }

    explicit operator bool() const noexcept { return ctx_ != nullptr; }
    velum_context_t *get() const noexcept { return ctx_; }
    const velum_api_t *api() const noexcept { return api_; }

    /* --- Schema and values ---------------------------------------------------------------- */

    void set_schema(const velum_schema_t *schema) noexcept {
        if (ctx_) api_->set_schema(ctx_, schema);
    }
    void set_value(const char *id, const velum_value_t &v) noexcept {
        if (ctx_) api_->set_value(ctx_, id, &v);
    }
    bool get_value(const char *id, velum_value_t &out) noexcept {
        return ctx_ && api_->get_value(ctx_, id, &out) != 0;
    }
    bool is_modified(const char *id) noexcept {
        return ctx_ && api_->is_modified(ctx_, id) != 0;
    }
    bool needs_restart() noexcept { return ctx_ && api_->needs_restart(ctx_) != 0; }

    /* Visits every value-bearing item, in schema order, with any callable that takes
     * (const char *id, velum_item_kind_t kind, const velum_value_t &value). A lambda is the usual
     * argument; the value's meaning can drive the formatting, because the kind comes with it. */
    template <class Fn>
    void for_each_value(Fn fn) noexcept {
        if (!ctx_ || !VELUM_API_HAS(api_, for_each_value)) return;
        api_->for_each_value(
            ctx_,
            [](void *user, const char *id, velum_item_kind_t kind, const velum_value_t *v) {
                (*static_cast<Fn *>(user))(id, kind, *v);
            },
            static_cast<void *>(&fn));
    }

    /* Restores every item that has a default; returns how many actually changed. Silent on
     * on_change, because this is not a user edit. */
    std::uint32_t reset_all_defaults() noexcept {
        if (!ctx_ || !VELUM_API_HAS(api_, reset_all_defaults)) return 0;
        return api_->reset_all_defaults(ctx_);
    }

    /* --- Lifecycle ------------------------------------------------------------------------ */

    void open(std::int64_t now_ns) noexcept {
        if (ctx_) api_->open(ctx_, now_ns);
    }
    /* Opens on a named page in one call, or navigates an already-open menu to it. */
    void open_page(const char *page_id, std::int64_t now_ns) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, open_page)) api_->open_page(ctx_, page_id, now_ns);
    }
    void request_close(std::int64_t now_ns) noexcept {
        if (ctx_) api_->request_close(ctx_, now_ns);
    }
    velum_lifecycle_t lifecycle() const noexcept {
        return ctx_ ? api_->lifecycle(ctx_) : VELUM_STATE_CLOSED;
    }
    bool is_capturing_input() const noexcept {
        return ctx_ && api_->is_capturing_input(ctx_) != 0;
    }
    bool want_frame(std::int64_t now_ns) noexcept {
        return ctx_ && api_->want_frame(ctx_, now_ns) != 0;
    }

    /* --- Input and rendering --------------------------------------------------------------- */

    void submit_gamepad(const velum_gamepad_t &pad, std::int64_t now_ns) noexcept {
        if (ctx_) api_->submit_gamepad(ctx_, &pad, now_ns);
    }
    void submit_pointer(const velum_pointer_t &ptr, std::int64_t now_ns) noexcept {
        if (ctx_) api_->submit_pointer(ctx_, &ptr, now_ns);
    }
    void render(std::int64_t now_ns, const velum_frame_t &frame) noexcept {
        if (ctx_) api_->render(ctx_, now_ns, &frame);
    }

    /* --- Runtime configuration ------------------------------------------------------------- */

    void set_theme(const velum_theme_t *theme) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_theme)) api_->set_theme(ctx_, theme);
    }
    void set_strings(const velum_strings_t *strings) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_strings)) api_->set_strings(ctx_, strings);
    }
    void set_on_change(velum_change_fn fn) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_on_change)) api_->set_on_change(ctx_, fn);
    }
    void set_gamepad_type(velum_gamepad_type_t type) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_gamepad_type)) api_->set_gamepad_type(ctx_, type);
    }
    void set_gamepad_name(const char *name) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_gamepad_name)) api_->set_gamepad_name(ctx_, name);
    }
    void set_toast_anchor(velum_toast_anchor_t anchor) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_toast_anchor)) api_->set_toast_anchor(ctx_, anchor);
    }
    void set_rail_action(const velum_rail_action_t *action) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_rail_action)) api_->set_rail_action(ctx_, action);
    }
    void set_layout_preset(velum_layout_preset_t preset) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_layout_preset))
            api_->set_layout_preset(ctx_, preset);
    }
    void set_user_scale(float scale) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_user_scale)) api_->set_user_scale(ctx_, scale);
    }
    void set_display_class(velum_display_class_t display_class) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_display_class))
            api_->set_display_class(ctx_, display_class);
    }
    void set_locale(const char *locale) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_locale)) api_->set_locale(ctx_, locale);
    }
    void set_item_hidden(const char *id, bool hidden) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_item_hidden))
            api_->set_item_hidden(ctx_, id, hidden ? 1 : 0);
    }

    /* --- Dynamic pages and surfaces -------------------------------------------------------- */

    void set_page(const char *page_id, const velum_page_t &page) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_page)) api_->set_page(ctx_, page_id, &page);
    }
    void set_item_state(const char *id, int disabled, const char *badge) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, set_item_state))
            api_->set_item_state(ctx_, id, disabled, badge);
    }
    /* The legacy tone (INFO or ERROR) and the four-tone call; both exist because a host moving
     * from the older API should not have to change its call sites. */
    void post_toast(const char *message, int is_error, std::uint32_t duration_ms = 0) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, post_toast))
            api_->post_toast(ctx_, message, is_error, duration_ms);
    }
    void post_toast(const char *message, velum_toast_icon_t icon,
                    std::uint32_t duration_ms = 0) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, post_toast_ex))
            api_->post_toast_ex(ctx_, message, icon, duration_ms);
    }
    void open_info_modal(const char *title, const char *body, std::int64_t now_ns) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, open_info_modal))
            api_->open_info_modal(ctx_, title, body, now_ns);
    }
    void open_gamepad_test(std::int64_t now_ns) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, open_gamepad_test))
            api_->open_gamepad_test(ctx_, now_ns);
    }

    /* A confirmation for a verb the host owns, with no schema row behind it. Confirming reports
     * `action_id` through on_action; `destructive` starts the cursor on Cancel. */
    void open_confirm_modal(const char *action_id, const char *title, const char *body,
                            bool destructive, std::int64_t now_ns) noexcept {
        if (ctx_ && VELUM_API_HAS(api_, open_confirm_modal))
            api_->open_confirm_modal(ctx_, action_id, title, body, destructive ? 1 : 0, now_ns);
    }

private:
    const velum_api_t *api_ = nullptr;
    velum_context_t *ctx_ = nullptr;
};

}  // namespace velum

#endif  /* VELUM_HPP */