#include "../../core/collections/array.hpp"
#include "../../core/failure/proven_calls.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/controls/settings.hpp"

#include "gui_forms/component.hpp"
#include "gui_forms/controls/toast.hpp"
#include "gui_forms/diagnostics/fail_fast/fail_fast.hpp"
#include "gui_forms/docking/dock_layout/dock_layout.hpp"
#include "gui_forms/window/window.hpp"

#include "../../platform/stxlib_bridge.hpp"

#include <stxlib/capabilities.hpp>
#include <stxlib/error.hpp>
#include <stxlib/inline_vector.hpp>
#include <stxlib/files.hpp>
#include <stxlib/numeric_text.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// gui_forms::Settings over stxlib::settings (settings.hpp says what is kept
// where). This file names the keys, converts GUI.Forms' states to and from
// text, and spreads each call over the three stores.

namespace gui_forms {

namespace detail {

// What an item keeps; each kind has its key prefix and its store.
enum class SettingsItemKind : std::uint8_t {
    window = 0,
    grid = 1,
    dock = 2,
    ribbon = 3,
    recent = 4,
    bookmarks = 5,
};

} // namespace detail

namespace {

using Kind = detail::SettingsItemKind;

constexpr std::size_t maximum_name_bytes = 40;
constexpr std::size_t window_text_bytes = 1024;
constexpr std::size_t grid_text_bytes = static_cast<std::size_t>(256) * 1024U;
constexpr std::size_t dock_text_bytes = static_cast<std::size_t>(512) * 1024U;
constexpr std::size_t ribbon_text_bytes = static_cast<std::size_t>(64) * 1024U;
constexpr std::size_t bookmark_bytes = 512;
constexpr std::size_t maximum_bookmarks = 1024;
constexpr std::size_t recent_path_bytes = 4096;
constexpr std::size_t maximum_recent_files = 64;
constexpr std::size_t recent_file_limit = static_cast<std::size_t>(4) << 20U;
constexpr std::size_t part_count = 3;
constexpr std::size_t preferences_part = 0;
constexpr std::size_t layout_part = 1;
constexpr std::size_t recent_part = 2;

constexpr std::string_view grid_header = "gui_forms.grid_layout 1";
constexpr std::string_view conflict_message = "Settings were changed in another window.";
constexpr std::string_view conflict_action = "Use mine";

[[nodiscard]] std::string_view prefix_of(const Kind kind) noexcept {
    switch (kind) {
    case Kind::window: return "window.";
    case Kind::grid: return "grid.";
    case Kind::dock: return "dock.";
    case Kind::ribbon: return "ribbon.";
    case Kind::recent: return "recent.";
    case Kind::bookmarks: return "bookmarks.";
    }
    return "window.";
}

[[nodiscard]] std::size_t part_of(const Kind kind) noexcept {
    switch (kind) {
    case Kind::window:
    case Kind::grid:
    case Kind::dock: return layout_part;
    case Kind::ribbon:
    case Kind::bookmarks: return preferences_part;
    case Kind::recent: return recent_part;
    }
    return layout_part;
}

[[nodiscard]] stxlib::ErrorRecord plan_refusal(const stxlib::HostCode code) noexcept {
    const stxlib::ErrorDetail detail{.code = static_cast<stxlib::u32>(code)};
    const stxlib::ErrorRecord result =
        stxlib::ErrorRecord::make(stxlib::ErrorKind::invalid_argument, "gf.settings.plan", detail);
    return result;
}

[[nodiscard]] stxlib::ErrorRecord value_refusal(const stxlib::HostCode code) noexcept {
    const stxlib::ErrorDetail detail{.code = static_cast<stxlib::u32>(code)};
    const stxlib::ErrorRecord result =
        stxlib::ErrorRecord::make(stxlib::ErrorKind::invalid_argument, "gf.settings.value", detail);
    return result;
}

[[nodiscard]] bool lower_letter(const char c) noexcept {
    const bool result = c >= 'a' && c <= 'z';
    return result;
}

[[nodiscard]] bool digit(const char c) noexcept {
    const bool result = c >= '0' && c <= '9';
    return result;
}

// 1 to 40 bytes of a-z, 0-9, '_' and '-'.
[[nodiscard]] bool valid_name(const std::string_view name) noexcept {
    if (name.empty() || name.size() > maximum_name_bytes) {
        return false;
    }
    for (const char c : name) {
        const bool accepted = lower_letter(c) || digit(c) || c == '_' || c == '-';
        if (!accepted) {
            return false;
        }
    }
    return true;
}

// stxlib::settings' identity rule: 3 to 128 bytes of a-z, 0-9, '-' and '.',
// in at least three non-empty parts.
[[nodiscard]] bool valid_identity(const std::string_view identity) noexcept {
    if (identity.size() < 3U || identity.size() > stxlib::settings::maximum_identity_bytes) {
        return false;
    }
    std::size_t parts = 0;
    std::size_t part_bytes = 0;
    for (const char c : identity) {
        if (c == '.') {
            if (part_bytes == 0U) {
                return false;
            }
            ++parts;
            part_bytes = 0;
            continue;
        }
        const bool accepted = lower_letter(c) || digit(c) || c == '-';
        if (!accepted) {
            return false;
        }
        ++part_bytes;
    }
    if (part_bytes == 0U) {
        return false;
    }
    ++parts;
    const bool result = parts >= 3U;
    return result;
}

// A key: the kind's prefix and the item's name (at most 10 + 40 bytes).
// A push past maximum_key_bytes refuses.
using KeyText = stxlib::InlineVector<char, stxlib::settings::maximum_key_bytes>;

// Requirement: valid_name(name).
[[nodiscard]] KeyText key_of(const Kind kind, const std::string_view name) noexcept {
    KeyText key{};
    const std::string_view prefix = prefix_of(kind);
    for (const char c : prefix) {
        static_cast<void>(key.push(c));
    }
    for (const char c : name) {
        static_cast<void>(key.push(c));
    }
    return key;
}

[[nodiscard]] stxlib::TextView key_view(const KeyText& key) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked =
        platform::validated_text(std::string_view(key.begin(), key.count()));
    const stxlib::TextView result = *checked.value();
    return result;
}
stxlib::TextView key_view(const KeyText&& key) = delete;

// Text this file made from text the store holds (valid UTF-8) as a view.
[[nodiscard]] stxlib::TextView checked_view(const std::string& text) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(text);
    const stxlib::TextView result = checked.succeeded() ? *checked.value() : stxlib::TextView();
    return result;
}
stxlib::TextView checked_view(const std::string&& text) = delete;

// Sets a text key from the program's text: invalid_argument, changing
// nothing, for text that is not UTF-8 (the store keeps only UTF-8).
[[nodiscard]] stxlib::OperationStatus set_checked_text(stxlib::settings::Store& store, const stxlib::TextView key,
                                                       const std::string_view text) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(text);
    if (checked.failed()) {
        return stxlib::OperationStatus::failure(*checked.error());
    }
    const stxlib::OperationStatus result = store.set_text(key, *checked.value());
    return result;
}

[[nodiscard]] stxlib::TextView slice_view(const std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(text);
    const stxlib::TextView result = checked.succeeded() ? *checked.value() : stxlib::TextView();
    return result;
}

[[nodiscard]] bool parse_real(const std::string_view text, double& value) noexcept {
    if (text.empty()) {
        return false;
    }
    const stxlib::text::Parsed<double> parsed = stxlib::text::parse_double(slice_view(text));
    if (!parsed.succeeded()) {
        return false;
    }
    value = *parsed.value();
    const bool result = std::isfinite(value);
    return result;
}

[[nodiscard]] bool parse_count(const std::string_view text, std::size_t& value) noexcept {
    if (text.empty()) {
        return false;
    }
    const stxlib::text::Parsed<stxlib::u64> parsed = stxlib::text::parse_unsigned(slice_view(text));
    if (!parsed.succeeded()) {
        return false;
    }
    value = static_cast<std::size_t>(*parsed.value());
    return true;
}

[[nodiscard]] std::string real_text(const double value) {
    const stxlib::text::NumberText number = stxlib::text::to_text(value);
    std::string result(platform::standard_text(number.view()));
    return result;
}

[[nodiscard]] std::string count_text(const std::size_t value) {
    const stxlib::text::NumberText number = stxlib::text::to_text(static_cast<stxlib::u64>(value));
    std::string result(platform::standard_text(number.view()));
    return result;
}

// The next field up to a single space, advancing past it; false at the end.
[[nodiscard]] bool next_field(std::string_view& rest, std::string_view& field) noexcept {
    if (rest.empty()) {
        return false;
    }
    const std::size_t space = rest.find(' ');
    if (space == std::string_view::npos) {
        field = rest;
        rest = std::string_view();
        return true;
    }
    field = text_slice(rest, 0U, space);
    rest = text_slice(rest, space + 1U);
    return true;
}

[[nodiscard]] std::string_view state_name(const WindowPlacementState state) noexcept {
    switch (state) {
    case WindowPlacementState::normal: return "normal";
    case WindowPlacementState::maximized: return "maximized";
    case WindowPlacementState::full_screen: return "full_screen";
    }
    return "normal";
}

[[nodiscard]] bool parse_state(const std::string_view text, WindowPlacementState& state) noexcept {
    if (text == "normal") {
        state = WindowPlacementState::normal;
        return true;
    }
    if (text == "maximized") {
        state = WindowPlacementState::maximized;
        return true;
    }
    if (text == "full_screen") {
        state = WindowPlacementState::full_screen;
        return true;
    }
    return false;
}

// -- grid layouts -------------------------------------------------------------

struct GridColumnEntry final {
    std::size_t display{0};
    bool visible{true};
    double width{0.0};
    std::string_view name{};
};

struct GridLayoutEntries final {
    std::vector<GridColumnEntry> columns{};
    DataGridViewSortDirection sort{DataGridViewSortDirection::none};
    std::string_view sort_name{};
};

struct DisplayOrder final {
    bool operator()(const GridColumnEntry& left, const GridColumnEntry& right) const noexcept {
        const bool result = left.display < right.display;
        return result;
    }
};

[[nodiscard]] bool line_free(const std::string_view text) noexcept {
    const bool result = text.find('\n') == std::string_view::npos && text.find('\r') == std::string_view::npos;
    return result;
}

[[nodiscard]] bool parse_column_line(const std::string_view value, GridColumnEntry& entry) noexcept {
    std::string_view rest = value;
    std::string_view display{};
    std::string_view visible{};
    std::string_view width{};
    if (!next_field(rest, display) || !next_field(rest, visible) || !next_field(rest, width)) {
        return false;
    }
    if (rest.empty() || !parse_count(display, entry.display) || !parse_real(width, entry.width)) {
        return false;
    }
    if (visible != "0" && visible != "1") {
        return false;
    }
    if (entry.width < 0.0) {
        return false;
    }
    entry.visible = visible == "1";
    entry.name = rest;
    return true;
}

[[nodiscard]] bool parse_sort_line(const std::string_view value, GridLayoutEntries& entries) noexcept {
    if (value == "none") {
        entries.sort = DataGridViewSortDirection::none;
        return true;
    }
    std::string_view rest = value;
    std::string_view direction{};
    if (!next_field(rest, direction) || rest.empty()) {
        return false;
    }
    if (direction == "ascending") {
        entries.sort = DataGridViewSortDirection::ascending;
    } else if (direction == "descending") {
        entries.sort = DataGridViewSortDirection::descending;
    } else {
        return false;
    }
    entries.sort_name = rest;
    return true;
}

[[nodiscard]] bool parse_grid_layout(const std::string_view text, GridLayoutEntries& entries) {
    std::string_view rest = text;
    bool header = true;
    while (!rest.empty()) {
        const std::size_t end = rest.find('\n');
        const std::string_view line = end == std::string_view::npos ? rest : rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1U);
        if (header) {
            if (line != grid_header) {
                return false;
            }
            header = false;
            continue;
        }
        if (line.empty()) {
            continue;
        }
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            return false;
        }
        const std::string_view key = line.substr(0, equals);
        const std::string_view value = line.substr(equals + 1U);
        if (key == "column") {
            GridColumnEntry entry{};
            if (!parse_column_line(value, entry)) {
                return false;
            }
            entries.columns.push_back(entry);
        } else if (key == "sort") {
            if (!parse_sort_line(value, entries)) {
                return false;
            }
        }
        // Other keys are a later version's: skipped.
    }
    const bool result = !header;
    return result;
}

// -- recent files -------------------------------------------------------------

[[nodiscard]] char ascii_lower(const char c) noexcept {
    const char result = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return result;
}

[[nodiscard]] bool ascii_letter(const char c) noexcept {
    const bool result = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    return result;
}

// The form two recent paths are compared in: '\' as '/', no empty or "."
// segments, and a drive path ("C:/x") in ASCII lower case.
[[nodiscard]] std::string comparison_form(const std::string_view path) {
    std::string unified(path);
    std::replace(unified.begin(), unified.end(), '\\', '/');
    const bool drive = unified.size() >= 2U && ascii_letter(unified[0]) && unified[1] == ':';
    const bool network = unified.size() >= 2U && unified[0] == '/' && unified[1] == '/';
    std::string result = network ? "//" : (!unified.empty() && unified[0] == '/' ? "/" : "");
    std::string_view rest(unified);
    bool first = true;
    while (!rest.empty()) {
        const std::size_t slash = rest.find('/');
        const std::string_view segment = slash == std::string_view::npos ? rest : rest.substr(0, slash);
        rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash + 1U);
        if (segment.empty() || segment == ".") {
            continue;
        }
        if (!first) {
            result.push_back('/');
        }
        result.append(segment);
        first = false;
    }
    if (drive) {
        std::transform(result.begin(), result.end(), result.begin(), ascii_lower);
    }
    return result;
}

} // namespace

namespace detail {

struct KeptName final {
    SettingsItemKind kind{SettingsItemKind::window};
    stxlib::Utf8String name{};
    std::size_t maximum{0};
};

struct SettingsPlanState final {
    stxlib::Utf8String identity{};
    std::array<stxlib::settings::Schema, part_count> schemas{};
    stxlib::Vector<KeptName> kept{};
};

class SettingsFollower;

struct SettingsState final {
    stxlib::Unique<SettingsPlanState> plan{};
    std::array<stxlib::settings::Store, part_count> stores{};
    std::unique_ptr<SettingsFollower> activation{};
    std::unique_ptr<SettingsFollower> notice{};
    // What diagnostic() returns past the count.
    stxlib::settings::Diagnostic no_diagnostic{};
};

} // namespace detail

namespace {

using detail::KeptName;
using detail::SettingsPlanState;
using detail::SettingsState;

[[nodiscard]] const KeptName* find_kept(const SettingsPlanState& plan, const Kind kind,
                                        const std::string_view name) noexcept {
    for (stxlib::usize index = 0; index < plan.kept.count(); ++index) {
        const KeptName& kept = plan.kept[index];
        if (kept.kind == kind && platform::standard_text(kept.name.view()) == name) {
            return &kept;
        }
    }
    return nullptr;
}

// The item as declared; an undeclared name is the program's defect, which
// fails fast (settings.hpp).
[[nodiscard]] const KeptName& declared_item(const SettingsState& state, const Kind kind,
                                            const std::string_view name) noexcept {
    const KeptName* const kept = find_kept(*state.plan, kind, name);
    if (kept == nullptr) {
        gui_forms::fail_fast("settings.undeclared_item", "gui_forms::Settings: an item was not declared in its SettingsPlan");
    }
    return *kept;
}

[[nodiscard]] KeyText declared_key(const SettingsState& state, const Kind kind, const std::string_view name) noexcept {
    static_cast<void>(declared_item(state, kind, name));
    const KeyText result = key_of(kind, name);
    return result;
}

[[nodiscard]] std::size_t declared_maximum(const SettingsState& state, const Kind kind,
                                           const std::string_view name) noexcept {
    const std::size_t result = declared_item(state, kind, name).maximum;
    return result;
}

// A list index past the count is the program's defect (settings.hpp).
void require_index(const std::size_t index, const std::size_t count, const stxlib::Operation site) noexcept {
    if (index >= count) {
        gui_forms::fail_fast(site, "gui_forms::Settings: a list index past the list's count");
    }
}

[[nodiscard]] stxlib::settings::Store& store_of(SettingsState& state, const Kind kind) noexcept {
    stxlib::settings::Store& result = state.stores[part_of(kind)];
    return result;
}

[[nodiscard]] stxlib::OperationStatus keep_item(SettingsPlanState& plan, const Kind kind, const std::string_view name,
                                                const std::size_t maximum) noexcept {
    const std::string_view text = name;
    if (!valid_name(text) || find_kept(plan, kind, text) != nullptr) {
        return stxlib::OperationStatus::failure(plan_refusal(stxlib::HostCode::invalid_name));
    }
    const KeyText key = key_of(kind, text);
    stxlib::settings::Schema& schema = plan.schemas[part_of(kind)];
    stxlib::OperationStatus added = stxlib::OperationStatus::success();
    switch (kind) {
    case Kind::window: added = schema.add_text(key_view(key), window_text_bytes, ""); break;
    case Kind::grid: added = schema.add_text(key_view(key), grid_text_bytes, ""); break;
    case Kind::dock: added = schema.add_text(key_view(key), dock_text_bytes, ""); break;
    case Kind::ribbon: added = schema.add_text(key_view(key), ribbon_text_bytes, ""); break;
    case Kind::recent: added = schema.add_text_list(key_view(key), recent_path_bytes, maximum); break;
    case Kind::bookmarks: added = schema.add_text_list(key_view(key), bookmark_bytes, maximum); break;
    default:
        // A value outside Kind keeps no item.
        added = stxlib::OperationStatus::failure(plan_refusal(stxlib::HostCode::invalid_value));
        break;
    }
    if (added.failed()) {
        return added;
    }
    stxlib::OperationResult<stxlib::Utf8String> copied = platform::stxlib_text_copy(name);
    if (copied.failed()) {
        return stxlib::OperationStatus::failure(*copied.error());
    }
    KeptName kept{};
    kept.kind = kind;
    kept.name = std::move(copied).take_value();
    kept.maximum = maximum;
    const stxlib::OperationStatus result = plan.kept.push(std::move(kept));
    return result;
}

[[nodiscard]] stxlib::OperationStatus save_state(SettingsState& state) noexcept {
    stxlib::OperationStatus result = stxlib::OperationStatus::success();
    for (stxlib::settings::Store& store : state.stores) {
        if (!store.changed()) {
            continue;
        }
        const stxlib::OperationResult<stxlib::settings::SaveOutcome> saved = store.save();
        if (saved.failed() && result.succeeded()) {
            result = stxlib::OperationStatus::failure(*saved.error());
        }
    }
    return result;
}

[[nodiscard]] stxlib::OperationResult<bool> reload_state(SettingsState& state) noexcept {
    bool adopted = false;
    const stxlib::ErrorRecord* first = nullptr;
    stx::Array<stxlib::OperationResult<bool>, part_count> results{
        state.stores[0].reload_if_changed(), state.stores[1].reload_if_changed(), state.stores[2].reload_if_changed()};
    for (const stxlib::OperationResult<bool>& result : results.view()) {
        if (result.failed()) {
            if (first == nullptr) {
                first = result.error();
            }
            continue;
        }
        if (*result.value()) {
            adopted = true;
        }
    }
    if (first != nullptr) {
        return stxlib::OperationResult<bool>::failure(*first);
    }
    return stxlib::OperationResult<bool>::success(adopted);
}

[[nodiscard]] std::size_t conflicts_of(const SettingsState& state) noexcept {
    std::size_t result = 0;
    for (const stxlib::settings::Store& store : state.stores) {
        result += store.conflict_count();
    }
    return result;
}

[[nodiscard]] stxlib::OperationStatus resolve_store(stxlib::settings::Store& store,
                                                    const stxlib::settings::Resolution resolution) noexcept {
    const std::size_t count = store.conflict_count();
    for (std::size_t round = 0; round < count && store.conflict_count() > 0U; ++round) {
        stxlib::OperationResult<stxlib::Utf8String> key = stxlib::Utf8String::copy_of(store.conflict_key(0));
        if (key.failed()) {
            return stxlib::OperationStatus::failure(*key.error());
        }
        const stxlib::OperationStatus resolved = store.resolve((*key.value()).view(), resolution);
        if (resolved.failed()) {
            return resolved;
        }
    }
    return stxlib::OperationStatus::success();
}

[[nodiscard]] stxlib::OperationStatus resolve_state(SettingsState& state,
                                                    const stxlib::settings::Resolution resolution) noexcept {
    for (stxlib::settings::Store& store : state.stores) {
        const stxlib::OperationStatus resolved = resolve_store(store, resolution);
        if (resolved.failed()) {
            return resolved;
        }
    }
    if (resolution == stxlib::settings::Resolution::keep_theirs) {
        return stxlib::OperationStatus::success();
    }
    const stxlib::OperationStatus result = save_state(state);
    return result;
}

} // namespace

namespace detail {

// Receives the window's activation and the conflict notice's action for one
// Settings; destroying it ends both subscriptions (Component).
class SettingsFollower final : public Component {
public:
    explicit SettingsFollower(SettingsState* state) noexcept : state_(state) {}

    void on_active_changed(const bool active) {
        if (!active) {
            return;
        }
        const stxlib::OperationResult<bool> reloaded = reload_state(*state_);
        static_cast<void>(reloaded);
    }

    void on_use_mine() {
        const stxlib::OperationStatus resolved = resolve_state(*state_, stxlib::settings::Resolution::use_mine);
        static_cast<void>(resolved);
    }

private:
    SettingsState* state_;
};

} // namespace detail

// -- window placement ---------------------------------------------------------

std::string window_placement_text(const WindowPlacement& placement) {
    const stx::Array<double, 4> numbers{placement.bounds.x, placement.bounds.y, placement.bounds.width,
                                        placement.bounds.height};
    std::string text("1");
    for (const double number : numbers.view()) {
        text.push_back(' ');
        text.append(real_text(number));
    }
    text.push_back(' ');
    text.append(state_name(placement.state));
    text.push_back(' ');
    text.append(placement.monitor_id);
    return text;
}

stxlib::Optional<WindowPlacement> parse_window_placement(const std::string_view text) {
    std::string_view rest = text;
    stx::Array<std::string_view, 6> fields{};
    for (std::string_view& fields_item : fields.mutable_view()) {
        if (!next_field(rest, fields_item)) {
            return stxlib::Optional<WindowPlacement>::none();
        }
    }
    if (fields.at<0>() != "1") {
        return stxlib::Optional<WindowPlacement>::none();
    }
    WindowPlacement placement{};
    const bool numbers = parse_real(fields.at<1>(), placement.bounds.x) && parse_real(fields.at<2>(), placement.bounds.y) &&
                         parse_real(fields.at<3>(), placement.bounds.width) &&
                         parse_real(fields.at<4>(), placement.bounds.height);
    if (!numbers || placement.bounds.width <= 0.0 || placement.bounds.height <= 0.0) {
        return stxlib::Optional<WindowPlacement>::none();
    }
    if (!parse_state(fields.at<5>(), placement.state)) {
        return stxlib::Optional<WindowPlacement>::none();
    }
    placement.monitor_id = std::string(rest);
    return stxlib::Optional<WindowPlacement>::of(std::move(placement));
}

WindowPlacement fit_window_placement(const WindowPlacement& placement, const std::span<const HostMonitor> monitors) {
    if (monitors.empty()) {
        WindowPlacement unchanged = placement;
        return unchanged;
    }
    std::vector<DockMonitor> docking{};
    docking.reserve(monitors.size());
    for (const HostMonitor& monitor : monitors) {
        DockMonitor converted{};
        converted.id = monitor.id;
        converted.work_area = monitor.work_area;
        converted.primary = monitor.primary;
        docking.push_back(std::move(converted));
    }
    const DockMonitorPlacement placed =
        place_on_monitor(placement.bounds, placement.monitor_id, std::span<const DockMonitor>(docking));
    WindowPlacement result{};
    result.bounds = placed.frame;
    result.state = placement.state;
    result.monitor_id = placed.monitor_id;
    return result;
}

WindowPlacementState placement_state_of(const FormWindowState state, const bool full_screen) noexcept {
    if (full_screen) {
        return WindowPlacementState::full_screen;
    }
    const WindowPlacementState result =
        state == FormWindowState::maximized ? WindowPlacementState::maximized : WindowPlacementState::normal;
    return result;
}

// -- grid layouts -------------------------------------------------------------

std::string grid_layout_text(const DataGridView& grid) {
    std::string text(grid_header);
    text.push_back('\n');
    const std::span<const DataGridViewColumn> columns = grid.columns();
    for (std::size_t index = 0; index < columns.size(); ++index) {
        const DataGridViewColumn& column = columns[index];
        if (column.name.empty() || !line_free(column.name)) {
            continue;
        }
        text.append("column=");
        text.append(count_text(grid.column_display_index(index).value));
        text.append(column.visible ? " 1 " : " 0 ");
        text.append(real_text(column.width));
        text.push_back(' ');
        text.append(column.name);
        text.push_back('\n');
    }
    const stxlib::Optional<std::size_t> sorted = grid.sorted_column();
    const DataGridViewSortDirection order = grid.sort_order();
    const bool kept_sort = sorted.present() && order != DataGridViewSortDirection::none &&
                           !columns[*sorted.value()].name.empty() && line_free(columns[*sorted.value()].name);
    if (kept_sort) {
        text.append(order == DataGridViewSortDirection::ascending ? "sort=ascending " : "sort=descending ");
        text.append(columns[*sorted.value()].name);
        text.push_back('\n');
    } else {
        text.append("sort=none\n");
    }
    return text;
}

bool apply_grid_layout(DataGridView& grid, const std::string_view text) {
    GridLayoutEntries entries{};
    if (!parse_grid_layout(text, entries)) {
        return false;
    }
    const std::size_t column_count = grid.columns().size();
    std::stable_sort(entries.columns.begin(), entries.columns.end(), DisplayOrder{});
    for (const GridColumnEntry& entry : entries.columns) {
        const stxlib::Optional<std::size_t> found = grid.column_index(entry.name);
        if (!found.present()) {
            continue;
        }
        const std::size_t column = *found.value();
        const double minimum = grid.columns()[column].minimum_width;
        grid.set_column_width(column, std::max(entry.width, minimum));
        grid.set_column_visible(column, entry.visible);
    }
    for (const GridColumnEntry& entry : entries.columns) {
        const stxlib::Optional<std::size_t> found = grid.column_index(entry.name);
        if (!found.present() || column_count == 0U) {
            continue;
        }
        const std::size_t target = std::min(entry.display, column_count - 1U);
        grid.set_column_display_index(*found.value(), DataGridViewDisplayIndex{target});
    }
    if (entries.sort != DataGridViewSortDirection::none) {
        const stxlib::Optional<std::size_t> found = grid.column_index(entries.sort_name);
        if (found.present()) {
            const bool sorted = grid.sort(*found.value(), entries.sort);
            static_cast<void>(sorted);
        }
    }
    return true;
}

// -- SettingsPlan -------------------------------------------------------------

stxlib::OperationResult<SettingsPlan> SettingsPlan::create(const std::string_view identity,
                                                           const std::uint32_t preferences_version) noexcept {
    if (!valid_identity(identity)) {
        return stxlib::OperationResult<SettingsPlan>::failure(plan_refusal(stxlib::HostCode::invalid_name));
    }
    if (preferences_version == 0U) {
        return stxlib::OperationResult<SettingsPlan>::failure(plan_refusal(stxlib::HostCode::invalid_value));
    }
    stxlib::OperationResult<stxlib::Unique<SettingsPlanState>> made = stxlib::Unique<SettingsPlanState>::make();
    if (made.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*made.error());
    }
    stxlib::Unique<SettingsPlanState> state = std::move(made).take_value();
    SettingsPlanState& plan = *state;
    stxlib::OperationResult<stxlib::Utf8String> named = platform::stxlib_text_copy(identity);
    if (named.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*named.error());
    }
    plan.identity = std::move(named).take_value();
    stxlib::OperationResult<stxlib::settings::Schema> preferences =
        stxlib::settings::Schema::create("preferences", preferences_version);
    stxlib::OperationResult<stxlib::settings::Schema> layout = stxlib::settings::Schema::create("layout", 1);
    stxlib::OperationResult<stxlib::settings::Schema> recent = stxlib::settings::Schema::create("recent", 1);
    if (preferences.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*preferences.error());
    }
    if (layout.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*layout.error());
    }
    if (recent.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*recent.error());
    }
    plan.schemas[preferences_part] = std::move(preferences).take_value();
    plan.schemas[layout_part] = std::move(layout).take_value();
    plan.schemas[recent_part] = std::move(recent).take_value();
    // A dock layout is up to 512 KiB of XML, more once escaped.
    const stxlib::OperationStatus layout_limit =
        plan.schemas[layout_part].set_file_limit(stxlib::settings::largest_file_limit);
    const stxlib::OperationStatus recent_limit = plan.schemas[recent_part].set_file_limit(recent_file_limit);
    if (layout_limit.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*layout_limit.error());
    }
    if (recent_limit.failed()) {
        return stxlib::OperationResult<SettingsPlan>::failure(*recent_limit.error());
    }
    SettingsPlan result{};
    result.state_ = std::move(state);
    return stxlib::OperationResult<SettingsPlan>::success(std::move(result));
}

SettingsPlan::SettingsPlan() noexcept = default;
SettingsPlan::SettingsPlan(SettingsPlan&&) noexcept = default;
SettingsPlan& SettingsPlan::operator=(SettingsPlan&&) noexcept = default;
SettingsPlan::~SettingsPlan() = default;

stxlib::OperationStatus SettingsPlan::keep_window(const std::string_view name) noexcept {
    const stxlib::OperationStatus result = keep_item(*state_, Kind::window, name, 0);
    return result;
}

stxlib::OperationStatus SettingsPlan::keep_grid(const std::string_view name) noexcept {
    const stxlib::OperationStatus result = keep_item(*state_, Kind::grid, name, 0);
    return result;
}

stxlib::OperationStatus SettingsPlan::keep_dock_layout(const std::string_view name) noexcept {
    const stxlib::OperationStatus result = keep_item(*state_, Kind::dock, name, 0);
    return result;
}

stxlib::OperationStatus SettingsPlan::keep_ribbon(const std::string_view name) noexcept {
    const stxlib::OperationStatus result = keep_item(*state_, Kind::ribbon, name, 0);
    return result;
}

stxlib::OperationStatus SettingsPlan::keep_recent_files(const std::string_view name,
                                                        const std::size_t maximum) noexcept {
    if (maximum == 0U || maximum > maximum_recent_files) {
        return stxlib::OperationStatus::failure(plan_refusal(stxlib::HostCode::invalid_value));
    }
    const stxlib::OperationStatus result = keep_item(*state_, Kind::recent, name, maximum);
    return result;
}

stxlib::OperationStatus SettingsPlan::keep_bookmarks(const std::string_view name) noexcept {
    const stxlib::OperationStatus result = keep_item(*state_, Kind::bookmarks, name, maximum_bookmarks);
    return result;
}

stxlib::settings::Schema& SettingsPlan::preferences() & noexcept {
    stxlib::settings::Schema& result = (*state_).schemas[preferences_part];
    return result;
}

// -- Settings -----------------------------------------------------------------

namespace {

[[nodiscard]] stxlib::OperationResult<Settings> refused_open() noexcept {
    const stxlib::ErrorDetail detail{.code = static_cast<stxlib::u32>(stxlib::HostCode::invalid_name)};
    const stxlib::ErrorRecord record =
        stxlib::ErrorRecord::make(stxlib::ErrorKind::invalid_argument, "gf.settings.open", detail);
    return stxlib::OperationResult<Settings>::failure(record);
}

} // namespace

Settings::Settings() noexcept = default;
Settings::Settings(Settings&&) noexcept = default;
Settings& Settings::operator=(Settings&&) noexcept = default;
Settings::~Settings() = default;

stxlib::OperationResult<Settings> Settings::open(SettingsPlan&& plan) noexcept {
    if (!plan.state_.present()) {
        return refused_open();
    }
    stxlib::OperationResult<stxlib::Unique<SettingsState>> made = stxlib::Unique<SettingsState>::make();
    if (made.failed()) {
        return stxlib::OperationResult<Settings>::failure(*made.error());
    }
    stxlib::Unique<SettingsState> state = std::move(made).take_value();
    (*state).plan = std::move(plan.state_);
    const SettingsPlanState& kept = *(*state).plan;
    const std::array<stxlib::settings::Placement, part_count> placements{
        stxlib::settings::Placement::roaming, stxlib::settings::Placement::local,
        stxlib::settings::Placement::local};
    for (std::size_t part = 0; part < part_count; ++part) {
        stxlib::OperationResult<stxlib::settings::Store> opened =
            stxlib::settings::Store::open(kept.identity.view(), placements[part], kept.schemas[part]);
        if (opened.failed()) {
            return stxlib::OperationResult<Settings>::failure(*opened.error());
        }
        (*state).stores[part] = std::move(opened).take_value();
    }
    Settings result{};
    result.state_ = std::move(state);
    return stxlib::OperationResult<Settings>::success(std::move(result));
}

stxlib::OperationResult<Settings> Settings::open_in(SettingsPlan&& plan, const stxlib::Path& roaming,
                                                    const stxlib::Path& local) noexcept {
    if (!plan.state_.present()) {
        return refused_open();
    }
    stxlib::OperationResult<stxlib::Unique<SettingsState>> made = stxlib::Unique<SettingsState>::make();
    if (made.failed()) {
        return stxlib::OperationResult<Settings>::failure(*made.error());
    }
    const stxlib::OperationStatus roaming_made = stxlib::create_directories(roaming);
    if (roaming_made.failed()) {
        return stxlib::OperationResult<Settings>::failure(*roaming_made.error());
    }
    const stxlib::OperationStatus local_made = stxlib::create_directories(local);
    if (local_made.failed()) {
        return stxlib::OperationResult<Settings>::failure(*local_made.error());
    }
    stxlib::Unique<SettingsState> state = std::move(made).take_value();
    (*state).plan = std::move(plan.state_);
    const SettingsPlanState& kept = *(*state).plan;
    const std::array<const stxlib::Path*, part_count> directories{&roaming, &local, &local};
    for (std::size_t part = 0; part < part_count; ++part) {
        stxlib::OperationResult<stxlib::settings::Store> opened =
            stxlib::settings::Store::open_in(*directories[part], kept.schemas[part]);
        if (opened.failed()) {
            return stxlib::OperationResult<Settings>::failure(*opened.error());
        }
        (*state).stores[part] = std::move(opened).take_value();
    }
    Settings result{};
    result.state_ = std::move(state);
    return stxlib::OperationResult<Settings>::success(std::move(result));
}

stxlib::settings::Store& Settings::preferences() & noexcept {
    stxlib::settings::Store& result = (*state_).stores[preferences_part];
    return result;
}

stxlib::Optional<WindowPlacement> Settings::window_placement(const std::string_view name) const {
    const KeyText key = declared_key(*state_, Kind::window, name);
    const stxlib::TextView text = store_of(*state_, Kind::window).text(key_view(key));
    if (text.empty()) {
        return stxlib::Optional<WindowPlacement>::none();
    }
    stxlib::Optional<WindowPlacement> result = parse_window_placement(platform::standard_text(text));
    return result;
}

stxlib::OperationStatus Settings::set_window_placement(const std::string_view name,
                                                       const WindowPlacement& placement) {
    const KeyText key = declared_key(*state_, Kind::window, name);
    const std::string text = window_placement_text(placement);
    const stxlib::OperationStatus result = set_checked_text(store_of(*state_, Kind::window), key_view(key), text);
    return result;
}

stxlib::OperationStatus Settings::keep_grid_layout(const std::string_view name, const DataGridView& grid) {
    const KeyText key = declared_key(*state_, Kind::grid, name);
    const std::string text = grid_layout_text(grid);
    if (text.size() > grid_text_bytes) {
        return stxlib::OperationStatus::failure(value_refusal(stxlib::HostCode::invalid_value));
    }
    const stxlib::OperationStatus result = set_checked_text(store_of(*state_, Kind::grid), key_view(key), text);
    return result;
}

bool Settings::restore_grid_layout(const std::string_view name, DataGridView& grid) const {
    const KeyText key = declared_key(*state_, Kind::grid, name);
    const stxlib::TextView text = store_of(*state_, Kind::grid).text(key_view(key));
    if (text.empty()) {
        return false;
    }
    const bool result = apply_grid_layout(grid, platform::standard_text(text));
    return result;
}

stxlib::OperationStatus Settings::keep_dock_layout(const std::string_view name, const DockWorkspace& workspace) {
    const KeyText key = declared_key(*state_, Kind::dock, name);
    const DockLayoutWriteResult written = workspace.save_layout();
    if (!written || written.text.size() > dock_text_bytes) {
        return stxlib::OperationStatus::failure(value_refusal(stxlib::HostCode::invalid_value));
    }
    const stxlib::OperationStatus result = set_checked_text(store_of(*state_, Kind::dock), key_view(key), written.text);
    return result;
}

DockRestoreResult Settings::restore_dock_layout(const std::string_view name, DockWorkspace& workspace,
                                                const DockRestoreOptions& options) const {
    const KeyText key = declared_key(*state_, Kind::dock, name);
    const stxlib::TextView text = store_of(*state_, Kind::dock).text(key_view(key));
    if (text.empty()) {
        return DockRestoreResult{};
    }
    DockRestoreResult result = workspace.load_layout(platform::standard_text(text), options);
    return result;
}

stxlib::OperationStatus Settings::keep_ribbon_state(const std::string_view name, const RibbonState& state) {
    const KeyText key = declared_key(*state_, Kind::ribbon, name);
    const std::string text = serialize_ribbon_state(state);
    if (text.size() > ribbon_text_bytes) {
        return stxlib::OperationStatus::failure(value_refusal(stxlib::HostCode::invalid_value));
    }
    const stxlib::OperationStatus result = set_checked_text(store_of(*state_, Kind::ribbon), key_view(key), text);
    return result;
}

RibbonStateParseResult Settings::ribbon_state(const std::string_view name) const {
    const KeyText key = declared_key(*state_, Kind::ribbon, name);
    const stxlib::TextView text = store_of(*state_, Kind::ribbon).text(key_view(key));
    if (text.empty()) {
        return RibbonStateParseResult{};
    }
    RibbonStateParseResult result = parse_ribbon_state(platform::standard_text(text));
    return result;
}

std::size_t Settings::recent_file_count(const std::string_view name) const {
    const KeyText key = declared_key(*state_, Kind::recent, name);
    const std::size_t result = store_of(*state_, Kind::recent).item_count(key_view(key));
    return result;
}

std::string_view Settings::recent_file(const std::string_view name, const std::size_t index) const& {
    const KeyText key = declared_key(*state_, Kind::recent, name);
    const stxlib::settings::Store& store = store_of(*state_, Kind::recent);
    require_index(index, store.item_count(key_view(key)), "settings.recent_file");
    const std::string_view result = platform::standard_text(store.item(key_view(key), index));
    return result;
}

namespace {

// Replaces a recent list with `paths` (copies, so the store's own items are
// never read while they are replaced).
[[nodiscard]] stxlib::OperationStatus store_paths(stxlib::settings::Store& store, const stxlib::TextView key,
                                                  const std::vector<std::string>& paths) {
    std::vector<stxlib::TextView> views{};
    views.reserve(paths.size());
    for (const std::string& path : paths) {
        views.push_back(checked_view(path));
    }
    const stxlib::OperationStatus result =
        store.set_items(key, platform::stxlib_view(std::span<const stxlib::TextView>(views)));
    return result;
}

[[nodiscard]] std::vector<std::string> paths_except(const stxlib::settings::Store& store, const stxlib::TextView key,
                                                    const std::string& comparison) {
    std::vector<std::string> result{};
    const std::size_t count = store.item_count(key);
    for (std::size_t index = 0; index < count; ++index) {
        const std::string_view item = platform::standard_text(store.item(key, index));
        if (comparison_form(item) == comparison) {
            continue;
        }
        result.emplace_back(item);
    }
    return result;
}

[[nodiscard]] bool acceptable_path(const std::string_view path) noexcept {
    const bool result = !path.empty() && path.size() <= recent_path_bytes && platform::validated_text(path).succeeded();
    return result;
}

} // namespace

stxlib::OperationStatus Settings::add_recent_file(const std::string_view name, const std::string_view path) {
    const KeyText key = declared_key(*state_, Kind::recent, name);
    const std::size_t maximum = declared_maximum(*state_, Kind::recent, name);
    if (!acceptable_path(path)) {
        return stxlib::OperationStatus::failure(value_refusal(stxlib::HostCode::invalid_value));
    }
    stxlib::settings::Store& store = store_of(*state_, Kind::recent);
    const std::string_view added = path;
    std::vector<std::string> others = paths_except(store, key_view(key), comparison_form(added));
    std::vector<std::string> paths{};
    paths.reserve(others.size() + 1U);
    paths.emplace_back(added);
    for (std::string& other : others) {
        if (paths.size() >= maximum) {
            break;
        }
        paths.push_back(std::move(other));
    }
    const stxlib::OperationStatus result = store_paths(store, key_view(key), paths);
    return result;
}

stxlib::OperationStatus Settings::remove_recent_file(const std::string_view name, const std::string_view path) {
    const KeyText key = declared_key(*state_, Kind::recent, name);
    stxlib::settings::Store& store = store_of(*state_, Kind::recent);
    const std::vector<std::string> paths = paths_except(store, key_view(key), comparison_form(path));
    if (paths.size() == store.item_count(key_view(key))) {
        return stxlib::OperationStatus::success();
    }
    const stxlib::OperationStatus result = store_paths(store, key_view(key), paths);
    return result;
}

stxlib::OperationStatus Settings::clear_recent_files(const std::string_view name) {
    const KeyText key = declared_key(*state_, Kind::recent, name);
    const stxlib::OperationStatus result =
        store_of(*state_, Kind::recent).set_items(key_view(key), stxlib::View<stxlib::TextView>());
    return result;
}

std::size_t Settings::bookmark_count(const std::string_view name) const {
    const KeyText key = declared_key(*state_, Kind::bookmarks, name);
    const std::size_t result = store_of(*state_, Kind::bookmarks).item_count(key_view(key));
    return result;
}

std::string_view Settings::bookmark(const std::string_view name, const std::size_t index) const& {
    const KeyText key = declared_key(*state_, Kind::bookmarks, name);
    const stxlib::settings::Store& store = store_of(*state_, Kind::bookmarks);
    require_index(index, store.item_count(key_view(key)), "settings.bookmark");
    const std::string_view result = platform::standard_text(store.item(key_view(key), index));
    return result;
}

stxlib::OperationStatus Settings::set_bookmarks(const std::string_view name, const std::span<const std::string_view> ids) {
    const KeyText key = declared_key(*state_, Kind::bookmarks, name);
    std::vector<stxlib::TextView> views{};
    views.reserve(ids.size());
    for (const std::string_view id : ids) {
        const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(id);
        if (checked.failed()) {
            return stxlib::OperationStatus::failure(*checked.error());
        }
        views.push_back(*checked.value());
    }
    const stxlib::OperationStatus result = store_of(*state_, Kind::bookmarks)
                                               .set_items(key_view(key), platform::stxlib_view(std::span<const stxlib::TextView>(views)));
    return result;
}

stxlib::OperationStatus Settings::save() noexcept {
    const stxlib::OperationStatus result = save_state(*state_);
    return result;
}

stxlib::OperationResult<bool> Settings::reload_if_changed() noexcept {
    stxlib::OperationResult<bool> result = reload_state(*state_);
    return result;
}

stxlib::OperationStatus Settings::finish() noexcept {
    stxlib::OperationStatus result = stxlib::OperationStatus::success();
    for (stxlib::settings::Store& store : (*state_).stores) {
        if (store.read_only()) {
            continue;
        }
        const stxlib::OperationStatus finished = store.finish();
        if (finished.failed() && result.succeeded()) {
            result = finished;
        }
    }
    return result;
}

void Settings::follow_activation(Window& window) {
    std::unique_ptr<detail::SettingsFollower> follower = std::make_unique<detail::SettingsFollower>(state_.get());
    on(window.active_changed(), *follower, &detail::SettingsFollower::on_active_changed);
    (*state_).activation = std::move(follower);
}

void Settings::stop_following() noexcept {
    (*state_).activation.reset();
}

std::size_t Settings::conflict_count() const noexcept {
    const std::size_t result = conflicts_of(*state_);
    return result;
}

stxlib::OperationStatus Settings::resolve_conflicts(const stxlib::settings::Resolution resolution) noexcept {
    const stxlib::OperationStatus result = resolve_state(*state_, resolution);
    return result;
}

std::uint64_t Settings::show_conflict_notice(Window& window, const Control::Ptr& owner) {
    if (conflicts_of(*state_) == 0U) {
        return 0;
    }
    // A notice shown before no longer acts once its follower is replaced.
    (*state_).notice.reset();
    std::unique_ptr<detail::SettingsFollower> follower = std::make_unique<detail::SettingsFollower>(state_.get());
    ToastContent content{};
    content.message = std::string(conflict_message);
    content.action_text = std::string(conflict_action);
    content.severity = NoticeSeverity::warning;
    content.closable = true;
    const std::shared_ptr<Toast> toast =
        make_control<Toast>(StableId(std::string("gui-forms.settings.conflict-notice")), std::move(content));
    on((*toast).action_invoked(), *follower, &detail::SettingsFollower::on_use_mine);
    (*state_).notice = std::move(follower);
    const std::uint64_t result = window.show_toast(owner, toast, std::chrono::milliseconds(0));
    return result;
}

std::size_t Settings::conflict_copy_count() const noexcept {
    std::size_t result = 0;
    for (const stxlib::settings::Store& store : (*state_).stores) {
        result += store.conflict_copy_count();
    }
    return result;
}

stxlib::OperationStatus Settings::adopt_conflict_copies() noexcept {
    for (stxlib::settings::Store& store : (*state_).stores) {
        const std::size_t count = store.conflict_copy_count();
        for (std::size_t round = 0; round < count && store.conflict_copy_count() > 0U; ++round) {
            const stxlib::OperationStatus adopted = store.adopt_conflict_copy(store.conflict_copy_number(0));
            if (adopted.failed()) {
                return adopted;
            }
        }
    }
    return stxlib::OperationStatus::success();
}

stxlib::OperationStatus Settings::discard_conflict_copies() noexcept {
    for (stxlib::settings::Store& store : (*state_).stores) {
        const std::size_t count = store.conflict_copy_count();
        for (std::size_t round = 0; round < count && store.conflict_copy_count() > 0U; ++round) {
            const stxlib::OperationStatus discarded = store.discard_conflict_copy(store.conflict_copy_number(0));
            if (discarded.failed()) {
                return discarded;
            }
        }
    }
    return stxlib::OperationStatus::success();
}

std::size_t Settings::diagnostic_count() const noexcept {
    std::size_t result = 0;
    for (const stxlib::settings::Store& store : (*state_).stores) {
        result += store.diagnostics().count();
    }
    return result;
}

const stxlib::settings::Diagnostic& Settings::diagnostic(const std::size_t index) const& noexcept {
    std::size_t remaining = index;
    for (const stxlib::settings::Store& store : (*state_).stores) {
        const stxlib::View<stxlib::settings::Diagnostic> diagnostics = store.diagnostics();
        if (remaining < diagnostics.count()) {
            return diagnostics[remaining];
        }
        remaining -= diagnostics.count();
    }
    return (*state_).no_diagnostic;
}

} // namespace gui_forms
