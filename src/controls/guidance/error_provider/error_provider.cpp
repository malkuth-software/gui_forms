#include "../../../core/collections/array.hpp"
#include "gui_forms/components/error_provider/error_provider.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "../error_layer/error_layer.hpp"
#include "../error_glyph/error_glyph.hpp"
#include "../guidance_utilities.hpp"
#include "gui_forms/binding.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/presentation/presentation_types.hpp"
#include "../../../core/binding/binding_source/binding_source_access.hpp"
#include "../../../core/control/control/control_provider_access.hpp"
#include "../../../core/surface_root/access/surface_lifetime_access.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "error_provider_ic_checks.hpp"

#include <array>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <utility>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {
namespace ic = detail::ic::error_provider;

using namespace guidance_detail;
struct ErrorProvider::Entry final : public LibraryAllocated {
    std::weak_ptr<Control> target;
    std::string error;
    ErrorIconAlignment alignment{ErrorIconAlignment::middle_right};
    double padding{};
    std::shared_ptr<ErrorLayer> layer;
    std::shared_ptr<ErrorGlyph> glyph;
    std::unique_ptr<OverlayToken> overlay;
    SubscriptionToken bounds_subscription;
    // The shown overlay's closed event: the visual is dropped when the
    // window closes the overlay (its target disposed or hidden, a text-scale
    // change, the window going).
    SubscriptionToken closed_subscription;
    // Visuals opened for the entry: each opening's layer and glyph take
    // their own stable ids. A visual closed in this turn (a text-scale
    // change closes every overlay) can still hold its ids until the window
    // settles, and the one opened again at once must not reuse them.
    std::uint64_t openings{};
};

struct ErrorProvider::TargetBoundsObserver final {
    ErrorProvider* provider{};
    std::weak_ptr<Control> target;

    void operator()(Rect) const {
        const std::shared_ptr<Control> retained = target.lock();
        if (!retained) {
            return;
        }
        Entry* entry = (*provider).find_entry(*retained);
        if (entry != nullptr) {
            (*provider).position_visual(*entry);
        }
    }
};

// The window closed the entry's overlay: the visual goes with it.
struct ErrorProvider::VisualClosedObserver final {
    ErrorProvider* provider{};
    std::uint64_t runtime_id{};

    void operator()() const {
        (*provider).visual_closed(runtime_id);
    }
};

[[nodiscard]] bool error_snapshot_less(
    const ErrorIconSnapshot& left,
    const ErrorIconSnapshot& right) noexcept {
    return left.target_stable_id < right.target_stable_id;
}

ErrorProvider::ErrorProvider(Window& window)
    : window_lifetime_(detail::SurfaceLifetimeAccess::observe(window)),
      provider_id_(next_error_provider_id.fetch_add(1U)) {
    window.verify_access("ErrorProvider construction");
    availability_subscription_ = window.control_availability_changed().subscribe(
        *this, Delegate<const ControlAvailabilityChange&>::bind<
            ErrorProvider, &ErrorProvider::control_availability_changed>(*this));
    presentation_subscription_ = window.presentation_changed().subscribe(
        *this, Delegate<const PresentationSettings&>::bind<
            ErrorProvider, &ErrorProvider::presentation_settings_changed>(*this));
    root_bounds_subscription_ = (*window.root()).arranged_bounds_changed().subscribe(
        *this, Delegate<Rect>::bind<
            ErrorProvider, &ErrorProvider::root_bounds_changed>(*this));
}

ErrorProvider::~ErrorProvider() {
    if (is_alive()) {
        try {
            dispose();
        } catch (...) {
            entries_.clear();
        }
    }
}

// The window's events reach a live provider only: dispose revokes the
// subscriptions it owns, and these return for one raised while it goes.
void ErrorProvider::control_availability_changed(
    const ControlAvailabilityChange&) {
    if (!is_alive()) {
        return;
    }
    refresh_all_visuals(false);
}

void ErrorProvider::presentation_settings_changed(
    const PresentationSettings&) {
    if (!is_alive()) {
        return;
    }
    refresh_all_visuals(false);
}

// By id, each entry found again after a write: a bounds write may settle,
// and what the settle raises may reach this provider (a visual closed, an
// entry erased).
void ErrorProvider::root_bounds_changed(Rect) {
    Window* owner = bound_window();
    if (owner == nullptr || !is_alive()) {
        return;
    }
    for (const std::uint64_t id : entry_ids()) {
        Entry* entry = find_entry(id);
        if (entry == nullptr) {
            continue;
        }
        if (!visual_live(*entry)) {
            close_visual(*entry);
            continue;
        }
        const std::shared_ptr<ErrorLayer> layer = (*entry).layer;
        (*layer).set_requested_bounds(
            {0.0, 0.0, (*owner).client_size().width, (*owner).client_size().height});
        entry = find_entry(id);
        if (entry != nullptr) {
            position_visual(*entry);
        }
    }
}

Window* ErrorProvider::bound_window() const noexcept {
    const std::shared_ptr<gui_forms::detail::WindowLifetime> lifetime = window_lifetime_.lock();
    return lifetime ? (*lifetime).window : nullptr;
}

void ErrorProvider::require_access(std::string_view operation) const {
    if (!is_alive()) {
        throw std::logic_error("GUI.Forms cannot use a disposed ErrorProvider");
    }
    Window* owner = bound_window();
    if (owner == nullptr) {
        throw std::logic_error("GUI.Forms cannot use an ErrorProvider after Window shutdown");
    }
    (*owner).verify_access(operation);
}

bool ErrorProvider::can_extend(const std::shared_ptr<Control>& target) const {
    Window* owner = bound_window();
    if ((owner == nullptr) || !target || !(*target).is_alive()) {
        return false;
    }
    (*owner).verify_access("ErrorProvider target query");
    return (*target).attached_window() == owner &&
           (*owner).find((*target).stable_id().value()).get() == target.get();
}

ErrorProvider::Entry* ErrorProvider::find_entry(const Control& target) {
    const EntryMap::iterator found = entries_.find(target.runtime_id().value);
    return found == entries_.end() ? nullptr : (*found).second.get();
}

ErrorProvider::Entry* ErrorProvider::find_entry(std::uint64_t runtime_id) {
    const EntryMap::iterator found = entries_.find(runtime_id);
    return found == entries_.end() ? nullptr : (*found).second.get();
}

std::vector<std::uint64_t> ErrorProvider::entry_ids() const {
    std::vector<std::uint64_t> ids;
    ids.reserve(entries_.size());
    for (const std::pair<const std::uint64_t, std::unique_ptr<Entry>>& mapped_entry : entries_) {
        ids.push_back(mapped_entry.first);
    }
    return ids;
}

const ErrorProvider::Entry* ErrorProvider::find_entry(const Control& target) const {
    const EntryMap::const_iterator found =
        entries_.find(target.runtime_id().value);
    return found == entries_.end() ? nullptr : (*found).second.get();
}

ErrorProvider::Entry& ErrorProvider::require_entry(
    const std::shared_ptr<Control>& target) {
    if (!can_extend(target)) {
        throw std::invalid_argument(
            "GUI.Forms ErrorProvider target must be live and attached to its Window");
    }
    if (Entry* existing = find_entry(*target)) {
        return *existing;
    }
    std::unique_ptr<gui_forms::ErrorProvider::Entry> entry = std::make_unique<Entry>();
    (*entry).target = target;
    const std::weak_ptr<Control> weak_target = target;
    (*entry).bounds_subscription = (*target).arranged_bounds_changed().subscribe(
        *this, TargetBoundsObserver{this, weak_target});
    Entry& result = *entry;
    entries_.emplace((*target).runtime_id().value, std::move(entry));
    return result;
}

void ErrorProvider::set_error(const std::shared_ptr<Control>& target,
                              std::string error_value) {
    require_access("ErrorProvider error mutation");
    if (!validate_utf8(error_value).valid()) {
        throw std::invalid_argument("GUI.Forms error text must be valid UTF-8");
    }
    Entry& entry = require_entry(target);
    if (entry.error == error_value) {
        return;
    }
    entry.error = std::move(error_value);
    if (entry.error.empty()) {
        detail::ControlProviderAccess::clear_provider_error(*target, provider_id_);
    } else {
        detail::ControlProviderAccess::set_provider_error(*target, provider_id_, entry.error);
    }
    refresh_visual(entry, true);
    const ErrorProviderChange change{
        std::string((*target).stable_id().value()), entry.error};
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), error_changed_, change)) {
        return;
    }
    erase_if_empty((*target).runtime_id().value);
}

std::string ErrorProvider::error(const Control& target) const {
    if (Window* owner = bound_window()) {
        (*owner).verify_access("ErrorProvider error query");
    }
    const Entry* entry = find_entry(target);
    return (entry != nullptr) ? (*entry).error : std::string{};
}

void ErrorProvider::clear() {
    require_access("ErrorProvider clear");
    // Taken out first: closing a visual settles and publishes, and what that
    // raises may reach this provider, which then finds no entry to change.
    EntryMap cleared = std::move(entries_);
    entries_.clear();
    for (std::pair<const std::uint64_t, std::unique_ptr<Entry>>& mapped_entry :
         cleared) {
        std::unique_ptr<Entry>& entry = mapped_entry.second;
        if (const std::shared_ptr<gui_forms::Control> target = (*entry).target.lock(); target && (*target).is_alive()) {
            detail::ControlProviderAccess::clear_provider_error(*target, provider_id_);
        }
        close_visual(*entry);
    }
}

bool ErrorProvider::has_errors() const noexcept {
    Window* owner = bound_window();
    for (const std::pair<const std::uint64_t, std::unique_ptr<Entry>>& pair :
         entries_) {
        const Entry& entry = *pair.second;
        const std::shared_ptr<gui_forms::Control> target = entry.target.lock();
        if (!entry.error.empty() && target && (*target).is_alive() &&
            (*target).attached_window() == owner) {
            return true;
        }
    }
    return false;
}

void ErrorProvider::set_icon_alignment(const std::shared_ptr<Control>& target,
                                       ErrorIconAlignment alignment) {
    require_access("ErrorProvider icon-alignment mutation");
    if (!valid_alignment(alignment)) {
        throw std::invalid_argument("GUI.Forms error icon alignment is invalid");
    }
    Entry& entry = require_entry(target);
    if (entry.alignment == alignment) {
        return;
    }
    entry.alignment = alignment;
    position_visual(entry);
}

ErrorIconAlignment ErrorProvider::icon_alignment(const Control& target) const {
    if (Window* owner = bound_window()) {
        (*owner).verify_access("ErrorProvider icon-alignment query");
    }
    const Entry* entry = find_entry(target);
    return (entry != nullptr) ? (*entry).alignment : ErrorIconAlignment::middle_right;
}

void ErrorProvider::set_icon_padding(const std::shared_ptr<Control>& target,
                                     double padding) {
    require_access("ErrorProvider icon-padding mutation");
    if (!std::isfinite(padding) || padding < -1024.0 || padding > 1024.0) {
        throw std::invalid_argument(
            "GUI.Forms error icon padding must be finite and bounded");
    }
    Entry& entry = require_entry(target);
    if (entry.padding == padding) {
        return;
    }
    entry.padding = padding;
    position_visual(entry);
}

double ErrorProvider::icon_padding(const Control& target) const {
    if (Window* owner = bound_window()) {
        (*owner).verify_access("ErrorProvider icon-padding query");
    }
    const Entry* entry = find_entry(target);
    return (entry != nullptr) ? (*entry).padding : 0.0;
}

void ErrorProvider::prepare_write(const decltype(icon_size)&, double& incoming) {
    require_access("ErrorProvider icon-size mutation");
    if (!ic::admits_icon_size(incoming)) {
        throw std::invalid_argument(
            "ErrorProvider icon size must be finite and between 8 and 64");
    }
}

void ErrorProvider::written(const decltype(icon_size)&) {
    refresh_all_visuals(false);
}

void ErrorProvider::prepare_write(const decltype(blink_rate)&, std::chrono::milliseconds& incoming) {
    require_access("ErrorProvider blink-rate mutation");
    if (incoming < minimum_flash_phase ||
        incoming > std::chrono::minutes(1)) {
        throw std::invalid_argument(
            "GUI.Forms ErrorProvider blink rate must be between 167 ms (three flashes a second) and 1 minute");
    }
}

void ErrorProvider::written(const decltype(blink_rate)&) {
    refresh_all_visuals(false);
}

void ErrorProvider::prepare_write(const decltype(blink_style)&, ErrorBlinkStyle& incoming) {
    require_access("ErrorProvider blink-style mutation");
    if (!valid_blink_style(incoming)) {
        throw std::invalid_argument("GUI.Forms ErrorProvider blink style is invalid");
    }
}

void ErrorProvider::written(const decltype(blink_style)&) {
    refresh_all_visuals(true);
}

void ErrorProvider::prepare_write(const decltype(right_to_left)&, bool&) {
    require_access("ErrorProvider direction mutation");
}

void ErrorProvider::written(const decltype(right_to_left)&) {
    refresh_all_visuals(false);
    gui_forms::detail::call_out_last(right_to_left_changed_, right_to_left.read());
}

void ErrorProvider::prepare_write(const decltype(icon)&, stxlib::Optional<ImageId>& incoming) {
    require_access("ErrorProvider icon mutation");
    Window* owner = bound_window();
    const ImageId* image = incoming.value();
    // A stock icon (E10) names no registry entry and is valid anywhere.
    const bool stock = image != nullptr && is_stock_icon_image(*image);
    if (image != nullptr && !stock && ((*image).value == 0U || (owner == nullptr) ||
                                       (*owner).image_resources().find(*image).absent())) {
        throw std::invalid_argument(
            "GUI.Forms ErrorProvider icon must identify a live Window image or a stock icon");
    }
}

void ErrorProvider::written(const decltype(icon)&) {
    refresh_all_visuals(false);
}

std::shared_ptr<Control> ErrorProvider::container_control() const noexcept {
    Window* owner = bound_window();
    return (owner != nullptr) ? (*owner).root() : std::shared_ptr<Control>{};
}

// data_source is a view onto the weak data_source_: an unchanged write
// updates the binding, and source_disposed resets the field.
void ErrorProvider::write_view(const decltype(data_source)&, std::shared_ptr<BindingSource> source) {
    require_access("ErrorProvider data-source mutation");
    if (data_source_.lock() == source) {
        update_binding();
        return;
    }
    if (source && (!(*source).is_alive() || detail::BindingSourceAccess::bound_window(*source) != bound_window())) {
        throw std::invalid_argument(
            "GUI.Forms ErrorProvider data source must be live and owned by its Window");
    }
    source_list_subscription_.disconnect();
    source_current_subscription_.disconnect();
    source_completion_subscription_.disconnect();
    source_disposed_subscription_.disconnect();
    clear_bound_errors();
    binding_errors_.clear();
    data_source_ = source;
    if (source) {
        source_list_subscription_ = (*source).list_changed().subscribe(
            *this, Delegate<const BindingListChange&>::bind<
                ErrorProvider, &ErrorProvider::source_list_changed>(*this));
        source_current_subscription_ = (*source).current_changed().subscribe(
            *this, Delegate<>::bind<
                ErrorProvider, &ErrorProvider::source_current_changed>(*this));
        source_completion_subscription_ = (*source).binding_complete().subscribe(
            *this, Delegate<BindingCompleteEvent&>::bind<
                ErrorProvider, &ErrorProvider::binding_completed>(*this));
        source_disposed_subscription_ = (*source).disposed_event().subscribe(
            *this, Delegate<>::bind<
                ErrorProvider, &ErrorProvider::source_disposed>(*this));
    }
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), data_source_changed_)) {
        return;
    }
    update_binding();
}

std::shared_ptr<BindingSource> ErrorProvider::read_view(const decltype(data_source)&) const {
    return data_source_.lock();
}

void ErrorProvider::source_list_changed(const BindingListChange&) {
    update_binding();
}

void ErrorProvider::source_current_changed() {
    binding_errors_.clear();
    update_binding();
}

void ErrorProvider::source_disposed() noexcept {
    source_list_subscription_.disconnect();
    source_current_subscription_.disconnect();
    source_completion_subscription_.disconnect();
    source_disposed_subscription_.disconnect();
    clear_bound_errors();
    binding_errors_.clear();
    data_source_.reset();
    // The steps above cannot throw; a data_source_changed handler's
    // exception ends the process at the fail-fast gate (STXC-EXC).
    // The tail form: nothing of this provider is used after the handlers,
    // so no caller is made (making one allocates).
    gui_forms::detail::call_out_last_failing_fast("error_provider.source_disposed", data_source_changed_);
}

void ErrorProvider::append_unique_error(
    std::vector<std::string>& values, std::string value) {
    if (!value.empty() &&
        std::find(values.begin(), values.end(), value) == values.end()) {
        values.push_back(std::move(value));
    }
}

// The name is canonicalized before the comparison.
void ErrorProvider::prepare_write(const decltype(data_member)&, std::string& incoming) {
    require_access("ErrorProvider data-member mutation");
    if (!validate_utf8(incoming).valid()) {
        throw std::invalid_argument(
            "GUI.Forms ErrorProvider data member must be valid UTF-8");
    }
    if (!incoming.empty()) {
        incoming = canonical_binding_name(incoming);
    }
}

void ErrorProvider::written(const decltype(data_member)&) {
    binding_errors_.clear();
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                     data_member_changed_, data_member.read())) {
        return;
    }
    update_binding();
}

void ErrorProvider::bind_to_data_and_errors(
    std::shared_ptr<BindingSource> source, std::string member) {
    data_member = std::move(member);
    data_source = std::move(source);
}

void ErrorProvider::clear_bound_errors() noexcept {
    std::unordered_map<std::uint64_t, std::weak_ptr<Control>> targets =
        std::move(bound_targets_);
    bound_targets_.clear();
    for (std::pair<const std::uint64_t, std::weak_ptr<Control>>& target_entry :
         targets) {
        std::weak_ptr<Control>& weak = target_entry.second;
        if (const std::shared_ptr<gui_forms::Control> target = weak.lock(); target && (*target).is_alive()) {
            try { set_error(target, {}); } catch (...) {}
        }
    }
}

void ErrorProvider::binding_completed(BindingCompleteEvent& event) {
    if ((event.binding == nullptr) || (*event.binding).source() != data_source_.lock()) {
        return;
    }
    Control* raw = (*event.binding).target();
    if (raw == nullptr) {
        return;
    }
    const std::shared_ptr<gui_forms::Control> target = (*raw).weak_from_this().lock();
    if (event.state == BindingCompleteState::success && !event.cancel) {
        binding_errors_.erase(event.binding);
    } else if (target) {
        std::string error = event.error_text;
        if (error.empty()) {
            error = "The value was not accepted.";
        }
        binding_errors_[event.binding] = {target, std::move(error)};
    }
    update_binding();
}

void ErrorProvider::update_binding() {
    require_access("ErrorProvider binding refresh");
    const std::shared_ptr<gui_forms::BindingSource> source = data_source_.lock();
    if (!source || !(*source).is_alive()) {
        clear_bound_errors();
        binding_errors_.clear();
        return;
    }

    struct Aggregate final {
        std::shared_ptr<Control> target;
        std::vector<std::string> errors;
    };
    std::unordered_map<std::uint64_t, Aggregate> aggregates;
    const std::vector<std::shared_ptr<Binding>> bindings = (*source).bindings();
    std::unordered_set<const Binding*> active_bindings;
    for (const std::shared_ptr<gui_forms::Binding>& binding : bindings) {
        if (binding) {
            active_bindings.insert(binding.get());
        }
        Control* raw = binding ? (*binding).target() : nullptr;
        const std::shared_ptr<gui_forms::Control> target = (raw != nullptr) ? (*raw).weak_from_this().lock() : nullptr;
        if (!target || !can_extend(target)) {
            continue;
        }
        Aggregate& aggregate = aggregates[(*target).runtime_id().value];
        aggregate.target = target;
        append_unique_error(aggregate.errors, (*source).current_error({}));
        std::string field((*binding).data_member());
        if (!data_member.read().empty()) {
            field = data_member.read() + "." + field;
        }
        std::string record_error = (*source).current_error(field);
        if (record_error.empty() && !data_member.read().empty()) {
            record_error = (*source).current_error((*binding).data_member());
        }
        append_unique_error(aggregate.errors, std::move(record_error));
        if (const BindingErrorMap::iterator found =
                binding_errors_.find(binding.get());
            found != binding_errors_.end()) {
            append_unique_error(aggregate.errors, (*found).second.second);
        }
    }

    std::unordered_map<std::uint64_t, std::weak_ptr<Control>> previous =
        std::move(bound_targets_);
    bound_targets_.clear();
    for (std::pair<const std::uint64_t, Aggregate>& aggregate_entry :
         aggregates) {
        const std::uint64_t id = aggregate_entry.first;
        Aggregate& aggregate = aggregate_entry.second;
        std::string text;
        for (const std::string& item : aggregate.errors) {
            if (!text.empty()) {
                text += "\n";
            }
            text += item;
        }
        set_error(aggregate.target, std::move(text));
        bound_targets_[id] = aggregate.target;
        previous.erase(id);
    }
    for (std::pair<const std::uint64_t, std::weak_ptr<Control>>& target_entry :
         previous) {
        std::weak_ptr<Control>& weak = target_entry.second;
        if (const std::shared_ptr<gui_forms::Control> target = weak.lock(); target && (*target).is_alive()) {
            set_error(target, {});
        }
    }
    BindingErrorMap::iterator error = binding_errors_.begin();
    while (error != binding_errors_.end()) {
        const std::shared_ptr<Control> target = (*error).second.first.lock();
        if (!target || !(*target).is_alive() ||
            !active_bindings.contains((*error).first)) {
            error = binding_errors_.erase(error);
        } else {
            ++error;
        }
    }
}

void ErrorProvider::write_view(const decltype(tag)&, std::any incoming) {
    require_access("ErrorProvider tag mutation");
    tag_ = std::move(incoming);
}

std::any ErrorProvider::read_view(const decltype(tag)&) const {
    std::any held = tag_;
    return held;
}

namespace {

// The alignment on the other side of the target, at the same height.
ErrorIconAlignment mirrored_alignment(ErrorIconAlignment alignment) noexcept {
    switch (alignment) {
    case ErrorIconAlignment::top_left: return ErrorIconAlignment::top_right;
    case ErrorIconAlignment::top_right: return ErrorIconAlignment::top_left;
    case ErrorIconAlignment::middle_left: return ErrorIconAlignment::middle_right;
    case ErrorIconAlignment::middle_right: return ErrorIconAlignment::middle_left;
    case ErrorIconAlignment::bottom_left: return ErrorIconAlignment::bottom_right;
    case ErrorIconAlignment::bottom_right: return ErrorIconAlignment::bottom_left;
    }
    // An alignment outside the enumeration is left as it is.
    return alignment;
}

} // namespace

Rect ErrorProvider::icon_bounds(const Entry& entry) const noexcept {
    const std::shared_ptr<gui_forms::Control> target = entry.target.lock();
    Window* owner = bound_window();
    if (!target || (owner == nullptr)) {
        return {};
    }
    const stxlib::Optional<Rect> anchor_bounds = (*target).hit_absolute_bounds();
    if (anchor_bounds.absent()) {
        return {};
    }
    const Rect anchor = (*anchor_bounds.value());
    ErrorIconAlignment alignment = entry.alignment;
    if (right_to_left.read()) {
        alignment = mirrored_alignment(alignment);
    }
    const bool left = alignment == ErrorIconAlignment::top_left ||
                      alignment == ErrorIconAlignment::middle_left ||
                      alignment == ErrorIconAlignment::bottom_left;
    double x = left ? anchor.x - icon_size.read() - entry.padding
                    : anchor.right() + entry.padding;
    double y = anchor.y;
    if (alignment == ErrorIconAlignment::middle_left ||
        alignment == ErrorIconAlignment::middle_right) {
        y = anchor.y + (anchor.height - icon_size.read()) * 0.5;
    } else if (alignment == ErrorIconAlignment::bottom_left ||
               alignment == ErrorIconAlignment::bottom_right) {
        y = anchor.bottom() - icon_size.read();
    }
    const Size client = (*owner).client_size();
    x = std::clamp(x, 0.0, std::max(0.0, client.width - icon_size.read()));
    y = std::clamp(y, 0.0, std::max(0.0, client.height - icon_size.read()));
    return {x, y, icon_size.read(), icon_size.read()};
}

// Whether the entry shows its visual: an entry holds a visual only while
// its overlay is open, since the closed event drops it (visual_closed).
bool ErrorProvider::visual_live(const Entry& entry) noexcept {
    const bool live = entry.overlay && (*entry.overlay).connected() && entry.layer && entry.glyph;
    return live;
}

// Whether the entry should show a visual: an error on a live, visible target
// of this provider's window.
bool ErrorProvider::visual_wanted(const Entry& entry) const {
    Window* owner = bound_window();
    const std::shared_ptr<gui_forms::Control> target = entry.target.lock();
    const bool wanted = !entry.error.empty() && (owner != nullptr) && target && (*target).is_alive() &&
                        (*target).attached_window() == owner && (*target).effectively_visible();
    return wanted;
}

void ErrorProvider::position_visual(Entry& entry) {
    if (!visual_live(entry)) {
        return;
    }
    const Rect bounds = icon_bounds(entry);
    const std::shared_ptr<ErrorGlyph> glyph = entry.glyph;
    (*glyph).set_requested_bounds(bounds);
}

// Taken out of the entry before the overlay is closed: closing detaches the
// layer, whose settle and publications may reach this provider again (a
// bounds change, a refresh, the closed event). They find the entry empty,
// and nothing this frame releases is still written to.
void ErrorProvider::close_visual(Entry& entry) noexcept {
    const std::unique_ptr<OverlayToken> overlay = std::move(entry.overlay);
    const std::shared_ptr<ErrorGlyph> glyph = std::move(entry.glyph);
    const std::shared_ptr<ErrorLayer> layer = std::move(entry.layer);
    entry.closed_subscription.disconnect();
    // The glyph's tooltip (its error text) goes with the glyph: closing the
    // overlay detaches it, which closes a tooltip that shows for it.
    if (overlay) {
        (*overlay).disconnect();
    }
}

void ErrorProvider::visual_closed(std::uint64_t runtime_id) {
    Entry* entry = find_entry(runtime_id);
    if (entry != nullptr && (*entry).overlay && !(*(*entry).overlay).connected()) {
        close_visual(*entry);
    }
}

// The visual is built and opened from locals, and published into the entry
// only once the window shows it: opening attaches the layer, and what the
// attachment raises may reach this provider again (a refresh, a bounds
// change). None of it finds a half-built visual in the entry, or frees one
// this frame still writes to.
void ErrorProvider::open_visual(Entry& entry, const std::shared_ptr<Control>& target) {
    Window* owner = bound_window();
    const std::uint64_t id = (*target).runtime_id().value;
    const std::string error_text = entry.error;
    ++entry.openings;
    const std::string prefix = "error-provider." + std::to_string(provider_id_) + "." + std::to_string(id) + "." +
                               std::to_string(entry.openings);
    const std::shared_ptr<ErrorLayer> layer = make_control<ErrorLayer>(StableId(prefix + ".layer"));
    (*layer).set_requested_bounds({0.0, 0.0, (*owner).client_size().width, (*owner).client_size().height});
    const std::shared_ptr<ErrorGlyph> glyph = make_control<ErrorGlyph>(StableId(prefix + ".glyph"));
    (*glyph).set_requested_bounds(icon_bounds(entry));
    (*glyph).set_error(error_text);
    (*glyph).set_icon(icon.read());
    (*glyph).configure_blink(blink_style.read(), blink_rate.read(), true);
    (*glyph).tool_tip_text = error_text;
    (*layer).add_child(glyph);
    std::unique_ptr<OverlayToken> overlay = std::make_unique<OverlayToken>(
        (*owner).open_overlay(target, layer, OverlayOptions{.require_enabled_owner = false, .transient = true}));
    // A refresh the opening raised may have erased the entry, cleared its
    // error, hidden its target or shown a visual of its own: the overlay
    // opened here then closes as its token goes.
    Entry* current = find_entry(id);
    if (current == nullptr || (*current).overlay || !visual_wanted(*current) || !(*overlay).connected()) {
        return;
    }
    Entry& shown = *current;
    if (Event<>* closed = (*overlay).closed_event()) {
        shown.closed_subscription = (*closed).subscribe(*this, VisualClosedObserver{this, id});
    }
    shown.layer = layer;
    shown.glyph = glyph;
    shown.overlay = std::move(overlay);
    if (shown.error != error_text) {
        (*glyph).set_error(shown.error);
        (*glyph).tool_tip_text = shown.error;
    }
    // The glyph's node shows the message: the field names it as its
    // error and description (gui-study item 5) while the error stands.
    detail::ControlProviderAccess::set_provider_error_node(*target, provider_id_,
                                                           std::string((*glyph).stable_id().value()));
}

void ErrorProvider::refresh_visual(Entry& entry, bool error_changed) {
    if (!visual_wanted(entry)) {
        close_visual(entry);
        return;
    }
    // An overlay whose closed event is still owed (its owner initializing)
    // is closed here.
    if (entry.overlay && !visual_live(entry)) {
        close_visual(entry);
    }
    const std::shared_ptr<gui_forms::Control> target = entry.target.lock();
    if (!entry.overlay) {
        open_visual(entry, target);
        return;
    }
    // The shown glyph and its text are held for the writes: a write may
    // settle, and what the settle raises may close the visual or change the
    // entry, which is found again for the placement.
    const std::uint64_t id = (*target).runtime_id().value;
    const std::shared_ptr<ErrorGlyph> glyph = entry.glyph;
    const std::string error_text = entry.error;
    (*glyph).set_error(error_text);
    (*glyph).set_icon(icon.read());
    (*glyph).configure_blink(blink_style.read(), blink_rate.read(), error_changed);
    (*glyph).tool_tip_text = error_text;
    if (Entry* current = find_entry(id)) {
        position_visual(*current);
    }
}

// By id, each entry found again after its refresh (see root_bounds_changed).
void ErrorProvider::refresh_all_visuals(bool restart_blink) {
    for (const std::uint64_t id : entry_ids()) {
        Entry* entry = find_entry(id);
        if (entry == nullptr) {
            continue;
        }
        refresh_visual(*entry, restart_blink);
        entry = find_entry(id);
        if (entry != nullptr && visual_live(*entry)) {
            const std::shared_ptr<ErrorGlyph> glyph = (*entry).glyph;
            (*glyph).refresh_motion_policy();
        }
    }
}

void ErrorProvider::erase_if_empty(std::uint64_t runtime_id) {
    const EntryMap::iterator found = entries_.find(runtime_id);
    if (found == entries_.end()) {
        return;
    }
    const Entry& entry = *(*found).second;
    if (entry.error.empty() && entry.alignment == ErrorIconAlignment::middle_right &&
        entry.padding == 0.0) {
        entries_.erase(found);
    }
}

ErrorProviderSnapshot ErrorProvider::snapshot() const {
    if (Window* owner = bound_window()) {
        (*owner).verify_access("ErrorProvider snapshot");
    }
    ErrorProviderSnapshot result;
    result.icons.reserve(entries_.size());
    for (const std::pair<const std::uint64_t, std::unique_ptr<Entry>>&
             mapped_entry : entries_) {
        const std::unique_ptr<Entry>& entry = mapped_entry.second;
        const std::shared_ptr<gui_forms::Control> target = (*entry).target.lock();
        const bool available = target && (*target).is_alive() &&
            (*target).attached_window() == bound_window() &&
            (*target).effectively_visible();
        const bool presented = (*entry).overlay && (*(*entry).overlay).connected() &&
            (*entry).glyph;
        if (!(*entry).error.empty() && target && (*target).is_alive()) {
            ++result.live_errors;
        }
        if (presented) {
            ++result.presented_icons;
        }
        result.icons.push_back({
            target ? std::string((*target).stable_id().value()) : std::string{},
            (*entry).error, icon_bounds(*entry), available, presented,
            presented && (*(*entry).glyph).blink_active(),
            !presented || (*(*entry).glyph).phase_visible()});
    }
    std::sort(result.icons.begin(), result.icons.end(), error_snapshot_less);
    return result;
}

void ErrorProvider::verify_dispose_thread() {
    if (Window* owner = bound_window()) {
        (*owner).verify_access("ErrorProvider disposal");
    }
}

void ErrorProvider::on_dispose() noexcept {
    try {
        source_list_subscription_.disconnect();
        source_current_subscription_.disconnect();
        source_completion_subscription_.disconnect();
        source_disposed_subscription_.disconnect();
        data_source_.reset();
        binding_errors_.clear();
        bound_targets_.clear();
        // Taken out first, as clear does.
        EntryMap disposed = std::move(entries_);
        entries_.clear();
        for (std::pair<const std::uint64_t, std::unique_ptr<Entry>>&
                 mapped_entry : disposed) {
            std::unique_ptr<Entry>& entry = mapped_entry.second;
            if (const std::shared_ptr<gui_forms::Control> target = (*entry).target.lock(); target && (*target).is_alive()) {
                detail::ControlProviderAccess::clear_provider_error(*target, provider_id_);
            }
            close_visual(*entry);
        }
    } catch (...) {
    }
    availability_subscription_.disconnect();
    presentation_subscription_.disconnect();
    root_bounds_subscription_.disconnect();
    tag_.reset();
    window_lifetime_.reset();
}

namespace {

// The events ErrorProvider adds to those of Component, in declaration order.
constexpr stx::Array<InteractionDeclaration, 4> error_provider_interactions{{
    {.name = "right_to_left_changed", .payload = "bool", .mutable_payload = false},
    {.name = "data_source_changed", .payload = "", .mutable_payload = false},
    {.name = "data_member_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "error_changed", .payload = "ErrorProviderChange", .mutable_payload = false},
}};

} // namespace

void ErrorProvider::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), error_provider_interactions.begin(), error_provider_interactions.end());
}

// property_codemod begin ErrorProvider (tools/property_families/error_provider.json; generated, do not edit)

// property_codemod end ErrorProvider

} // namespace gui_forms
