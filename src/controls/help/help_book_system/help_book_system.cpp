#include "../../client_spanning_bounds.hpp"
#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/help_book_system.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/components/help_provider/help_provider.hpp"
#include "gui_forms/components/ribbon_tool_tip/ribbon_tool_tip.hpp"
#include "gui_forms/controls/ribbon.hpp"
#include "gui_forms/controls/tab_control.hpp"
#include "gui_forms/controls/tab_page.hpp"
#include "gui_forms/help/help_page/help_page.hpp"
#include "gui_forms/window/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../core/failure/fail_fast.hpp"
#if defined(GUI_FORMS_MCP)
#include "../../automation/model_extensions/model_help_tools.hpp"
#endif

#include <stxlib/optional.hpp>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace gui_forms {
namespace detail {

// The help window's state, shared with its ready and closed callbacks,
// which hold it weakly: a callback after the HelpBookWindow is gone does
// nothing.
struct HelpBookWindowState final {
    std::shared_ptr<HelpBookViewer> viewer{};
    ApplicationWindowHandle handle{};
    bool open{};
    // The owning HelpBookSystem's topic tables (add_topics), in order; each
    // is the caller's. Held here, behind the window's pointer, so that
    // HelpBookSystem, an exported class, keeps its released size and layout.
    std::vector<std::span<const HelpTopicRecord>> topic_tables{};
};

// What Shift+F1 lays over the window: an input layer the size of the client
// that takes the next click (the control under it gets its help) or Escape
// (the mode ends). It paints nothing; over it the pointer is the help cursor
// (GAPS H3), an arrow with a question mark where the host has one.
class HelpPickLayer final : public Control {
public:
    HelpPickLayer(StableId stable_id, HelpBookSystem& system, Window& window)
        : Control(std::move(stable_id)), system_(&system), window_(&window) {
        focusable = true;
        cursor = stxlib::Optional<CursorKind>::of(CursorKind::help);
    }

    // Over the whole client at each layout (client_spanning_bounds).
    void arrange(Rect final_bounds) override {
        Control::arrange(detail::client_spanning_bounds(*this, final_bounds));
    }

    void on_mouse_down(MouseEventArgs& arguments) override {
        arguments.handled = true;
        if (arguments.button != PointerButton::primary) {
            (*system_).cancel_help_mode();
        } else {
            // The layer covers the client from its origin: its points are
            // the window's.
            (*system_).on_pick(*window_, arguments.window_position);
        }
        Control::on_mouse_down(arguments);
    }

    void on_key_down(KeyEventArgs& arguments) override {
        Control::on_key_down(arguments);
        if (arguments.handled || arguments.physical_key != PhysicalKey::escape) {
            return;
        }
        arguments.handled = true;
        (*system_).cancel_help_mode();
    }

private:
    // The system owns the layer and outlives it (it retires the layer
    // rather than dropping it inside the layer's own events).
    HelpBookSystem* system_;
    Window* window_;
};

} // namespace detail

namespace {

// A retired popup's or pick layer's release at the window's next dispatcher
// turn: by then no frame of their events is on the stack (HelpBookSystem::
// retire). Holds the controls only, never the system, which may be gone.
struct ReleaseRetired final {
    Control::Ptr first{};
    Control::Ptr second{};
    // Earlier ones that had no window to post to (HelpBookSystem::retired_).
    std::vector<Control::Ptr> earlier{};
    void operator()() noexcept {
        first.reset();
        second.reset();
        earlier.clear();
    }
};

// Ends the pick layer's focus scope (HelpBookSystem::cancel_help_mode),
// behind the fail-fast gate.
void end_pick_scope(Window* const window, const FocusScopeId scope) {
    static_cast<void>((*window).end_focus_scope(scope));
}

constexpr double popup_gap = 4.0;
constexpr double popup_minimum_height = 96.0;
constexpr double popup_maximum_height = 420.0;
// The popup paper's margins and title band around the print layout's
// content, so the measured page fits without a scroll bar.
constexpr double popup_chrome_height = 72.0;
constexpr double popup_text_inset = 24.0;
constexpr std::size_t maximum_resolve_depth = 256U;

// The help window's ready callback: records the handle.
struct HelpWindowReady final {
    std::weak_ptr<detail::HelpBookWindowState> state;

    void operator()(Window& window, ApplicationWindowHandle handle) const {
        static_cast<void>(window);
        const std::shared_ptr<detail::HelpBookWindowState> held = state.lock();
        if (!held) {
            return;
        }
        (*held).handle = handle;
    }
};

// The help window's closed callback (destroyed, with its owner or by
// close): the viewer goes with it.
struct HelpWindowClosed final {
    std::weak_ptr<detail::HelpBookWindowState> state;

    void operator()() const {
        const std::shared_ptr<detail::HelpBookWindowState> held = state.lock();
        if (!held) {
            return;
        }
        (*held).open = false;
        (*held).handle = ApplicationWindowHandle{};
        (*held).viewer.reset();
    }
};

// F1 and Shift+F1 in an attached window.
struct HelpKeyCallback final {
    HelpBookSystem* system;
    Window* window;
    bool help_mode;

    bool operator()() const;
};

} // namespace

// --- HelpBookWindow -----------------------------------------------------------------------

HelpBookWindow::HelpBookWindow(std::string stable_id)
    : stable_id_(std::move(stable_id)), state_(gui_forms::detail::make_library_shared<detail::HelpBookWindowState>()) {}

HelpBookWindow::~HelpBookWindow() { close(); }

HostServiceStatus HelpBookWindow::open(Window& owner, const ApplicationWindowHandle& owner_handle,
                                       std::string_view owner_id, std::string_view title, Size size) {
    detail::HelpBookWindowState& state = *state_;
    if (state.open && state.handle.active()) {
        const HostServiceStatus shown = state.handle.show();
        if (shown.accepted()) {
            static_cast<void>(state.handle.bring_to_front());
        }
        return shown;
    }
    const ApplicationWindows windows = owner_handle.windows();
    std::shared_ptr<HelpBookViewer> viewer = make_control<HelpBookViewer>(StableId(stable_id_ + ".viewer"));
    ApplicationWindow entry{};
    entry.stable_id = stable_id_;
    entry.owner_id = std::string(owner_id);
    entry.model = std::make_unique<Window>(viewer, size, owner.resources());
    entry.options.title = std::string(title);
    entry.options.initial_size = size;
    entry.options.hide_on_close = true;
    entry.options.ready = HelpWindowReady{state_};
    entry.options.closed = HelpWindowClosed{state_};
    // The viewer is wired (its section, labels and events) before the
    // window exists, so its first frame shows the page.
    state.viewer = viewer;
    // Nothing of this HelpBookWindow is read after the handlers: the state
    // is held by the entry (HelpWindowClosed) and `windows` is the caller's.
    detail::call_out_held(created_, *viewer);
    const ApplicationWindowOpenResult opened = windows.open_window(std::move(entry));
    if (!opened.status.accepted()) {
        state.viewer.reset();
        state.open = false;
        return opened.status;
    }
    state.open = true;
    if (opened.window.active()) {
        state.handle = opened.window;
    }
    return opened.status;
}

void HelpBookWindow::close() {
    if (!state_) {
        return;
    }
    detail::HelpBookWindowState& state = *state_;
    if (state.open && state.handle.active()) {
        const ApplicationWindowHandle handle = state.handle;
        static_cast<void>(handle.windows().destroy_window(handle));
    }
    state.open = false;
    state.handle = ApplicationWindowHandle{};
    state.viewer.reset();
}

bool HelpBookWindow::is_open() const noexcept { return (*state_).open && (*state_).handle.active(); }

std::shared_ptr<HelpBookViewer> HelpBookWindow::viewer() const noexcept { return (*state_).viewer; }

// --- HelpBookSystem -----------------------------------------------------------------------

bool HelpKeyCallback::operator()() const {
    return help_mode ? (*system).on_help_mode_key(*window) : (*system).on_help_key(*window);
}

HelpBookSystem::HelpBookSystem(HelpBookSystemOptions options)
    : options_(std::move(options)), locale_(options_.built_in_language), window_(options_.stable_id + ".window") {
    on(window_.created(), *this, &HelpBookSystem::on_window_viewer_created);
    // The help book's model tools (helpbook_open, helpbook_show,
    // helpbook_search) serve the first system made; a later one finds the
    // names taken. A build without the automation has none.
#if defined(GUI_FORMS_MCP)
    static_cast<void>(automation::register_model_help_tools(automation::model_tool_registry(), *this));
#endif
}

HelpBookSystem::~HelpBookSystem() {
#if defined(GUI_FORMS_MCP)
    automation::withdraw_model_help_tools(automation::model_tool_registry(), *this);
#endif
    cancel_help_mode();
    close_popup();
    attachments_.clear();
    // Behind the fail-fast gate: destroying the help window runs its
    // closed callback, and the destructor has no caller to hand a failure
    // to; a throw there ends the process (STXC-EXC) instead of leaving
    // this destructor.
    gui_forms::detail::call_failing_fast("help_book_system.teardown.close_window", &HelpBookWindow::close, window_);
}

void HelpBookSystem::refresh_catalog() { catalog_.adopt_locale(locale_); }

bool HelpBookSystem::refresh_program_values() {
    LocaleLayer program;
    for (const Attachment& attachment : attachments_) {
        Window* const window = attachment.window.get();
        if (window != nullptr) {
            append_control_help_fields(*window, program);
        }
    }
    const bool changed = locale_.set_program_values(std::move(program));
    if (changed) {
        refresh_catalog();
    }
    return changed;
}

LocaleReadResult HelpBookSystem::load_built_in(std::string_view locale_xml) {
    LocaleReadResult result = locale_.load_built_in(locale_xml);
    if (result) {
        refresh_catalog();
    }
    return result;
}

LocaleReadResult HelpBookSystem::load_translation(std::string_view locale_xml) {
    LocaleReadResult result = locale_.load_translation(locale_xml);
    if (result) {
        refresh_catalog();
    }
    return result;
}

LocaleReadResult HelpBookSystem::load_user_overrides(std::string_view locale_xml) {
    LocaleReadResult result = locale_.load_user_overrides(locale_xml);
    if (result) {
        refresh_catalog();
    }
    return result;
}

void HelpBookSystem::clear_user_overrides() {
    locale_.clear_user_overrides();
    refresh_catalog();
}

void HelpBookSystem::use_built_in_language(bool built_in_only) {
    locale_.set_built_in_only(built_in_only);
    refresh_catalog();
    external_section_ = false;
    compile();
}

XmlWriteResult HelpBookSystem::export_template(std::string_view language) {
    static_cast<void>(refresh_program_values());
    LocaleLayer records;
    put_declared_topics(records);
    for (const std::span<const HelpTopicRecord> table : (*window_.state_).topic_tables) {
        put_topic_records(table, records);
    }
    LocaleLayer authored;
    locale_template_records(locale_, language, authored);
    records.merge_over(authored);
    LocaleFileInfo info{};
    info.language = language.empty() ? locale_.built_in_language() : language;
    const LocaleFileInfo& translation = locale_.translation_info();
    if (info.language == translation.language) {
        info.name = translation.name;
        info.direction = translation.direction;
    }
    const XmlWriteResult written = write_locale(records, info);
    return written;
}

LocaleResolvedField HelpBookSystem::resolve_field(std::string_view stable_id, LocaleField field) {
    static_cast<void>(refresh_program_values());
    LocaleResolvedField resolved = locale_.resolve(stable_id, field);
    return resolved;
}

void HelpBookSystem::add_topics(std::span<const HelpTopicRecord> topics) {
    (*window_.state_).topic_tables.push_back(topics);
    // The next section() compiles them in.
    compiled_once_ = false;
}

void HelpBookSystem::gather_compile_inputs(std::vector<HelpSkeletonNode>& skeleton,
                                           std::vector<HelpTopicPlacement>& topics) {
    for (const Attachment& attachment : attachments_) {
        Window* const window = attachment.window.get();
        if (window != nullptr) {
            append_help_skeleton(*window, skeleton);
        }
    }
    collect_declared_topics(topics);
    put_declared_topics(catalog_.built_in());
    for (const std::span<const HelpTopicRecord> table : (*window_.state_).topic_tables) {
        append_topic_records(table, topics);
        put_topic_records(table, catalog_.built_in());
    }
}

const HelpBookCompileResult& HelpBookSystem::compile() {
    static_cast<void>(refresh_program_values());
    std::vector<HelpSkeletonNode> skeleton;
    std::vector<HelpTopicPlacement> topics;
    gather_compile_inputs(skeleton, topics);
    // The language's plural suffixes for the search unless the program gave
    // its own; the span reads locale_, which outlives the call.
    HelpBookCompileOptions compile_options = options_.compile;
    if (compile_options.plural_suffixes.empty()) {
        compile_options.plural_suffixes = locale_.plural_suffixes();
    }
    // The windows attached now are not the program's whole structure (its
    // dialogs, tabs not built yet); the build pass checks Show me links.
    compile_options.structure_is_complete = false;
    compiled_ = compile_helpbook_section(catalog_, skeleton, topics, compile_options);
    // The section moves out of the result (its index reads its text in
    // place, so it is never copied); the result keeps the rejections.
    section_ = gui_forms::detail::make_library_shared<const HelpBookSection>(std::move(compiled_.section));
    compiled_.section = HelpBookSection{};
    compiled_revision_ = catalog_.revision();
    compiled_once_ = true;
    external_section_ = false;
    compiled_skeleton_ = std::move(skeleton);
    compiled_topics_ = std::move(topics);
    compile_built_in();
    ++counters_.compiles;
    counters_.rejections = compiled_.rejections.size();
    if (embedded_viewer_) {
        (*embedded_viewer_).set_section(section_);
        apply_direction(*embedded_viewer_);
    }
    if (docked_viewer_ && docked_viewer_ != embedded_viewer_) {
        (*docked_viewer_).set_section(section_);
        apply_direction(*docked_viewer_);
    }
    const std::shared_ptr<HelpBookViewer> window_viewer = window_.viewer();
    if (window_viewer) {
        (*window_viewer).set_section(section_);
        apply_direction(*window_viewer);
    }
    return compiled_;
}

void HelpBookSystem::apply_direction(HelpBookViewer& viewer) const {
    // The language in force: the translation's unless the built-in one is
    // asked for or none is loaded.
    const bool translated = !locale_.built_in_only() && !locale_.translation_info().language.empty();
    const LocaleFileInfo& info = translated ? locale_.translation_info() : locale_.built_in_info();
    const std::shared_ptr<HelpBook> book = viewer.book();
    if (book) {
        (*book).set_right_to_left(info.direction == LocaleDirection::right_to_left);
    }
}

void HelpBookSystem::set_section(std::shared_ptr<const HelpBookSection> section) {
    section_ = std::move(section);
    external_section_ = true;
    if (embedded_viewer_) {
        (*embedded_viewer_).set_section(section_);
    }
    if (docked_viewer_ && docked_viewer_ != embedded_viewer_) {
        (*docked_viewer_).set_section(section_);
    }
    const std::shared_ptr<HelpBookViewer> window_viewer = window_.viewer();
    if (window_viewer) {
        (*window_viewer).set_section(section_);
    }
}

// The built-in language's book, compiled from a copy of the catalog that
// resolves only the built-in layer, with the built-in language's plural
// suffixes and the last compile's structure: what a translation, the
// user's overrides or the built-in-only switch change does not reach it,
// so the model help tools read the same bytes in every language and on
// every launch. Made with each compile, so it is never stale and never
// walks the windows on its own.
std::shared_ptr<const HelpBookSection> HelpBookSystem::built_in_section() {
    if (external_section_) {
        return section_;
    }
    static_cast<void>(section());
    if (!built_in_compiled_ || built_in_revision_ != compiled_revision_) {
        compile_built_in();
    }
    return built_in_section_;
}

void HelpBookSystem::compile_built_in() {
    HelpCatalog built_in = catalog_;
    built_in.set_built_in_only(true);
    HelpBookCompileOptions compile_options = options_.compile;
    compile_options.plural_suffixes = locale_.built_in_info().plural_suffixes;
    HelpBookCompileResult result =
        compile_helpbook_section(built_in, compiled_skeleton_, compiled_topics_, compile_options);
    // The digest of the built-in text: the generation moves only when it
    // does. The header's catalog facts are left out of it: the catalog's
    // revision moves with every compile and every layer loaded, and its
    // language is the translation's while one is loaded, though neither
    // reaches the built-in bytes.
    HelpBookSection& built = result.section;
    const std::uint64_t catalog_revision = built.catalog_revision;
    std::string language = std::move(built.language);
    built.catalog_revision = 0U;
    built.language.clear();
    std::vector<std::byte> bytes;
    write_helpbook_section(built, bytes);
    built.catalog_revision = catalog_revision;
    built.language = std::move(language);
    built_in_section_ = gui_forms::detail::make_library_shared<const HelpBookSection>(std::move(built));
    built_in_revision_ = compiled_revision_;
    built_in_compiled_ = true;
    std::uint64_t digest = 0xCBF29CE484222325ULL;
    for (const std::byte byte : bytes) {
        digest = (digest ^ static_cast<std::uint64_t>(byte)) * 0x100000001B3ULL;
    }
    if (digest != built_in_digest_ || built_in_generation_ == 0U) {
        built_in_digest_ = digest;
        ++built_in_generation_;
    }
}

std::shared_ptr<const HelpBookSection> HelpBookSystem::section() {
    if (!external_section_) {
        static_cast<void>(refresh_program_values());
    }
    if (!external_section_ && (!compiled_once_ || catalog_.revision() != compiled_revision_)) {
        compile();
    }
    return section_;
}

// --- Windows ------------------------------------------------------------------------------

void HelpBookSystem::drop_closed_attachments() noexcept {
    std::vector<Attachment>::iterator attachment = attachments_.begin();
    while (attachment != attachments_.end()) {
        if ((*attachment).window.get() == nullptr) {
            attachment = attachments_.erase(attachment);
            compiled_once_ = false;
        } else {
            ++attachment;
        }
    }
}

HelpBookSystem::Attachment* HelpBookSystem::find_attachment(const Window& window) noexcept {
    drop_closed_attachments();
    for (Attachment& attachment : attachments_) {
        if (attachment.window.get() == &window) {
            return &attachment;
        }
    }
    return nullptr;
}

void HelpBookSystem::attach(Window& window, ApplicationWindowHandle handle, std::string window_id) {
    if (find_attachment(window) != nullptr) {
        return;
    }
    Attachment attachment{};
    attachment.window = window.window_ref();
    attachment.handle = handle;
    attachment.window_id = std::move(window_id);
    if (options_.help_keys) {
        attachment.help_key = window.register_accelerator(*this, KeyGesture{PhysicalKey::f1, Modifier::none},
                                                          HelpKeyCallback{this, &window, false});
        attachment.help_mode_key = window.register_accelerator(*this, KeyGesture{PhysicalKey::f1, Modifier::shift},
                                                               HelpKeyCallback{this, &window, true});
    }
    attachments_.push_back(std::move(attachment));
    // The window's structure joins the contents on the next use.
    compiled_once_ = false;
}

void HelpBookSystem::detach(Window& window) noexcept {
    const PickShown* const pick = pick_presentation_.shown_state();
    if (pick != nullptr && (*pick).window == &window) {
        cancel_help_mode();
    }
    const PopupShown* const popup = popup_presentation_.open_state();
    const Control::Ptr anchor = popup != nullptr && (*popup).layer ? (*(*popup).layer).anchor() : Control::Ptr{};
    if (anchor && (*anchor).attached_window() == &window) {
        close_popup();
    }
    for (std::vector<Attachment>::iterator attachment = attachments_.begin(); attachment != attachments_.end();
         ++attachment) {
        if ((*attachment).window.get() != &window) {
            continue;
        }
        attachments_.erase(attachment);
        compiled_once_ = false;
        return;
    }
}

void HelpBookSystem::set_viewer(std::shared_ptr<HelpBookViewer> viewer) {
    if (viewer == embedded_viewer_) {
        return;
    }
    embedded_viewer_ = std::move(viewer);
    if (embedded_viewer_) {
        wire_viewer(*embedded_viewer_);
    }
}

std::shared_ptr<HelpBookViewer> HelpBookSystem::active_viewer() const {
    if (embedded_viewer_) {
        return embedded_viewer_;
    }
    return window_.viewer();
}

void HelpBookSystem::attach_ribbon_tool_tip(RibbonToolTip& tool_tip) {
    on(tool_tip.help_requested(), *this, &HelpBookSystem::on_ribbon_help);
}

void HelpBookSystem::attach_ribbon(Ribbon& ribbon) {
    on(ribbon.help_button_clicked(), *this, &HelpBookSystem::on_ribbon_button_help);
}

void HelpBookSystem::wire_viewer(HelpBookViewer& viewer) {
    on(viewer.external_link(), *this, &HelpBookSystem::on_viewer_external);
    on(viewer.popup_requested(), *this, &HelpBookSystem::on_viewer_popup);
    on(viewer.print_requested(), *this, &HelpBookSystem::on_viewer_print);
    on(viewer.show_requested(), *this, &HelpBookSystem::on_viewer_show);
    on(viewer.presentation_requested(), *this, &HelpBookSystem::on_viewer_presentation);
    on(viewer.close_requested(), *this, &HelpBookSystem::on_viewer_close);
    on(viewer.built_in_language_requested(), *this, &HelpBookSystem::on_viewer_built_in_language);
    viewer.set_labels(options_.labels);
    viewer.set_images(options_.images);
    viewer.set_home(options_.home);
    viewer.set_presentation_switch_visible(docked_viewer_ != nullptr);
    // The help system carries Show me out (on_viewer_show).
    viewer.set_show_me_visible(true);
    viewer.set_section(section());
    apply_direction(viewer);
}

void HelpBookSystem::on_window_viewer_created(HelpBookViewer& viewer) {
    wire_viewer(viewer);
    viewer.set_presentation(HelpViewerPresentation::window);
}

void HelpBookSystem::relabel(HelpBookViewerLabels labels, HelpBookLabels book_labels, std::string more,
                             std::string window_title) {
    options_.labels = std::move(labels);
    options_.book_labels = std::move(book_labels);
    options_.more = std::move(more);
    options_.window_title = std::move(window_title);
    // One viewer may be in two places (embedded and docked are the same
    // viewer when the program offers its pane both ways): it is told once.
    const std::array<std::shared_ptr<HelpBookViewer>, 3> shown{embedded_viewer_, docked_viewer_, window_.viewer()};
    for (std::size_t index = 0; index < shown.size(); ++index) {
        const std::shared_ptr<HelpBookViewer>& viewer = shown[index];
        bool earlier = false;
        for (std::size_t before = 0; before < index; ++before) {
            earlier = earlier || shown[before] == viewer;
        }
        if (viewer != nullptr && !earlier) {
            (*viewer).set_labels(options_.labels);
        }
    }
    const std::shared_ptr<HelpBook> book = popup_book();
    if (book != nullptr) {
        (*book).set_labels(options_.book_labels);
    }
}

void HelpBookSystem::offer_docked_viewer(std::shared_ptr<HelpBookViewer> viewer) {
    if (viewer == docked_viewer_) {
        return;
    }
    if (presentation_ == HelpViewerPresentation::docked) {
        static_cast<void>(set_presentation(HelpViewerPresentation::window));
    }
    docked_viewer_ = std::move(viewer);
    if (docked_viewer_) {
        wire_viewer(*docked_viewer_);
        (*docked_viewer_).set_presentation(HelpViewerPresentation::docked);
    }
    const std::shared_ptr<HelpBookViewer> window_viewer = window_.viewer();
    if (window_viewer) {
        (*window_viewer).set_presentation_switch_visible(docked_viewer_ != nullptr);
    }
}

HelpViewerPresentation HelpBookSystem::presentation() const noexcept { return presentation_; }

// The swap carries the shown viewer's history (adopt_history), so the
// page, Back and Forward survive it; the window closes when help docks and
// opens when it leaves the dock.
bool HelpBookSystem::set_presentation(HelpViewerPresentation presentation) {
    if (presentation != HelpViewerPresentation::window && presentation != HelpViewerPresentation::docked) {
        return false;
    }
    if (presentation == presentation_) {
        return true;
    }
    if (presentation == HelpViewerPresentation::docked) {
        if (!docked_viewer_) {
            return false;
        }
        const std::shared_ptr<HelpBookViewer> from = window_.viewer();
        // Wired when offered: shown here without wiring again.
        embedded_viewer_ = docked_viewer_;
        if (from) {
            (*docked_viewer_).adopt_history(*from);
        }
        presentation_ = presentation;
        window_.close();
    } else {
        const std::shared_ptr<HelpBookViewer> from = docked_viewer_;
        embedded_viewer_.reset();
        presentation_ = presentation;
        const std::shared_ptr<HelpBookViewer> to = present();
        if (to && from) {
            (*to).adopt_history(*from);
        }
    }
    gui_forms::detail::call_out_last(presentation_changed_);
    return true;
}

std::shared_ptr<HelpBookViewer> HelpBookSystem::present() {
    if (embedded_viewer_) {
        // Held before the call-out: its handler may end this system.
        std::shared_ptr<HelpBookViewer> viewer = embedded_viewer_;
        // A page goes to the docked book: the program shows its panel when
        // it is hidden (F1, a ribbon tooltip's F1, helpbook_open).
        if (presentation_ == HelpViewerPresentation::docked && embedded_viewer_ == docked_viewer_) {
            gui_forms::detail::call_out_last(docked_shown_);
        }
        return viewer;
    }
    for (const Attachment& attachment : attachments_) {
        Window* const window = attachment.window.get();
        if (!attachment.handle.active() || window == nullptr) {
            continue;
        }
        const HostServiceStatus status = window_.open(*window, attachment.handle, attachment.window_id,
                                                      options_.window_title, options_.window_size);
        if (!status.accepted()) {
            return {};
        }
        return window_.viewer();
    }
    return window_.viewer();
}

// --- Finding and showing help ---------------------------------------------------------------

HelpTarget HelpBookSystem::resolve(const Control& control) {
    HelpTarget target{};
    const std::shared_ptr<const HelpBookSection> held = section();
    if (!held) {
        return target;
    }
    const HelpBookSection& book = *held;
    // Up from the control: the first record with a body is the page; a
    // record with only a help line on the way is shown as a line on that
    // page, so it becomes the anchor.
    // `held_parent` keeps each ancestor alive while it is read.
    const Control* current = &control;
    Control::Ptr held_parent{};
    std::size_t steps = 0U;
    while (current != nullptr && steps < maximum_resolve_depth) {
        const std::string id((*current).stable_id().value());
        const stxlib::Optional<std::size_t> record = book.find(id);
        if (record.present()) {
            const HelpBookRecord& found = book.records[(*record.value())];
            if (!found.help.empty()) {
                target.page = id;
                return target;
            }
            if (target.anchor.empty() && !found.help_line.empty()) {
                target.anchor = id;
            }
        }
        held_parent = (*current).parent();
        current = held_parent.get();
        ++steps;
    }
    // Nothing had a page: home.
    target.home = true;
    target.anchor.clear();
    if (!options_.home.empty() && book.find(options_.home).present()) {
        target.page = options_.home;
        return target;
    }
    for (const HelpContentsNode& node : book.contents.nodes) {
        if (book.find(node.stable_id).present()) {
            target.page = node.stable_id;
            return target;
        }
    }
    if (!book.records.empty()) {
        target.page = book.records.front().stable_id;
    }
    return target;
}

bool HelpBookSystem::show(std::string_view stable_id, std::string_view anchor) {
    const std::shared_ptr<HelpBookViewer> viewer = present();
    if (!viewer) {
        return false;
    }
    const bool shown = (*viewer).show(stable_id, anchor);
    if (shown) {
        ++counters_.pages_shown;
    }
    return shown;
}

bool HelpBookSystem::show_help_for(const Control& control) {
    const HelpTarget target = resolve(control);
    if (target.page.empty()) {
        return false;
    }
    return show(target.page, target.anchor);
}

bool HelpBookSystem::show_naming_page(std::string_view stable_id) {
    const std::shared_ptr<const HelpBookSection> held = section();
    if (!held) {
        return false;
    }
    const HelpBookSection& book = *held;
    // In contents order: the first page whose links name the control.
    for (const HelpContentsNode& node : book.contents.nodes) {
        const stxlib::Optional<std::size_t> record = book.find(node.stable_id);
        if (record.absent()) {
            continue;
        }
        for (const HelpLinkEntry& link : book.links) {
            if (link.record == *record.value() && link.target == stable_id &&
                (link.kind == HelpLinkKind::show || link.kind == HelpLinkKind::topic)) {
                return show(node.stable_id, stable_id);
            }
        }
    }
    return false;
}

bool HelpBookSystem::show_contents() {
    const std::shared_ptr<HelpBookViewer> viewer = present();
    if (!viewer) {
        return false;
    }
    (*viewer).show_contents();
    return true;
}

bool HelpBookSystem::show_index(std::string_view keyword) {
    const std::shared_ptr<HelpBookViewer> viewer = present();
    if (!viewer) {
        return false;
    }
    (*viewer).show_index(keyword);
    return true;
}

bool HelpBookSystem::show_search(std::string_view text) {
    const std::shared_ptr<HelpBookViewer> viewer = present();
    if (!viewer) {
        return false;
    }
    (*viewer).show_search(text);
    return true;
}

// --- The paper popup ---------------------------------------------------------------------------

bool HelpBookSystem::show_popup(std::string_view stable_id, const Control::Ptr& anchor) {
    const std::shared_ptr<const HelpBookSection> held = section();
    if (!held || !anchor) {
        return false;
    }
    const stxlib::Optional<std::size_t> record = (*held).find(stable_id);
    if (record.absent()) {
        return false;
    }
    HelpPageModel page{};
    static_cast<void>(build_help_page(*held, (*record.value()), page));
    return open_popup(std::move(page), anchor);
}

bool HelpBookSystem::show_card(const Control::Ptr& anchor) { return show_card_for(anchor, anchor); }

bool HelpBookSystem::show_card_for(const Control::Ptr& subject, const Control::Ptr& anchor) {
    const std::shared_ptr<const HelpBookSection> held = section();
    if (!held || !subject || !anchor) {
        return false;
    }
    const HelpTarget target = resolve(*subject);
    // The help line: the subject's own, else the nearest one above it.
    const HelpBookRecord* line_record = nullptr;
    Control::Ptr current = subject;
    std::size_t steps = 0U;
    while (current && steps < maximum_resolve_depth && line_record == nullptr) {
        const stxlib::Optional<std::size_t> record = (*held).find((*current).stable_id().value());
        if (record.present() && !(*held).records[(*record.value())].help_line.empty()) {
            line_record = &(*held).records[(*record.value())];
        }
        current = (*current).parent();
        ++steps;
    }
    if (line_record == nullptr) {
        if (target.page.empty()) {
            return false;
        }
        return show_popup(target.page, anchor);
    }
    HelpPageModel page{};
    page.stable_id = (*line_record).stable_id;
    page.title = (*line_record).title;
    page.fallback = (*line_record).fallback;
    HelpPageBlock block{};
    block.kind = HelpPageBlockKind::paragraph;
    block.first_run = 0U;
    HelpPageRun line{};
    line.text = (*line_record).help_line;
    page.runs.push_back(std::move(line));
    if (!target.page.empty()) {
        HelpPageLink more{};
        more.kind = HelpLinkKind::topic;
        more.target = target.page;
        more.fragment = target.anchor;
        page.links.push_back(std::move(more));
        HelpPageRun space{};
        space.text = " ";
        page.runs.push_back(std::move(space));
        HelpPageRun link{};
        link.text = options_.more;
        link.link.set(0U);
        page.runs.push_back(std::move(link));
    }
    block.run_count = page.runs.size();
    page.blocks.push_back(std::move(block));
    return open_popup(std::move(page), anchor);
}

bool HelpBookSystem::open_popup(HelpPageModel page, const Control::Ptr& anchor) {
    close_popup();
    // A popup still closing is not replaced until it has closed.
    if (!popup_presentation_.is_closed()) {
        return false;
    }
    Window* const window = (*anchor).attached_window();
    if (window == nullptr) {
        return false;
    }
    const std::string prefix = options_.stable_id;
    std::shared_ptr<HelpBook> book = make_control<HelpBook>(StableId(prefix + ".popup"));
    (*book).set_close_visible(true);
    (*book).set_labels(options_.book_labels);
    (*book).set_images(options_.images);
    (*book).show_page(std::move(page));
    AnchoredOverlayPlacement placement{};
    placement.preferred_size = Size{options_.popup_width, popup_minimum_height};
    placement.gap = popup_gap;
    std::shared_ptr<AnchoredOverlayLayer> layer =
        make_control<AnchoredOverlayLayer>(StableId(prefix + ".popup-layer"), anchor, placement);
    const Size client = (*window).client_size();
    (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    (*layer).set_content(book);
    (*layer).dismiss_on_click_away = true;
    (*layer).dismiss_on_escape = true;
    on((*layer).dismiss_requested(), *this, &HelpBookSystem::on_popup_dismissed);
    on((*book).close_requested(), *this, &HelpBookSystem::on_popup_close);
    on((*book).link_activated(), *this, &HelpBookSystem::on_popup_link);
    PopupShown shown{};
    shown.overlay = (*window).open_overlay(anchor, layer, OverlayOptions{.transient = true});
    if (!shown.overlay.connected()) {
        (*layer).clear_content();
        return false;
    }
    shown.layer = layer;
    shown.book = book;
    // No focus scope: the popup is open as soon as it is shown.
    popup_presentation_ = OverlayPresentation<PopupShown>::open(std::move(shown));
    // Now the book can lay text out: size the paper to the page.
    const double content = (*book).layout_for_print(std::max(0.0, options_.popup_width - popup_text_inset));
    placement.preferred_size.height =
        std::clamp(content + popup_chrome_height, popup_minimum_height, popup_maximum_height);
    (*layer).placement = placement;
    static_cast<void>((*window).request_focus(book));
    ++counters_.popups;
    return true;
}

// The layer and book stay alive (retired) past a close from inside their
// own event. A close or open asked meanwhile is refused.
void HelpBookSystem::close_popup() noexcept {
    if (!popup_presentation_.begin_closing()) {
        return;
    }
    PopupShown& closing = *popup_presentation_.closing_state();
    Window* const window = closing.layer ? (*closing.layer).attached_window() : nullptr;
    closing.overlay.disconnect();
    if (closing.layer) {
        // Behind the fail-fast gate: an allocation failure while retiring
        // ends the process (retire), it never leaves this noexcept close.
        gui_forms::detail::call_failing_fast("help_book_system.close_popup.retire", &HelpBookSystem::retire, *this,
                                             window, closing.layer, closing.book);
        closing.layer.reset();
        closing.book.reset();
    }
    popup_presentation_.finish_closing();
}

// An allocation failure here ends the process (the closing callers are
// noexcept): there is no state to fall back to that keeps the frames on the
// stack alive.
void HelpBookSystem::retire(Window* const window, Control::Ptr first, Control::Ptr second) {
    if (window != nullptr) {
        // A window whose dispatcher is closing refuses the post by name (not
        // pending); the controls then wait here.
        const DispatchOperation posted =
            (*window).begin_invoke(std::function<void()>(ReleaseRetired{first, second, retired_}));
        if (posted.pending()) {
            retired_.clear();
            return;
        }
    }
    if (first) {
        retired_.push_back(std::move(first));
    }
    if (second) {
        retired_.push_back(std::move(second));
    }
}

bool HelpBookSystem::popup_open() const noexcept {
    const PopupShown* const shown = popup_presentation_.open_state();
    return shown != nullptr && (*shown).overlay.connected();
}

std::shared_ptr<HelpBook> HelpBookSystem::popup_book() const noexcept {
    const PopupShown* const shown = popup_presentation_.open_state();
    if (shown == nullptr) {
        return {};
    }
    return (*shown).book;
}

void HelpBookSystem::on_popup_link(HelpLinkActivation& activation) {
    if (activation.kind == HelpLinkKind::external) {
        ++counters_.external_links;
        gui_forms::detail::call_out_last(external_link_, activation);
        return;
    }
    if (activation.kind != HelpLinkKind::topic && activation.kind != HelpLinkKind::popup) {
        return;
    }
    const std::string target = activation.target;
    const std::string fragment = activation.fragment;
    close_popup();
    activation.handled = show(target, fragment);
}

void HelpBookSystem::on_popup_close() { close_popup(); }

void HelpBookSystem::on_popup_dismissed(OverlayDismissReason reason) {
    static_cast<void>(reason);
    close_popup();
}

// --- What's This -------------------------------------------------------------------------------------

bool HelpBookSystem::enter_help_mode(Window& window) {
    cancel_help_mode();
    close_popup();
    const Control::Ptr root = window.root();
    if (!root) {
        return false;
    }
    if (!pick_presentation_.is_closed()) {
        return false;
    }
    std::shared_ptr<detail::HelpPickLayer> layer =
        make_control<detail::HelpPickLayer>(StableId(options_.stable_id + ".pick"), *this, window);
    const Size client = window.client_size();
    (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    PickShown opening{};
    opening.lease.overlay = window.open_overlay(root, layer, OverlayOptions{.transient = true});
    if (!opening.lease.overlay.connected()) {
        return false;
    }
    // The window may take the layer back itself (its root hidden, the
    // window closing): help mode then ends without touching the window
    // again (state hunt S6: the scope and the raw window pointer outlived
    // the overlay, and the next cancel ended a scope on a window that may
    // be gone).
    if (Event<>* const closed = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed =
            (*closed).subscribe(Delegate<>::bind<HelpBookSystem, &HelpBookSystem::on_pick_revoked>(*this));
    }
    opening.layer = layer;
    opening.window = &window;
    pick_presentation_ = OverlayPresentation<PickShown>::opening(std::move(opening));
    // Beginning the scope runs focus handlers; one may cancel help mode,
    // and then the scope begun here is ended here. A refused scope (a
    // containing scope, the nesting limit) ends help mode before the
    // refusal leaves.
    FocusScopeId scope{};
    try {
        scope = window.begin_focus_scope(layer, layer);
    } catch (...) {
        cancel_help_mode();
        throw;
    }
    if (!pick_presentation_.settle_open()) {
        if (scope) {
            static_cast<void>(window.end_focus_scope(scope));
        }
        return false;
    }
    (*pick_presentation_.open_state()).lease.scope = scope;
    ++counters_.help_mode_entries;
    return true;
}

// The pick layer stays alive (retired) past a cancel from inside its own
// event. A cancel or entry asked meanwhile is refused.
void HelpBookSystem::cancel_help_mode() noexcept {
    if (!pick_presentation_.begin_closing()) {
        return;
    }
    PickShown& closing = *pick_presentation_.closing_state();
    if (closing.window != nullptr && closing.lease.scope) {
        // Behind the fail-fast gate: ending the scope is a teardown step;
        // a failure in it ends the process instead of leaving this noexcept
        // cancel.
        gui_forms::detail::call_failing_fast("help_book_system.cancel_help_mode.end_scope", &end_pick_scope,
                                             closing.window, closing.lease.scope);
    }
    closing.lease.scope = FocusScopeId{};
    closing.lease.overlay_closed.disconnect();
    closing.lease.overlay.disconnect();
    if (closing.layer) {
        const Control::Ptr none{};
        gui_forms::detail::call_failing_fast("help_book_system.cancel_help_mode.retire", &HelpBookSystem::retire,
                                             *this, closing.window, closing.layer, none);
        closing.layer.reset();
    }
    pick_presentation_.finish_closing();
}

// The window took the pick layer back: its scope went with the overlay, and
// the window is not touched again (it may be closing).
void HelpBookSystem::on_pick_revoked() {
    if (!pick_presentation_.begin_closing()) {
        return;
    }
    PickShown& closing = *pick_presentation_.closing_state();
    closing.lease.scope = FocusScopeId{};
    closing.window = nullptr;
    closing.lease.overlay_closed.disconnect();
    if (closing.layer) {
        retire(nullptr, std::move(closing.layer), Control::Ptr{});
    }
    pick_presentation_.finish_closing();
}

bool HelpBookSystem::agrees_with_itself() const noexcept {
    // Help mode held: a layer, a window, and while shown its overlay is in
    // that window. The popup held: a layer and a book.
    const PickShown* const pick = pick_presentation_.held_state();
    if (pick != nullptr) {
        if (!(*pick).layer || (*pick).window == nullptr) {
            return false;
        }
        if (pick_presentation_.is_shown() && !(*pick).lease.overlay.connected()) {
            return false;
        }
    }
    const PopupShown* const popup = popup_presentation_.held_state();
    if (popup != nullptr && !(*popup).layer) {
        return false;
    }
    return true;
}

bool HelpBookSystem::help_mode_active() const noexcept {
    const PickShown* const shown = pick_presentation_.shown_state();
    return shown != nullptr && (*shown).lease.overlay.connected();
}

void HelpBookSystem::on_pick(Window& window, Point position) {
    cancel_help_mode();
    const Control::Ptr picked = window.hit_test(position);
    if (!picked) {
        return;
    }
    show_card(picked);
}

// --- Keys and program routes ---------------------------------------------------------------------------

bool HelpBookSystem::on_help_key(Window& window) {
    ++counters_.requests;
    if (help_mode_active()) {
        cancel_help_mode();
        return true;
    }
    Control::Ptr focused = window.focused_control();
    if (!focused) {
        focused = window.root();
    }
    if (!focused) {
        return false;
    }
    return show_help_for(*focused);
}

bool HelpBookSystem::on_help_mode_key(Window& window) {
    ++counters_.requests;
    return enter_help_mode(window);
}

void HelpBookSystem::on_help_requested(HelpRequestEvent& request) {
    if (request.handled) {
        return;
    }
    ++counters_.requests;
    for (const Attachment& attachment : attachments_) {
        Window* const window = attachment.window.get();
        const Control::Ptr target = window != nullptr ? (*window).find(request.target_stable_id) : Control::Ptr{};
        if (!target) {
            continue;
        }
        request.handled = show_help_for(*target);
        return;
    }
    request.handled = show(request.target_stable_id);
}

void HelpBookSystem::on_ribbon_help(const RibbonToolTipHelpRequest& request) {
    ++counters_.requests;
    // The tooltip's topic; else the item's record, then the target's.
    if (!request.help_topic.empty() && show(request.help_topic)) {
        return;
    }
    if (!request.item_id.empty() && show(request.item_id)) {
        return;
    }
    // A command with no page of its own: the first page that names it, at
    // the line that does (F1 on Pencil opens the page whose prose says
    // "Click [Pencil](tool-2)").
    if (!request.item_id.empty() && show_naming_page(request.item_id)) {
        return;
    }
    for (const Attachment& attachment : attachments_) {
        Window* const window = attachment.window.get();
        const Control::Ptr target = window != nullptr ? (*window).find(request.target_stable_id) : Control::Ptr{};
        if (!target) {
            continue;
        }
        show_help_for(*target);
        return;
    }
    show(request.target_stable_id);
}

void HelpBookSystem::on_ribbon_button_help(const RibbonHelpRequest& request) {
    ++counters_.requests;
    for (const Attachment& attachment : attachments_) {
        Window* const window = attachment.window.get();
        const Control::Ptr ribbon = window != nullptr ? (*window).find(request.ribbon_id) : Control::Ptr{};
        if (!ribbon) {
            continue;
        }
        static_cast<void>(show_card_for((*window).root(), ribbon));
        return;
    }
}

// --- Viewer events ---------------------------------------------------------------------------------------

void HelpBookSystem::on_viewer_external(HelpLinkActivation& activation) {
    ++counters_.external_links;
    gui_forms::detail::call_out_last(external_link_, activation);
}

void HelpBookSystem::on_viewer_popup(HelpLinkActivation& activation) {
    const std::shared_ptr<HelpBookViewer> viewer = active_viewer();
    if (!viewer) {
        return;
    }
    activation.handled = show_popup(activation.target, (*viewer).book());
}

void HelpBookSystem::on_viewer_print(HelpPrintRequest& request) { gui_forms::detail::call_out_last(print_requested_, request); }

void HelpBookSystem::on_viewer_built_in_language() { use_built_in_language(true); }

void HelpBookSystem::on_viewer_show(HelpLinkActivation& activation) {
    const HelpShowResult result = show_control(activation.target);
    activation.handled = result.found;
}

void HelpBookSystem::on_viewer_presentation() {
    const HelpViewerPresentation next = presentation_ == HelpViewerPresentation::window
                                            ? HelpViewerPresentation::docked
                                            : HelpViewerPresentation::window;
    static_cast<void>(set_presentation(next));
}

void HelpBookSystem::on_viewer_close() { gui_forms::detail::call_out_last(docked_close_requested_); }

// --- Show me -------------------------------------------------------------------------------------

namespace {

// How long Show me lends the ring when no input takes it back first.
constexpr FrameInterval show_me_duration = std::chrono::seconds(4);
// The deepest a tree walk looks for a ribbon.
constexpr std::size_t maximum_show_depth = 256U;

struct RibbonItem final {
    std::shared_ptr<Ribbon> ribbon{};
    std::string virtual_item{};
    std::size_t tab{};
    std::string tab_text{};
    std::string text{};
};

// `text` without its mnemonic marks ("&Home" is "Home", "&&" is "&").
[[nodiscard]] std::string without_mnemonic(std::string_view text) {
    std::string plain;
    plain.reserve(text.size());
    for (std::size_t index = 0U; index < text.size(); ++index) {
        if (text[index] == '&' && index + 1U < text.size()) {
            ++index;
        }
        plain.push_back(text[index]);
    }
    return plain;
}

[[nodiscard]] std::string ribbon_node(std::string_view ribbon_id, std::string_view kind, std::string_view id) {
    std::string identity(ribbon_id);
    identity.push_back('.');
    identity.append(kind);
    identity.push_back('.');
    identity.append(id);
    return identity;
}

// The ribbon item (a tab, a group or a command) `stable_id` names in
// `ribbon`'s definition, if any.
[[nodiscard]] bool find_in_ribbon(const std::shared_ptr<Ribbon>& ribbon, std::string_view stable_id, RibbonItem& found) {
    const std::string ribbon_id((*ribbon).stable_id().value());
    const std::span<const RibbonTabSpec> tabs = (*ribbon).tabs();
    for (std::size_t tab = 0U; tab < tabs.size(); ++tab) {
        const RibbonTabSpec& spec = tabs[tab];
        found.ribbon = ribbon;
        found.tab = tab;
        found.tab_text = without_mnemonic(spec.text);
        if (spec.stable_id == stable_id) {
            found.virtual_item = ribbon_node(ribbon_id, "tab", spec.stable_id);
            found.text = found.tab_text;
            return true;
        }
        for (const RibbonGroupSpec& group : spec.groups) {
            if (group.stable_id == stable_id) {
                found.virtual_item = ribbon_node(ribbon_id, "group", group.stable_id);
                found.text = group.caption;
                return true;
            }
            for (const RibbonCommandSpec& command : group.commands) {
                if (command.stable_id == stable_id) {
                    found.virtual_item = ribbon_node(ribbon_id, "command", command.stable_id);
                    found.text = without_mnemonic(command.text);
                    return true;
                }
            }
        }
    }
    return false;
}

// Walks `control`'s subtree for a ribbon whose definition names
// `stable_id`.
[[nodiscard]] bool find_ribbon_item(const Control::Ptr& control, std::string_view stable_id, std::size_t depth,
                                    RibbonItem& found) {
    if (!control || depth > maximum_show_depth) {
        return false;
    }
    const std::shared_ptr<Ribbon> ribbon = std::dynamic_pointer_cast<Ribbon>(control);
    if (ribbon && find_in_ribbon(ribbon, stable_id, found)) {
        return true;
    }
    for (const Control::Ptr& child : (*control).children()) {
        if (find_ribbon_item(child, stable_id, depth + 1U, found)) {
            return true;
        }
    }
    return false;
}

} // namespace

HelpBookSystem::ShownTarget HelpBookSystem::find_shown_target(std::string_view stable_id) const {
    ShownTarget target{};
    if (stable_id.empty()) {
        return target;
    }
    for (const Attachment& attachment : attachments_) {
        Window* const live = attachment.window.get();
        if (live == nullptr) {
            continue;
        }
        Window& window = *live;
        const Control::Ptr control = window.find(stable_id);
        if (control) {
            target.window = &window;
            target.window_id = attachment.window_id;
            target.control = control;
            // The name assistive technology reads for it.
            target.title = (*control).semantic_descriptor().name;
            return target;
        }
    }
    for (const Attachment& attachment : attachments_) {
        Window* const live = attachment.window.get();
        if (live == nullptr) {
            continue;
        }
        Window& window = *live;
        RibbonItem item{};
        if (find_ribbon_item(window.root(), stable_id, 0U, item)) {
            target.window = &window;
            target.window_id = attachment.window_id;
            target.control = item.ribbon;
            target.virtual_item = std::move(item.virtual_item);
            target.ribbon_tab = stxlib::Optional<std::size_t>::of(item.tab);
            target.ribbon_tab_text = std::move(item.tab_text);
            target.title = std::move(item.text);
            return target;
        }
    }
    return target;
}

// Selects each tab page above the control and the ribbon tab of a ribbon
// item; expands nothing that would run the program's code and invokes
// nothing. Answers where it is, innermost last ("Home tab").
std::string HelpBookSystem::reveal_path(const ShownTarget& target, std::string_view stable_id) {
    static_cast<void>(stable_id);
    std::string where;
    const std::size_t* const ribbon_tab = target.ribbon_tab.value();
    if (ribbon_tab != nullptr) {
        Ribbon& ribbon = static_cast<Ribbon&>(*target.control);
        const std::span<const RibbonTabSpec> tabs = ribbon.tabs();
        const bool available = *ribbon_tab < tabs.size() &&
                               (tabs[*ribbon_tab].tab_set.empty() ||
                                ribbon.tab_set_availability(tabs[*ribbon_tab].tab_set) !=
                                    RibbonTabSetAvailability::not_available) &&
                               tabs[*ribbon_tab].enabled;
        if (available && ribbon.selected_tab.read() != stxlib::Optional<std::size_t>::of(*ribbon_tab)) {
            ribbon.selected_tab = stxlib::Optional<std::size_t>::of(*ribbon_tab);
        }
        if (!target.ribbon_tab_text.empty()) {
            where = target.ribbon_tab_text + " tab";
        }
        return where;
    }
    // Up from the control: each tab page on the way is selected in its
    // tab control, outermost last, so the words read inside out.
    std::vector<std::string> pages;
    Control::Ptr child = target.control;
    Control::Ptr parent = child ? (*child).parent() : Control::Ptr{};
    std::size_t steps = 0U;
    while (parent && steps < maximum_show_depth) {
        const std::shared_ptr<TabPage> page = std::dynamic_pointer_cast<TabPage>(parent);
        const Control::Ptr above = (*parent).parent();
        // The page's tab control: its parent, or the control whose page
        // host holds it, a few levels up.
        std::shared_ptr<TabControl> tabs{};
        Control::Ptr holder = page ? above : Control::Ptr{};
        for (std::size_t level = 0U; holder && !tabs && level < 3U; ++level) {
            tabs = std::dynamic_pointer_cast<TabControl>(holder);
            holder = (*holder).parent();
        }
        if (page && tabs) {
            if ((*tabs).selected_tab.read() != page) {
                (*tabs).selected_tab = page;
            }
            if (!(*page).text.read().empty()) {
                pages.push_back(without_mnemonic((*page).text.read()) + " tab");
            }
        }
        child = parent;
        parent = above;
        ++steps;
    }
    // Outermost first: the pages were met walking up.
    for (std::vector<std::string>::const_reverse_iterator page_name = pages.crbegin(); page_name != pages.crend();
         ++page_name) {
        if (!where.empty()) {
            where += ", ";
        }
        where += *page_name;
    }
    return where;
}

HelpShowResult HelpBookSystem::show_control(std::string_view stable_id) {
    HelpShowResult result{};
    result.stable_id = std::string(stable_id);
    const ShownTarget target = find_shown_target(stable_id);
    const std::shared_ptr<HelpBookViewer> viewer = active_viewer();
    if (target.window == nullptr || !target.control) {
        return result;
    }
    result.found = true;
    result.window_id = target.window_id;
    // The book's title for the control when it has one, else its own.
    const std::shared_ptr<const HelpBookSection> held = section();
    result.title = target.title;
    if (held) {
        const stxlib::Optional<std::size_t> record = (*held).find(stable_id);
        if (record.present() && !(*held).records[(*record.value())].title.empty()) {
            result.title = (*held).records[(*record.value())].title;
        }
    }
    if (result.title.empty()) {
        result.title = result.stable_id;
    }
    result.where = reveal_path(target, stable_id);
    result.announcement = result.where.empty() ? result.title : result.title + ", " + result.where;
    // The ring is lent at the next settle, after the tab just selected
    // lays out; the window's own focus stays where it is.
    (*target.window).point_out(target.control, show_me_duration, target.virtual_item);
    if (viewer) {
        (*viewer).set_status(result.announcement);
    }
    ++counters_.controls_shown;
    return result;
}

HelpBookSystemSnapshot HelpBookSystem::snapshot() const noexcept {
    HelpBookSystemSnapshot snapshot = counters_;
    snapshot.attached_windows = attachments_.size();
    snapshot.popup_open = popup_open();
    snapshot.help_mode = help_mode_active();
    return snapshot;
}

namespace {

// The events HelpBookSystem adds to those of Component, in declaration order.
constexpr stx::Array<InteractionDeclaration, 5> help_book_system_interactions{{
    {.name = "external_link", .payload = "HelpLinkActivation", .mutable_payload = true},
    {.name = "print_requested", .payload = "HelpPrintRequest", .mutable_payload = true},
    {.name = "presentation_changed", .payload = "", .mutable_payload = false},
    {.name = "docked_close_requested", .payload = "", .mutable_payload = false},
    {.name = "docked_shown", .payload = "", .mutable_payload = false},
}};

} // namespace

void HelpBookSystem::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), help_book_system_interactions.begin(), help_book_system_interactions.end());
}

} // namespace gui_forms
