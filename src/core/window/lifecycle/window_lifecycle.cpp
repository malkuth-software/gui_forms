#include "gui_forms/window.hpp"
#include "gui_forms/application.hpp"
#include "gui_forms/theme/gui_forms_theme/gui_forms_theme.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "../../drag_engine/drag_engine.hpp"
#include "../../scheduler/request/scheduled_frame_request.hpp"
#include "../../surface_root/accelerator/accelerator_attachment.hpp"
#include "../../surface_root/overlay/overlay_attachment.hpp"
#include "../../surface_root/alerts/window_alerts.hpp"
#include "../../surface_root/interaction/interaction_state.hpp"
#include "../../surface_root/tool_tips/tool_tip_presenter.hpp"
#include "../toasts/toast_presenter.hpp"
#include "../../resources/stock_icons/stock_icon_cache.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>

namespace gui_forms {
namespace {

// The current application, when a window made on this thread may join it.
Application* joinable_application() noexcept {
    Application* const current = Application::current();
    if (current == nullptr) {
        return nullptr;
    }
    const bool here = (*current).resources() && (*(*current).resources()).check_access();
    return here ? current : nullptr;
}

// The resources of a window made without its own: the application's, or
// fresh ones with the built-in theme.
std::shared_ptr<ApplicationResources> default_window_resources(Application* application) {
    if (application != nullptr) {
        return (*application).resources();
    }
    std::shared_ptr<ApplicationResources> own = gui_forms::detail::make_library_shared<ApplicationResources>(ImageRegistryLimits{});
    return own;
}

// Fresh resources with `limits`, taking the application's theme.
std::shared_ptr<ApplicationResources> limited_window_resources(Application* application,
                                                               ImageRegistryLimits limits) {
    std::shared_ptr<ApplicationResources> own = gui_forms::detail::make_library_shared<ApplicationResources>(limits);
    if (application != nullptr) {
        (*own).set_theme((*(*application).resources()).program_theme_ptr());
    }
    return own;
}

// The application an explicit window joins: refused off its thread or
// once closed.
Application& checked_application(Application& application) {
    if (application.closed()) {
        throw std::logic_error("GUI.Forms window: the application is closed");
    }
    if (!(*application.resources()).check_access()) {
        throw std::logic_error("GUI.Forms window: the application belongs to another thread");
    }
    return application;
}

// `resources` with the process's theme request settled (user_themes.hpp:
// --theme, GUI_FORMS_THEME_SHEET) before the first window reads their
// theme. Off their thread nothing is settled; the constructor refuses then.
std::shared_ptr<ApplicationResources> settled_resources(std::shared_ptr<ApplicationResources> resources) {
    if (resources && (*resources).check_access()) {
        (*resources).settle_theme_request();
    }
    return resources;
}

} // namespace

Window::Window(Control::Ptr root, Size client_size)
    : Window(std::move(root), client_size, default_window_resources(joinable_application()),
             joinable_application()) {}

Window::Window(Application& application, Control::Ptr root, Size client_size)
    : Window(std::move(root), client_size, checked_application(application).resources(), &application) {}

Window::Window(Control::Ptr root, Size client_size, ImageRegistryLimits image_limits)
    : Window(std::move(root), client_size, limited_window_resources(joinable_application(), image_limits),
             joinable_application()) {}

Window::Window(Control::Ptr root, Size client_size,
               std::shared_ptr<ApplicationResources> resources)
    : Window(std::move(root), client_size, std::move(resources), joinable_application()) {}

Window::Window(Control::Ptr root, Size client_size, std::shared_ptr<ApplicationResources> resources,
               Application* application)
    : SurfaceRoot(std::move(root), client_size, settled_resources(std::move(resources))) {
    owned_presenting_window() = this;
    if (application != nullptr) {
        owned_application_tool_tips_shown() = (*application).tool_tips_shown_;
    }
    // The application's key table, read until a window-local change (K.1).
    if (application != nullptr) {
        owned_inherited_key_bindings() = (*application).key_bindings();
    }
    owned_tool_tips() = std::make_unique<detail::ToolTipPresenter>(*this);
    toasts_ = std::make_unique<detail::ToastPresenter>(*this);
    owned_alerts() = std::make_unique<detail::WindowAlerts>(*this);
    initialize_cursor_identity();
    (*owned_lifetime()).window = this;
    if (!owned_resources()) {
        throw std::invalid_argument("GUI.Forms window requires application resources");
    }
    if (!(*owned_resources()).check_access()) {
        throw std::logic_error("GUI.Forms window resources belong to another thread");
    }
    if (!owned_root()) {
        throw std::invalid_argument("GUI.Forms window requires a retained root control");
    }
    if ((*owned_root()).parent()) {
        throw std::logic_error("GUI.Forms window root may not already have a parent");
    }
    if (!(*owned_root()).is_alive()) {
        throw std::logic_error("GUI.Forms window root may not be disposed");
    }
    // The status icons are baked for the window's scale at launch (stock
    // icons, E10), once per scale for the process. Not in the static web
    // build, which shows no message boxes (cmake/WebStatic.cmake): they
    // would be 4 MiB of its fixed block for nothing.
#if !defined(GUI_FORMS_WEB_STATIC)
    detail::prebake_stock_icons(scale());
#endif
    attach_subtree(owned_root(), {});
    // The theme's backdrop request (stage T5) until the application makes
    // its own. Undeclared, the window is granted `opaque` whatever it asks.
    owned_backdrop_request() = (*owned_theme()).definition().window_backdrop.request;
    // No handler can be subscribed to a window under construction: these
    // call-outs run no application code, and the window survives them.
    static_cast<void>(refresh_backdrop());
    // The theme's `window { backdrop: ... }`, which may imply its own
    // request (implied_backdrop_request).
    static_cast<void>(lower_theme_backdrop_chain());
    const Rect initial_damage{0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()};
    add_damage_all_planes(initial_damage);
    owned_metrics().record_dirty_mark(initial_damage.area());
    // A joined window takes the application's presentation as its own, with
    // its consequences (the scheme's theme among them) once the tree is
    // attached.
    if (application != nullptr && (*application).presentation_settings() != owned_presentation_settings()) {
        owned_presentation_base() = (*application).presentation_settings();
        static_cast<void>(apply_presentation(owned_presentation_base()));
    }
    // Last: a constructor that throws never leaves itself registered.
    (*owned_resources()).attach(*this);
    if (application != nullptr) {
        (*application).join(*this);
    }
}
Window::~Window() {
    // Destroying the window from inside its own layout pass (a measure,
    // arrange or on_layout override, or a handler of an event the pass
    // raises) is refused at this edge (callback lifetimes): the pass's
    // frames, up to the public call that flushed the layout, hold the
    // window, and none of them can sensibly continue without it.
    if (layout_flush_running()) {
        detail::fail_fast("window.destroyed_in_layout", "a window was destroyed inside its own layout pass");
    }
    // The same edge for the frame's paint (audit 2026-12-20 Q17-002): a
    // paint routine (on_paint, on_paint_background, on_paint_overlay or a
    // handler they raise) that destroys the window being painted is
    // refused here, so the describe pass's guard and the frame after it
    // always find the root they write.
    if (frame_paint_running()) {
        detail::fail_fast("window.destroyed_in_paint", "a window was destroyed inside its own paint");
    }
    // The bound document area stops observing this window.
    release_document_area();
    // The tooltip presenter goes first: it holds an overlay and a wake, and
    // raises nothing while it shuts down.
    if (owned_tool_tips()) {
        (*owned_tool_tips()).shutdown();
    }
    // The toast presenter likewise holds an overlay and a wake.
    if (toasts_) {
        (*toasts_).shutdown();
    }
    // Waiting alerts go unshown; one showing returns to nothing.
    if (owned_alerts()) {
        (*owned_alerts()).shutdown();
    }
    invalidate_cursor_interaction(CursorError::closing);
    release_tree();
    if (application_ != nullptr) {
        (*application_).leave(*this);
    }
    (*owned_resources()).detach(*this);
    (*owned_lifetime()).window = nullptr;
}

void Window::resize(Size client_size) {
    require_root_thread("window resize");
    if (!resize_surface(client_size)) {
        return;
    }
    if (toasts_) {
        (*toasts_).client_resized();
    }
    invalidate_cursor_interaction(CursorError::stale_metrics);
}

Size Window::size_client_to_content() {
    require_root_thread("size to content");
    if (host_phase_ != HostLifecyclePhase::constructed) {
        throw std::logic_error("Window::size_client_to_content: a host has attached; ask it for a size with "
                               "ApplicationWindowHandle::request_client_size");
    }
    const Control::Ptr content = root();
    if (!content) {
        return client_size();
    }
    Control& control = *content;
    const Insets margin = control.margin.read();
    const double margin_width = margin.left + margin.right;
    const double margin_height = margin.top + margin.bottom;
    // The widest the root lays out, and the narrowest, with the height
    // that narrowest width needs.
    const LayoutConstraint widest{max_content_extent(), max_content_extent()};
    const Size preferred = control.measure_for_layout(widest);
    const LayoutConstraint narrowest{min_content_extent(), max_content_extent()};
    const double least_width = control.measure_for_layout(narrowest).width;
    const LayoutConstraint at_least_width{definite_extent(LogicalLength{least_width}), max_content_extent()};
    const double least_height = control.measure_for_layout(at_least_width).height;
    const Size content_size{preferred.width + margin_width, preferred.height + margin_height};
    // The root slot is the client area less the band and the safe insets:
    // size once to the content, then grow by what the slot keeps back.
    static_cast<void>(resize_surface(content_size));
    const Rect slot = root_slot();
    const double reserved_width = std::max(0.0, content_size.width - slot.width);
    const double reserved_height = std::max(0.0, content_size.height - slot.height);
    const Size fitted{content_size.width + reserved_width, content_size.height + reserved_height};
    static_cast<void>(resize_surface(fitted));
    minimum_size = Size{least_width + margin_width + reserved_width, least_height + margin_height + reserved_height};
    return fitted;
}

void Window::set_scale(double scale) {
    require_root_thread("scale mutation");
    if (!set_surface_scale(scale)) {
        return;
    }
#if !defined(GUI_FORMS_WEB_STATIC)
    detail::prebake_stock_icons(scale);
#endif
    invalidate_cursor_interaction(CursorError::stale_metrics);
}

// Nothing a control shows depends on the key map yet (no control displays a
// command's keys), so changing it invalidates nothing.

void Window::install_host_key_map(const KeyMap& defaults) {
    require_root_thread("host key map installation");
    // Seeds the table the window holds or reads (its application's, shared
    // by the application's windows), made now for a window with neither.
    static_cast<void>(held_key_bindings().seed(defaults));
}

void Window::install_host_locale(const HostLocale& locale) {
    require_root_thread("host locale installation");
    const std::shared_ptr<ApplicationResources> shared = resources();
    if (shared) {
        (*shared).seed_host_locale(locale);
    }
}

void Window::note_host_locale(const HostLocale& locale) {
    require_root_thread("host locale change");
    const std::shared_ptr<ApplicationResources> shared = resources();
    if (shared) {
        (*shared).note_host_locale(locale);
    }
}

} // namespace gui_forms
