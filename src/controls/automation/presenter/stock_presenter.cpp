#include "stock_presenter.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/event/event/event.hpp"
#include "gui_forms/host/windowing/desktop_coordinates.hpp"
#include "gui_forms/host/windowing/host_windowing.hpp"
#include "gui_forms/surface_root/requests/surface_requests.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/presentation/band/window_band.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../core/surface_root/access/surface_request_access.hpp"
#include "../../../core/surface_root/access/surface_schedule_access.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <string_view>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <utility>

namespace gui_forms::automation {
namespace {

// The band the presenter declares on a window that has none: wide enough
// to read as "a model is using this" from across the room (MCP round 1),
// not the study's thin effect.
constexpr double sign_band_width = 5.0;
// How long the band moves after a read, and after the last call of a run of
// acts ends (a sweep's lap and more).
constexpr std::chrono::milliseconds glint_moment{1800};
// The glint's laps a second (the band's limiter allows at most 1).
constexpr double sweep_frequency = 0.6;
constexpr Color white{255U, 255U, 255U, 255U};

// The most scalar values of a client's name the presenter shows.
constexpr std::size_t maximum_label_scalars = 40U;

// Whether a scalar value is left out of a shown name: C0 and C1 controls
// and DEL, and the format characters that move or hide text (soft hyphen,
// the zero-width and joiner marks, the bidirectional marks, embeddings,
// overrides and isolates, the line and paragraph separators, the byte
// order mark).
bool hidden_scalar(const std::uint32_t scalar) noexcept {
    const bool control = scalar < 0x20U || (scalar >= 0x7FU && scalar <= 0x9FU);
    const bool format = scalar == 0xADU || (scalar >= 0x200BU && scalar <= 0x200FU) ||
                        (scalar >= 0x2028U && scalar <= 0x202EU) || (scalar >= 0x2060U && scalar <= 0x2069U) ||
                        scalar == 0xFEFFU;
    return control || format;
}

// A name a client states, as the presenter shows it: one line, hidden
// scalars dropped, each run of spaces one space, trimmed, and at most
// maximum_label_scalars scalars (an ellipsis marks a cut). The name is the
// client's own and unverified (ClientIdentity), from either path (MCP or
// attach), so this is the one place both are cleaned. The text is valid
// UTF-8 (both paths validate it); a byte that starts no sequence is dropped.
std::string displayed_name(const std::string& name) {
    std::string shown{};
    std::size_t scalars = 0U;
    bool space_pending = false;
    std::size_t at = 0U;
    while (at < name.size()) {
        const unsigned char lead = static_cast<unsigned char>(name[at]);
        std::size_t length = 1U;
        std::uint32_t scalar = lead;
        if (lead >= 0xF0U) {
            length = 4U;
            scalar = lead & 0x07U;
        } else if (lead >= 0xE0U) {
            length = 3U;
            scalar = lead & 0x0FU;
        } else if (lead >= 0xC0U) {
            length = 2U;
            scalar = lead & 0x1FU;
        } else if (lead >= 0x80U) {
            at += 1U;
            continue;
        }
        if (length > name.size() - at) {
            break;
        }
        const std::string_view sequence = std::string_view(name).substr(at, length);
        for (std::size_t next = 1U; next < length; ++next) {
            scalar = (scalar << 6U) | (static_cast<unsigned char>(sequence[next]) & 0x3FU);
        }
        const bool space = scalar == 0x20U || scalar == 0x09U || scalar == 0x0AU || scalar == 0x0DU ||
                           scalar == 0xA0U || scalar == 0x2028U || scalar == 0x2029U;
        if (space) {
            space_pending = !shown.empty();
        } else if (!hidden_scalar(scalar)) {
            const std::size_t needed = scalars + (space_pending ? 1U : 0U) + 1U;
            if (needed > maximum_label_scalars) {
                shown.append("\u2026");
                break;
            }
            if (space_pending) {
                shown.push_back(' ');
                scalars += 1U;
                space_pending = false;
            }
            shown.append(name, at, length);
            scalars += 1U;
        }
        at += length;
    }
    return shown;
}

// The model as the title note names it: its own name when the client gives
// one, else the client's, else "A model"; shown as displayed_name makes it.
std::string model_label(const ClientIdentity& client) {
    const std::string model = displayed_name(client.model_name);
    if (!model.empty()) {
        return model;
    }
    const std::string named = displayed_name(client.client_name);
    if (!named.empty()) {
        return named;
    }
    return std::string("A model");
}

// The sentence that tells who asks, after the library's own question: the
// name a client gives itself is quoted at the end, so it cannot change what
// the question says.
std::string stated_by(const ClientIdentity& client) {
    const std::string text = " It names itself \u201c" + model_label(client) + "\u201d.";
    return text;
}

constexpr Size dialog_size{480.0, 200.0};
// The take question's countdown ticks once a second.
constexpr std::chrono::milliseconds countdown_tick{1000};

// A dialog's stable ID and window title.
const char* dialog_id(PresenterDialog dialog) noexcept {
    switch (dialog) {
    case PresenterDialog::take: return "automation.take";
    case PresenterDialog::take_back: return "automation.take-back";
    case PresenterDialog::consent: return "automation.question";
    case PresenterDialog::model_dialog: return "automation.model-dialog";
    }
    return "automation.question";
}

const char* dialog_title(PresenterDialog dialog) noexcept {
    switch (dialog) {
    case PresenterDialog::take: return "Allow a model to take control?";
    case PresenterDialog::take_back: return "Take back control?";
    case PresenterDialog::consent: return "Allow destructive acts?";
    case PresenterDialog::model_dialog: return "A model is answering a dialog";
    }
    return "Allow destructive acts?";
}

std::size_t dialog_index(PresenterDialog dialog) noexcept {
    const std::size_t index = static_cast<std::size_t>(dialog);
    return index < presenter_dialog_count ? index : presenter_dialog_count - 1U;
}

// A dialog's content: the heading, the text, an optional warning, and its
// two buttons. Its buttons' clicks reach the presenter, which outlives the
// dialog (it destroys its dialogs first).
class PresenterPanel final : public Control {
public:
    static constexpr bool initialize_tree_after_construction = true;

    PresenterPanel(StableId stable_id, StockPresenter* presenter, PresenterDialog dialog, std::string heading,
                   std::string text, std::string warning)
        : Control(std::move(stable_id)), presenter_(presenter), dialog_(dialog), heading_(std::move(heading)),
          text_(std::move(text)), warning_(std::move(warning)) {}

    void initialize_control_tree() {
        const std::string base(stable_id().value());
        heading_label_ = make_control<Label>(StableId(base + ".heading"), heading_);
        (*heading_label_).text_wrapping = TextWrapping::word;
        add_child(heading_label_);
        text_label_ = make_control<Label>(StableId(base + ".text"), text_);
        (*text_label_).text_wrapping = TextWrapping::word;
        add_child(text_label_);
        if (!warning_.empty()) {
            warning_label_ = make_control<Label>(StableId(base + ".warning"), warning_);
            (*warning_label_).text_wrapping = TextWrapping::word;
            add_child(warning_label_);
        }
        const bool take_back = dialog_ == PresenterDialog::take_back || dialog_ == PresenterDialog::model_dialog;
        decline_ = make_control<Button>(StableId(base + ".decline"), take_back ? "Keep Waiting" : "Don't Allow");
        on((*decline_).clicked(), *this, &PresenterPanel::decline_clicked);
        add_child(decline_);
        accept_ = make_control<Button>(StableId(base + ".accept"), take_back ? "Take Back Control" : "Allow");
        on((*accept_).clicked(), *this, &PresenterPanel::accept_clicked);
        add_child(accept_);
    }

    // The heading and paragraphs stack at their measured heights, a
    // paragraph's gap apart (round 3: fixed boxes centred each one, leaving
    // large gaps); the buttons sit at the bottom right.
    void arrange(Rect final_bounds) override {
        arrange_self(final_bounds);
        const double width = final_bounds.width - 2.0 * margin;
        double top = 14.0;
        place_paragraph(heading_label_, width, final_bounds.height, top);
        place_paragraph(text_label_, width, final_bounds.height, top);
        place_paragraph(warning_label_, width, final_bounds.height, top);
        set_child_layout(decline_, Rect{final_bounds.width - 330.0, final_bounds.height - 48.0, 140.0, 32.0});
        set_child_layout(accept_, Rect{final_bounds.width - 180.0, final_bounds.height - 48.0, 160.0, 32.0});
    }

    // Places `label` at `top` at its measured height; `top` moves below it.
    void place_paragraph(const std::shared_ptr<Label>& label, double width, double height, double& top) {
        if (!label) {
            return;
        }
        // Held: a library-made Label; its measure runs no application code.
        const Size wanted = gui_forms::detail::call_out_held_to(&Control::measure, *label, Size{width, height});
        set_child_layout(label, Rect{margin, top, width, wanted.height});
        top += wanted.height + paragraph_gap;
    }

    void accept_clicked(ButtonBase&) {
        if (presenter_ != nullptr) {
            (*presenter_).dialog_chosen(dialog_, true);
        }
    }
    void decline_clicked(ButtonBase&) {
        if (presenter_ != nullptr) {
            (*presenter_).dialog_chosen(dialog_, false);
        }
    }
    [[nodiscard]] const std::shared_ptr<Label>& text_label() const noexcept { return text_label_; }

private:
    StockPresenter* presenter_{};
    PresenterDialog dialog_{PresenterDialog::consent};
    std::string heading_{};
    std::string text_{};
    std::string warning_{};
    static constexpr double margin = 20.0;
    static constexpr double paragraph_gap = 10.0;
    std::shared_ptr<Label> heading_label_{};
    std::shared_ptr<Label> text_label_{};
    std::shared_ptr<Label> warning_label_{};
    std::shared_ptr<Button> decline_{};
    std::shared_ptr<Button> accept_{};
};

// A dialog's closed callback (ApplicationWindowOptions::closed).
// A dialog's ready callback: the dialog moves over the program window
// (presenter_dialog_place).
struct CentreOnOwner final {
    ApplicationWindowHandle owner{};
    void operator()(Window&, ApplicationWindowHandle dialog) const {
        const HostWindowFrameResult owner_frame = owner.frame();
        const HostWindowFrameResult dialog_frame = dialog.frame();
        if (!owner_frame.status.accepted() || !dialog_frame.status.accepted()) {
            return;
        }
        const HostMonitorResult screens = dialog.windows().monitors();
        const std::vector<HostMonitor> none{};
        const Rect content = presenter_dialog_place(owner_frame.frame, dialog_frame.frame,
                                                    screens.status.accepted() ? screens.monitors : none);
        static_cast<void>(dialog.request_frame(content));
    }
};

struct DialogClosed final {
    StockPresenter* presenter{};
    PresenterDialog dialog{};
    void operator()() const noexcept { (*presenter).dialog_closed(dialog); }
};

// A dialog closes at its own dispatcher turn: never from inside one of its
// own button's clicks, which run on the dialog's window.
struct DeferredClose final {
    std::weak_ptr<StockPresenter*> presenter{};
    PresenterDialog dialog{};
    std::uint64_t generation{};
    void operator()() const noexcept {
        const std::shared_ptr<StockPresenter*> live = presenter.lock();
        if (live) {
            (**live).close_posted_dialog(dialog, generation);
        }
    }
};

// The take question's countdown tick (schedule_ui_timer's callback).
struct CountdownTick final {
    std::weak_ptr<StockPresenter*> presenter{};
    void operator()(FrameTime) const noexcept {
        const std::shared_ptr<StockPresenter*> live = presenter.lock();
        if (live) {
            (**live).countdown_ticked();
        }
    }
};

// A read's glint ends (an ambient wake's callback: the glint never holds
// the window from idle).
struct GlintEnd final {
    StockPresenter* presenter{};
    WindowRef window{};
    void operator()(FrameTime) const noexcept { (*presenter).glint_ended(window); }
};

} // namespace

StockPresenter::StockPresenter() : self_(gui_forms::detail::make_library_shared<StockPresenter*>(this)) {}

StockPresenter::~StockPresenter() {
    self_.reset();
    countdown_tick_.disconnect();
    close_dialog_now(PresenterDialog::take);
    close_dialog_now(PresenterDialog::take_back);
    close_dialog_now(PresenterDialog::consent);
    close_dialog_now(PresenterDialog::model_dialog);
    disconnected();
    console_.hide();
}

void StockPresenter::bind_control(AutomationControl* control) noexcept {
    control_ = control;
}

Rect presenter_dialog_place(const HostWindowFrame& owner, const HostWindowFrame& dialog,
                            const std::vector<HostMonitor>& monitors) noexcept {
    // The dialog's decorations left of and above its client area.
    const double left = dialog.content.x - dialog.outer.x;
    const double top = dialog.content.y - dialog.outer.y;
    const double width = dialog.outer.width;
    const double height = dialog.outer.height;
    const Rect anchor = owner.outer.width > 0.0 && owner.outer.height > 0.0 ? owner.outer : owner.content;
    const Point centre{anchor.x + anchor.width / 2.0, anchor.y + anchor.height / 2.0};
    Rect outer{centre.x - width / 2.0, centre.y - height / 2.0, width, height};
    if (!monitors.empty()) {
        std::size_t chosen = monitors.size();
        for (std::size_t index = 0U; index < monitors.size(); ++index) {
            if (monitors[index].work_area.contains(centre)) {
                chosen = index;
                break;
            }
        }
        if (chosen == monitors.size()) {
            chosen = nearest_logical_monitor(monitors, DesktopLogicalPoint{centre.x, centre.y});
        }
        outer = fit_to_work_area(outer, monitors[chosen].work_area);
    }
    const Rect content{outer.x + left, outer.y + top, dialog.content.width, dialog.content.height};
    return content;
}

void StockPresenter::set_windowing(const ApplicationWindowHandle& owner, std::string_view owner_id,
                                   const WindowRef& owner_model) {
    if (owner_.active()) {
        return;
    }
    owner_ = owner;
    owner_id_ = std::string(owner_id);
    owner_model_ = owner_model;
}

StockPresenter::BandWindow* StockPresenter::find_band(const Window& window) noexcept {
    for (BandWindow& entry : windows_) {
        if (entry.window.get() == &window) {
            return &entry;
        }
    }
    return nullptr;
}

void StockPresenter::window_attached(Window& window) {
    // Unsigned: the window is never entered, so no band or note reaches it.
    if (unsigned_ || find_band(window) != nullptr) {
        return;
    }
    const Size client = window.client_size();
    const Rect content = window.content_rect();
    // A window that reserves a band of its own keeps it; the presenter only
    // changes its appearance.
    const bool band_reserved = content.width < client.width || content.height < client.height;
    if (!band_reserved) {
        WindowBandOptions options{};
        options.width = sign_band_width;
        window.declare_band(options);
    }
    BandWindow entry{};
    entry.window = window.window_ref();
    windows_.push_back(std::move(entry));
    window.set_band_appearance(sign_appearance(window, false));
    show_sign(window);
}

WindowBandAppearance StockPresenter::sign_appearance(const Window& window, bool moving) const {
    WindowBandAppearance appearance{};
    // No model: the band reserves its width and draws nothing.
    if (!connected_) {
        return appearance;
    }
    const Control::Ptr root = window.root();
    const Color accent = root ? product::basic_style((*root)).accent : Color{38U, 114U, 185U, 255U};
    // The accent, solid; in motion a white glint runs round it (the band
    // turns the glint into a tint change where motion is stilled).
    appearance.state = moving ? WindowBandState::sweeping : WindowBandState::rest;
    appearance.rest_colour = stxlib::Optional<Color>::of(accent);
    appearance.lit_colour = stxlib::Optional<Color>::of(white);
    appearance.frequency = sweep_frequency;
    return appearance;
}

void StockPresenter::show_sign(Window& window) noexcept {
    const bool connected = connected_ && !unsigned_;
    const bool in_control = connected && in_control_;
    try {
        // AI mode: the stripes over the control surfaces and the X cursor,
        // and no tooltips (one that shows closes at once; MCP round 4).
        window.set_model_veil(in_control);
        detail::SurfaceRequestAccess::hold_tool_tips(window, in_control);
        // Windows 11's own border joins the sign in the accent.
        stxlib::Optional<Color> border{};
        const Control::Ptr root = window.root();
        if (connected && root) {
            border = stxlib::Optional<Color>::of(product::basic_style((*root)).accent);
        }
        window.set_system_border_colour(border);
        if (!connected) {
            window.set_title_note(nullptr);
            return;
        }
        const std::string note =
            " \u2014 " + model_label(client_) + (in_control ? " is in control" : " is connected");
        window.set_title_note(note.c_str());
    } catch (...) {
        // A name that is not valid title text, or no memory: the band still
        // shows the model is connected.
    }
}

void StockPresenter::window_detached(Window& window) noexcept {
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].window.get() != &window) {
            continue;
        }
        windows_[index].glint_end.disconnect();
        const bool connected = connected_;
        connected_ = false;
        show_sign(window);
        connected_ = connected;
        windows_.erase(windows_.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
}

void StockPresenter::client_changed(const ClientIdentity& client) {
    client_ = client;
    connected_ = true;
    for (BandWindow& entry : windows_) {
        Window* const window = entry.window.get();
        if (window == nullptr) {
            continue;
        }
        (*window).set_band_appearance(sign_appearance(*window, entry.steady));
        show_sign(*window);
    }
    update_console();
}

void StockPresenter::activity(Window& window, AutomationActivity activity) {
    BandWindow* const entry = find_band(window);
    if (entry == nullptr) {
        return;
    }
    (*entry).glint_end.disconnect();
    switch (activity) {
    case AutomationActivity::reading: {
        // A read moves the band for a moment; while acts run it moves
        // already.
        if ((*entry).steady) {
            return;
        }
        window.set_band_appearance(sign_appearance(window, true));
        (*entry).glint_end = detail::SurfaceScheduleAccess::request_ambient_wake(
            window, FrameClock::now() + glint_moment, GlintEnd{this, window.window_ref()});
        return;
    }
    case AutomationActivity::acting:
    case AutomationActivity::waiting:
        // The band moves until the calls finish and a moment after: its
        // motion is ambient, so the act still reaches idle
        // (SurfaceRoot::next_settling_wake).
        (*entry).steady = true;
        window.set_band_appearance(sign_appearance(window, true));
        return;
    }
    rest(*entry);
}

void StockPresenter::rest(BandWindow& entry) noexcept {
    entry.glint_end.disconnect();
    entry.steady = false;
    Window* const window = entry.window.get();
    if (window == nullptr) {
        return;
    }
    try {
        (*window).set_band_appearance(sign_appearance(*window, false));
    } catch (...) {
        // The band refused (a window closing): nothing is left to show.
    }
}

void StockPresenter::glint_ended(const WindowRef& window) noexcept {
    for (BandWindow& entry : windows_) {
        if (entry.window.get() == window.get() && !entry.steady) {
            rest(entry);
        }
    }
}

void StockPresenter::pointer_moved(Window&, Point, bool) noexcept {
    // Nothing shows on the top border: the title note names the model.
}

void StockPresenter::calls_finished() noexcept {
    // The motion runs on a moment after the last call, so a quick act still
    // shows it; a new call before then keeps it moving.
    for (BandWindow& entry : windows_) {
        if (!entry.steady) {
            continue;
        }
        entry.steady = false;
        Window* const window = entry.window.get();
        if (window == nullptr) {
            rest(entry);
            continue;
        }
        try {
            entry.glint_end.disconnect();
            entry.glint_end = detail::SurfaceScheduleAccess::request_ambient_wake(
                *window, FrameClock::now() + glint_moment, GlintEnd{this, (*window).window_ref()});
        } catch (...) {
            rest(entry);
        }
    }
}

void StockPresenter::control_changed(ControlState state, const ClientIdentity& client) {
    client_ = client;
    in_control_ = state == ControlState::model_control;
    for (BandWindow& entry : windows_) {
        Window* const window = entry.window.get();
        if (window != nullptr) {
            show_sign(*window);
        }
    }
    update_console();
    if (!in_control_) {
        close_dialog(PresenterDialog::take_back);
    }
    if (control_hook_ != nullptr) {
        control_hook_(control_context_, state);
    }
    if (state != ControlState::asking) {
        countdown_tick_.disconnect();
        close_dialog(PresenterDialog::take);
    }
}

std::string StockPresenter::take_text(std::int64_t seconds) const {
    const std::string text = "A model wants to use this program. While it is in control your clicks and keys go "
                             "to a dialog that lets you take control back. Allowed in " +
                             std::to_string(std::max<std::int64_t>(seconds, 0)) + " s unless you refuse." +
                             stated_by(client_);
    return text;
}

void StockPresenter::ask_take(const ClientIdentity& client, std::chrono::milliseconds countdown) {
    client_ = client;
    countdown_end_ = FrameClock::now() + countdown;
    std::string why{};
    const std::int64_t seconds = std::chrono::duration_cast<std::chrono::seconds>(countdown).count();
    const bool opened = open_dialog(PresenterDialog::take, "Allow a model to take control?", take_text(seconds),
                                    std::string{}, why);
    // Nobody can be asked: refused (a question that cannot be shown is
    // never Allow).
    if (!opened) {
        if (control_ != nullptr) {
            (*control_).refuse_take();
        }
        return;
    }
    arm_countdown();
}

void StockPresenter::arm_countdown() noexcept {
    countdown_tick_.disconnect();
    for (const BandWindow& entry : windows_) {
        Window* const window = entry.window.get();
        const Control::Ptr root = window == nullptr ? Control::Ptr{} : (*window).root();
        if (!root) {
            continue;
        }
        try {
            countdown_tick_ = (*window).schedule_ui_timer(*root, countdown_tick, FrameClock::now() + countdown_tick,
                                                          CountdownTick{self_});
            return;
        } catch (...) {
            // This window cannot schedule (closing): the next one.
        }
    }
}

void StockPresenter::countdown_ticked() noexcept {
    countdown_tick_.disconnect();
    if (control_ == nullptr || (*control_).state() != ControlState::asking) {
        return;
    }
    const FrameTime now = FrameClock::now();
    const std::size_t take = dialog_index(PresenterDialog::take);
    if (dialogs_[take].get() == nullptr || dialog_closing_[take]) {
        // The question is no longer on screen (audit M24): a question not
        // shown is never Allow. Don't Allow only changes the control's
        // state (AutomationControl::refuse_take), and calls no presenter.
        (*control_).refuse_take();
        return;
    }
    if (now >= countdown_end_) {
        // The countdown ran out: Allow (the owner's control model).
        close_dialog(PresenterDialog::take);
        try {
            (*control_).answer_take(true);
        } catch (...) {
            // AI mode could not be shown: the control gave control back.
        }
        return;
    }
    const std::int64_t left =
        std::chrono::duration_cast<std::chrono::milliseconds>(countdown_end_ - now).count() / 1000 + 1;
    const std::shared_ptr<Label> label = countdown_label_.lock();
    if (label && dialogs_[dialog_index(PresenterDialog::take)].get() != nullptr) {
        try {
            (*label).text = take_text(left);
        } catch (...) {
            // The text could not change (no memory): the countdown runs on.
        }
    }
    arm_countdown();
}

void StockPresenter::offer_take_back(const ClientIdentity& client) {
    client_ = client;
    const std::size_t take_back = dialog_index(PresenterDialog::take_back);
    if (dialogs_[take_back].get() != nullptr && !dialog_closing_[take_back]) {
        return;
    }
    std::string why{};
    const std::string label = model_label(client);
    static_cast<void>(open_dialog(PresenterDialog::take_back, "Do you want to take back control of this program?",
                                  "Taking back ends " + label + "'s control and interrupts its work; it is told in "
                                  "its next reply.",
                                  label + " has not yet released the application.", why));
}

void StockPresenter::ask_consent(const ClientIdentity& client) {
    client_ = client;
    std::string why{};
    const bool opened = open_dialog(PresenterDialog::consent, "Allow file edits and destructive acts?",
                                    "Allow the connected model to edit files and perform potentially destructive "
                                    "acts? Your answer holds until the program closes." +
                                        stated_by(client),
                                    std::string{}, why);
    // No windowing to ask with: the question stays unasked, and the act
    // says it could not be shown (round 2: never "the user did not allow").
    if (!opened && control_ != nullptr) {
        (*control_).consent_not_shown(why);
    }
}

void StockPresenter::user_step_needed(Window& window, const SemanticNode& node, std::string_view what) {
    const Control::Ptr root = window.root();
    if (unsigned_ || !root) {
        return;
    }
    ToolTipRequest request{};
    request.text = std::string(what);
    request.description = client_label(client_) + " is waiting for you";
    request.anchor = node.bounds;
    request.duration = stxlib::Optional<std::chrono::milliseconds>::of(std::chrono::milliseconds{0});
    try {
        static_cast<void>(window.request_tool_tip(root, std::move(request)));
    } catch (const std::invalid_argument&) {
        // Empty text or a node outside the window: the reply still says it.
    }
}

void StockPresenter::model_dialog_shown(std::uint64_t dialog, std::string_view title, std::string_view summary) {
    // A shared launch only (M4 (a)); a first-come or script launch shows nothing.
    if (!shared_ || unsigned_ || !connected_ || title.empty()) {
        return;
    }
    model_dialog_closed(model_dialog_);
    model_dialog_ = dialog;
    for (BandWindow& entry : windows_) {
        Window* const window = entry.window.get();
        if (window == nullptr) {
            continue;
        }
        const Control::Ptr root = (*window).root();
        if (!root) {
            continue;
        }
        ToolTipRequest request{};
        request.text = std::string(title);
        request.description = client_label(client_) + " is answering this dialog";
        if (!summary.empty()) {
            request.description += ": " + std::string(summary);
        }
        // Shown until the dialog closes (model_dialog_closed withdraws it).
        request.duration = stxlib::Optional<std::chrono::milliseconds>::of(std::chrono::milliseconds{0});
        try {
            model_notice_ = (*window).request_tool_tip(root, std::move(request));
            model_notice_window_ = (*window).window_ref();
        } catch (const std::invalid_argument&) {
            // Text that is not valid UTF-8: the model's reply still names the dialog.
        }
        break;
    }
    update_console();
}

void StockPresenter::model_dialog_closed(std::uint64_t dialog) noexcept {
    if (dialog == 0U || dialog != model_dialog_) {
        return;
    }
    model_dialog_ = 0U;
    Window* const window = model_notice_window_.get();
    // A notice the root already dropped changes nothing (an ID that is not
    // current is ignored).
    if (window != nullptr && model_notice_ != 0U) {
        // The presenter runs on the root thread, so the withdrawal's thread
        // check holds; anything it throws is a defect, which ends here
        // (STXC-EXC's fail-fast edge).
        try {
            (*window).withdraw_tool_tip_request(model_notice_);
        } catch (const std::exception& error) {
            gui_forms::detail::fail_fast("stock_presenter.model_dialog_closed", error.what());
        }
    }
    model_notice_ = 0U;
    model_notice_window_ = WindowRef{};
    update_console();
}

void StockPresenter::disconnected() noexcept {
    model_dialog_closed(model_dialog_);
    connected_ = false;
    in_control_ = false;
    countdown_tick_.disconnect();
    close_dialog(PresenterDialog::take);
    close_dialog(PresenterDialog::take_back);
    close_dialog(PresenterDialog::consent);
    for (BandWindow& entry : windows_) {
        // rest() reads connected_, now false: the plain band.
        rest(entry);
        Window* const window = entry.window.get();
        if (window == nullptr) {
            continue;
        }
        show_sign(*window);
    }
    update_console();
}

bool StockPresenter::presenter_window(const SurfaceRoot& window) const noexcept {
    for (const WindowRef& dialog : dialogs_) {
        const SurfaceRoot* const own = dialog.get();
        if (own != nullptr && own == &window) {
            return true;
        }
    }
    return console_.owns(window);
}

void StockPresenter::update_console() noexcept {
    const bool shown = connected_ && in_control_ && !unsigned_;
    if (!shown) {
        console_.hide();
        return;
    }
    try {
        static_cast<void>(console_.show(owner_, owner_id_, owner_model_));
    } catch (...) {
        // The button could not open (no memory, a refusing host): AI mode
        // still shows on the window itself.
    }
}

void StockPresenter::console_changed() {
    console_.refresh();
}

void StockPresenter::console_pressed() {
    if (control_ == nullptr || (*control_).state() != ControlState::model_control) {
        return;
    }
    (*control_).offer_take_back();
}

bool StockPresenter::dialog_open(PresenterDialog dialog) const noexcept {
    const bool open = dialogs_[dialog_index(dialog)].get() != nullptr;
    return open;
}

bool StockPresenter::open_dialog(PresenterDialog dialog, const std::string& heading, const std::string& text,
                                 const std::string& warning, std::string& why) {
    const std::size_t index = dialog_index(dialog);
    // A dialog already on screen is the question asked. One whose close is
    // posted is not (audit M24: the take question re-asked before the user's
    // Don't Allow closed it counted as shown, and its countdown then
    // allowed with nothing on screen): it closes now and a fresh one opens.
    if (dialogs_[index].get() != nullptr && !dialog_closing_[index]) {
        return true;
    }
    if (dialogs_[index].get() != nullptr) {
        close_dialog_now(dialog);
    }
    if (!owner_.active()) {
        why = "the program has no window to ask from";
        return false;
    }
    const ApplicationWindows windowing = owner_.windows();
    if (!windowing.active()) {
        why = "the program's windowing has stopped";
        return false;
    }
    const char* const id = dialog_id(dialog);
    const std::shared_ptr<PresenterPanel> panel =
        make_control<PresenterPanel>(StableId(std::string(id)), this, dialog, heading, text, warning);
    if (dialog == PresenterDialog::take) {
        countdown_label_ = (*panel).text_label();
    }
    std::unique_ptr<Window> model = std::make_unique<Window>(panel, dialog_size);
    const WindowRef reference = (*model).window_ref();
    ApplicationWindow entry{};
    entry.stable_id = id;
    entry.owner_id = owner_id_;
    entry.tool_window = true;
    // The take and take-back questions answer whatever modal state the
    // model opened, at any depth (owner, round 3: Take Back Control did not
    // respond while the model's Resize dialog was open).
    entry.outside_modality = true;
    entry.model = std::move(model);
    entry.options.title = dialog_title(dialog);
    entry.options.initial_size = dialog_size;
    entry.options.minimum_size = dialog_size;
    entry.options.minimizable = false;
    entry.options.closed = DialogClosed{this, dialog};
    entry.options.ready = CentreOnOwner{owner_};
    // Set before opening: the gate asks presenter_window for the dialog's
    // first input, which may come during open_window.
    dialogs_[index] = reference;
    dialog_closing_[index] = false;
    dialog_generations_[index] = dialog_generations_[index] + 1U;
    const ApplicationWindowOpenResult opened = windowing.open_window(std::move(entry));
    if (!opened.status.accepted()) {
        dialogs_[index] = WindowRef{};
        why = "the program refused to open the dialog window";
        return false;
    }
    dialog_handles_[index] = opened.window;
    return true;
}

void StockPresenter::close_dialog(PresenterDialog dialog) noexcept {
    const std::size_t index = dialog_index(dialog);
    if (self_ && dialogs_[index].get() != nullptr) {
        for (const BandWindow& entry : windows_) {
            Window* const window = entry.window.get();
            if (window == nullptr) {
                continue;
            }
            try {
                static_cast<void>(
                    (*window).begin_invoke(DeferredClose{self_, dialog, dialog_generations_[index]}));
                dialog_closing_[index] = true;
                return;
            } catch (...) {
                // The window stopped accepting work: close now.
                break;
            }
        }
    }
    close_dialog_now(dialog);
}

void StockPresenter::close_posted_dialog(PresenterDialog dialog, std::uint64_t generation) noexcept {
    const std::size_t index = dialog_index(dialog);
    if (generation != dialog_generations_[index]) {
        return;
    }
    close_dialog_now(dialog);
}

void StockPresenter::close_dialog_now(PresenterDialog dialog) noexcept {
    const std::size_t index = dialog_index(dialog);
    dialog_closing_[index] = false;
    ApplicationWindowHandle& handle = dialog_handles_[index];
    if (!handle.active()) {
        dialogs_[index] = WindowRef{};
        return;
    }
    const ApplicationWindowHandle closing = handle;
    handle = ApplicationWindowHandle{};
    // The closed callback runs before destroy_window returns; it finds the
    // handle cleared and answers nothing.
    try {
        static_cast<void>(owner_.windows().destroy_window(closing));
    } catch (...) {
        // The run is ending: its windows close with it.
    }
    dialogs_[index] = WindowRef{};
}

void StockPresenter::dialog_closed(PresenterDialog dialog) noexcept {
    const std::size_t index = dialog_index(dialog);
    ApplicationWindowHandle& handle = dialog_handles_[index];
    const bool by_user = handle.active();
    handle = ApplicationWindowHandle{};
    dialogs_[index] = WindowRef{};
    dialog_closing_[index] = false;
    if (!by_user || control_ == nullptr) {
        return;
    }
    try {
        // Closing the take question or the destructive-act question is
        // Don't Allow; closing the take-back dialog keeps waiting.
        if (dialog == PresenterDialog::take) {
            countdown_tick_.disconnect();
            (*control_).answer_take(false);
        } else if (dialog == PresenterDialog::consent) {
            if ((*control_).consent() == ConsentState::asking) {
                (*control_).answer_consent(false);
            }
        }
    } catch (...) {
        // The control's presenter call failed: the state already changed
        // (the control changes state first).
    }
}

void StockPresenter::dialog_chosen(PresenterDialog dialog, bool accepted) {
    close_dialog(dialog);
    if (control_ == nullptr) {
        return;
    }
    switch (dialog) {
    case PresenterDialog::take:
        countdown_tick_.disconnect();
        (*control_).answer_take(accepted);
        return;
    case PresenterDialog::take_back:
    case PresenterDialog::model_dialog:
        // Taking back ends the model's questions, cancelling its dialog.
        if (accepted) {
            (*control_).user_took_back();
        }
        return;
    case PresenterDialog::consent:
        if ((*control_).consent() == ConsentState::asking) {
            (*control_).answer_consent(accepted);
        }
        return;
    }
    // A value outside PresenterDialog: no dialog of the presenter's, nothing
    // to answer.
    return;
}

} // namespace gui_forms::automation
