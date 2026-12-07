#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/data_grid_view.hpp"
#include "gui_forms/controls/dock_workspace.hpp"
#include "gui_forms/controls/ribbon_state.hpp"
#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/window/chrome/window_chrome.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/path.hpp>
#include <stxlib/result.hpp>
#include <stxlib/settings.hpp>
#include <stxlib/unique.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace gui_forms {

class Window;

// A program's settings between runs, through one API: its own preferences,
// window placement, grid, ribbon and dock layouts, recent files and help
// bookmarks (notes planning/studies/SETTINGS_STORE.md, section 6; the
// owner's decisions of 2026-11-22). Built on stxlib::settings
// (stxlib/settings.hpp), which owns the files, their format, damage
// recovery, migrations and the rules for several running copies of one
// program; this layer names what GUI.Forms keeps and converts it.
//
// Three files per program identity ("app.<vendor>.<name>", the MCP
// identity):
//   preferences  roaming   the program's own keys, ribbon states, bookmarks
//   layout       local     window placements, grid and dock layouts
//   recent       local     recent file lists
// (Placement::roaming roams on Windows only; local never roams, so a laptop
// does not open windows sized for a desktop's monitors.)
//
// Nothing saves on its own (RB-44, DK-33): the program captures a state and
// hands it here, and calls save() when it chooses (on close, typically
// finish()). Each kept item is declared in a SettingsPlan before open, by
// name: a name is 1 to 40 bytes of a-z, 0-9, '_' and '-'.
//
// Several running copies (decision 1, option a): a change another copy made
// to the same item first is never overwritten; conflicts() lists what this
// copy could not write, and resolve_conflicts settles them all one way
// (show_conflict_notice offers that in a non-modal toast). finish() writes
// what is still unsettled to a conflict copy, offered at the next open.
// follow_activation reloads, when a window is activated, what another copy
// saved for items this copy has not changed (decision 7).
//
// Text crosses this API as std::string_view and std::string, as everywhere
// in GUI.Forms; the stores' own types (stxlib::settings::Schema, Store,
// Diagnostic, Resolution) are STXlib's, since the program declares and
// reads its own keys through them. Failures the stores report come back as
// stxlib::OperationStatus and OperationResult. Naming an item the plan did
// not declare, or reading a list past its count, is a defect in the
// program: it fails fast (gui_forms::fail_fast), as every client bug does.
//
// On the web the three files live under the page's persisted home
// directory, written and persisted by stxlib::settings' web backend
// (stxlib/settings.hpp), so a program keeps its settings across reloads
// with no code of its own.
//
// Threads: the UI thread.

// The state a window is restored to. A minimized window is kept as normal:
// it comes back on screen.
enum class WindowPlacementState : std::uint8_t {
    normal = 0,
    maximized = 1,
    full_screen = 2,
};

// Where a window was: its client rectangle while normal (desktop logical
// units, ApplicationWindowHandle::frame().content), the monitor it was on and
// how it was shown.
struct GUI_FORMS_API WindowPlacement final {
    Rect bounds{};
    std::string monitor_id{};
    WindowPlacementState state{WindowPlacementState::normal};
};

// The placement as kept: "1 <x> <y> <width> <height> <state> <monitor>",
// numbers in shortest round-trip form, state normal, maximized or
// full_screen, the monitor id last (it may hold spaces).
[[nodiscard]] GUI_FORMS_API std::string window_placement_text(const WindowPlacement& placement);
// Reads window_placement_text's form; none for anything else, a rectangle
// that is not finite or not positive in size included.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<WindowPlacement> parse_window_placement(std::string_view text);
// The placement fitted to the monitors now connected (DK-34's fallback,
// place_on_monitor): the monitor with the kept id, else the one the bounds
// overlap most, else the primary; the bounds keep their size and move so the
// caption is reachable in that monitor's work area. No monitors: unchanged.
[[nodiscard]] GUI_FORMS_API WindowPlacement fit_window_placement(const WindowPlacement& placement,
                                                                 std::span<const HostMonitor> monitors);
// The state to keep for a window shown as `state`, full screen or not.
[[nodiscard]] GUI_FORMS_API WindowPlacementState placement_state_of(FormWindowState state, bool full_screen) noexcept;

// A grid's layout as kept: each column's width, display index and
// visibility by name, and the sorted column. One entry per line:
//   gui_forms.grid_layout 1
//   column=<display index> <visible 0|1> <width> <name>
//   sort=<ascending|descending> <name>      (or sort=none)
// Columns are matched by DataGridViewColumn::name; a column without a name
// (or one holding a line break) is not kept.
[[nodiscard]] GUI_FORMS_API std::string grid_layout_text(const DataGridView& grid);
// Applies grid_layout_text's form to `grid`: widths and visibility, then
// display indices in kept order, then the sort (where the rows allow it).
// Names the grid no longer has are skipped; its new columns keep theirs.
// false, changing nothing, when the text does not read.
GUI_FORMS_API bool apply_grid_layout(DataGridView& grid, std::string_view text);

namespace detail {
struct SettingsPlanState;
struct SettingsState;
} // namespace detail

// What a program keeps, declared before Settings::open. Move-only.
class GUI_FORMS_API SettingsPlan final {
public:
    // invalid_argument (invalid_name) for an identity stxlib::settings
    // refuses (three or more '.'-separated parts of a-z, 0-9 and '-');
    // invalid_value for version 0. `preferences_version` is the version of
    // the program's own keys (preferences()), raised with each of its
    // migrations.
    [[nodiscard]] static stxlib::OperationResult<SettingsPlan> create(std::string_view identity,
                                                                      std::uint32_t preferences_version = 1) noexcept;

    SettingsPlan() noexcept;
    SettingsPlan(SettingsPlan&&) noexcept;
    SettingsPlan& operator=(SettingsPlan&&) noexcept;
    SettingsPlan(const SettingsPlan&) = delete;
    SettingsPlan& operator=(const SettingsPlan&) = delete;
    ~SettingsPlan();

    // Each declares one item by name; invalid_argument (invalid_name) for a
    // malformed or repeated name.
    [[nodiscard]] stxlib::OperationStatus keep_window(std::string_view name) noexcept;
    [[nodiscard]] stxlib::OperationStatus keep_grid(std::string_view name) noexcept;
    // A dock layout of at most 512 KiB of XML.
    [[nodiscard]] stxlib::OperationStatus keep_dock_layout(std::string_view name) noexcept;
    [[nodiscard]] stxlib::OperationStatus keep_ribbon(std::string_view name) noexcept;
    // A list of at most `maximum` (1 to 64) paths.
    [[nodiscard]] stxlib::OperationStatus keep_recent_files(std::string_view name, std::size_t maximum) noexcept;
    [[nodiscard]] stxlib::OperationStatus keep_bookmarks(std::string_view name) noexcept;
    // The program's own keys, in the roaming "preferences" file: add them
    // here (Schema::add_*, add_migration) before open. Their keys may not
    // begin with "ribbon." or "bookmarks.", which this layer uses.
    [[nodiscard]] stxlib::settings::Schema& preferences() & noexcept;
    stxlib::settings::Schema& preferences() && = delete;

private:
    friend class Settings;
    stxlib::Unique<detail::SettingsPlanState> state_;
};

// One program's open settings. Move-only.
class GUI_FORMS_API Settings final {
public:
    // Opens the three files under the user's configuration directories
    // (stxlib::settings::Store::open). Takes the plan, which the stores
    // borrow. Fails as Store::open does; a damaged or newer file is not a
    // failure (diagnostics()).
    [[nodiscard]] static stxlib::OperationResult<Settings> open(SettingsPlan&& plan) noexcept;
    // The same in directories of the caller's choosing (tests; imports),
    // created when they do not exist (stxlib::create_directories).
    [[nodiscard]] static stxlib::OperationResult<Settings> open_in(SettingsPlan&& plan, const stxlib::Path& roaming,
                                                                   const stxlib::Path& local) noexcept;

    Settings() noexcept;
    Settings(Settings&&) noexcept;
    Settings& operator=(Settings&&) noexcept;
    Settings(const Settings&) = delete;
    Settings& operator=(const Settings&) = delete;
    ~Settings();

    [[nodiscard]] bool valid() const noexcept { return state_.present(); }

    // The program's own keys (SettingsPlan::preferences).
    [[nodiscard]] stxlib::settings::Store& preferences() & noexcept;
    stxlib::settings::Store& preferences() && = delete;

    // Window placement. An undeclared name fails fast (above), here and in
    // every call below that names an item.
    [[nodiscard]] stxlib::Optional<WindowPlacement> window_placement(std::string_view name) const;
    [[nodiscard]] stxlib::OperationStatus set_window_placement(std::string_view name,
                                                               const WindowPlacement& placement);

    // Grid layouts (grid_layout_text, apply_grid_layout).
    [[nodiscard]] stxlib::OperationStatus keep_grid_layout(std::string_view name, const DataGridView& grid);
    // false when nothing is kept or the kept text does not read.
    bool restore_grid_layout(std::string_view name, DataGridView& grid) const;

    // Dock layouts (DockWorkspace::save_layout and load_layout, DK-33).
    // invalid_argument (invalid_value) when the workspace cannot write its
    // layout or it passes 512 KiB.
    [[nodiscard]] stxlib::OperationStatus keep_dock_layout(std::string_view name, const DockWorkspace& workspace);
    // kept_current with no diagnostic when nothing is kept.
    DockRestoreResult restore_dock_layout(std::string_view name, DockWorkspace& workspace,
                                          const DockRestoreOptions& options = {}) const;

    // Ribbon states (serialize_ribbon_state, parse_ribbon_state; RB-44: the
    // program captures and applies them).
    [[nodiscard]] stxlib::OperationStatus keep_ribbon_state(std::string_view name, const RibbonState& state);
    // The default state with no diagnostic when nothing is kept.
    [[nodiscard]] RibbonStateParseResult ribbon_state(std::string_view name) const;

    // Recent files, most recent first. add puts `path` first, removing an
    // earlier entry for the same file (paths compare after normalizing
    // separators and "." segments, and without case for a drive path such
    // as "C:/x", as Windows compares them), and drops the oldest past the
    // list's maximum. invalid_argument (invalid_value) for an empty path or
    // one past 4096 bytes.
    [[nodiscard]] std::size_t recent_file_count(std::string_view name) const;
    // Borrowed until the next change of this list. An index at or past the
    // count fails fast.
    [[nodiscard]] std::string_view recent_file(std::string_view name, std::size_t index) const&;
    std::string_view recent_file(std::string_view name, std::size_t index) const&& = delete;
    [[nodiscard]] stxlib::OperationStatus add_recent_file(std::string_view name, std::string_view path);
    [[nodiscard]] stxlib::OperationStatus remove_recent_file(std::string_view name, std::string_view path);
    [[nodiscard]] stxlib::OperationStatus clear_recent_files(std::string_view name);

    // Help bookmarks (HelpBookSystem::bookmarks, set_bookmarks): stable ids.
    [[nodiscard]] std::size_t bookmark_count(std::string_view name) const;
    // Borrowed until the next change of this list; an index past the count
    // fails fast. set_bookmarks refuses an id that is not UTF-8 or holds a
    // line break (invalid_argument), changing nothing.
    [[nodiscard]] std::string_view bookmark(std::string_view name, std::size_t index) const&;
    std::string_view bookmark(std::string_view name, std::size_t index) const&& = delete;
    [[nodiscard]] stxlib::OperationStatus set_bookmarks(std::string_view name, std::span<const std::string_view> ids);

    // Writes every file with a change (Store::save). The first failure is
    // returned after every file was tried; changes stay for the next save.
    [[nodiscard]] stxlib::OperationStatus save() noexcept;
    // Adopts what another copy saved for items this copy has not changed
    // (Store::reload_if_changed). true when any file was adopted.
    [[nodiscard]] stxlib::OperationResult<bool> reload_if_changed() noexcept;
    // The last save of a run (Store::finish): unsettled changes go to
    // conflict copies.
    [[nodiscard]] stxlib::OperationStatus finish() noexcept;
    // Reloads (reload_if_changed) whenever `window` becomes active, until
    // this Settings is destroyed or follows another window. The window must
    // outlive this Settings or be followed no longer (stop_following).
    void follow_activation(Window& window);
    void stop_following() noexcept;

    // Keys this copy changed and could not write because another copy
    // changed them first, across the three files.
    [[nodiscard]] std::size_t conflict_count() const noexcept;
    // Settles every conflict: keep_theirs adopts the other copy's values,
    // use_mine writes this copy's on the next save (which this calls).
    [[nodiscard]] stxlib::OperationStatus resolve_conflicts(stxlib::settings::Resolution resolution) noexcept;
    // Offers the conflicts in a non-modal toast on `window` (Window::
    // show_toast, owned by `owner`): "Settings were changed in another
    // window." with a "Use mine" action, which resolves them with use_mine.
    // Closing it leaves them unsettled, so finish() keeps this copy's
    // values in a conflict copy and nothing is lost. The action does
    // nothing once this Settings is destroyed. Returns the toast's ID, or 0, showing nothing, when
    // there is no conflict. Throws as show_toast does.
    std::uint64_t show_conflict_notice(Window& window, const Control::Ptr& owner);

    // Conflict copies earlier runs left (Store::conflict_copy_count), across
    // the files; adopt_conflict_copies takes every one as changes,
    // discard_conflict_copies removes them.
    [[nodiscard]] std::size_t conflict_copy_count() const noexcept;
    [[nodiscard]] stxlib::OperationStatus adopt_conflict_copies() noexcept;
    [[nodiscard]] stxlib::OperationStatus discard_conflict_copies() noexcept;

    // The three files' diagnostics, in the order preferences, layout,
    // recent (Store::diagnostics). diagnostic(index) for an index at or
    // past the count is an empty Diagnostic.
    [[nodiscard]] std::size_t diagnostic_count() const noexcept;
    [[nodiscard]] const stxlib::settings::Diagnostic& diagnostic(std::size_t index) const& noexcept;
    const stxlib::settings::Diagnostic& diagnostic(std::size_t index) const&& = delete;

private:
    stxlib::Unique<detail::SettingsState> state_;
};

} // namespace gui_forms
