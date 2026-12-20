// GF_TABLE_SETTINGS (since 1.8): a program's settings between runs, over the
// C++ gui_forms::Settings. See gf_abi.h.
//
// A settings object is a SettingsHandle component in the registry, so
// objects.release ends it as it ends any object. The handle remembers the
// names and keys the plan declared, with their kinds and types, so a call
// naming an undeclared one is refused here (GF_STATUS_NOT_FOUND) before
// Settings, for which it would be a defect that fails fast, sees it. Every
// function runs on the UI thread. Item names and paths reach Settings as
// std::string_view; program keys and values reach its stxlib::settings
// store as stxlib::TextView, the store's own vocabulary.

#include "abi_records.hpp"
#include "abi_tables.hpp"

#include "../ic/abi_settings_ic_checks.hpp"

#include "../failure/abi_failure.hpp"
#include "../registry/abi_registry.hpp"
#include "../../caller_buffer.hpp"
#include "../windows/abi_window_handle.hpp"

#include "../../../platform/stxlib_bridge.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/controls/data_grid_view.hpp"
#include "gui_forms/controls/dock_workspace.hpp"
#include "gui_forms/controls/settings.hpp"
#include "gui_forms/window.hpp"

#include <stxlib/capabilities.hpp>
#include <stxlib/error.hpp>
#include <stxlib/path.hpp>
#include <stxlib/settings.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::abi1 {
namespace {

constexpr SlotIdentity open_slot{GF_TABLE_SETTINGS, 0U};
constexpr SlotIdentity boolean_slot{GF_TABLE_SETTINGS, 1U};
constexpr SlotIdentity set_boolean_slot{GF_TABLE_SETTINGS, 2U};
constexpr SlotIdentity integer_slot{GF_TABLE_SETTINGS, 3U};
constexpr SlotIdentity set_integer_slot{GF_TABLE_SETTINGS, 4U};
constexpr SlotIdentity real_slot{GF_TABLE_SETTINGS, 5U};
constexpr SlotIdentity set_real_slot{GF_TABLE_SETTINGS, 6U};
constexpr SlotIdentity text_slot{GF_TABLE_SETTINGS, 7U};
constexpr SlotIdentity set_text_slot{GF_TABLE_SETTINGS, 8U};
constexpr SlotIdentity item_count_slot{GF_TABLE_SETTINGS, 9U};
constexpr SlotIdentity item_at_slot{GF_TABLE_SETTINGS, 10U};
constexpr SlotIdentity set_items_slot{GF_TABLE_SETTINGS, 11U};
constexpr SlotIdentity reset_slot{GF_TABLE_SETTINGS, 12U};
constexpr SlotIdentity window_placement_slot{GF_TABLE_SETTINGS, 13U};
constexpr SlotIdentity set_window_placement_slot{GF_TABLE_SETTINGS, 14U};
constexpr SlotIdentity keep_grid_layout_slot{GF_TABLE_SETTINGS, 15U};
constexpr SlotIdentity restore_grid_layout_slot{GF_TABLE_SETTINGS, 16U};
constexpr SlotIdentity keep_dock_layout_slot{GF_TABLE_SETTINGS, 17U};
constexpr SlotIdentity restore_dock_layout_slot{GF_TABLE_SETTINGS, 18U};
constexpr SlotIdentity recent_file_count_slot{GF_TABLE_SETTINGS, 19U};
constexpr SlotIdentity recent_file_at_slot{GF_TABLE_SETTINGS, 20U};
constexpr SlotIdentity add_recent_file_slot{GF_TABLE_SETTINGS, 21U};
constexpr SlotIdentity remove_recent_file_slot{GF_TABLE_SETTINGS, 22U};
constexpr SlotIdentity clear_recent_files_slot{GF_TABLE_SETTINGS, 23U};
constexpr SlotIdentity bookmark_count_slot{GF_TABLE_SETTINGS, 24U};
constexpr SlotIdentity bookmark_at_slot{GF_TABLE_SETTINGS, 25U};
constexpr SlotIdentity set_bookmarks_slot{GF_TABLE_SETTINGS, 26U};
constexpr SlotIdentity save_slot{GF_TABLE_SETTINGS, 27U};
constexpr SlotIdentity reload_if_changed_slot{GF_TABLE_SETTINGS, 28U};
constexpr SlotIdentity finish_slot{GF_TABLE_SETTINGS, 29U};
constexpr SlotIdentity conflict_count_slot{GF_TABLE_SETTINGS, 30U};
constexpr SlotIdentity resolve_conflicts_slot{GF_TABLE_SETTINGS, 31U};
constexpr SlotIdentity conflict_copy_count_slot{GF_TABLE_SETTINGS, 32U};
constexpr SlotIdentity adopt_conflict_copies_slot{GF_TABLE_SETTINGS, 33U};
constexpr SlotIdentity discard_conflict_copies_slot{GF_TABLE_SETTINGS, 34U};
constexpr SlotIdentity diagnostic_count_slot{GF_TABLE_SETTINGS, 35U};
constexpr SlotIdentity diagnostic_at_slot{GF_TABLE_SETTINGS, 36U};
constexpr SlotIdentity follow_activation_slot{GF_TABLE_SETTINGS, 37U};
constexpr SlotIdentity stop_following_slot{GF_TABLE_SETTINGS, 38U};

// The 1.8 sizes of the records this table reads and writes.
constexpr std::uint32_t item_size_1_8 = 32U;
constexpr std::uint32_t key_size_1_8 = 112U;
constexpr std::uint32_t plan_size_1_8 = 88U;
constexpr std::uint32_t placement_size_1_8 = 56U;
constexpr std::uint32_t diagnostic_size_1_8 = 32U;
static_assert(sizeof(gf_settings_item) == item_size_1_8);
static_assert(sizeof(gf_settings_key) == key_size_1_8);
static_assert(sizeof(gf_settings_plan) == plan_size_1_8);
static_assert(sizeof(gf_window_placement) == placement_size_1_8);
static_assert(sizeof(gf_settings_diagnostic) == diagnostic_size_1_8);

// gf_settings_resolution and gf_window_placement_state number their choices
// as the C++ enumerations do.
static_assert(GF_SETTINGS_USE_MINE == static_cast<std::uint32_t>(stxlib::settings::Resolution::use_mine));
static_assert(GF_WINDOW_PLACEMENT_FULL_SCREEN == static_cast<std::uint32_t>(WindowPlacementState::full_screen));

// Bounds on what a plan may hold (stxlib::settings' and Settings').
constexpr std::uint64_t maximum_plan_items = 4096U;
constexpr std::uint64_t maximum_plan_keys = stxlib::settings::maximum_keys;
constexpr std::uint64_t maximum_list_items = stxlib::settings::maximum_keys;

constexpr const char* not_settings = "the object is not a settings object";

struct DeclaredItem final {
    gf_settings_item_kind kind{GF_SETTINGS_ITEM_WINDOW};
    std::string name{};
};

struct DeclaredKey final {
    gf_settings_value_type type{GF_SETTINGS_VALUE_BOOLEAN};
    std::string key{};
};

// The settings object behind a gf_object.
class SettingsHandle final : public Component {
public:
    SettingsHandle(Settings opened, std::vector<DeclaredItem> items, std::vector<DeclaredKey> keys) noexcept
        : settings_(std::move(opened)), items_(std::move(items)), keys_(std::move(keys)) {}

    [[nodiscard]] Settings& settings() noexcept { return settings_; }

    [[nodiscard]] bool declares_item(const gf_settings_item_kind kind, const std::string_view name) const noexcept {
        for (const DeclaredItem& item : items_) {
            if (item.kind == kind && item.name == name) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool declares_key(const gf_settings_value_type type, const std::string_view key) const noexcept {
        for (const DeclaredKey& declared : keys_) {
            if (declared.type == type && declared.key == key) {
                return true;
            }
        }
        return false;
    }

private:
    Settings settings_;
    std::vector<DeclaredItem> items_;
    std::vector<DeclaredKey> keys_;
};

using HandlePtr = std::shared_ptr<SettingsHandle>;

// The C status for a refusal of stxlib::settings or Settings.
gf_status status_of(const stxlib::OperationStatus& status, const SlotIdentity slot) {
    if (status.succeeded()) {
        return GF_STATUS_OK;
    }
    const stxlib::ErrorRecord& record = *status.error();
    const std::uint32_t code = record.code();
    switch (record.kind()) {
    case stxlib::ErrorKind::invalid_argument:
        if (code == static_cast<std::uint32_t>(stxlib::HostCode::invalid_state)) {
            return fail(GF_STATUS_INVALID_STATE, slot, "the settings file was written by a newer program");
        }
        if (code == static_cast<std::uint32_t>(stxlib::HostCode::table_full)) {
            return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "the plan declares more keys than a store holds");
        }
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a name, key or value is malformed or out of range");
    case stxlib::ErrorKind::limit_exceeded:
        return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "another process held the settings files, or a bound was reached");
    case stxlib::ErrorKind::out_of_memory: return fail(GF_STATUS_OUT_OF_MEMORY, slot, "out of memory");
    case stxlib::ErrorKind::not_found: return fail(GF_STATUS_NOT_FOUND, slot, "the settings folder was not found");
    default: return fail(GF_STATUS_INTERNAL, slot, "the settings files could not be read or written");
    }
}

gf_status enter_settings(const gf_object object, const SlotIdentity slot, HandlePtr& handle) {
    Component::Ptr component;
    const gf_status entered = registry().enter_component(object, slot, component);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    HandlePtr typed = std::dynamic_pointer_cast<SettingsHandle>(component);
    if (typed == nullptr) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, not_settings);
    }
    if (!(*typed).is_alive()) {
        return fail(GF_STATUS_DISPOSED, slot, "the settings object has been disposed");
    }
    handle = std::move(typed);
    return GF_STATUS_OK;
}

// Text the registry validated, as STXlib text over the same bytes.
stxlib::TextView stxlib_text(const std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = platform::validated_text(text);
    const stxlib::TextView result = checked.succeeded() ? *checked.value() : stxlib::TextView();
    return result;
}

// A declared program key of `type`.
gf_status read_key(const SettingsHandle& handle, const gf_utf8_view view, const gf_settings_value_type type,
                   const SlotIdentity slot, stxlib::TextView& key) {
    std::string_view text;
    const gf_status read = read_text(view, slot, text);
    if (read != GF_STATUS_OK) {
        return read;
    }
    if (!handle.declares_key(type, text)) {
        return fail(GF_STATUS_NOT_FOUND, slot, "the plan declared no key of that name and type");
    }
    key = stxlib_text(text);
    return GF_STATUS_OK;
}

// A declared item of `kind`.
gf_status read_name(const SettingsHandle& handle, const gf_utf8_view view, const gf_settings_item_kind kind,
                    const SlotIdentity slot, std::string_view& name) {
    std::string_view text;
    const gf_status read = read_text(view, slot, text);
    if (read != GF_STATUS_OK) {
        return read;
    }
    if (!handle.declares_item(kind, text)) {
        return fail(GF_STATUS_NOT_FOUND, slot, "the plan declared no item of that name and kind");
    }
    name = text;
    return GF_STATUS_OK;
}

// count texts of a caller's array (null only when count is zero), checked
// whole before anything changes.
gf_status read_texts(const gf_utf8_view* views, const std::uint64_t count, const SlotIdentity slot,
                     std::vector<std::string_view>& texts) {
    if (count > maximum_list_items) {
        return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "the list holds more items than a store does");
    }
    if (views == nullptr && count != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a list with items needs its array");
    }
    std::vector<std::string_view> read;
    read.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t index = 0U; index < count; ++index) {
        std::string_view text;
        const gf_status checked = read_text(views[index], slot, text);
        if (checked != GF_STATUS_OK) {
            return checked;
        }
        read.push_back(text);
    }
    texts = std::move(read);
    return GF_STATUS_OK;
}

// An output the declaration requires (gf_abi_settings.ic.toml), checked by
// its generated predicate.
gf_status checked_output(const bool admitted, const SlotIdentity slot) {
    if (!admitted) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the call needs its output");
    }
    return GF_STATUS_OK;
}

gf_status write_view(const std::string_view text, char* buffer, const std::uint64_t capacity,
                     std::uint64_t* required, const SlotIdentity slot) {
    if (required == nullptr || (buffer == nullptr && capacity != 0U)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a size output, and a buffer unless its capacity is zero");
    }
    const gf_status result = write_text(text, buffer, capacity, required, slot);
    return result;
}

gf_status write_view(const stxlib::TextView text, char* buffer, const std::uint64_t capacity,
                     std::uint64_t* required, const SlotIdentity slot) {
    const gf_status result = write_view(platform::standard_text(text), buffer, capacity, required, slot);
    return result;
}

// -- open -------------------------------------------------------------------------

[[nodiscard]] bool reserved_key(const std::string_view key) noexcept {
    const bool result = key.rfind("ribbon.", 0) == 0U || key.rfind("bookmarks.", 0) == 0U;
    return result;
}

gf_status keep_declared_item(SettingsPlan& plan, const gf_settings_item& record, const SlotIdentity slot,
                             std::vector<DeclaredItem>& items) {
    std::string_view name;
    const gf_status read = read_text(record.name, slot, name);
    if (read != GF_STATUS_OK) {
        return read;
    }
    const std::string_view text = name;
    stxlib::OperationStatus kept = stxlib::OperationStatus::success();
    switch (record.kind) {
    case GF_SETTINGS_ITEM_WINDOW: kept = plan.keep_window(text); break;
    case GF_SETTINGS_ITEM_GRID: kept = plan.keep_grid(text); break;
    case GF_SETTINGS_ITEM_DOCK_LAYOUT: kept = plan.keep_dock_layout(text); break;
    case GF_SETTINGS_ITEM_RECENT_FILES:
        kept = plan.keep_recent_files(text, static_cast<std::size_t>(record.maximum));
        break;
    case GF_SETTINGS_ITEM_BOOKMARKS: kept = plan.keep_bookmarks(text); break;
    default: return fail(GF_STATUS_INVALID_ARGUMENT, slot, "an item has a known kind");
    }
    if (record.kind != GF_SETTINGS_ITEM_RECENT_FILES && record.maximum != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "only a recent list has a maximum");
    }
    const gf_status status = status_of(kept, slot);
    if (status != GF_STATUS_OK) {
        return status;
    }
    items.push_back(DeclaredItem{record.kind, std::string(name)});
    return GF_STATUS_OK;
}

gf_status add_declared_key(SettingsPlan& plan, const gf_settings_key& record, const SlotIdentity slot,
                           std::vector<DeclaredKey>& keys) {
    std::string_view key;
    std::string_view fallback;
    gf_status read = read_text(record.key, slot, key);
    if (read == GF_STATUS_OK) {
        read = read_text(record.text_default, slot, fallback);
    }
    if (read != GF_STATUS_OK) {
        return read;
    }
    if (reserved_key(key)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a program key may not begin with ribbon. or bookmarks.");
    }
    stxlib::settings::Schema& schema = plan.preferences();
    const stxlib::TextView text = stxlib_text(key);
    stxlib::OperationStatus added = stxlib::OperationStatus::success();
    switch (record.type) {
    case GF_SETTINGS_VALUE_BOOLEAN:
        if (record.boolean_default > 1U) {
            return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a boolean default is 0 or 1");
        }
        added = schema.add_boolean(text, record.boolean_default == 1U);
        break;
    case GF_SETTINGS_VALUE_INTEGER:
        added = schema.add_integer(text, record.integer_minimum, record.integer_maximum, record.integer_default);
        break;
    case GF_SETTINGS_VALUE_REAL:
        added = schema.add_real(text, record.real_minimum, record.real_maximum, record.real_default);
        break;
    case GF_SETTINGS_VALUE_TEXT:
        added = schema.add_text(text, static_cast<std::size_t>(record.maximum_bytes), stxlib_text(fallback));
        break;
    case GF_SETTINGS_VALUE_TEXT_LIST:
        added = schema.add_text_list(text, static_cast<std::size_t>(record.maximum_bytes),
                                     static_cast<std::size_t>(record.maximum_items));
        break;
    default: return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a key has a known type");
    }
    const gf_status status = status_of(added, slot);
    if (status != GF_STATUS_OK) {
        return status;
    }
    keys.push_back(DeclaredKey{record.type, std::string(key)});
    return GF_STATUS_OK;
}

gf_status read_directory(const gf_utf8_view view, const SlotIdentity slot, stxlib::Path& directory) {
    std::string_view text;
    const gf_status read = read_text(view, slot, text);
    if (read != GF_STATUS_OK) {
        return read;
    }
#if defined(_WIN32)
    // A Windows caller names the directory as its host does, '\' or '/'
    // separating; STXlib's Path separates with '/' (as Path::from_windows_name
    // reads a host name). '\' is ASCII, never inside a multi-byte sequence.
    std::string separated(text);
    for (char& character : separated) {
        if (character == '\\') character = '/';
    }
    text = separated;
#endif
    stxlib::OperationResult<stxlib::Path> parsed = stxlib::Path::parse(stxlib_text(text));
    if (parsed.failed()) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a directory is a valid path");
    }
    directory = std::move(parsed).take_value();
    return GF_STATUS_OK;
}

// The plan's items and keys into plan, remembered in items and keys.
gf_status declare_plan(const gf_settings_plan& record, SettingsPlan& plan, std::vector<DeclaredItem>& items,
                       std::vector<DeclaredKey>& keys) {
    if (record.item_count > maximum_plan_items || record.key_count > maximum_plan_keys) {
        return fail(GF_STATUS_LIMIT_EXCEEDED, open_slot, "the plan declares more items or keys than a store holds");
    }
    ArrayStride item_stride;
    ArrayStride key_stride;
    gf_status checked = check_array(record.items, record.item_count, item_size_1_8, open_slot, item_stride);
    if (checked == GF_STATUS_OK) {
        checked = check_array(record.keys, record.key_count, key_size_1_8, open_slot, key_stride);
    }
    if (checked != GF_STATUS_OK) {
        return checked;
    }
    for (std::uint64_t index = 0U; index < record.item_count; ++index) {
        const gf_status kept = keep_declared_item(plan, element_at(record.items, item_stride, index), open_slot, items);
        if (kept != GF_STATUS_OK) {
            return kept;
        }
    }
    for (std::uint64_t index = 0U; index < record.key_count; ++index) {
        const gf_status added = add_declared_key(plan, element_at(record.keys, key_stride, index), open_slot, keys);
        if (added != GF_STATUS_OK) {
            return added;
        }
    }
    return GF_STATUS_OK;
}

// The record's two directories: user_folders when it gives neither (the
// user's configuration folders), else both, parsed.
gf_status read_directories(const gf_settings_plan& record, bool& user_folders, stxlib::Path& roaming,
                           stxlib::Path& local) {
    if (record.roaming_directory.size == 0U && record.local_directory.size == 0U) {
        user_folders = true;
        return GF_STATUS_OK;
    }
    if (record.roaming_directory.size == 0U || record.local_directory.size == 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, open_slot, "both directories are given, or neither");
    }
    gf_status read = read_directory(record.roaming_directory, open_slot, roaming);
    if (read == GF_STATUS_OK) {
        read = read_directory(record.local_directory, open_slot, local);
    }
    if (read != GF_STATUS_OK) {
        return read;
    }
    user_folders = false;
    return GF_STATUS_OK;
}

stxlib::OperationResult<Settings> open_settings(SettingsPlan plan, const bool user_folders, const stxlib::Path& roaming,
                                                const stxlib::Path& local) {
    if (user_folders) {
        return Settings::open(std::move(plan));
    }
    return Settings::open_in(std::move(plan), roaming, local);
}

// Everything that can fail runs before enter_ui binds the thread, so a
// refused open leaves the library as it was (N10) with nothing to undo.
gf_status settings_open_body(const gf_settings_plan* plan, gf_object* settings) {
    if (!ic_settings::admits_open_outputs(plan, settings) || (*plan).struct_size < plan_size_1_8) {
        return fail(GF_STATUS_INVALID_ARGUMENT, open_slot, "open needs a plan of at least the 1.8 size and an output");
    }
    if (!registry().calling_ui_thread()) {
        return fail(GF_STATUS_WRONG_THREAD, open_slot, "this function runs on the GUI.Forms UI thread only");
    }
    std::string_view identity;
    const gf_status read = read_text((*plan).identity, open_slot, identity);
    if (read != GF_STATUS_OK) {
        return read;
    }
    stxlib::OperationResult<SettingsPlan> created =
        SettingsPlan::create(identity, (*plan).preferences_version);
    if (created.failed()) {
        return status_of(stxlib::OperationStatus::failure(*created.error()), open_slot);
    }
    SettingsPlan made = std::move(created).take_value();
    std::vector<DeclaredItem> items;
    std::vector<DeclaredKey> keys;
    const gf_status declared = declare_plan(*plan, made, items, keys);
    if (declared != GF_STATUS_OK) {
        return declared;
    }
    bool user_folders = true;
    stxlib::Path roaming;
    stxlib::Path local;
    const gf_status placed = read_directories(*plan, user_folders, roaming, local);
    if (placed != GF_STATUS_OK) {
        return placed;
    }
    stxlib::OperationResult<Settings> opened = open_settings(std::move(made), user_folders, roaming, local);
    if (opened.failed()) {
        return status_of(stxlib::OperationStatus::failure(*opened.error()), open_slot);
    }
    const HandlePtr handle = gui_forms::detail::make_library_shared<SettingsHandle>(
        std::move(opened).take_value(), std::move(items), std::move(keys));
    const gf_status entered = registry().enter_ui(open_slot, true);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    *settings = registry().add_reference(handle);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_open(const gf_settings_plan* plan, gf_object* settings) noexcept {
    return call_slot(open_slot, settings_open_body, plan, settings);
}

// -- program keys -----------------------------------------------------------------

gf_status settings_boolean_body(gf_object settings, gf_utf8_view key, std::uint32_t* value) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = checked_output(ic_settings::admits_boolean_value(value), boolean_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, boolean_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_BOOLEAN, boolean_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *value = (*handle).settings().preferences().boolean(text) ? 1U : 0U;
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_boolean(gf_object settings, gf_utf8_view key, std::uint32_t* value) noexcept {
    return call_slot(boolean_slot, settings_boolean_body, settings, key, value);
}

gf_status settings_set_boolean_body(gf_object settings, gf_utf8_view key, std::uint32_t value) {
    if (value > 1U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_boolean_slot, "a boolean is 0 or 1");
    }
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = enter_settings(settings, set_boolean_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_BOOLEAN, set_boolean_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().preferences().set_boolean(text, value == 1U), set_boolean_slot);
}

gf_status GF_CALL settings_set_boolean(gf_object settings, gf_utf8_view key, std::uint32_t value) noexcept {
    return call_slot(set_boolean_slot, settings_set_boolean_body, settings, key, value);
}

gf_status settings_integer_body(gf_object settings, gf_utf8_view key, std::int64_t* value) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = checked_output(ic_settings::admits_integer_value(value), integer_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, integer_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_INTEGER, integer_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *value = (*handle).settings().preferences().integer(text);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_integer(gf_object settings, gf_utf8_view key, std::int64_t* value) noexcept {
    return call_slot(integer_slot, settings_integer_body, settings, key, value);
}

gf_status settings_set_integer_body(gf_object settings, gf_utf8_view key, std::int64_t value) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = enter_settings(settings, set_integer_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_INTEGER, set_integer_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().preferences().set_integer(text, value), set_integer_slot);
}

gf_status GF_CALL settings_set_integer(gf_object settings, gf_utf8_view key, std::int64_t value) noexcept {
    return call_slot(set_integer_slot, settings_set_integer_body, settings, key, value);
}

gf_status settings_real_body(gf_object settings, gf_utf8_view key, double* value) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = checked_output(ic_settings::admits_real_value(value), real_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, real_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_REAL, real_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *value = (*handle).settings().preferences().real(text);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_real(gf_object settings, gf_utf8_view key, double* value) noexcept {
    return call_slot(real_slot, settings_real_body, settings, key, value);
}

gf_status settings_set_real_body(gf_object settings, gf_utf8_view key, double value) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = enter_settings(settings, set_real_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_REAL, set_real_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().preferences().set_real(text, value), set_real_slot);
}

gf_status GF_CALL settings_set_real(gf_object settings, gf_utf8_view key, double value) noexcept {
    return call_slot(set_real_slot, settings_set_real_body, settings, key, value);
}

gf_status settings_text_body(gf_object settings, gf_utf8_view key, char* buffer, std::uint64_t capacity,
                             std::uint64_t* required) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = enter_settings(settings, text_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_TEXT, text_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return write_view((*handle).settings().preferences().text(text), buffer, capacity, required, text_slot);
}

gf_status GF_CALL settings_text(gf_object settings, gf_utf8_view key, char* buffer, std::uint64_t capacity,
                                std::uint64_t* required) noexcept {
    return call_slot(text_slot, settings_text_body, settings, key, buffer, capacity, required);
}

gf_status settings_set_text_body(gf_object settings, gf_utf8_view key, gf_utf8_view value) {
    HandlePtr handle;
    stxlib::TextView text;
    std::string_view written;
    gf_status status = enter_settings(settings, set_text_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_TEXT, set_text_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = read_text(value, set_text_slot, written);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().preferences().set_text(text, stxlib_text(written)), set_text_slot);
}

gf_status GF_CALL settings_set_text(gf_object settings, gf_utf8_view key, gf_utf8_view value) noexcept {
    return call_slot(set_text_slot, settings_set_text_body, settings, key, value);
}

gf_status settings_item_count_body(gf_object settings, gf_utf8_view key, std::uint64_t* count) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = checked_output(ic_settings::admits_item_count_count(count), item_count_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, item_count_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_TEXT_LIST, item_count_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *count = (*handle).settings().preferences().item_count(text);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_item_count(gf_object settings, gf_utf8_view key, std::uint64_t* count) noexcept {
    return call_slot(item_count_slot, settings_item_count_body, settings, key, count);
}

gf_status settings_item_at_body(gf_object settings, gf_utf8_view key, std::uint64_t index, char* buffer,
                                std::uint64_t capacity, std::uint64_t* required) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = enter_settings(settings, item_at_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_TEXT_LIST, item_at_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    const stxlib::settings::Store& store = (*handle).settings().preferences();
    if (index >= store.item_count(text)) {
        return fail(GF_STATUS_NOT_FOUND, item_at_slot, "the index is past the list");
    }
    return write_view(store.item(text, static_cast<std::size_t>(index)), buffer, capacity, required, item_at_slot);
}

gf_status GF_CALL settings_item_at(gf_object settings, gf_utf8_view key, std::uint64_t index, char* buffer,
                                   std::uint64_t capacity, std::uint64_t* required) noexcept {
    return call_slot(item_at_slot, settings_item_at_body, settings, key, index, buffer, capacity, required);
}

gf_status settings_set_items_body(gf_object settings, gf_utf8_view key, const gf_utf8_view* items,
                                  std::uint64_t count) {
    HandlePtr handle;
    stxlib::TextView text;
    std::vector<std::string_view> read;
    gf_status status = enter_settings(settings, set_items_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_key(*handle, key, GF_SETTINGS_VALUE_TEXT_LIST, set_items_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = read_texts(items, count, set_items_slot, read);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    std::vector<stxlib::TextView> texts;
    texts.reserve(read.size());
    for (const std::string_view item : read) {
        texts.push_back(stxlib_text(item));
    }
    const stxlib::View<stxlib::TextView> view = platform::stxlib_view(std::span<const stxlib::TextView>(texts));
    return status_of((*handle).settings().preferences().set_items(text, view), set_items_slot);
}

gf_status GF_CALL settings_set_items(gf_object settings, gf_utf8_view key, const gf_utf8_view* items,
                                     std::uint64_t count) noexcept {
    return call_slot(set_items_slot, settings_set_items_body, settings, key, items, count);
}

// A key of any declared type.
gf_status read_any_key(const SettingsHandle& handle, const gf_utf8_view view, const SlotIdentity slot,
                       stxlib::TextView& key) {
    std::string_view text;
    const gf_status read = read_text(view, slot, text);
    if (read != GF_STATUS_OK) {
        return read;
    }
    for (gf_settings_value_type type = GF_SETTINGS_VALUE_BOOLEAN; type <= GF_SETTINGS_VALUE_TEXT_LIST; ++type) {
        if (handle.declares_key(type, text)) {
            key = stxlib_text(text);
            return GF_STATUS_OK;
        }
    }
    return fail(GF_STATUS_NOT_FOUND, slot, "the plan declared no key of that name");
}

gf_status settings_reset_body(gf_object settings, gf_utf8_view key) {
    HandlePtr handle;
    stxlib::TextView text;
    gf_status status = enter_settings(settings, reset_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_any_key(*handle, key, reset_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().preferences().reset(text), reset_slot);
}

gf_status GF_CALL settings_reset(gf_object settings, gf_utf8_view key) noexcept {
    return call_slot(reset_slot, settings_reset_body, settings, key);
}

// -- window placement --------------------------------------------------------------

gf_status settings_window_placement_body(gf_object settings, gf_utf8_view name, gf_window_placement* placement,
                                         char* text_buffer, std::uint64_t text_capacity,
                                         std::uint64_t* text_required) {
    if (placement == nullptr || (*placement).struct_size < placement_size_1_8 || text_required == nullptr ||
        (text_buffer == nullptr && text_capacity != 0U)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, window_placement_slot,
                    "an output record of at least the 1.8 size, a text size output, and a buffer unless its "
                    "capacity is zero are needed");
    }
    HandlePtr handle;
    std::string_view text;
    gf_status status = enter_settings(settings, window_placement_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_WINDOW, window_placement_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    const stxlib::Optional<WindowPlacement> kept = (*handle).settings().window_placement(text);
    if (!kept.present()) {
        return fail(GF_STATUS_NOT_FOUND, window_placement_slot, "no placement is kept for the window");
    }
    const WindowPlacement& found = *kept.value();
    const std::string_view monitor = found.monitor_id;
    *text_required = monitor.size();
    if (text_capacity < monitor.size()) {
        return fail(GF_STATUS_BUFFER_TOO_SMALL, window_placement_slot,
                    "the text buffer is smaller than the monitor id");
    }
    gf_window_placement complete{};
    complete.struct_size = placement_size_1_8;
    complete.state = static_cast<gf_window_placement_state>(found.state);
    complete.x = found.bounds.x;
    complete.y = found.bounds.y;
    complete.width = found.bounds.width;
    complete.height = found.bounds.height;
    // It fits: the size was checked above.
    CallerBuffer output(text_buffer, text_capacity);
    const CallerCopy copied = output.append(monitor);
    complete.monitor_id = gf_utf8_view{copied.data, copied.size};
    write_record(complete, placement);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_window_placement(gf_object settings, gf_utf8_view name, gf_window_placement* placement,
                                            char* text_buffer, std::uint64_t text_capacity,
                                            std::uint64_t* text_required) noexcept {
    return call_slot(window_placement_slot, settings_window_placement_body, settings, name, placement, text_buffer,
                     text_capacity, text_required);
}

gf_status settings_set_window_placement_body(gf_object settings, gf_utf8_view name,
                                             const gf_window_placement* placement) {
    if (placement == nullptr || (*placement).struct_size < placement_size_1_8) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_window_placement_slot, "a placement of at least the 1.8 size");
    }
    const gf_window_placement& record = *placement;
    const bool finite = std::isfinite(record.x) && std::isfinite(record.y) && std::isfinite(record.width) &&
                        std::isfinite(record.height);
    if (!finite || record.width <= 0.0 || record.height <= 0.0 || record.state > GF_WINDOW_PLACEMENT_FULL_SCREEN) {
        return fail(GF_STATUS_INVALID_ARGUMENT, set_window_placement_slot,
                    "a placement has a positive, finite rectangle and a known state");
    }
    HandlePtr handle;
    std::string_view text;
    std::string_view monitor;
    gf_status status = enter_settings(settings, set_window_placement_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_WINDOW, set_window_placement_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = read_text(record.monitor_id, set_window_placement_slot, monitor);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    WindowPlacement kept{};
    kept.bounds = Rect{record.x, record.y, record.width, record.height};
    kept.state = static_cast<WindowPlacementState>(record.state);
    kept.monitor_id = std::string(monitor);
    return status_of((*handle).settings().set_window_placement(text, kept), set_window_placement_slot);
}

gf_status GF_CALL settings_set_window_placement(gf_object settings, gf_utf8_view name,
                                                const gf_window_placement* placement) noexcept {
    return call_slot(set_window_placement_slot, settings_set_window_placement_body, settings, name, placement);
}

// -- grids and docks ---------------------------------------------------------------

gf_status find_grid(const gf_object object, const SlotIdentity slot, std::shared_ptr<DataGridView>& grid) {
    Component::Ptr component;
    const gf_status found = registry().find_component(object, slot, component);
    if (found != GF_STATUS_OK) {
        return found;
    }
    std::shared_ptr<DataGridView> typed = std::dynamic_pointer_cast<DataGridView>(component);
    if (typed == nullptr) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is not a data grid");
    }
    if (!(*typed).is_alive()) {
        return fail(GF_STATUS_DISPOSED, slot, "the data grid has been disposed");
    }
    grid = std::move(typed);
    return GF_STATUS_OK;
}

gf_status find_workspace(const gf_object object, const SlotIdentity slot, std::shared_ptr<DockWorkspace>& workspace) {
    Component::Ptr component;
    const gf_status found = registry().find_component(object, slot, component);
    if (found != GF_STATUS_OK) {
        return found;
    }
    std::shared_ptr<DockWorkspace> typed = std::dynamic_pointer_cast<DockWorkspace>(component);
    if (typed == nullptr) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is not a dock workspace");
    }
    if (!(*typed).is_alive()) {
        return fail(GF_STATUS_DISPOSED, slot, "the dock workspace has been disposed");
    }
    workspace = std::move(typed);
    return GF_STATUS_OK;
}

gf_status settings_keep_grid_layout_body(gf_object settings, gf_utf8_view name, gf_object grid) {
    HandlePtr handle;
    std::string_view text;
    std::shared_ptr<DataGridView> typed;
    gf_status status = enter_settings(settings, keep_grid_layout_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_GRID, keep_grid_layout_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = find_grid(grid, keep_grid_layout_slot, typed);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().keep_grid_layout(text, *typed), keep_grid_layout_slot);
}

gf_status GF_CALL settings_keep_grid_layout(gf_object settings, gf_utf8_view name, gf_object grid) noexcept {
    return call_slot(keep_grid_layout_slot, settings_keep_grid_layout_body, settings, name, grid);
}

gf_status settings_restore_grid_layout_body(gf_object settings, gf_utf8_view name, gf_object grid,
                                            std::uint32_t* restored) {
    HandlePtr handle;
    std::string_view text;
    std::shared_ptr<DataGridView> typed;
    gf_status status =
        checked_output(ic_settings::admits_restore_grid_layout_restored(restored), restore_grid_layout_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, restore_grid_layout_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_GRID, restore_grid_layout_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = find_grid(grid, restore_grid_layout_slot, typed);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *restored = (*handle).settings().restore_grid_layout(text, *typed) ? 1U : 0U;
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_restore_grid_layout(gf_object settings, gf_utf8_view name, gf_object grid,
                                               std::uint32_t* restored) noexcept {
    return call_slot(restore_grid_layout_slot, settings_restore_grid_layout_body, settings, name, grid, restored);
}

gf_status settings_keep_dock_layout_body(gf_object settings, gf_utf8_view name, gf_object workspace) {
    HandlePtr handle;
    std::string_view text;
    std::shared_ptr<DockWorkspace> typed;
    gf_status status = enter_settings(settings, keep_dock_layout_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_DOCK_LAYOUT, keep_dock_layout_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = find_workspace(workspace, keep_dock_layout_slot, typed);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().keep_dock_layout(text, *typed), keep_dock_layout_slot);
}

gf_status GF_CALL settings_keep_dock_layout(gf_object settings, gf_utf8_view name, gf_object workspace) noexcept {
    return call_slot(keep_dock_layout_slot, settings_keep_dock_layout_body, settings, name, workspace);
}

gf_status settings_restore_dock_layout_body(gf_object settings, gf_utf8_view name, gf_object workspace,
                                            std::uint32_t* restored) {
    HandlePtr handle;
    std::string_view text;
    std::shared_ptr<DockWorkspace> typed;
    gf_status status =
        checked_output(ic_settings::admits_restore_dock_layout_restored(restored), restore_dock_layout_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, restore_dock_layout_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_DOCK_LAYOUT, restore_dock_layout_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = find_workspace(workspace, restore_dock_layout_slot, typed);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    const DockRestoreResult result = (*handle).settings().restore_dock_layout(text, *typed);
    *restored = result.status == DockRestoreStatus::restored ? 1U : 0U;
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_restore_dock_layout(gf_object settings, gf_utf8_view name, gf_object workspace,
                                               std::uint32_t* restored) noexcept {
    return call_slot(restore_dock_layout_slot, settings_restore_dock_layout_body, settings, name, workspace, restored);
}

// -- recent files and bookmarks ----------------------------------------------------

gf_status settings_recent_file_count_body(gf_object settings, gf_utf8_view name, std::uint64_t* count) {
    HandlePtr handle;
    std::string_view text;
    gf_status status = checked_output(ic_settings::admits_recent_file_count_count(count), recent_file_count_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, recent_file_count_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_RECENT_FILES, recent_file_count_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *count = (*handle).settings().recent_file_count(text);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_recent_file_count(gf_object settings, gf_utf8_view name, std::uint64_t* count) noexcept {
    return call_slot(recent_file_count_slot, settings_recent_file_count_body, settings, name, count);
}

gf_status settings_recent_file_at_body(gf_object settings, gf_utf8_view name, std::uint64_t index, char* buffer,
                                       std::uint64_t capacity, std::uint64_t* required) {
    HandlePtr handle;
    std::string_view text;
    gf_status status = enter_settings(settings, recent_file_at_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_RECENT_FILES, recent_file_at_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    const Settings& kept = (*handle).settings();
    if (index >= kept.recent_file_count(text)) {
        return fail(GF_STATUS_NOT_FOUND, recent_file_at_slot, "the index is past the list");
    }
    return write_view(kept.recent_file(text, static_cast<std::size_t>(index)), buffer, capacity, required,
                      recent_file_at_slot);
}

gf_status GF_CALL settings_recent_file_at(gf_object settings, gf_utf8_view name, std::uint64_t index, char* buffer,
                                          std::uint64_t capacity, std::uint64_t* required) noexcept {
    return call_slot(recent_file_at_slot, settings_recent_file_at_body, settings, name, index, buffer, capacity,
                     required);
}

gf_status settings_add_recent_file_body(gf_object settings, gf_utf8_view name, gf_utf8_view path) {
    HandlePtr handle;
    std::string_view text;
    std::string_view added;
    gf_status status = enter_settings(settings, add_recent_file_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_RECENT_FILES, add_recent_file_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = read_text(path, add_recent_file_slot, added);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().add_recent_file(text, added), add_recent_file_slot);
}

gf_status GF_CALL settings_add_recent_file(gf_object settings, gf_utf8_view name, gf_utf8_view path) noexcept {
    return call_slot(add_recent_file_slot, settings_add_recent_file_body, settings, name, path);
}

gf_status settings_remove_recent_file_body(gf_object settings, gf_utf8_view name, gf_utf8_view path) {
    HandlePtr handle;
    std::string_view text;
    std::string_view removed;
    gf_status status = enter_settings(settings, remove_recent_file_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_RECENT_FILES, remove_recent_file_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = read_text(path, remove_recent_file_slot, removed);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().remove_recent_file(text, removed), remove_recent_file_slot);
}

gf_status GF_CALL settings_remove_recent_file(gf_object settings, gf_utf8_view name, gf_utf8_view path) noexcept {
    return call_slot(remove_recent_file_slot, settings_remove_recent_file_body, settings, name, path);
}

gf_status settings_clear_recent_files_body(gf_object settings, gf_utf8_view name) {
    HandlePtr handle;
    std::string_view text;
    gf_status status = enter_settings(settings, clear_recent_files_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_RECENT_FILES, clear_recent_files_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().clear_recent_files(text), clear_recent_files_slot);
}

gf_status GF_CALL settings_clear_recent_files(gf_object settings, gf_utf8_view name) noexcept {
    return call_slot(clear_recent_files_slot, settings_clear_recent_files_body, settings, name);
}

gf_status settings_bookmark_count_body(gf_object settings, gf_utf8_view name, std::uint64_t* count) {
    HandlePtr handle;
    std::string_view text;
    gf_status status = checked_output(ic_settings::admits_bookmark_count_count(count), bookmark_count_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, bookmark_count_slot, handle);
    }
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_BOOKMARKS, bookmark_count_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *count = (*handle).settings().bookmark_count(text);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_bookmark_count(gf_object settings, gf_utf8_view name, std::uint64_t* count) noexcept {
    return call_slot(bookmark_count_slot, settings_bookmark_count_body, settings, name, count);
}

gf_status settings_bookmark_at_body(gf_object settings, gf_utf8_view name, std::uint64_t index, char* buffer,
                                    std::uint64_t capacity, std::uint64_t* required) {
    HandlePtr handle;
    std::string_view text;
    gf_status status = enter_settings(settings, bookmark_at_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_BOOKMARKS, bookmark_at_slot, text);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    const Settings& kept = (*handle).settings();
    if (index >= kept.bookmark_count(text)) {
        return fail(GF_STATUS_NOT_FOUND, bookmark_at_slot, "the index is past the bookmarks");
    }
    return write_view(kept.bookmark(text, static_cast<std::size_t>(index)), buffer, capacity, required,
                      bookmark_at_slot);
}

gf_status GF_CALL settings_bookmark_at(gf_object settings, gf_utf8_view name, std::uint64_t index, char* buffer,
                                       std::uint64_t capacity, std::uint64_t* required) noexcept {
    return call_slot(bookmark_at_slot, settings_bookmark_at_body, settings, name, index, buffer, capacity, required);
}

gf_status settings_set_bookmarks_body(gf_object settings, gf_utf8_view name, const gf_utf8_view* ids,
                                      std::uint64_t count) {
    HandlePtr handle;
    std::string_view text;
    std::vector<std::string_view> texts;
    gf_status status = enter_settings(settings, set_bookmarks_slot, handle);
    if (status == GF_STATUS_OK) {
        status = read_name(*handle, name, GF_SETTINGS_ITEM_BOOKMARKS, set_bookmarks_slot, text);
    }
    if (status == GF_STATUS_OK) {
        status = read_texts(ids, count, set_bookmarks_slot, texts);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    return status_of((*handle).settings().set_bookmarks(text, std::span<const std::string_view>(texts)),
                     set_bookmarks_slot);
}

gf_status GF_CALL settings_set_bookmarks(gf_object settings, gf_utf8_view name, const gf_utf8_view* ids,
                                         std::uint64_t count) noexcept {
    return call_slot(set_bookmarks_slot, settings_set_bookmarks_body, settings, name, ids, count);
}

// -- saving and other copies -------------------------------------------------------

gf_status settings_save_body(gf_object settings) {
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, save_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    return status_of((*handle).settings().save(), save_slot);
}

gf_status GF_CALL settings_save(gf_object settings) noexcept {
    return call_slot(save_slot, settings_save_body, settings);
}

gf_status settings_reload_if_changed_body(gf_object settings, std::uint32_t* adopted) {
    HandlePtr handle;
    gf_status status = checked_output(ic_settings::admits_reload_if_changed_adopted(adopted), reload_if_changed_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, reload_if_changed_slot, handle);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    const stxlib::OperationResult<bool> reloaded = (*handle).settings().reload_if_changed();
    if (reloaded.failed()) {
        return status_of(stxlib::OperationStatus::failure(*reloaded.error()), reload_if_changed_slot);
    }
    *adopted = *reloaded.value() ? 1U : 0U;
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_reload_if_changed(gf_object settings, std::uint32_t* adopted) noexcept {
    return call_slot(reload_if_changed_slot, settings_reload_if_changed_body, settings, adopted);
}

gf_status settings_finish_body(gf_object settings) {
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, finish_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    return status_of((*handle).settings().finish(), finish_slot);
}

gf_status GF_CALL settings_finish(gf_object settings) noexcept {
    return call_slot(finish_slot, settings_finish_body, settings);
}

gf_status settings_conflict_count_body(gf_object settings, std::uint64_t* count) {
    HandlePtr handle;
    gf_status status = checked_output(ic_settings::admits_conflict_count_count(count), conflict_count_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, conflict_count_slot, handle);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *count = (*handle).settings().conflict_count();
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_conflict_count(gf_object settings, std::uint64_t* count) noexcept {
    return call_slot(conflict_count_slot, settings_conflict_count_body, settings, count);
}

gf_status settings_resolve_conflicts_body(gf_object settings, gf_settings_resolution resolution) {
    if (resolution > GF_SETTINGS_USE_MINE) {
        return fail(GF_STATUS_INVALID_ARGUMENT, resolve_conflicts_slot, "a resolution is KEEP_THEIRS or USE_MINE");
    }
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, resolve_conflicts_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const stxlib::settings::Resolution chosen = static_cast<stxlib::settings::Resolution>(resolution);
    return status_of((*handle).settings().resolve_conflicts(chosen), resolve_conflicts_slot);
}

gf_status GF_CALL settings_resolve_conflicts(gf_object settings, gf_settings_resolution resolution) noexcept {
    return call_slot(resolve_conflicts_slot, settings_resolve_conflicts_body, settings, resolution);
}

gf_status settings_conflict_copy_count_body(gf_object settings, std::uint64_t* count) {
    HandlePtr handle;
    gf_status status = checked_output(ic_settings::admits_conflict_copy_count_count(count), conflict_copy_count_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, conflict_copy_count_slot, handle);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *count = (*handle).settings().conflict_copy_count();
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_conflict_copy_count(gf_object settings, std::uint64_t* count) noexcept {
    return call_slot(conflict_copy_count_slot, settings_conflict_copy_count_body, settings, count);
}

gf_status settings_adopt_conflict_copies_body(gf_object settings) {
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, adopt_conflict_copies_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    return status_of((*handle).settings().adopt_conflict_copies(), adopt_conflict_copies_slot);
}

gf_status GF_CALL settings_adopt_conflict_copies(gf_object settings) noexcept {
    return call_slot(adopt_conflict_copies_slot, settings_adopt_conflict_copies_body, settings);
}

gf_status settings_discard_conflict_copies_body(gf_object settings) {
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, discard_conflict_copies_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    return status_of((*handle).settings().discard_conflict_copies(), discard_conflict_copies_slot);
}

gf_status GF_CALL settings_discard_conflict_copies(gf_object settings) noexcept {
    return call_slot(discard_conflict_copies_slot, settings_discard_conflict_copies_body, settings);
}

gf_status settings_diagnostic_count_body(gf_object settings, std::uint64_t* count) {
    HandlePtr handle;
    gf_status status = checked_output(ic_settings::admits_diagnostic_count_count(count), diagnostic_count_slot);
    if (status == GF_STATUS_OK) {
        status = enter_settings(settings, diagnostic_count_slot, handle);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    *count = (*handle).settings().diagnostic_count();
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_diagnostic_count(gf_object settings, std::uint64_t* count) noexcept {
    return call_slot(diagnostic_count_slot, settings_diagnostic_count_body, settings, count);
}

gf_status settings_diagnostic_at_body(gf_object settings, std::uint64_t index, gf_settings_diagnostic* diagnostic,
                                      char* text_buffer, std::uint64_t text_capacity, std::uint64_t* text_required) {
    if (diagnostic == nullptr || (*diagnostic).struct_size < diagnostic_size_1_8 || text_required == nullptr ||
        (text_buffer == nullptr && text_capacity != 0U)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, diagnostic_at_slot,
                    "an output record of at least the 1.8 size, a text size output, and a buffer unless its "
                    "capacity is zero are needed");
    }
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, diagnostic_at_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const Settings& kept = (*handle).settings();
    if (index >= kept.diagnostic_count()) {
        return fail(GF_STATUS_NOT_FOUND, diagnostic_at_slot, "the index is past the diagnostics");
    }
    const stxlib::settings::Diagnostic& found = kept.diagnostic(static_cast<std::size_t>(index));
    const std::string_view key = platform::standard_text(found.key.view());
    *text_required = key.size();
    if (text_capacity < key.size()) {
        return fail(GF_STATUS_BUFFER_TOO_SMALL, diagnostic_at_slot, "the text buffer is smaller than the key");
    }
    gf_settings_diagnostic complete{};
    complete.struct_size = diagnostic_size_1_8;
    complete.issue = static_cast<gf_settings_issue>(found.issue);
    complete.line = found.line;
    // It fits: the size was checked above.
    CallerBuffer output(text_buffer, text_capacity);
    const CallerCopy copied = output.append(key);
    complete.key = gf_utf8_view{copied.data, copied.size};
    write_record(complete, diagnostic);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_diagnostic_at(gf_object settings, std::uint64_t index, gf_settings_diagnostic* diagnostic,
                                         char* text_buffer, std::uint64_t text_capacity,
                                         std::uint64_t* text_required) noexcept {
    return call_slot(diagnostic_at_slot, settings_diagnostic_at_body, settings, index, diagnostic, text_buffer,
                     text_capacity, text_required);
}

// The window a window object holds while it is alive.
gf_status find_window(const gf_object object, const SlotIdentity slot, Window*& window) {
    Component::Ptr component;
    const gf_status found = registry().find_component(object, slot, component);
    if (found != GF_STATUS_OK) {
        return found;
    }
    const std::shared_ptr<WindowHandle> handle = std::dynamic_pointer_cast<WindowHandle>(component);
    if (handle == nullptr) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is not a window");
    }
    Window* const held = (*handle).window();
    if (!(*handle).is_alive() || held == nullptr) {
        return fail(GF_STATUS_DISPOSED, slot, "the window has been disposed or has closed");
    }
    window = held;
    return GF_STATUS_OK;
}

gf_status settings_follow_activation_body(gf_object settings, gf_object window) {
    HandlePtr handle;
    Window* followed = nullptr;
    gf_status status = enter_settings(settings, follow_activation_slot, handle);
    if (status == GF_STATUS_OK) {
        status = find_window(window, follow_activation_slot, followed);
    }
    if (status != GF_STATUS_OK) {
        return status;
    }
    (*handle).settings().follow_activation(*followed);
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_follow_activation(gf_object settings, gf_object window) noexcept {
    return call_slot(follow_activation_slot, settings_follow_activation_body, settings, window);
}

gf_status settings_stop_following_body(gf_object settings) {
    HandlePtr handle;
    const gf_status entered = enter_settings(settings, stop_following_slot, handle);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    (*handle).settings().stop_following();
    return GF_STATUS_OK;
}

gf_status GF_CALL settings_stop_following(gf_object settings) noexcept {
    return call_slot(stop_following_slot, settings_stop_following_body, settings);
}

constexpr gf_settings_table table{
    .struct_size = sizeof(gf_settings_table),
    .abi_minor = GF_ABI_MINOR,
    .open = &settings_open,
    .boolean = &settings_boolean,
    .set_boolean = &settings_set_boolean,
    .integer = &settings_integer,
    .set_integer = &settings_set_integer,
    .real = &settings_real,
    .set_real = &settings_set_real,
    .text = &settings_text,
    .set_text = &settings_set_text,
    .item_count = &settings_item_count,
    .item_at = &settings_item_at,
    .set_items = &settings_set_items,
    .reset = &settings_reset,
    .window_placement = &settings_window_placement,
    .set_window_placement = &settings_set_window_placement,
    .keep_grid_layout = &settings_keep_grid_layout,
    .restore_grid_layout = &settings_restore_grid_layout,
    .keep_dock_layout = &settings_keep_dock_layout,
    .restore_dock_layout = &settings_restore_dock_layout,
    .recent_file_count = &settings_recent_file_count,
    .recent_file_at = &settings_recent_file_at,
    .add_recent_file = &settings_add_recent_file,
    .remove_recent_file = &settings_remove_recent_file,
    .clear_recent_files = &settings_clear_recent_files,
    .bookmark_count = &settings_bookmark_count,
    .bookmark_at = &settings_bookmark_at,
    .set_bookmarks = &settings_set_bookmarks,
    .save = &settings_save,
    .reload_if_changed = &settings_reload_if_changed,
    .finish = &settings_finish,
    .conflict_count = &settings_conflict_count,
    .resolve_conflicts = &settings_resolve_conflicts,
    .conflict_copy_count = &settings_conflict_copy_count,
    .adopt_conflict_copies = &settings_adopt_conflict_copies,
    .discard_conflict_copies = &settings_discard_conflict_copies,
    .diagnostic_count = &settings_diagnostic_count,
    .diagnostic_at = &settings_diagnostic_at,
    .follow_activation = &settings_follow_activation,
    .stop_following = &settings_stop_following,
};

} // namespace

const gf_settings_table& settings_table() noexcept {
    return table;
}

} // namespace gui_forms::abi1
