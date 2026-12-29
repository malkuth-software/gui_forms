#pragma once
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/types/published_checking/published_checking.hpp"
#include "gui_forms/types/runtime_id/runtime_id.hpp"
#include "gui_forms/tracker/record/record.hpp"
#include "gui_forms/types/cursor_image/cursor_image.hpp"

#include "gui_forms/anatomy.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/control/active_border/active_border.hpp"
#include "gui_forms/control/stable_id/stable_id.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/binding_types.hpp"
#include "gui_forms/commands/types/command_types.hpp"
#include "gui_forms/binding/property_table/property_table.hpp"
#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/control/control_capabilities/control_capabilities.hpp"
#include "gui_forms/control/control_layout_styles/control_layout_styles.hpp"
#include "gui_forms/display.hpp"
#include "gui_forms/dispatcher.hpp"
#include "gui_forms/dispatcher/dispatch_owner/dispatch_owner.hpp"
#include "gui_forms/dirty.hpp"
#include "gui_forms/theme/theme_rules/cascade_facts.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/events.hpp"
#include "gui_forms/host/types/host_locale/host_locale.hpp"
#include "gui_forms/layout/geometry/geometry_facts.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/semantics.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/scheduler.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/theme/compiled_inline_style/compiled_inline_style.hpp"
#include "gui_forms/theme/theme/resolved_font.hpp"
#include "gui_forms/theme/types/control_visual_types.hpp"
#include "gui_forms/text/locale_file/locale_file.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <atomic>
#include <any>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <map>
#include <optional>
#include <stxlib/optional.hpp>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

namespace gui_forms {

class Window;
class SurfaceRoot;
class Control;
// A container's relations over its children (Control::child_relations).
struct ChildRelations;
class Painter;
struct PartPaint;
// The theme, named here and defined in gui_forms/theme.hpp: control.hpp
// takes them by reference, pointer or shared pointer only, so a unit that
// reads a theme includes the theme's headers itself.
class Theme;
struct ThemeRoleColours;
class InlineStyleResult;
struct ThemeCompileDiagnostic;
struct HitArea;
class ThemeCompileResult;
class ThemeOverrides;
class CompiledThemeRules;
class CommandTarget;
class Binding;
class ControlBindingsCollection;
class PropertyLink;
struct HelpRequestEvent;

// One custom semantic action a control offers for its own node or for one
// of its virtual children (gui-study item 11; Control::set_semantic_custom_actions):
// the published action (its ID and localizable label) and what performing
// it runs. `perform` runs the same command as the action's visible route
// (a menu item, a button), through the window it is asked in, and answers
// whether it ran; make_command_custom_action builds one over a Command. A
// missing `perform` refuses the action.
struct GUI_FORMS_API SemanticCustomActionBinding final {
    SemanticCustomAction action{};
    std::function<bool(SurfaceRoot&)> perform{};
};

namespace detail {
class ControlInputAccess;
// The property capabilities' entry to the write and view hooks.
class ControlStorageAccess;
// A content region's and the guidance providers' entries (src/core/control/control/).
class ControlContainerAccess;
class ControlProviderAccess;
// The root's authority over its controls (src/core/control/control/control_tree_access.hpp).
class ControlTreeAccess;
// A geometry container's entry to its own geometry record and its
// children's relation facts (gui_forms/layout/geometry/geometry_access.hpp).
class ControlGeometryAccess;
class GeometryStore;
// How a geometry container takes its solver content coordinates to its
// client coordinates (its padding and overflow shift, less its scroll).
using GeometryClientOffset = Point (*)(const Control& container) noexcept;
class DisplayChunk;
// Whether controls keep their layouts (S5); on by default. Off, every
// layout is made afresh: for tests that compare kept layouts with fresh ones.
GUI_FORMS_API void set_layout_keeping(bool keeping) noexcept;
// Whether controls keep their cascade results and style places; on by
// default. Off, every recipe, plan and cascade is made afresh from the
// control's ancestors: for tests that compare kept results with fresh ones.
GUI_FORMS_API void set_resolution_keeping(bool keeping) noexcept;
[[nodiscard]] GUI_FORMS_API bool resolution_keeping() noexcept;
// set_published_checking and published_checking: gui_forms/types/published_checking.
// What a control's getter or layout entry needs settled before it reads
// (structure refactor stage C, 2.4; SurfaceRoot::settle_for_read,
// reached through SurfaceTreeAccess::settle_for_read): its
// marks (the pending touches settled; off the root's thread nothing is
// done and the stored value is read), its geometry (the layout read
// barrier: ensure_layout(true)), or a layout now (ensure_layout(false)).
enum class ReadSettle : std::uint8_t {
    marks,
    geometry,
    layout_now,
};
struct DispatcherState;
struct ControlSemanticFacts;
struct ControlInlineStyle;
struct ControlThemeSheet;
class CompositeLook;
struct InlineRestyle;
// A control's semantic node facts beside its descriptor (gui-study items 3
// to 11 and 17; Control's set_semantic_* setters), made on the first write
// and kept, so a control without any pays one pointer. Debug builds make it
// for every control made through make_control, to hold where it was made.
struct GUI_FORMS_API ControlSemanticFacts final : public LibraryAllocated {
    std::string language{};
    bool required{};
    std::string labelled_by{};
    std::vector<std::string> described_by{};
    std::vector<std::string> controlled_nodes{};
    std::string item_status{};
    std::string item_type{};
    SemanticLandmark landmark{SemanticLandmark::none};
    bool peripheral{};
    std::vector<SemanticCustomActionBinding> custom_actions{};
    // Per virtual child (by its stable identity), ordered by identity.
    std::map<std::string, std::vector<SemanticCustomActionBinding>> child_custom_actions{};
    // The command the control presents (set_semantic_command): observed,
    // never kept alive; its accelerators give the node's shortcuts.
    std::weak_ptr<Component> command{};
    std::string command_shortcut{};
    std::string availability_reason{};
    bool command_enabled{true};
    // Each guidance provider's message node, by provider identity: the node
    // whose text says why the control is invalid (ErrorProvider's glyph).
    std::map<std::uint64_t, std::string> provider_error_nodes{};
    // make_control's caller, in debug builds; null and 0 otherwise. The
    // file name is a literal of the program (std::source_location).
    const char* creation_file{};
    std::uint32_t creation_line{};
};

// A control's help fields (Control::help_line, help and keywords), made on
// the first non-empty write and released when all three are empty again,
// so a control without help pays one pointer.
struct GUI_FORMS_API ControlHelpFields final : public LibraryAllocated {
    std::string help_line{};
    std::string help{};
    std::string keywords{};
};

template <typename EventType, typename... Values>
class DeferredEventPublication final {
public:
    explicit DeferredEventPublication(EventType& event, Values... values)
        : event_(&event), values_(std::move(values)...) {}

    void operator()() {
        emit(std::index_sequence_for<Values...>{});
    }

private:
    template <std::size_t... Indexes>
    void emit(std::index_sequence<Indexes...>) {
        gui_forms::detail::call_out_last((*event_), std::get<Indexes>(values_)...);
    }

    EventType* event_{};
    std::tuple<Values...> values_;
};
}

// Exact WinForms flag values. Masked bounds mutation is kept in the portable
// retained core because layout authors and generated facades need one coherent
// source of truth for partial geometry updates.
enum class BoundsSpecified : std::uint8_t {
    none = 0U,
    x = 1U,
    y = 2U,
    width = 4U,
    height = 8U,
    location = 3U,
    size = 12U,
    all = 15U,
};

enum class GetChildAtPointSkip : std::uint8_t {
    none = 0U,
    invisible = 1U,
    disabled = 2U,
    transparent = 4U,
};

// The most rectangles a control's overlay takes the pointer in
// (Control::overlay_hit_rectangles).
inline constexpr std::size_t maximum_overlay_hit_rectangles = 4U;

enum class OwnerDecorationLayer : std::uint8_t {
    before_content,
    after_content,
};

struct GUI_FORMS_API OwnerDecorationRecipe final {
    OwnerDecorationLayer layer{OwnerDecorationLayer::after_content};
    Size size{};
    // Offsets from the owner's edges: exactly one of left and right, and one
    // of top and bottom, is present (set_owned_decorations checks).
    stxlib::Optional<double> left{};
    stxlib::Optional<double> top{};
    stxlib::Optional<double> right{};
    stxlib::Optional<double> bottom{};
    double rotation_degrees{};
    MaterialBorderEdges border_edges;
    friend bool operator==(const OwnerDecorationRecipe& left_value,
                           const OwnerDecorationRecipe& right_value) noexcept {
        return left_value.layer == right_value.layer &&
               left_value.size == right_value.size &&
               left_value.left == right_value.left &&
               left_value.top == right_value.top &&
               left_value.right == right_value.right &&
               left_value.bottom == right_value.bottom &&
               left_value.rotation_degrees == right_value.rotation_degrees &&
               left_value.border_edges == right_value.border_edges;
    }
};

// What Control::on_paint_background receives (Windows Forms'
// PaintEventArgs for OnPaintBackground): the painter the window records the
// control into and the local area being painted. Both are borrowed for the
// call; the painter is valid only until the raiser returns.
struct GUI_FORMS_API PaintEventArgs final {
    Painter& painter;
    Rect local_damage{};
};

enum class AutoValidate : std::int8_t {
    inherit = -1,
    disable = 0,
    enable_prevent_focus_change = 1,
    enable_allow_focus_change = 2,
};

// Exact WinForms values. The portable core retains the result independently
// from any native modal loop; a host/facade decides whether a non-None result
// closes a currently modal top-level presentation.
enum class DialogResult : std::uint8_t {
    none = 0,
    ok = 1,
    cancel = 2,
    abort = 3,
    retry = 4,
    ignore = 5,
    yes = 6,
    no = 7,
    try_again = 10,
    continue_ = 11,
};

enum class ValidationConstraints : std::uint8_t {
    none = 0U,
    selectable = 1U << 0U,
    enabled = 1U << 1U,
    visible = 1U << 2U,
    tab_stop = 1U << 3U,
    immediate_children = 1U << 4U,
};

[[nodiscard]] constexpr ValidationConstraints operator|(
    ValidationConstraints left, ValidationConstraints right) noexcept {
    return static_cast<ValidationConstraints>(
        static_cast<std::uint8_t>(left) | static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr ValidationConstraints operator&(
    ValidationConstraints left, ValidationConstraints right) noexcept {
    return static_cast<ValidationConstraints>(
        static_cast<std::uint8_t>(left) & static_cast<std::uint8_t>(right));
}

constexpr ValidationConstraints& operator|=(ValidationConstraints& left,
                                             ValidationConstraints right) noexcept {
    left = left | right;
    return left;
}

[[nodiscard]] constexpr bool has_validation_constraint(
    ValidationConstraints value, ValidationConstraints flag) noexcept {
    return (value & flag) != ValidationConstraints::none;
}

struct GUI_FORMS_API ControlValidationEvent final {
    Control* control{};
    Control* destination{};
    bool bulk{};
    bool cancel{};
};

// Renderer-neutral snapshot of a WinForms-style per-control layout
// transaction. Requested and committed revisions make deferred work
// observable without exposing a platform layout engine.
struct GUI_FORMS_API LayoutTransactionState final {
    std::uint32_t suspend_depth{};
    bool deferred{};
    std::uint64_t requested_revision{};
    std::uint64_t committed_revision{};
};

// WinForms-compatible mnemonic text is renderer-neutral retained state. A
// single '&' marks the following Unicode scalar; '&&' displays one literal
// ampersand. Matching currently applies Unicode identity plus ASCII case
// folding, which covers the desktop command vocabulary without importing a
// locale-dependent platform text API into the core.
struct GUI_FORMS_API MnemonicText final {
    std::string display_text;
    stxlib::Optional<char32_t> mnemonic;
};

[[nodiscard]] GUI_FORMS_API MnemonicText parse_mnemonic_text(std::string_view text);
// The character the first '&' marks, as UTF-8 (a semantic node's
// access_key, 12.13), or empty when `text` marks none.
[[nodiscard]] GUI_FORMS_API std::string mnemonic_access_key(std::string_view text);
[[nodiscard]] GUI_FORMS_API bool is_mnemonic(char32_t character,
                               std::string_view text) noexcept;
// Whether `text` marks no mnemonic and its first displayed scalar matches
// `character` (the same folding as is_mnemonic): a menu's first-letter jump
// for items without a mnemonic, as Windows menus and ToolStripDropDown do.
[[nodiscard]] GUI_FORMS_API bool is_first_letter(char32_t character, std::string_view text) noexcept;

// Where a control's plain tooltip (Control::tool_tip_text) shows. Its
// window's one presenter reads it; a control type chooses it once, in its
// constructor.
// - bubble: a bubble near the pointer when it rests over the control, and
//   below the control when keyboard focus reaches it.
// - field_hint: a typed-text field (TextBox, NumericUpDown and the like).
//   Hover shows the bubble; keyboard focus shows the text inside the empty
//   field in light gray instead, as placeholder text, which the control
//   paints itself. A placeholder the program set wins.
// - owner_item: shown only over the item of an owning control that stands
//   for this one, such as a TabPage's tab header; never over the control's
//   own body.
enum class ToolTipPresentation : std::uint8_t { bubble, field_hint, owner_item };

// Forms-compatible style requests the core reads. GUI.Forms is always
// coherently composited, so clearing a buffering bit never opts a control
// into visible partial painting. The values are Windows Forms' bit
// positions; the Windows Forms styles the core never read (container,
// user paint, opaque, fixed width and height, user mouse, transparent
// back color, all painting in one pass, cache text, notify message, text
// for accessibility) were removed (audit A17) and belong to a
// compatibility facade.
enum class ControlStyles : std::uint32_t {
    none = 0U,
    resize_redraw = 1U << 3U,
    standard_click = 1U << 6U,
    selectable = 1U << 7U,
    standard_double_click = 1U << 10U,
    double_buffer = 1U << 14U,
    optimized_double_buffer = 1U << 15U,
};

[[nodiscard]] constexpr ControlStyles operator|(ControlStyles left,
                                                ControlStyles right) noexcept {
    return static_cast<ControlStyles>(static_cast<std::uint32_t>(left) |
                                      static_cast<std::uint32_t>(right));
}

[[nodiscard]] constexpr ControlStyles operator&(ControlStyles left,
                                                ControlStyles right) noexcept {
    return static_cast<ControlStyles>(static_cast<std::uint32_t>(left) &
                                      static_cast<std::uint32_t>(right));
}

constexpr ControlStyles& operator|=(ControlStyles& left,
                                    ControlStyles right) noexcept {
    left = left | right;
    return left;
}

[[nodiscard]] constexpr BoundsSpecified operator|(BoundsSpecified left,
                                                   BoundsSpecified right) noexcept {
    return static_cast<BoundsSpecified>(static_cast<std::uint8_t>(left) |
                                        static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr BoundsSpecified operator&(BoundsSpecified left,
                                                   BoundsSpecified right) noexcept {
    return static_cast<BoundsSpecified>(static_cast<std::uint8_t>(left) &
                                        static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr bool has_bounds_specified(
    BoundsSpecified value, BoundsSpecified flag) noexcept {
    return (value & flag) != BoundsSpecified::none;
}

[[nodiscard]] constexpr GetChildAtPointSkip operator|(
    GetChildAtPointSkip left, GetChildAtPointSkip right) noexcept {
    return static_cast<GetChildAtPointSkip>(static_cast<std::uint8_t>(left) |
                                            static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr GetChildAtPointSkip operator&(
    GetChildAtPointSkip left, GetChildAtPointSkip right) noexcept {
    return static_cast<GetChildAtPointSkip>(static_cast<std::uint8_t>(left) &
                                            static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr bool has_child_skip(GetChildAtPointSkip value,
                                             GetChildAtPointSkip flag) noexcept {
    return (value & flag) != GetChildAtPointSkip::none;
}

// The deepest a control tree may nest, in levels, the root counted as one:
// a root with one child is two levels deep. Control::add_child and
// Control::insert_child (and through them the form loader, the static-tree
// builder and the C ABI's insert_child) refuse with ControlTreeDepthError,
// before changing anything, an attachment whose target's depth plus the
// attached subtree's height would pass it. A window or overlay root is
// attached at level one, so every tree it can take is within the limit.
//
// The stack budget (house rule, owner 2026-11-11: recursion over
// runtime-shaped data needs an enforced depth): the walks over the tree
// that still recurse once per level (layout, paint, hit testing, semantic
// publication, focus order, disposal) run on the window's root thread.
// The smallest such stack the supported hosts give is a macOS secondary
// thread's 512 KiB; Windows' main thread reserves 1 MiB, macOS and Linux
// main threads 8 MiB. Half of 512 KiB, 256 KiB, is given to the deepest
// recursive walk, at 4 KiB per level: layout recurses through several
// frames per level (the root's measure pass, the container's layout
// engine, the child's measure override), each a few hundred bytes, and
// 4 KiB leaves room for an application override's own frame. 256 KiB at
// 4 KiB per level is 64 levels. (A sanitizer build's larger frames run on
// the 8 MiB main threads of macOS and Linux.) Win32 itself copes badly
// with child windows nested past about 50, so no Windows Forms layout
// relies on deeper trees. Destruction does not recurse per level
// (Control::release_children_iteratively).
inline constexpr std::size_t maximum_control_tree_depth = 64U;

// The tracker record (gui_forms/tracker/record/record.hpp, tracker::Record,
// declared as RecordStorage so that classes derived from Control see no
// injected name Record) is a private base: the control's own state for its
// surface root, reached by the root and the resolver only through
// ControlTreeAccess::record.
// ic: gui_forms::Control: generated from include/gui_forms/control/control/control.ic.toml by tools/ic_declarations.py;
// ic: edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API Control : public Component,
                public std::enable_shared_from_this<Control>,
                public ControlCapabilities<Control>,
                public detail::DispatchOwner,
                private detail::tracker::RecordStorage {
public:
    using Ptr = std::shared_ptr<Control>;
    using WeakPtr = std::weak_ptr<Control>;
    // Compound controls opt in explicitly by hiding this constant with true.
    // make_control never infers lifecycle behavior from method presence.
    static constexpr bool initialize_tree_after_construction = false;

    explicit Control(StableId stable_id);
    ~Control() override;
    Control(const Control&) = delete;
    Control& operator=(const Control&) = delete;

    [[nodiscard]] RuntimeId runtime_id() const noexcept { return runtime_id_; }
    [[nodiscard]] const StableId& stable_id() const noexcept { return stable_id_; }
    [[nodiscard]] Event<const std::string&>& name_changed() noexcept {
        return name_changed_;
    }
    [[nodiscard]] Event<bool>& visible_changed() noexcept {
        return visible_changed_;
    }
    [[nodiscard]] Event<bool>& enabled_changed() noexcept {
        return enabled_changed_;
    }
    // Windows Forms' RightToLeftChanged: raised on every control whose
    // resolved direction (effective_layout_direction) changes, by a write
    // of its own or an ancestor's layout_direction (right_to_left) or by a
    // reparenting; the payload is true when it now resolves right to left.
    // Every affected control's resolved value is updated first; then the
    // events run an ancestor before its descendants and siblings in painter
    // order, each after that control is marked arrange, paint and hit-test
    // dirty. A handler may write directions or move controls: the nested
    // change announces its own controls, and a control it already
    // announced is not announced again.
    [[nodiscard]] Event<bool>& right_to_left_changed() noexcept {
        return right_to_left_changed_;
    }
    [[nodiscard]] Ptr parent() const noexcept { return parent_.lock(); }
    // Back to front (painter order, as the C ABI's insert_child and
    // child_at count): index 0 paints first, the last child paints on top.
    // A borrowed view: in the sanitizer tree (GUI_FORMS_CHECKED_BORROWS) it
    // reports a use after the child list changed or this control died.
    // Spell ChildView to keep the check; a walk that calls out to code that
    // may edit the tree (measure, arrange, events) walks child_count() and
    // child_at() instead.
    using ChildView = BorrowedSpan<Ptr>;
    [[nodiscard]] ChildView children() const& noexcept { return detail::lend_view(children_); }
    ChildView children() const&& = delete;
    // The number of children, and the child at `index` in children()'s order
    // as a shared copy (null past the end). The copy keeps the child alive
    // across a callback; re-read child_count() after one, since the list may
    // have changed (children_revision() tells).
    [[nodiscard]] std::size_t child_count() const noexcept { return children_.size(); }
    [[nodiscard]] Ptr child_at(std::size_t index) const {
        if (index >= children_.size()) {
            return Ptr();
        }
        Ptr child = children_[index];
        return child;
    }
    // Advances whenever the child list changes (an add, a removal, a new
    // order, a disposal), so a walk that indexes the live list instead of
    // copying it can tell that a callback changed it meanwhile (audit N84).
    [[nodiscard]] std::uint64_t children_revision() const noexcept { return children_revision_; }
    [[nodiscard]] bool attached() const noexcept { return detail::tracker::link_of(*this).segment != nullptr; }

    // Refuses, before any change, a null child, this control, a disposed
    // child, a cycle, a child of another window, and (ControlTreeDepthError)
    // a child whose subtree would end deeper than maximum_control_tree_depth.
    void add_child(Ptr child);
    // Adds child at index counted from the top (zero is topmost), in one
    // validated mutation; a child already here moves as
    // set_child_index_from_top moves it. On failure the tree is unchanged.
    // The refusals are add_child's.
    void insert_child(Ptr child, std::size_t index);
    [[nodiscard]] Ptr remove_child(RuntimeId child);
    // Windows Forms' z-order index, counted from the top (index 0 is the
    // last of children()); the names say so (audit A11). An index past the
    // last puts the child at the bottom. Moving a child to where it is
    // changes nothing; returns false for a child this control does not hold.
    bool set_child_index_from_top(RuntimeId child, std::size_t index);
    [[nodiscard]] stxlib::Optional<std::size_t> child_index_from_top(
        RuntimeId child) const noexcept;
    void clear_children();

    [[nodiscard]] Rect requested_bounds() const noexcept { return requested_bounds_; }
    // Throws std::invalid_argument, changing nothing, unless the bounds are
    // finite with finite edges and a size from 0 to
    // practical_unbounded_extent; the size is then held between
    // minimum_size and maximum_size.
    void set_requested_bounds(Rect bounds);
    void set_bounds(Rect values,
                    BoundsSpecified specified = BoundsSpecified::all);
    [[nodiscard]] double left() const noexcept { return requested_bounds_.x; }
    [[nodiscard]] double top() const noexcept { return requested_bounds_.y; }
    [[nodiscard]] double width() const noexcept { return requested_bounds_.width; }
    [[nodiscard]] double height() const noexcept { return requested_bounds_.height; }
    [[nodiscard]] double right() const noexcept {
        return requested_bounds_.x + requested_bounds_.width;
    }
    [[nodiscard]] double bottom() const noexcept {
        return requested_bounds_.y + requested_bounds_.height;
    }
    [[nodiscard]] Rect arranged_bounds() const;
    [[nodiscard]] Rect committed_arranged_bounds() const noexcept { return arranged_bounds_; }
    // The slot a parent's arrange just assigned, before the window commits
    // it; the committed bounds when none is pending. A scrolling parent
    // offsets this, never the committed bounds, which already carry its
    // previous offset.
    [[nodiscard]] Rect pending_layout_bounds() const noexcept {
        return detail::tracker::granted_by_tree(*this).layout_slot.value_or(arranged_bounds_);
    }
    [[nodiscard]] Rect client_rectangle() const noexcept {
        return {0.0, 0.0, arranged_bounds_.width, arranged_bounds_.height};
    }
    [[nodiscard]] virtual Rect display_rectangle() const noexcept {
        return client_rectangle();
    }
    // This control's bounds in its window's coordinates: its arranged
    // bounds mapped through its parent's window frame, so under a contain
    // or cover above it the rectangle it is seen in.
    [[nodiscard]] Rect absolute_bounds() const;
    // The map from this control's local coordinates into its window's
    // (stage VA, the in-tree scale frame): its position, at the product of
    // every contain or cover scale the window carries out above it (scale 1
    // in a subtree nothing contains). point_to_window, point_from_window,
    // rectangle_to_window and rectangle_from_window map through it, and so
    // do the pointer's location and the text input caret; a local length
    // is window_frame().scale window units long.
    [[nodiscard]] ScaleFrame window_frame() const;
    // The frame the window applies to this control's children as the
    // viewport owner carrying out a contain or cover: their
    // coordinates into this control's. The identity otherwise. Set by the
    // window's viewport check after each layout flush.
    [[nodiscard]] ScaleFrame content_frame() const noexcept;
    [[nodiscard]] Point point_to_window(Point local) const;
    [[nodiscard]] Point point_from_window(Point window_point) const;
    [[nodiscard]] Rect rectangle_to_window(Rect local) const;
    [[nodiscard]] Rect rectangle_from_window(Rect window_rectangle) const;
    // The same maps for a hit test or a placement read on a path that must
    // not throw: none when this control is disposed (nothing hits a disposed
    // control). A call from a thread other than the window's is a defect and
    // fails fast at its check, as does a layout flush that throws.
    [[nodiscard]] stxlib::Optional<ScaleFrame> hit_frame() const noexcept;
    [[nodiscard]] stxlib::Optional<Rect> hit_absolute_bounds() const noexcept;
    [[nodiscard]] stxlib::Optional<Point> hit_point_from_window(Point window_point) const noexcept;
    [[nodiscard]] stxlib::Optional<Rect> hit_rectangle_from_window(Rect window_rectangle) const noexcept;
    [[nodiscard]] bool contains(const Control& candidate) const noexcept;
    [[nodiscard]] Ptr get_child_at_point(
        Point client_point,
        GetChildAtPointSkip skip = GetChildAtPointSkip::none) const;
    [[nodiscard]] Ptr get_next_control(const Ptr& control, bool forward) const;
    void bring_to_front();
    void send_to_back();
    // Borrowed back links: checked in the sanitizer tree, plain pointers
    // otherwise. A detach (or this control's death) ends the copies lent.
    // Both are read through the control's segment link (its tracker record):
    // the surface root is the segment's owner, the window the window that
    // presents it.
    [[nodiscard]] BorrowedPointer<Window> attached_window() const noexcept;
    // The surface root whose segment holds this control (null while detached).
    // Inside a sub-surface attached_window() is null and this is not. Its
    // scale() is the device scale the control paints at (1 while detached).
    [[nodiscard]] BorrowedPointer<SurfaceRoot> attached_surface_root() const noexcept;
    // Resolves the authored font against the attached window's presentation
    // text scale. Custom controls should use this for both measurement and
    // painting so text, wrapping, hit geometry, and carets remain coherent.
    // It also admits the font's families for where the control is
    // (admit_font, gui_forms/typography/app_fonts/app_fonts.hpp): an
    // application font family draws in a composite (the control carries a
    // look: look_rules()) and in a sub-surface (a root that presents no
    // Window), and is dropped everywhere else.
    [[nodiscard]] double effective_text_scale() const noexcept;
    // The text scale of one class (gui-study item 29): the surface's text
    // scale times the user's factor for `text_class`. The plain
    // effective_text_scale is the body class's. Each call records the class
    // as read (reads_text_class), so a change of its factor alone measures
    // this control again.
    [[nodiscard]] double effective_text_scale(TextClass text_class) const noexcept;
    // The user's factor for the theme's minimum control sizes
    // (TextClass::minimum_size), recorded as read. It multiplies scaled
    // lengths only, never a physical one (`dpx`, device_pixel_size).
    [[nodiscard]] double effective_minimum_size_scale() const noexcept;
    // Whether this control has read `text_class`'s scale since it was made:
    // a font of the class (effective_font, text_font), a role's em
    // (text_role_em) or the class's scale. A control that never read a class
    // is not measured again when only that class's factor changes.
    [[nodiscard]] bool reads_text_class(TextClass text_class) const noexcept;
    // `authored` scaled for where the control is. Its class is the theme's
    // typography token it is (the caption token a caption, the heading and
    // title tokens a title, the monospace token monospace), else body.
    [[nodiscard]] FontSpec effective_font(FontSpec authored) const noexcept;
    // The control's primary text font (T4 fonts, owner ruling of
    // 2026-11-04), scaled as effective_font: `own`, the font the control
    // holds, with its theme's font fields over it (Theme::resolve_font),
    // unless code set the font (set_font_from_code), since inline code wins.
    // Controls take it for the text a theme styles, for measurement and
    // painting alike; their fixed secondary fonts take effective_font. The
    // theme's fields are the control's kept row in its root's style rows,
    // so a call costs a row lookup.
    [[nodiscard]] FontSpec text_font(FontSpec own) const noexcept;
    // The primary text font before the text scale, with where each field
    // came from.
    [[nodiscard]] ResolvedFont resolved_text_font(FontSpec own) const noexcept;
    // Whether the control's theme declares it clear (Theme::declares_clarity,
    // owner decision 2026-11-04): a clear control reports no opaque cover
    // (report_opaque_cover), so that a surface's backdrop is drawn beneath
    // it. Read from the control's kept row, as text_font is.
    [[nodiscard]] bool declares_clarity() const noexcept;
    // Resolves an already-effective FontSpec (normally from effective_font)
    // through the attached terminal provider without applying text scale a
    // second time.
    [[nodiscard]] ResolvedTextLayout resolve_text_layout_utf8(
        std::string_view utf8, FontSpec effective) const;
    // The extent resolve_text_layout_utf8 reports, without the layout (D2):
    // for measuring, as a wrap probe does.
    [[nodiscard]] TextExtent measure_text_extent_utf8(
        std::string_view utf8, FontSpec effective) const;
    // The attached window's line-break opportunities
    // (Window::fill_line_break_opportunities_utf8), or the estimate while
    // detached.
    [[nodiscard]] TextResolutionStatus fill_line_break_opportunities_utf8(
        std::string_view utf8, std::span<LineBreakOpportunity> opportunities) const;
    [[nodiscard]] double snap_text_baseline(double logical_baseline) const noexcept;
    // The theme the control is drawn in: the nearest override on the
    // control or an ancestor, else its window's application theme, else the
    // default theme; but GUI.Forms' own theme where that theme has no
    // variant for the window's color scheme (T4 theme variants).
    [[nodiscard]] const Theme& effective_theme() const noexcept;
    // Whether the control is drawn in GUI.Forms' own theme in place of the
    // theme it was given (effective_theme): its back_color, fore_color,
    // authored surface material and parts' authored colors are then not
    // applied, since they were chosen against the other theme. They apply
    // again when that theme is shown.
    [[nodiscard]] bool application_colours_suspended() const noexcept;
    // The colors of the application color role `name` (a role the theme
    // package declares with `color-roles`, such as `syntax-keyword`) for
    // this control's window (window_media_facts; light, unforced while
    // detached): from effective_theme, else, where that is GUI.Forms' own
    // in place of the chosen theme, from the chosen theme. None where
    // neither declares the role. Code draws program-meant colors through
    // this rather than hard-coding them (T4 theme variants).
    [[nodiscard]] stxlib::Optional<ThemeRoleColours> theme_role_colours(std::string_view name) const noexcept;
    // Whether back_color or fore_color has been set on this control, which
    // writes the warning W404 `inline_colour` once for each (T4 theme
    // variants, stage A: color belongs in the theme).
    [[nodiscard]] bool back_color_warned() const noexcept { return back_color_warned_; }
    [[nodiscard]] bool fore_color_warned() const noexcept { return fore_color_warned_; }
    // The attached window's key map (Window::key_map), or the PC
    // convention's while detached. A control asks it whether a key event is
    // a named keyboard command instead of naming the keys itself.
    [[nodiscard]] const KeyMap& effective_key_map() const noexcept;
    // The locale the control formats dates and numbers with (exhibit gap
    // E11): its window's application locale (ApplicationResources::locale),
    // or the portable default while detached. The reference stays valid
    // while the control is attached and the locale unchanged; a control
    // keeping something derived from it keys it by
    // effective_locale_generation() (0 while detached).
    [[nodiscard]] const HostLocale& effective_locale() const noexcept;
    [[nodiscard]] std::uint64_t effective_locale_generation() const noexcept;
    [[nodiscard]] std::shared_ptr<const Theme> theme_override() const noexcept {
        return theme_override_;
    }
    // Setting or clearing the override changes the theme in effect for the
    // subtree: each inline style there defining custom properties is
    // compiled against the new theme first, and where one does not compile
    // the change is refused, invalid_argument, with nothing changed (P12b).
    // A user theme (ThemeRuleSet::user) is invalid_argument too.
    void set_theme_override(std::shared_ptr<const Theme> theme);
    void clear_theme_override();
    [[nodiscard]] const std::optional<SurfaceMaterial>&
    authored_surface_material() const noexcept {
        return authored_surface_material_;
    }
    void set_authored_surface_material(SurfaceMaterial material);
    void clear_authored_surface_material();
    // The background and foreground colors the application authored for
    // this control (WinForms' BackColor and ForeColor), or none: the theme's
    // colors stand. They are the T4-1 authored colors of the control's
    // parts (PartPaint::authored_background and authored_foreground), with
    // the same rules: a part's own authored color, the most specific,
    // stands over them; the theme's important declarations stand over them;
    // forced high contrast drops them; and a disabled part keeps the
    // theme's disabled colors, so disabled text stays grayed.
    // - The background paints the control's bounds before its content, as
    //   WinForms' OnPaintBackground does, and fills the control's grounds
    //   (faces, wells, plates) flat, keeping their borders.
    // - The foreground draws the control's text, marks and rules.
    // They reach what a control paints through paint_part; a control that
    // draws its own text or surfaces directly reads ambient_back_color and
    // ambient_fore_color.
    // Ambient inheritance, as WinForms: a control without its own color
    // takes its nearest ancestor's (ambient_back_color, ambient_fore_color),
    // so a color set on a container flows to every descendant that sets
    // none. An inherited background is not painted again over the bounds
    // (the ancestor already painted it) and does not fill a well: an
    // editor's or a list's well keeps the theme's window color, as WinForms'
    // text and list boxes keep SystemColors.Window under a colored form.
    // A check box's box is a well too: it keeps the theme's color under an
    // inherited background, but the check box's own background fills it,
    // where WinForms' box stays white. Writing one (std::nullopt clears it)
    // repaints the control and its descendants.
    // This control's own color, else its nearest ancestor's, else none.
    [[nodiscard]] stxlib::Optional<Color> ambient_back_color() const noexcept;
    [[nodiscard]] stxlib::Optional<Color> ambient_fore_color() const noexcept;
    [[nodiscard]] std::span<const OwnerDecorationRecipe>
    owned_decorations() const& noexcept {
        return std::span<const OwnerDecorationRecipe>(owned_decorations_.data(), owned_decorations_.size());
    }
    std::span<const OwnerDecorationRecipe> owned_decorations() const&& = delete;
    void set_owned_decorations(const OwnerDecorationRecipe* decorations,
                               std::size_t decoration_count);
    void clear_owned_decorations();
    // The control border (active_border.hpp; the active border study's
    // phase 2): set, validated first (an invalid border throws
    // std::invalid_argument and changes nothing), or cleared with
    // none. It paints after the control's content and its owned
    // decorations, and its reach (active_border_reach) widens the visual
    // outsets. A change repaints the control; a moving border repaints on
    // a paint-gated timer (ADR-016) only while its pose moves, and its
    // motion restarts lit whenever the timer starts. UI thread.
    void set_active_border(stxlib::Optional<ActiveBorder> border);
    // A plain border is refused: pass stxlib::Optional<ActiveBorder>::of(border).
    void set_active_border(ActiveBorder border) = delete;
    [[nodiscard]] stxlib::Optional<ActiveBorder> active_border() const;
    // The pose the border last painted with (resolve_active_border), empty
    // before its first paint or with no border; and whether its timer runs.
    [[nodiscard]] stxlib::Optional<ActiveBorderPose> active_border_pose() const noexcept;
    [[nodiscard]] bool active_border_animating() const noexcept;
    [[nodiscard]] ControlVisualStatus visual_status() const noexcept {
        return visual_status_;
    }
    void set_visual_status(ControlVisualStatus status);
    // Specimen states (theme palettes and tests only; owner request
    // 2026-11-11): shows `shown` among the control's published states
    // (base_anatomy_states, so anatomy_states and the parts' states, and
    // visual_context) on top of what its input, focus and values give it,
    // so that a palette can draw a control hot, pressed or focused without
    // sending input. Nothing else changes: no event is raised; focus,
    // pointer capture, values and semantics stay as they are; and real
    // input still adds its own states. A shown disabled replaces enabled,
    // and a shown focus_visible adds focused. Every standard state in
    // `shown` must be one anatomy().states declares and every custom index
    // one anatomy().custom_states declares; otherwise std::invalid_argument
    // naming the first other, changing nothing. An empty set ends the
    // presentation. Repaints the control. UI thread.
    //
    // A palette reaches value states (checked, selected, read_only,
    // invalid, disabled) through the control's real values instead:
    // show_specimen_state (gui_forms/capture/specimen_states) chooses the
    // route per state. A control whose paint reads its own flags rather
    // than its published states draws a shown state as its rest state.
    void set_specimen_states(AnatomyStateSet shown);
    [[nodiscard]] AnatomyStateSet specimen_states() const noexcept { return specimen_states_; }
    [[nodiscard]] ControlVisualContext visual_context(VisualInteraction interaction = {}) const noexcept;
    [[nodiscard]] bool invoke_required() const noexcept;
    [[nodiscard]] DispatchOperation begin_invoke(std::function<void()> callback);
    // Executes inline on the owning UI thread. A worker caller blocks without
    // pumping until the installed host drains the callback, then receives the
    // original exception or DispatchCancelledError.
    void invoke(std::function<void()> callback);
    [[nodiscard]] Point auto_scroll_offset() const noexcept {
        return auto_scroll_offset_;
    }
    void set_auto_scroll_offset(Point offset);
    [[nodiscard]] Event<bool>& auto_size_changed() noexcept {
        return auto_size_changed_;
    }
    [[nodiscard]] virtual Size get_preferred_size(Size proposed);
    // The parts this control takes presses on outside what it draws, for the
    // hit-area diagnostic (collect_hit_areas). A control with hit slop reports
    // its own, with the function its hit test uses; by default none.
    virtual void append_hit_areas(std::vector<HitArea>& areas) const;

    // Per-control layout transactions are independent from Window update
    // scopes. Nested suspension preserves committed geometry; the final
    // ResumeLayout(true) performs at most one bounded retained flush.
    void suspend_layout();
    void resume_layout(bool perform_layout = true);
    void perform_layout();
    // Settles the surface root's pending touches first (see dirty()).
    [[nodiscard]] LayoutTransactionState layout_transaction_state() const;

    // Layout collapse is assigned only by a retained parent layout. It does
    // not mutate authored visibility, but it removes the subtree from the
    // effective visual/input/semantic surface until the parent reveals it.
    [[nodiscard]] bool layout_collapsed() const noexcept {
        return detail::tracker::granted_by_tree(*this).layout_collapsed;
    }
    [[nodiscard]] Event<bool>& causes_validation_changed() noexcept {
        return causes_validation_changed_;
    }
    [[nodiscard]] Event<ControlValidationEvent&>& validating() noexcept {
        return validating_;
    }
    [[nodiscard]] Event<>& validated() noexcept { return validated_; }
    // hit_test_transparent: a transparent hit target remains paintable and
    // queryable, but ordinary
    // pointer routing passes through it. GetChildAtPoint can include it or skip
    // it explicitly, matching the purpose of GetChildAtPointSkip::Transparent
    // without importing a platform window-style bit into the core.
    [[nodiscard]] ControlStyles styles() const noexcept { return styles_; }
    [[nodiscard]] bool has_style(ControlStyles style) const noexcept {
        return (styles_ & style) == style;
    }
    void set_style(ControlStyles style, bool enabled);
    // tag, focusable, double_buffered (a view over the two buffering style
    // bits) and classes (style classes, T2 plan E4; valid_style_class_name)
    // are capabilities (control_capabilities.hpp).
    // Adds or removes one style class; false when the class was already there (or
    // absent). An invalid name throws std::invalid_argument.
    bool add_class(std::string_view name);
    bool remove_class(std::string_view name);
    [[nodiscard]] bool has_class(std::string_view name) const noexcept;
    // The control's inline style (T3, R2-10): declarations for the control,
    // then blocks for its own parts and states with its selector implied,
    // as `opacity: 0.9; border-radius: 6px !important; ::part(face):hover
    // { scale: 1.04 }`. The control owns it: it styles this control alone,
    // whatever its stable ID, and it survives theme replacement. In the
    // cascade (the owner's rule E1) an `!important` declaration wins
    // whichever side it is on, and where neither or both are important the
    // inline style wins; under forced high contrast only the inline
    // `!important` declarations that are not colors stand. A refused style
    // changes nothing: the control keeps its previous one, and the result
    // holds the diagnostics. Empty text clears the style. Its diagnostics
    // name the file `inline:<stable ID>`. A style defining custom
    // properties (`--accent: #c00; ::part(face) { fill: var(--accent) }`),
    // or reading one the theme defines, is compiled against the theme in
    // effect for the control (the default theme while it has none): where
    // its definitions win for a part, the theme's rules reading them read
    // the style's values, and where they do not, its own var()s read the
    // theme's. A change of that
    // theme compiles it again (ApplicationResources::set_theme,
    // set_theme_override, attachment).
    [[nodiscard]] InlineStyleResult set_inline_style(std::string_view text);
    // An inline style compiled at build time (gui_forms_add_inline_styles):
    // applied as set_inline_style(style.text) would apply it, with no theme
    // compiler at run time. A bake this engine cannot read is refused with
    // E991 and changes nothing. The style is kept by address and must
    // outlive the control: a generated one is static. A change of the theme
    // lowers its bake again.
    [[nodiscard]] InlineStyleResult set_inline_style(const CompiledInlineStyle& style);
    // The control's theme sheet (the ImGui-class demonstrator's I7): a whole
    // program theme's text, as theme_sheet_package(text, name) holds it,
    // compiled with the stock control anatomies into the window's
    // ApplicationResources and set as this control's theme override for
    // its subtree. Set while the control is attached to a window with
    // resources, it compiles at once; set while it is not, it compiles when
    // it is next attached, after the attachment is committed. It compiles
    // again on an attachment to another window's resources (the theme's
    // images belong to the resources it was compiled into). Every
    // compilation raises theme_sheet_compiled with its result, the
    // diagnostics included, whether it applied or was refused; a refused
    // sheet leaves the theme override as it was, and so does a sheet an
    // inline style of the subtree cannot compile against (reported as a
    // refusal with the code E000 `inline_style_refused`). Empty text
    // removes the sheet and the override it set. Returns true when the
    // sheet compiled and applied now; false when it was refused now or
    // waits for an attachment (theme_sheet_pending).
    bool set_theme_sheet(std::string_view text, std::string_view name = "sheet");
    // The sheet's text; empty without one. Valid until the sheet is set.
    [[nodiscard]] std::string_view theme_sheet() const noexcept;
    // Whether the sheet waits for an attachment to compile.
    [[nodiscard]] bool theme_sheet_pending() const noexcept;
    // Raised after each compilation of the sheet, on the control's thread.
    [[nodiscard]] Event<const ThemeCompileResult&>& theme_sheet_compiled();
    // Typed run-time styling (the ImGui-class demonstrator's I6): the
    // overrides' sheet (ThemeOverrides::sheet_text) set as the theme sheet,
    // named `overrides`, with set_theme_sheet's timing, reports and result.
    // Empty overrides remove the sheet.
    bool set_theme_overrides(const ThemeOverrides& overrides);
    // The inline style's text in force; empty without one. Valid until the
    // style is set, cleared or recompiled for a theme change (checked
    // builds fail fast on a later read).
    [[nodiscard]] BorrowedText inline_style() const noexcept;
    // Its compiled rules (CompiledThemeRules::compile_inline), or null
    // without one; the cascade reads them for this control alone.
    [[nodiscard]] const CompiledThemeRules* inline_style_rules() const noexcept;
    // The rules of the composite look this control is styled by, for the
    // theme in effect (CompiledThemeRules::compile_look), or null: a
    // composite control sets its definition's look on itself and on each
    // control its definition made (CompositeControl), not on slot content
    // or controls added later. The cascade consults it beside the theme in
    // effect, so the theme, a theme switch, a user theme and forced high
    // contrast reach the control as they reach any other, and the look's
    // rules stand over the theme's sheet rules only where they say
    // something. A look reading the theme's roles or custom properties is
    // compiled for each theme before resolution, at attachment and when a
    // theme is applied, once for all the controls it styles
    // (detail::CompositeLook); this reads that compilation and compiles
    // nothing. The rules are borrowed until a theme is applied.
    [[nodiscard]] const CompiledThemeRules* look_rules() const noexcept;
    // Sets or (null) clears that look (CompositeControl) and invalidates
    // the control's paint and text font. Shared: a control taken out of
    // its composite keeps the look, and the definition it belongs to,
    // alive.
    void set_composite_look(std::shared_ptr<detail::CompositeLook> look);
    [[nodiscard]] bool has_composite_look() const noexcept { return composite_look_ != nullptr; }
    // Whether this control or one of its ancestors is marked ceremonial
    // (the ceremonial capability: T2 GIVEN B3-1; design language §10, an
    // installer's or a first run's world).
    [[nodiscard]] bool on_ceremonial_surface() const noexcept;
    // A stock assignment clears the image override. Null images select fallback.
    void set_custom_cursor(CursorImagesPtr images, CursorKind fallback = CursorKind::arrow);
    [[nodiscard]] CursorImagesPtr effective_cursor_images() const noexcept;
    // tool_tip_text, the control's plain tooltip: text,
    // never markup,
    // that its window's tooltip presenter shows as tool_tip_presentation()
    // says, when the window's and the program's switches allow. Empty, the
    // default, never shows. The text also reaches the control's semantic
    // node (SemanticNode::tool_tip). Throws std::invalid_argument for text
    // that is not valid UTF-8, changing nothing. Raises tool_tip_text_changed
    // when the text changes. Bindable as "tool_tip_text".
    [[nodiscard]] Event<const std::string&>& tool_tip_text_changed() noexcept {
        return tool_tip_text_changed_;
    }
    [[nodiscard]] ToolTipPresentation tool_tip_presentation() const noexcept {
        return tool_tip_presentation_;
    }
    // Whether this control's semantic virtual children may carry tooltips
    // of authored parts (SemanticNode::tool_tip), as a strip's items and a
    // tab control's headers do. The tooltip presenter looks for a part's
    // tooltip only in such a control; a list of data items never sets it,
    // with one exception: DataGridView sets it for its error glyphs, which
    // are the grid's interface, not data, and tooltip their error text, and
    // for its cells and column headers while show_cell_tool_tips is on.
    [[nodiscard]] bool publishes_item_tool_tips() const noexcept {
        return publishes_item_tool_tips_;
    }
    // The command target this control offers its window's command routing
    // chain while focus is on it or inside it (the focused route, owner
    // decision DK-29; see gui_forms/commands/command_route). The control
    // shares ownership, so a docking workspace may also name the same target
    // as an active panel's or document's. None by default.
    [[nodiscard]] const std::shared_ptr<CommandTarget>& command_target() const noexcept {
        return command_target_;
    }
    void set_command_target(std::shared_ptr<CommandTarget> target) noexcept {
        command_target_ = std::move(target);
    }
    // The cursor shown over the control: its `cursor`, else its nearest
    // ancestor's. A control whose regions want different cursors (a
    // resize edge, an axis, a handle) writes `cursor` as the pointer moves
    // between them, from on_mouse_move, and puts it back on leave, as
    // DataGridView does at its column edges.
    [[nodiscard]] CursorKind effective_cursor() const noexcept;
    [[nodiscard]] bool effectively_visible() const noexcept;
    [[nodiscard]] bool effectively_enabled() const noexcept;
    [[nodiscard]] bool eligible_for_input() const noexcept;
    // Pointer capture. A primary press captures the pointer to the control
    // it lands on, unless that control is focusable and refuses focus; the
    // primary release ends the capture. Other buttons do not capture. A
    // control calls set_pointer_capture(true) only to capture outside a
    // primary press (a secondary-button drag), and false to end a capture
    // early.
    void set_pointer_capture(bool captured);
    [[nodiscard]] bool has_pointer_capture() const noexcept;
    // Relative pointer mode (gui_forms/events/relative_pointer): asks this
    // control's window for the pointer's motion as deltas, every sample
    // (relative_pointer), until the mode ends (relative_pointer_ended).
    // SurfaceRoot::begin_relative_pointer gives the rules; a detached
    // control is refused with RelativePointerResult::detached. Release ends
    // this control's mode only (false when it has none). warp_pointer moves
    // the pointer to `position` in this control's coordinates where the host
    // can (false where it cannot, or while this control has no mode).
    RelativePointerGrant request_relative_pointer(RelativePointerRequest request = {});
    bool release_relative_pointer();
    [[nodiscard]] bool has_relative_pointer() const noexcept;
    bool warp_pointer(Point position);

    // An attached control's flags are read after its surface root settles
    // the touches made since the last read (SurfaceRoot::settle_dirty): an
    // ancestor's flags are set by its descendants' touches at the settle.
    [[nodiscard]] Dirty dirty() const;
    [[nodiscard]] Dirty subtree_dirty() const;
    // This control's slot in its surface root's segment, for
    // inspection (SurfaceRoot::segment); unassigned while detached.
    [[nodiscard]] detail::tracker::Slot surface_slot() const noexcept { return detail::tracker::link_of(*this).slot; }
    // The plane this control draws on (control by default). A window draws
    // one whole plane after another (backplane, control, overlay), each
    // control in its own plane's pass. A child does not take its parent's
    // plane: a child of an overlay-plane control must set the overlay plane
    // itself, or it draws beneath its parent.
    [[nodiscard]] PaintPlane paint_plane() const noexcept { return detail::tracker::own_facts(*this).paint_plane; }
    void set_paint_plane(PaintPlane plane);
    [[nodiscard]] stxlib::Optional<DisplayChunkInfo> display_chunk_info() const noexcept;
    // The control's content effect (capability review decision 1, owner
    // 2026-11-16): PaintGroupEffect's color stages, blur and masks applied
    // to what this control and its descendants paint, as one image. The
    // window draws the control's display chunk and its descendants' chunks
    // in its paint plane inside one paint group carrying the effect, over
    // the control's visual bounds and child viewport, and grows every
    // damage of the control and its descendants by the effect's reach
    // (paint_group_effect_reach), so that the blur's spread repaints. An
    // effect set here wins over the theme's (`filter` and `mask-*` on a
    // control rule). Null for none. Throws std::invalid_argument, changing
    // nothing, for an effect valid_paint_group_effect refuses. Shared
    // read-only: the window's recordings keep it alive. Under forced high
    // contrast the window paints it without its color stages
    // (SurfaceRoot::painted_content_effect).
    void set_content_effect(std::shared_ptr<const PaintGroupEffect> effect);
    [[nodiscard]] const std::shared_ptr<const PaintGroupEffect>& content_effect() const& noexcept {
        return content_effect_;
    }
    const std::shared_ptr<const PaintGroupEffect>& content_effect() const&& = delete;
    // The effect the window draws: the one set, else the theme's.
    [[nodiscard]] const std::shared_ptr<const PaintGroupEffect>& shown_content_effect() const& noexcept {
        return content_effect_ ? content_effect_ : theme_content_effect_;
    }
    const std::shared_ptr<const PaintGroupEffect>& shown_content_effect() const&& = delete;
    void invalidate(Dirty dirty);
    // invalidate for a path that must not throw: a disposed control has
    // nothing to redraw, so this does nothing then. A call from a thread
    // other than the window's is a defect and fails fast at its check.
    void invalidate_if_alive(Dirty dirty) noexcept;
    // Marks only a local client rectangle for repaint. The retained display
    // chunk remains the authoritative complete presentation, while host
    // damage and replay stay clipped to this bounded region.
    void invalidate(Rect local_damage);
    // Declares that what this control painted inside `area` (client
    // coordinates) has moved by `offset` logical units, as a pan of its
    // content does. The window then moves those pixels with a scroll copy
    // (SurfaceRoot::request_content_scroll) and repaints only the band the
    // move exposed and what is drawn over the area (this control's
    // children, later siblings, overlays); the control's display chunk is
    // recorded again. The caller's promise: the next paint draws, inside
    // the area and outside the exposed band, exactly the pixels it drew
    // before, moved by `offset`; paint that stays in place (a marker at a
    // fixed spot) is the caller's to invalidate where it is and where the
    // copy moved it. Returns false and invalidates the area instead when
    // the window cannot copy: copies are off, the visible area or the
    // offset is not whole device pixels, the offset is not smaller than the
    // area, the control or an ancestor is hidden, or its last paint did not
    // report an opaque cover of the visible area (report_opaque_cover).
    // Not during a paint.
    bool scroll_content(Rect area, Point offset);
    void invalidate_subtree(Dirty dirty);
    void invalidate_declared(Dirty declared_effects);
    // A redraw of this control and everything in it (property-capabilities
    // study, decision 10): folds every content region of the subtree at
    // once (fold_content_regions), drawing nothing for their pending items,
    // then marks the subtree with `kinds` and the folded kinds. Use it
    // where the whole control moves or changes look (a scroll, a theme).
    void redraw_all(Dirty kinds);

    void begin_init();
    void end_init();
    [[nodiscard]] bool initializing() const noexcept { return initialization_depth_ != 0; }
    [[nodiscard]] std::uint64_t initialization_depth() const noexcept {
        return initialization_depth_;
    }
    [[nodiscard]] Event<Dirty, bool>& initialization_completed() noexcept {
        return initialization_completed_;
    }
    [[nodiscard]] Event<const PointerEvent&>& pointer_observed() noexcept {
        return pointer_observed_;
    }
    // Reports this control's participation in the preview route before the
    // eventual target callback. Compound/application roots use it for bounded
    // click-away state transitions without replacing Window hit testing.
    [[nodiscard]] Event<const PointerEvent&>& pointer_preview_observed() noexcept {
        return pointer_preview_observed_;
    }
    // The WinForms mouse events (owner's mouse-event rule, 2026-11-08). The
    // window raises them on the UI thread in WinForms' order: MouseDown,
    // then on the release over the control the same button pressed Click
    // and MouseClick (or, for a press the host counted as the second of a
    // double-click on a control with ControlStyles::standard_double_click,
    // DoubleClick and MouseDoubleClick), then MouseUp. Both need
    // ControlStyles::standard_click, as in WinForms; a primary Click is
    // followed by on_activate.
    // MouseEnter, MouseHover (once per entry, after the pointer rests within
    // the hover rectangle for the hover time) and MouseLeave follow the
    // pointer; MouseCaptureChanged is raised on the control losing the
    // capture. The events are kept in a record made by the first accessor
    // called, so a control nobody listens to stores none.
    [[nodiscard]] Event<const MouseEventArgs&>& mouse_down() { return mouse_events().mouse_down; }
    [[nodiscard]] Event<const MouseEventArgs&>& mouse_up() { return mouse_events().mouse_up; }
    [[nodiscard]] Event<const MouseEventArgs&>& mouse_move() { return mouse_events().mouse_move; }
    [[nodiscard]] Event<const MouseEventArgs&>& mouse_wheel() { return mouse_events().mouse_wheel; }
    [[nodiscard]] Event<>& mouse_enter() { return mouse_events().mouse_enter; }
    [[nodiscard]] Event<>& mouse_hover() { return mouse_events().mouse_hover; }
    [[nodiscard]] Event<>& mouse_leave() { return mouse_events().mouse_leave; }
    [[nodiscard]] Event<>& mouse_capture_changed() { return mouse_events().mouse_capture_changed; }
    [[nodiscard]] Event<>& click() { return mouse_events().click; }
    [[nodiscard]] Event<const MouseEventArgs&>& mouse_click() { return mouse_events().mouse_click; }
    [[nodiscard]] Event<>& double_click() { return mouse_events().double_click; }
    [[nodiscard]] Event<const MouseEventArgs&>& mouse_double_click() {
        return mouse_events().mouse_double_click;
    }
    [[nodiscard]] Event<ContextMenuRequest&>& context_menu_requested() {
        return mouse_events().context_menu_requested;
    }
    [[nodiscard]] Event<bool>& focus_observed() noexcept {
        return focus_observed_;
    }
    [[nodiscard]] Event<Rect>& arranged_bounds_changed() noexcept {
        return arranged_bounds_changed_;
    }
    [[nodiscard]] Event<HelpRequestEvent&>& help_requested() noexcept {
        return help_requested_;
    }
    // The Windows Forms key events (key_events.hpp gives their order):
    // PreviewKeyDown and KeyDown/KeyUp on the focused control for each key,
    // KeyPress for the committed text a key produces. A handler that sets
    // handled ends the key's route; is_input_key keeps a key from dialog
    // processing; suppress_key_press drops the key's text. Kept, like the
    // mouse events, in a record made by the first accessor called.
    [[nodiscard]] Event<PreviewKeyDownEventArgs&>& preview_key_down() { return key_events().preview_key_down; }
    [[nodiscard]] Event<KeyEventArgs&>& key_down() { return key_events().key_down; }
    [[nodiscard]] Event<KeyPressEventArgs&>& key_press() { return key_events().key_press; }
    [[nodiscard]] Event<KeyEventArgs&>& key_up() { return key_events().key_up; }
    // The relative pointer events (request_relative_pointer): one
    // relative_pointer per host sample while this control holds the mode,
    // then relative_pointer_ended once. Kept in a record made by the first
    // accessor called.
    [[nodiscard]] Event<RelativePointerEventArgs&>& relative_pointer() {
        return relative_pointer_events().relative_pointer;
    }
    [[nodiscard]] Event<const RelativePointerEnded&>& relative_pointer_ended() {
        return relative_pointer_events().relative_pointer_ended;
    }
    // The touchpad gestures (gesture_events.hpp: pinch to magnify, rotate,
    // smart magnify, swipe), raised by on_gesture's base. Kept with the
    // mouse events, in their record.
    // Reaching the event to subscribe is the opt-in: it sets gesture input
    // (below), so the window asks its host for gestures and a touch pinch
    // arrives as magnify with its turn, not as Ctrl+wheel lines.
    [[nodiscard]] Event<const GestureEventArgs&>& gesture() {
        set_gesture_input(true);
        return mouse_events().gesture;
    }
    // Whether this control handles touchpad gestures: a control that
    // overrides on_gesture or subscribes to gesture() sets it, so that its
    // window asks its host for them (SurfaceRoot::gesture_input_requested;
    // on Windows that engages DirectManipulation, which a window without a
    // gesture handler never does).
    void set_gesture_input(bool requested) noexcept;
    [[nodiscard]] bool gesture_input() const noexcept { return gesture_input_; }
    // What a touch-screen finger landing on this control may become
    // (TouchAction, input_events.hpp): automatic (the default) inherits
    // what the ancestors allow; any other value is this control's
    // declaration, which the window intersects with the rest of the path
    // when the first contact goes down. A change applies from the next
    // contact; one already down keeps what was settled for it.
    void set_touch_action(TouchAction action) noexcept { touch_action_ = action; }
    [[nodiscard]] TouchAction touch_action() const noexcept { return touch_action_; }
    // This control's part of the settle for a contact at `window_position`
    // (TouchDeclaration): by default touch_action() and no pan of its own.
    // A scrolling control adds the axes it scrolls and its position on
    // them; a control whose default depends on its state (a track bar's
    // orientation) answers it here while touch_action() is automatic. Read
    // once per contact, at its settle, and by a fling at each step.
    [[nodiscard]] virtual TouchDeclaration touch_declaration(Point window_position) const;
    [[nodiscard]] ControlBindingsCollection& data_bindings();
    [[nodiscard]] const ControlBindingsCollection& data_bindings() const;
    // Keeps `link`, a form binding's link of one of this control's
    // properties to its source (form_binding.hpp), for the control's life:
    // destroying the control ends it (owner ruling FD-6 R4). A null link is
    // std::invalid_argument. UI thread.
    void adopt_property_link(std::unique_ptr<PropertyLink> link);
    // Control's own table (its capabilities' entries); a derived type joins
    // it first (join_property_tables) and returns the joined table.
    static constexpr std::size_t control_property_count = 46U;
    [[nodiscard]] static const std::array<PropertyEntry, control_property_count>& control_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;
    // The properties below are the instance registry's
    // (define_bindable_property) and the type's table's (Component::
    // property_table) together; a registration replaces a table entry of the
    // same name.
    [[nodiscard]] bool has_bindable_property(std::string_view name) const;
    // Whether the instance registry holds `canonical_name` (a registered,
    // snake_case name), which then replaces the table entry of that name.
    // The form schema asks it once per type (audit S7).
    [[nodiscard]] bool registry_holds_property(const std::string& canonical_name) const {
        const bool held = bindable_properties_.find(canonical_name) != bindable_properties_.end();
        return held;
    }
    [[nodiscard]] std::vector<std::string> bindable_property_names() const;
    [[nodiscard]] std::optional<PropertyDescriptor> property_descriptor(
        std::string_view name) const;
    [[nodiscard]] std::vector<PropertyDescriptor> property_descriptors() const;
    [[nodiscard]] std::optional<BindingValue> property_value(
        std::string_view name) const;
    void set_property_value(std::string_view name, BindingValue value);
    [[nodiscard]] SubscriptionToken subscribe_property_changed(
        std::string_view name, Component& owner, std::function<void()> changed);
    // Returns false only when the named property does not exist or has no
    // declared reset path. A supported reset may be a no-op when already at
    // its default, matching deterministic ShouldSerialize behavior.
    bool reset_property(std::string_view name);
    [[nodiscard]] bool should_serialize_property(std::string_view name) const;
    [[nodiscard]] PropertyValueOrigin property_value_origin(
        std::string_view name) const;

    // The properties this type provides to its direct children (attached
    // properties: study sections 10 and 15.4), stored here per child.
    // Empty by default; a container returns its constant child table
    // (join_property_tables puts a base's entries first).
    [[nodiscard]] virtual std::span<const ChildPropertyEntry> child_property_table() const noexcept;
    // The table's descriptors, in table order.
    [[nodiscard]] std::vector<PropertyDescriptor> child_property_descriptors() const;
    // `child`'s value of the child property `name` (registered or kebab-case
    // spelling); nullopt when this type provides no such property. Throws
    // std::invalid_argument when `child` is not a live direct child.
    [[nodiscard]] std::optional<BindingValue> child_property_value(const Control& child,
                                                                   std::string_view name) const;
    // Writes `child`'s value, converted to the property's kind. Throws
    // std::invalid_argument for an unknown name, a value that does not
    // convert or that the property refuses, or a `child` that is not a live
    // direct child; nothing changes then.
    void set_child_property_value(const Control& child, std::string_view name, const BindingValue& value);
    // Restores `child`'s default; false when this type provides no such
    // property or it has no default.
    bool reset_child_property(const Control& child, std::string_view name);
    [[nodiscard]] bool should_serialize_child_property(const Control& child, std::string_view name) const;

    [[nodiscard]] virtual Size measure(Size available);
    // Places this control and, by default, its docked and anchored
    // children. The window's layout pass calls it; a program may call it on
    // a detached control, or on an attached one outside a pass. While the
    // pass arranges one control, arranging any other control of that window
    // (a custom layout calling a child's arrange) is refused: Control::arrange
    // and arrange_self then change nothing, and the window records
    // LayoutDiagnosticCode::arrange_outside_slot and counts it in
    // MetricsSnapshot::layout_arrange_refusals. A custom layout arranges
    // only itself (arrange_self) and publishes each child's slot with
    // set_child_layout; the pass then arranges the child in that slot.
    virtual void arrange(Rect final_bounds);
    // The measure entry layout solvers call. It answers from this
    // control's measure cache when an entry was stored under exactly this
    // constraint since the control last became measure-dirty, and otherwise
    // calls measure_intrinsic once and stores the answer. The cache holds
    // four entries: one min-content width, one max-content width, and the
    // two most recent other queries. A result with a negative or non-finite
    // dimension is clamped to zero and counted. Throws std::invalid_argument,
    // with the cache unchanged, when valid_layout_constraint rejects the
    // constraint. An attached control is measured on its window's UI
    // thread only. The window's own measure pass calls this too, so a
    // container's later query under the same constraint is a hit.
    [[nodiscard]] Size measure_for_layout(const LayoutConstraint& constraint);
    // The baselines a layout container aligns this control by (stage L,
    // PLAN.md section 12.3): its first and last line boxes' baselines, as
    // offsets from the top of its border box when laid out at `width` (and
    // at the height it measures at that width). None means it has no line
    // box; the container then synthesizes one from the border box, as CSS
    // does. The defaults answer none. Every stock control that shows text
    // answers from the text it paints (Label, TextBlock, the buttons, check
    // boxes and radio buttons, LinkLabel, the text fields, the up-down
    // controls, DateTimePicker, ComboBox and ListBox), and FlexPanel,
    // GridPanel and BlockPanel answer their first baseline-bearing item's,
    // offset by its place, as CSS defines for flex, grid and block
    // containers (layout study, stage A). Flex and grid alignment use the
    // first baseline; an inline item in BlockPanel uses inline_baseline.
    [[nodiscard]] virtual stxlib::Optional<double> first_baseline(double width);
    [[nodiscard]] virtual stxlib::Optional<double> last_baseline(double width);
    // The display a BlockPanel item style may give this control as an
    // atomic inline box, and so the baseline it sits on a line by: by
    // default DisplayKind::inline_block, which sits by its last baseline;
    // FlexPanel answers inline_flex and GridPanel inline_grid, which sit by
    // their first, as CSS's inline-flex and inline-grid do. In GUI.Forms the
    // element chooses the container, so `display: inline-flex` is a
    // FlexPanel laid out inline.
    [[nodiscard]] virtual DisplayKind inline_display() const noexcept;
    // The baseline inline_display gives: last_baseline for inline_block,
    // first_baseline otherwise.
    [[nodiscard]] stxlib::Optional<double> inline_baseline(double width);
    // Whether a CSS container fills the space it assigns this control while
    // the control has no item record of its own (layout study, stage A, as
    // the owner amended it on 2026-12-13): FlexPanel grows it on the main
    // axis and stretches it on the cross axis, GridPanel stretches it in
    // both directions in its area, and BlockPanel gives it the panel's
    // definite height. Its measure then answers only a floor and the
    // contribution it makes where the container has no definite size. The
    // default is false; a multi-line TextBox answers true, as a form wants
    // a text area filled. An item record set for the child replaces the
    // filling default whole.
    [[nodiscard]] virtual bool fills_layout_slot() const noexcept;
    // Advances whenever this control becomes measure-dirty; a cache entry
    // stored under an earlier generation is never answered. Settles first
    // (see dirty()): a descendant's touch advances it at the settle.
    [[nodiscard]] std::uint64_t measure_generation() const;
    // Layout boundaries. A descendant's measure
    // dirtiness marks an ancestor for measure only while the ancestor's size
    // can depend on it: while the ancestor's own measure reads its children
    // (size_depends_on_content) or its parent sizes it from its measure
    // (sizes_children_from_content). The first ancestor for which neither
    // holds is a layout boundary: it is marked for arrange only, and nothing
    // above it is marked. Both default to true, which keeps every existing
    // control's measure propagation unchanged; a container overrides them
    // only when it can state the answer for every configuration.
    [[nodiscard]] virtual bool size_depends_on_content() const noexcept;
    [[nodiscard]] virtual bool sizes_children_from_content() const noexcept;
    // Whether this control's parent lays it out as `display: contents`
    // (mark_laid_out_as_contents): it has no box of its own. It paints
    // nothing, takes no hits (its children do), measures as nothing, and
    // passes a child's measure mark on to its parent as if the child were
    // the parent's own; it stays in the semantic tree with its children.
    // Cleared when the control is given a parent.
    [[nodiscard]] bool laid_out_as_contents() const noexcept { return laid_out_as_contents_; }
    // The font this control's font-relative lengths are measured in
    // (layout study, stage B): `em` is its size and `ch` the advance of
    // "0" in it, and the root control's size is every descendant's `rem`.
    // By default the primary text font the control last asked for
    // (text_font), or, for a control that shows no text, the theme's
    // control typography through text_font, so a theme's root font size
    // reaches every container. A control whose primary font is not its
    // last asked overrides it.
    [[nodiscard]] virtual FontSpec layout_font() const noexcept;
    // Whether this control's layout reads the root's font through `rem`
    // lengths: then a root font change lays it out again. The CSS
    // containers answer from their last layout's styles and item records;
    // the default is false.
    [[nodiscard]] virtual bool uses_root_font_units() const noexcept;
    // Whether this control's layout reads physical lengths (`dpx`, a whole
    // number of device pixels; gui-study item 25): then a display scale
    // change lays it out again, at the settle's scale step. The CSS
    // containers answer from their last layout; the default is false.
    [[nodiscard]] virtual bool uses_device_pixel_units() const noexcept;
    // The relations a container keeps over its own children (the GUI.Forms
    // pairs, runs and shared lead column of a ContainerControl), held
    // opaquely, so that children moved to another control can take theirs
    // along (the form export's apply). Null when it keeps none.
    [[nodiscard]] virtual std::shared_ptr<const ChildRelations> child_relations() const;
    // Replaces the relations with `relations`, as child_relations gave
    // them, naming this control's direct children; null clears them.
    // Throws std::invalid_argument, keeping the relations it had, for a
    // member that is no direct child or relations this control does not
    // lay out. UI thread.
    virtual void set_child_relations(const std::shared_ptr<const ChildRelations>& relations);
    // The container's invalidation policy (property-capabilities study,
    // decision 9): the kinds of a descendant's touch that escalate to this
    // control's subtree mark instead of staying with the descendant (for
    // example measure, where one child's size change re-lays out every
    // child anyway). The nearest ancestor escalating a kind takes it, at
    // the settle. Constant per type. The default escalates nothing.
    [[nodiscard]] virtual Dirty child_touch_escalation() const noexcept;
    // Content regions. A control
    // owning ContentRegion members overrides both. gather_content_regions
    // runs after the window's layout when one of its regions asked for it:
    // it turns each region's pending items into damage at their final
    // geometry (invalidate with a rectangle) and clears them.
    // fold_content_regions returns the union of every region's folded kinds
    // (ContentRegion::fold_pending), drawing nothing; redraw_all and the
    // control's detach call it. The defaults do nothing.
    virtual void gather_content_regions();
    [[nodiscard]] virtual Dirty fold_content_regions() noexcept;
    // Whether this container's arrange asks each child the content
    // questions its algorithm needs (min-content, max-content, a height at
    // a definite width) rather than the at-most question the window's
    // measure pass would ask. When true, the window's pass leaves a
    // measure-dirty direct child to its arrange: the child's dirtiness has
    // already emptied its cache, and measuring it against the parent's
    // available size too would cost a second callback whose answer nothing
    // reads (stage L, PLAN section 5: one item's text change costs one
    // callback). False by default, which keeps every existing container's
    // measure pass unchanged.
    [[nodiscard]] virtual bool measures_children_in_arrange() const noexcept;
    // Whether a requested width or height of 0 means "from content" when
    // this control is placed by its parent's dock and anchor layout without
    // AutoSize. The
    // parent then measures it once, at the requested width (else the
    // client's), and takes each zero axis from the answer: width first,
    // then the height at that width (the A8 rule), so one layout pass
    // converges. False by default, so a 0 stays 0 for every control that
    // does not say otherwise; Label answers true.
    [[nodiscard]] virtual bool sizes_unrequested_extents_from_content() const noexcept;
    // The visible-area guarantee. Whether this control scrolls
    // its content: its scroll range reaches every part of what overflows
    // its viewport, so it answers an overflow by scrolling whatever its
    // viewport_fit says (OverflowAnswer::scroll). False by default;
    // ScrollableControl answers its auto_scroll, and a control that
    // positions its children in a scrolled space of its own answers true.
    [[nodiscard]] virtual bool content_scrolls() const noexcept;
    // The scale this control applies to its content itself, as the
    // viewport owner carrying out a contain or cover of its viewport_fit;
    // none while it applies none. None by default: the window carries out
    // every other owner's contain or cover through its content frame
    // (content_frame). A SubSurfaceHost applies its sub-surface's root
    // scale; ScaledPanel and ScaledGroupBox their stretch.
    [[nodiscard]] virtual stxlib::Optional<double> applied_viewport_scale() const noexcept;
    // Whether this control shows media (an image, a video, a canvas, a game
    // in a sub-surface) rather than controls: a
    // contain of media is bounded by its viewport_fit's minimum_scale
    // alone; one of controls also by the presentation settings' floor
    // (PresentationSettings::minimum_content_scale). False by default.
    [[nodiscard]] virtual bool shows_media_content() const noexcept;
    // Whether this control maps its own design space onto its arranged
    // size (ScaledPanel's and ScaledGroupBox's explicit stretch, decision
    // 10). Such a control is laid out in its whole viewport, at the root
    // too: the designed contain (content_layout_rectangle,
    // SurfaceRoot::root_layout_rectangle) applies only where no control
    // declares its own mapping. False by default.
    [[nodiscard]] virtual bool scales_design_space() const noexcept;
    // The rectangle Control::arrange lays the children out in: the child
    // viewport, or, while this control has a design_size and its
    // viewport_fit answers contain or cover (and it neither scrolls its
    // content nor scales it itself, scales_design_space), that size at the
    // viewport's origin.
    // A layout container overriding arrange lays out in it too to take
    // part in a designed contain.
    [[nodiscard]] Rect content_layout_rectangle() const noexcept;
    // layout_direction stores the authored inline direction, `inherit` by
    // default: Windows Forms' RightToLeft. The
    // registry, the property grid and forms spell it `right_to_left` (No,
    // Yes, Inherit; RightToLeft in layout_types.hpp; owner ruling of
    // 2026-11-11); the `layout_direction` name is hidden there and refused
    // in forms. Writing it re-arranges and repaints every control whose
    // resolved direction changes.
    // The direction this control lays out in: its own when not `inherit`,
    // otherwise the nearest ancestor's, and left to right at a root (the
    // top-level window's default, No). Kept resolved: a read walks nothing;
    // a write or a reparenting refreshes the affected subtree once.
    // Directional controls (progress and scroll bars, track bars, up-downs,
    // combo boxes, check boxes) mirror when it is right_to_left.
    [[nodiscard]] LayoutDirection effective_layout_direction() const noexcept;
    virtual void on_paint(Painter& painter, Rect local_damage);
    // Bounded decoration may paint outside arranged bounds without changing
    // layout or hit testing. Parents still clip descendants to their client
    // rectangle. The compositor uses these outsets for damage and replay.
    // The contract for an override: the answer is published,
    // sampled by the root at the control's marks, at its arrange and after
    // its routines run, and read from the sample while painting; so it may
    // change only together with a mark on the control (an invalidate of
    // any kind) or with its arranged size, never on a state of its own that
    // changes without one. Under published checking a painting read compares
    // the sample with the answer and fails fast on a difference. A type
    // whose answer depends on the window declares outsets_follow_window.
    [[nodiscard]] virtual Insets visual_outsets() const noexcept;
    // One ambient frame of the window's motion clock, for a control that
    // enlisted itself (MotionClock::enlist_control_ambient): advance what
    // moves to `now` and invalidate what it covers. Return false when the
    // control was not painted since its last frame (it is no longer shown):
    // the clock then drops it, so a control can never keep a window
    // painting by itself. The default returns false.
    virtual bool on_ambient_frame(FrameTime now);
    // Whether what on_paint and on_paint_overlay draw at a point changes
    // when only the control's size does. A control that answers false keeps
    // its pixels inside its old extent when it is resized in place, and only
    // the strips the resize exposed or vacated are repainted. The default is
    // the resize_redraw style, which is on unless the control clears it.
    [[nodiscard]] virtual bool paint_depends_on_size() const noexcept;
    // A hairline belongs to one boundary (gui-study item 24): where two
    // regions meet, exactly one draws the line between them, the container
    // holding both or, between siblings, the earlier one in child order
    // (shared_boundary_owner, gui_forms/controls/layout_audit.hpp).
    // claims_boundary_line: this control's look puts a line on `side` (a
    // Panel's line border). draws_boundary_line: its paint draws that line
    // now, the claim less the edges another region owns. Both false by
    // default; a control that draws a boundary line answers both, and the
    // layout audit reports two regions that both draw one edge's line.
    [[nodiscard]] virtual bool claims_boundary_line(BoundarySide side) const noexcept;
    [[nodiscard]] virtual bool draws_boundary_line(BoundarySide side) const noexcept;
    // The axes of the control's own size along which its children's layout
    // changes: a resize along another axis leaves every child where it was.
    // Read by the arrange pass when the control's size changes and kept as
    // its resize registration in the segment, for resize damage and
    // the resize_relayouts counter; arrange runs either way (reduced M0.4).
    // When the last arrange ran Control::arrange (the dock and anchor
    // layout), the default reads that layout over the visible children:
    // docked fill answers both axes, top or bottom horizontal, left or
    // right vertical; undocked, a child held by its right edge (or by
    // neither side) answers horizontal and one held by its bottom edge (or
    // by neither) vertical, with left and right exchanged in a
    // right-to-left layout. A control whose arrange places its children by
    // another engine answers both axes when it has children, unless it
    // overrides this with its engine's answer.
    [[nodiscard]] virtual ResizeAxes layout_resize_response() const noexcept;
    [[nodiscard]] virtual bool hit_test_local(Point local_point) const;

    // The pointer and key routes' preview (root to target) and bubble
    // (target to root) phases. The target phase is the interaction raisers
    // (on_mouse_down, on_key_down and the rest, below).
    virtual void on_pointer_preview(PointerEvent& event);
    virtual void on_pointer_bubble(PointerEvent& event);
    virtual void on_key_preview(KeyEvent& event);
    virtual void on_key_bubble(KeyEvent& event);
    // The MouseEventArgs a routed pointer event carries on this control,
    // as the window builds its mouse raisers' (SurfaceRoot::
    // mouse_event_arguments), for a handler of the routed form that reads
    // the raisers' fields; key_event_arguments is the keys' counterpart.
    // A detached control takes the event's own click count.
    [[nodiscard]] MouseEventArgs mouse_event_arguments(const PointerEvent& event) const;
    // Where the pointer is, as this control's window last saw it, in this
    // control's coordinates and the window's (PointerLocation): the
    // position on_mouse_enter and on_mouse_leave, which carry no
    // arguments, read for the crossing. All zero while detached.
    [[nodiscard]] PointerLocation pointer_location() const;
    virtual void on_text_input(TextInputEvent& event);
    // Dialog characters are routed by Window only after the focused key route
    // and accelerators decline them. The base implementation traverses the
    // retained subtree in stable child order.
    virtual bool process_mnemonic(char32_t character);
    [[nodiscard]] virtual SemanticDescriptor semantic_descriptor() const;
    // Extender providers enrich the final semantic projection after a stock or
    // custom control has authored its own descriptor. This keeps validation
    // and help metadata from depending on every subclass remembering to call a
    // particular base implementation.
    void apply_provider_semantics(SemanticDescriptor& descriptor) const;
    // The control's part in the dialog that holds it, published as its
    // node's dialog_button (the MCP dialogs design, M9): a dialog whose
    // buttons are not Button::default_button or a cancel dialog result (a
    // task dialog's) names them here. none leaves the control's own.
    void set_semantic_dialog_button(SemanticDialogButton button) noexcept;
    [[nodiscard]] SemanticDialogButton semantic_dialog_button() const noexcept { return semantic_dialog_button_; }
    // The node facts of the gui-study handoff, set by a program or a stock
    // control beside the control's own descriptor and added to it by
    // apply_provider_semantics (a field the descriptor already sets wins).
    // Each setter marks the control's semantics when the value changes and
    // validates before it stores: a stable identity that breaks the segment
    // rule, a language tag that is not letters, digits and '-' (at most
    // maximum_language_tag_bytes), text that is not valid UTF-8 or a custom
    // action ID that breaks the segment rule or repeats throws
    // std::invalid_argument, changing nothing. Identities may name any node
    // of the window, a control's or a virtual child's; one that names no
    // node of a snapshot is dropped from it.
    // - language: a BCP 47 tag for this node and the nodes below it that set
    //   none; empty inherits (item 4). Also the registered property
    //   `language` (a form's language="fr"; control.language = "fr").
    // - required: SemanticState::required (item 5); also the registered
    //   property `required`.
    // - labelled_by: the node whose text names this one (item 6). Temporary
    //   until `pair` (item 18) sets it from its lead.
    // - described_by and controlled_nodes: items 6 and 7.
    // - item_status and item_type: item 8; landmark: item 8, also the
    //   registered property `landmark` (a form's landmark="navigation");
    //   peripheral: item 9.
    // language, required and landmark are authored with the layout, so
    // they are properties; the other facts come from a control's data,
    // validation or bindings and stay setters.
    // - custom actions: item 11; the control's own, and each virtual
    //   child's by the child's stable identity (an empty list removes them).
    void set_semantic_language(std::string tag);
    void set_semantic_required(bool required);
    void set_semantic_labelled_by(std::string stable_id);
    void set_semantic_described_by(std::vector<std::string> stable_ids);
    void set_semantic_controlled_nodes(std::vector<std::string> stable_ids);
    void set_semantic_item_status(std::string status);
    void set_semantic_item_type(std::string type);
    void set_semantic_landmark(SemanticLandmark landmark);
    void set_semantic_peripheral(bool peripheral);
    void set_semantic_custom_actions(std::vector<SemanticCustomActionBinding> actions);
    void set_semantic_child_custom_actions(std::string child_stable_id,
                                           std::vector<SemanticCustomActionBinding> actions);
    // The command this control presents (a CommandBinding's button), with
    // its current state: its window's accelerators for `command` become the
    // node's shortcuts (item 3; else `state.shortcut`), and while the
    // control is disabled and the command is, `state.availability_reason`
    // is added to the node's description (item 10). The control observes
    // the command and never keeps it alive. A null command clears it.
    void set_semantic_command(const std::shared_ptr<Component>& command, const CommandState& state);
    // The facts set, or null while none is.
    [[nodiscard]] const detail::ControlSemanticFacts* semantic_facts() const noexcept { return semantic_facts_.get(); }
    // Where make_control was called for this control, in debug builds; null
    // and 0 in release builds and for a control made another way.
    [[nodiscard]] const char* creation_file() const noexcept;
    [[nodiscard]] std::uint32_t creation_line() const noexcept;
    // Records `site` as where the control was made. make_control calls it
    // in debug builds. Throws std::bad_alloc when memory runs out.
    void note_creation_site(const std::source_location& site);
    // The control's scroll position and view for assistive technology (item
    // 13), or none for a control that does not scroll. apply_provider_semantics
    // publishes it as the node's `scroll`. ScrollableControl answers from its
    // axes; a control scrolling another way answers its own.
    [[nodiscard]] virtual stxlib::Optional<SemanticScroll> semantic_scroll() const;
    // Scrolls as `request` asks, as the user's own scroll of that amount
    // would (no other layout input changes). False when the control does
    // not scroll that way. The window calls it for SemanticAction::scroll.
    virtual bool on_semantic_scroll(const SemanticScrollRequest& request);
    // Runs custom action `id` of this control's own node, or of its virtual
    // child `child_stable_id`, as SemanticAction::custom asks: false when the
    // control lists no such action now (a stale one), when the child is no
    // longer published, or when the action refused. Root thread.
    bool perform_semantic_custom_action(SurfaceRoot& window, std::string_view id);
    bool perform_semantic_child_custom_action(SurfaceRoot& window, std::string_view child_stable_id,
                                              std::string_view id);
    // Adds the per-child custom actions to the control's published virtual
    // children, for the window (apply_provider_semantics' counterpart).
    void apply_provider_child_semantics(std::vector<SemanticNode>& children) const;
    [[nodiscard]] virtual std::vector<SemanticNode> semantic_virtual_children() const;
    // The stable identity of the virtual child (semantic_virtual_children)
    // whose node holds the nodes of `child`, a direct child control: a
    // property row holding its editor, as a grid row holds its cells. Empty
    // (the default), or naming no published virtual child, keeps them
    // beside the virtual children.
    [[nodiscard]] virtual std::string semantic_virtual_parent_of(const Control& child) const;
    // How the keyboard reaches the controls inside this one
    // (KeyboardNavigation): tab_stops by default.
    [[nodiscard]] virtual KeyboardNavigation keyboard_navigation() const noexcept;
    // Enters the control's keyboard drag mode (the window's drag engine,
    // roadmap 2.1) on its subject: the begin_keyboard_drag rule action and
    // the move command reach it. True when a keyboard drag started; false
    // for a control that declares no drag (the default) or has nothing to
    // drag now.
    virtual bool begin_keyboard_drag();
    // The parts whose tooltips the root's tooltip route looks for, in root
    // coordinates, read only when publishes_item_tool_tips is set: the
    // semantic virtual children by default. A control whose tooltip parts
    // are not semantic children (SubSurfaceHost: its sub-surface's requests)
    // returns them here.
    [[nodiscard]] virtual std::vector<SemanticNode> tool_tip_items() const;
    virtual bool on_semantic_action(SemanticAction action,
                                    std::string_view value);
    virtual bool on_semantic_child_action(std::string_view stable_id,
                                          SemanticAction action,
                                          std::string_view value);
    // Editable text for hosts, reached only
    // through Window::semantic_text_layout and
    // Window::set_semantic_text_selection, which have already refused stale
    // identities and calls during paint. A control whose own node publishes
    // editable text fills `layout` (empty on entry) with offsets into the
    // value its descriptor publishes and returns done. It may build the
    // stale layout its next paint would build (such as a multiline box's
    // rows and scroll bars) but changes no text, selection or scroll
    // position. The base returns no_text.
    [[nodiscard]] virtual SemanticTextResult on_semantic_text_layout(SemanticTextLayout& layout);
    // Moves the selection of the published text to `selection` without
    // moving focus, as the user's own selection would (selection_changed is
    // raised; the text is unchanged). Refuses an offset off a grapheme
    // boundary with off_boundary and changes nothing then. The base returns
    // no_text.
    [[nodiscard]] virtual SemanticTextResult on_set_semantic_text_selection(SemanticTextSelection selection);
    virtual void on_drag_preview(DragEvent& event);
    virtual void on_drag(DragEvent& event);
    virtual void on_drag_bubble(DragEvent& event);
    virtual void on_focus_changed(bool focused);
    // What the window invalidates on this control when it gains or loses
    // focus, after on_focus_changed: invalidation::focus (paint, semantics,
    // accessibility) by default. A control that repaints only its focused
    // part itself in on_focus_changed (a ribbon's key stop) leaves paint out.
    [[nodiscard]] virtual Dirty focus_invalidation() const noexcept;
    // Whether this control paints anything of its own. False for an input
    // catcher (a transparent layer that takes outside clicks): its own
    // invalidation and attachment damage nothing, and a resize that keeps its
    // origin damages nothing; its children damage their own bounds.
    [[nodiscard]] virtual bool paints_content() const noexcept;
    // Focus moved to `descendant`, a control inside this one: the window
    // calls this on each ancestor of a newly focused control, innermost
    // first, after the focused control's on_focus_changed (Windows Forms'
    // ScrollControlIntoView on activation). Return true when this control
    // scrolls its content to reveal `descendant`; the ancestors above then
    // reveal this control instead. The default reveals nothing: false.
    virtual bool reveal_focused_descendant(const Control& descendant);
    // The inner control that takes keyboard focus for this one: a composite
    // field (ComboBox with an edit field, NumericUpDown, MaskedTextBox,
    // SearchField and the like) returns its edit part, which must be a
    // descendant. SurfaceRoot::request_focus gives focus to the target
    // instead (Windows Forms' Focus on a ComboBox puts the caret in its
    // edit), and SurfaceRoot::active_control reports the composite while
    // its target has focus. A composite with a target keeps focusable
    // false itself, so keyboard traversal reaches only the target. The
    // default is null: the control takes focus itself.
    [[nodiscard]] virtual Ptr focus_target() const;
    // Where an input method places its composition and candidate windows
    // while this control has focus: the caret's box, in local coordinates.
    // The base returns none, and SurfaceRoot::text_input_caret then uses a
    // one-unit-wide box at the control's left edge.
    [[nodiscard]] virtual stxlib::Optional<Rect> text_input_caret() const;
    // Window focus visibility is input-modality state, distinct from actual
    // focus. Controls with bounded focus-cue presentation may retarget here.
    virtual void on_focus_cue_changed(bool visible);
    virtual void on_activate();
    // A context menu was asked for on this control (ContextMenuRequest),
    // before the control's ContextMenuRequested subscribers. A control that
    // shows its own menu sets `request.handled`, which also stops the
    // request reaching its ancestors. The base does nothing.
    virtual void on_context_menu_requested(ContextMenuRequest& request);
    // Whether Click, MouseClick, DoubleClick and MouseDoubleClick are raised
    // for the primary button only. The base answers false: as in WinForms, a
    // release of any button over the control it pressed is a click.
    // ButtonBase answers true.
    [[nodiscard]] virtual bool clicks_primary_button_only() const noexcept;
    // Whether the control is a touch target: a touch in its owned padding
    // (owned_hit_padding, part_shape.hpp) outside its bounds may select it
    // (SurfaceRoot's touch selection, read when the window lays out its
    // touch targets). The base answers `focusable`: a control that takes
    // focus takes presses. A type that takes presses without focus (a
    // link, a strip of items) answers true. A click never reads it.
    [[nodiscard]] virtual bool takes_touch_press() const;

    // Anatomy. A control type opts in by overriding anatomy(),
    // publish_part_geometry() and anatomy_states() together; the defaults
    // publish base_control_anatomy(). The anatomy describes the type, never
    // the instance: it is the same record for every object of the type.
    [[nodiscard]] virtual const ControlAnatomy& anatomy() const noexcept;
    // Fills one record per declared part, in declaration order, in local
    // coordinates after layout. `geometry` must hold exactly
    // anatomy().parts.size() records; otherwise this throws
    // std::invalid_argument and leaves `geometry` unchanged. This is the
    // generic path for the engine, inspection and tools; C++ callers read
    // parts() instead.
    void fill_part_geometry(std::span<PartGeometry> geometry) const;
    // The active states. Every standard state in the result is one
    // anatomy().states declares, and every custom index is in range.
    [[nodiscard]] virtual AnatomyStateSet anatomy_states() const;

    // The parts and states every control publishes, as dot members. A type
    // that declares its own anatomy hides these with records of its own.
    // Every record reads the control's published geometry and states, so a
    // record read through a base type agrees with the dynamic type.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry focus;
    };
    struct GUI_FORMS_API States final {
        bool normal{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;

    // Repeated items. A list, tree or grid
    // publishes its realized (visible) items, each with the parts and states
    // of its item system in anatomy() and the stable ID of its semantic
    // virtual child. `item` counts realized items in paint order across
    // every item system, not model positions. This is the generic path;
    // item-bearing types also offer typed records through realized_items().
    [[nodiscard]] virtual std::size_t realized_item_count() const;
    // Throws std::out_of_range for an item past realized_item_count(), as
    // realized_item_anatomy_states does; an override keeps that rule (a count
    // read before the items changed must not index past them).
    [[nodiscard]] virtual std::string realized_item_stable_id(std::size_t item) const;
    // The item system a realized item belongs to; the first by default.
    // Throws std::out_of_range for an item past realized_item_count().
    [[nodiscard]] ItemSystemIndex realized_item_system(std::size_t item) const;
    // Fills one record per part of the item's system for one realized item.
    // Throws std::out_of_range for an item past realized_item_count() and
    // std::invalid_argument when `geometry` does not hold exactly one record
    // per part of realized_item_system(item); `geometry` is then unchanged.
    void fill_realized_item_geometry(std::size_t item,
                                     std::span<PartGeometry> geometry) const;
    [[nodiscard]] virtual AnatomyStateSet realized_item_anatomy_states(
        std::size_t item) const;

protected:
    // The value show_focus_ring has until a program writes one: true unless
    // the type says otherwise (RasterCanvas, an editable text editor of
    // several lines). A written value stands over it.
    void set_type_focus_ring(bool shown);
    // The surface's facts as the segment that indexes this control holds
    // them (its header, tracker::SurfaceFacts): the same answers in a window
    // and in a sub-surface, where window() is null. While no segment
    // indexes the control: scale 1, inactive, no focus cue, not focused,
    // and the default presentation settings.
    [[nodiscard]] double surface_scale() const noexcept;
    [[nodiscard]] bool surface_active() const noexcept;
    [[nodiscard]] bool surface_focus_cue_visible() const noexcept;
    // Whether this control is its surface's focused control.
    [[nodiscard]] bool focused_in_surface() const noexcept;
    [[nodiscard]] PresentationSettings surface_presentation() const noexcept;
    // Raised after a changed write of the property, its touch and side
    // effects done (P-8, option 1b; Windows Forms' OnVisibleChanged and
    // the others). The base raises the property's change event where the
    // control has one (visible, enabled, auto_size, causes_validation) and
    // does nothing for the rest until their events exist. An override
    // calls the base.
    virtual void on_visible_changed();
    virtual void on_enabled_changed();
    virtual void on_auto_size_changed();
    virtual void on_causes_validation_changed();
    virtual void on_cursor_changed();
    virtual void on_back_color_changed();
    virtual void on_fore_color_changed();
    virtual void on_margin_changed();
    virtual void on_padding_changed();
    virtual void on_dock_changed();
    virtual void on_layout_direction_changed();
    // Called on each control whose resolved direction changed, in the
    // order right_to_left_changed() states, after its invalidation; the
    // base raises right_to_left_changed. An override that keeps
    // direction-dependent state drops it and calls the base.
    virtual void on_right_to_left_changed();
    virtual void on_tab_index_changed();
    virtual void on_tab_stop_changed();

    // The interaction raisers (Windows Forms' OnClick, OnMouseDown, OnKeyDown
    // and the rest; projects:desks/coordinator/ON_HOOKS_PLAN.md, step 4). The
    // window calls each one on the UI thread at a fixed point of the event's
    // dispatch, so subscribers see the order the event headers state
    // (mouse_events.hpp, key_events.hpp). The base raises the event; an
    // override places its code before or after the base call, and one that
    // does not call the base keeps the event from its subscribers. A raiser
    // is called whether or not anything subscribes; MouseHover is the
    // exception: the window arms its hover timer only for a control whose
    // MouseHover has a subscriber or a rule, so on_mouse_hover runs only
    // then.
    //
    // The mouse. on_mouse_down, on_mouse_move, on_mouse_wheel and
    // on_mouse_up are the target phase of the pointer route: they run on
    // the target after the preview route, and setting handled ends the
    // route there (no bubble). A control's own pointer handling runs in its
    // override before the base call, so the subscribers see the state it
    // left; the window's rules for MouseDown and MouseUp run in the base,
    // before the subscribers, and a rule that consumes one keeps it from
    // them only. After the route of a release over the control the same
    // button pressed: on_click and on_mouse_click (or on_double_click and
    // on_mouse_double_click), whose rules the window offers first. The
    // owner's input order (ADR-003 amendment, 2026-11-12) differs from
    // Windows Forms, which raises MouseUp last: physical events come first
    // (rule 1), so on_mouse_up comes before on_click; the derived events
    // follow on the same target only (rule 2); a MouseUp that sets
    // suppress_click cancels on_click, on_mouse_click and on_activate
    // (rule 3; handled only ends the route, so a control's own release
    // handling keeps its clicks); at on_mouse_up the button is up and the
    // capture released
    // (rule 4); and when a handler disposes the control, opens a modal
    // window or layer, or the capture is lost, the sequence's remaining
    // derived events are dropped (rule 5). The second press of a
    // double-click raises on_double_click and on_mouse_double_click only.
    // on_mouse_enter and on_mouse_leave follow the pointer (the window's
    // hover tracking, not the route): during the move that crosses, the
    // old control's leave and then the new one's enter, before the move's
    // own route. They carry no arguments, as in Windows Forms;
    // pointer_location() reads where the crossing happened.
    // on_mouse_capture_changed runs on the control losing the capture,
    // after the release's on_click.
    virtual void on_mouse_down(MouseEventArgs& arguments);
    virtual void on_mouse_up(MouseEventArgs& arguments);
    virtual void on_mouse_move(MouseEventArgs& arguments);
    virtual void on_mouse_wheel(MouseEventArgs& arguments);
    // A touchpad gesture (gesture_events.hpp), routed as the wheel: the
    // target's on_gesture, then each ancestor's (arguments.phase bubble),
    // until one sets handled. The base raises gesture. A control that
    // overrides it calls set_gesture_input(true), so that its window asks
    // the host for gestures.
    virtual void on_gesture(GestureEventArgs& arguments);
    virtual void on_mouse_enter();
    virtual void on_mouse_hover();
    virtual void on_mouse_leave();
    virtual void on_mouse_capture_changed();
    virtual void on_click();
    virtual void on_double_click();
    virtual void on_mouse_click(MouseEventArgs& arguments);
    virtual void on_mouse_double_click(MouseEventArgs& arguments);
    // The keys, on the focused control. on_preview_key_down runs first for
    // a key down; setting is_input_key keeps the key from dialog
    // processing. on_key_down and on_key_up are the target phase of the
    // key route, after the window's own key_down and key_up and the preview
    // route: the base raises the event and turns suppress_key_press into
    // handled; a control's own key handling runs in its override after the
    // base call, and only when handled is still clear, so a subscriber that
    // sets handled keeps the key from the control as well as from the
    // bubble route. on_key_press runs for the committed text a key
    // produced, after the window's key_press; suppress_key_press on a
    // key_down cancels it and the text and handled does not (input order
    // rule 3, as in Windows Forms), except for an IME's commit while a
    // composition is open. A key_up the window raises
    // because it lost activation (released_by_deactivation) also runs
    // on_key_up; a control's handling skips it.
    virtual void on_preview_key_down(PreviewKeyDownEventArgs& arguments);
    virtual void on_key_down(KeyEventArgs& arguments);
    virtual void on_key_press(KeyPressEventArgs& arguments);
    virtual void on_key_up(KeyEventArgs& arguments);
    // Focus. When the control gains focus: on_enter, on_focus_changed(true),
    // then on_got_focus, whose base raises focus_observed(true). When it
    // loses focus: on_focus_changed(false), on_lost_focus (whose base
    // raises focus_observed(false)), then on_leave. Validation
    // (on_validating, on_validated) runs before the change, from
    // perform_validation. on_enter and on_leave run on the focused control
    // only: a container whose subtree gains or loses focus is not told yet,
    // and they raise no event yet.
    virtual void on_enter();
    virtual void on_got_focus();
    virtual void on_lost_focus();
    // The settle's scale step: called once after the window's scale changed
    // to `scale`, at the next settle and before its layout pass, on every
    // control of the tree and its overlays (parents before children). A
    // control rebakes what it drew for the old scale here (pack images,
    // rasters) and swaps it in, children included; arrange only positions.
    // A child added here is reached in the same step. The default does
    // nothing. Application code: the window calls it through the call-out
    // primitive (call_out.hpp), as it calls on_enter.
    virtual void on_scale_settled(double scale);
    virtual void on_leave();
    virtual void on_validating(ControlValidationEvent& event);
    virtual void on_validated();
    // HelpProvider's request for this control (F1 or the help button),
    // before the provider's own help_requested.
    virtual void on_help_requested(HelpRequestEvent& request);
    // A drag over a control that allows drops, by its action, after
    // on_drag has seen it at the target phase. They raise no event yet;
    // an override may set accepted_effect and handled as on_drag does.
    virtual void on_drag_enter(DragEvent& event);
    virtual void on_drag_over(DragEvent& event);
    virtual void on_drag_drop(DragEvent& event);
    virtual void on_drag_leave(DragEvent& event);
    // Runs in the window's layout pass right after arrange placed the
    // control and its children, under the same rules as arrange. It raises
    // no event yet. It may release controls; destroying the window from
    // here (or from any callback of the layout pass) fails fast
    // (Window::~Window).
    virtual void on_layout();
    // Paints the control's background, before its owned decorations and
    // on_paint: the base paints the back color and the authored surface.
    // An override that does not call the base leaves the background
    // unpainted. No event.
    virtual void on_paint_background(PaintEventArgs& arguments);
    // The window's focus cue appeared (visible) or went away, on the
    // focused control after on_focus_cue_changed (Windows Forms'
    // OnChangeUICues). It raises no event yet.
    virtual void on_change_ui_cues(bool visible);

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    // Stops the application colors an ancestor authored (back_color and
    // fore_color, the ambient colors paint_part applies) at this control:
    // it and its descendants then take only their own authored colors and
    // the theme's. For a layer drawn over the window rather than in it, such
    // as a tooltip's (cp29: a tooltip's ink and plate are the tool_tip
    // role's, as a Windows Forms ToolTip, which is no child control,
    // inherits no ForeColor). Called from the layer's constructor; it
    // advances the inherited-value generation, so a later call also holds.
    void stop_inherited_colours();
    // Whether code set the control's primary font (T4 fonts): a control's
    // set_font marks it, after validating the font, and a clear_font that
    // returns to the control's default unmarks it. Marked, text_font is
    // `own` scaled, whatever the theme declares.
    void set_font_from_code(bool from_code) noexcept;
    // The opaque cover hint. Called from a paint
    // callback right after drawing an opaque solid fill of `local`, in this
    // control's coordinates, with nothing translated, clipped or grouped:
    // the control's display chunk then leaves `local` opaque whatever lay
    // beneath, and the window skips painting what lies under it (the
    // backplane and the controls painted before this one). Ignored unless
    // the window is recording this control into `painter`, and dropped if
    // the recording later begins a copy group.
    void report_opaque_cover(const Painter& painter, Rect local) const noexcept;
    // Answers one measure_for_layout miss; `constraint` is already valid.
    // The default maps the query onto measure(Size) through
    // measure_available_size: a definite or at-most axis passes its extent
    // and a content axis the practical unbounded extent, so a control that
    // cannot rewrap reports its preferred size as both its min-content and
    // its max-content size. A definite axis then reports exactly its extent.
    // Text that wraps (Label) overrides it to answer min-content from its
    // widest unbreakable segment.
    [[nodiscard]] virtual Size measure_intrinsic(const LayoutConstraint& constraint);
    // The band inside the padding that docked children leave free (Windows
    // Forms' DisplayRectangle less the client): none by default; GroupBox
    // answers its caption band, so a child docked to fill sits below the
    // caption. Children placed by bounds are not moved by it.
    [[nodiscard]] virtual Insets dock_insets() const noexcept;
    // Called by fill_part_geometry with `geometry` already sized to
    // anatomy().parts.size() and every record reset to absent.
    virtual void publish_part_geometry(std::span<PartGeometry> geometry) const;
    // The geometry publish_part_geometry produces for the dynamic type.
    [[nodiscard]] PartGeometryBuffer published_part_geometry() const;
    // Called by realized_item_system with `item` in range. A type with more
    // than one item system overrides it.
    [[nodiscard]] virtual ItemSystemIndex publish_realized_item_system(std::size_t item) const;
    // Called by fill_realized_item_geometry with `geometry` sized to the
    // parts of the item's system, every record absent, and `item` in range.
    virtual void publish_realized_item_geometry(std::size_t item,
                                                std::span<PartGeometry> geometry) const;
    [[nodiscard]] PartGeometryBuffer published_realized_item_geometry(
        std::size_t item) const;
    // The base states every control shares: normal, enabled or disabled,
    // focused and focus-visible. Overrides start from this and add their own.
    [[nodiscard]] AnatomyStateSet base_anatomy_states() const;
    [[nodiscard]] BorrowedPointer<Window> window() const noexcept;
    // The surface root whose segment holds this control; null while
    // detached. Set and cleared together with window().
    [[nodiscard]] BorrowedPointer<SurfaceRoot> surface_root() const noexcept;
    // Chooses where this type's tooltip shows (ToolTipPresentation); bubble
    // by default. Call it from the constructor, or when the control changes
    // what it is (a ComboBox gaining or losing its edit field).
    void set_tool_tip_presentation(ToolTipPresentation presentation) noexcept {
        tool_tip_presentation_ = presentation;
    }
    // Declares that this type follows the framework's states (structure
    // refactor stage B, 2.6): what its paint routines draw depends only on
    // its own state and on three facts the framework keeps, pointer over
    // (hot), focused and the focus cue (focus_visible). Then a hover, focus
    // or cue change shows a specification the control already wrote in
    // those states, if it has one, without running its routines again.
    // A type may declare it only when its routines, and everything they and
    // visual_outsets call, read pointer over and focus from the framework's
    // facts (base_anatomy_states, focused_in_surface,
    // surface_focus_cue_visible) and never from members its own handlers
    // keep; its pointer and focus handlers do not invalidate paint; and its
    // routines read no clock and run no application code. Call it from the
    // constructor with the declaring class's own type, typeid(Class): the
    // declaration holds only for an object of exactly that type, so that a
    // class derived from it (an application's, whose routines may read
    // anything) does not follow unless it declares so itself. It is a type
    // constant, sampled when a surface first indexes the control. Off by
    // default.
    void follow_framework_states(const std::type_info& declaring_type) noexcept {
        following_type_ = &declaring_type;
    }
    // Declares that this type's visual_outsets depend on the window: its
    // client size, and this control's place in it. The root
    // then marks the control's paint when the client size changes and
    // samples its outsets again after each layout flush. Call it from the
    // constructor with the declaring class's own type, as
    // follow_framework_states. A type constant; off by default.
    // Declines the enablement half of following: a type that
    // follows the framework's states but whose look on an enablement change
    // is not a function of its states alone (Button restarts its danger
    // glow) has every enablement change marked paint. Call it from the
    // constructor; a type constant (TypeConstants::follows_enablement).
    void decline_enablement_following() noexcept { enablement_declined_ = true; }
    // Declares that this type's paint routine reads each part's rectangle
    // and states from its part declaration (parts(), drawn_bounds(),
    // drawn_state_set()) and keys every part it draws. Under
    // published checking each part entry its specification stores is then
    // compared with the declaration, and an unkeyed one fails. Call it from
    // the constructor with the declaring class's own type, as
    // follow_framework_states. A type constant; off by default.
    void paint_declared_parts(const std::type_info& declaring_type) noexcept {
        declared_parts_type_ = &declaring_type;
    }
    // State-only mark: this control's published states
    // changed (its anatomy_states answer) and nothing else its routines
    // read did. Recorded on the control's pending touch and decided once at
    // the settle, from the control's final state: for a type that follows
    // the framework's states, with a current specification, unchanged states
    // cost nothing, states a remembered specification was written under
    // present it (no routine run), and new states are a paint mark whose
    // specification is remembered; any other control gets a paint mark.
    // Several state changes before the settle (a click's release and check)
    // are one decision. Detached, or while being initialized, it is
    // invalidate(Dirty::paint). A change that starts a motion, or that any
    // routine reads besides the states, is a paint mark.
    void invalidate_states();
    // Items moved: a scroll changed only which of this list's
    // items are shown and where, not any item's content, states or width. A
    // paint mark, in whose specification the routine may keep the rows it
    // specified before (PartItemScope::keep), unless any other paint mark
    // comes with it. Detached, or with retained presenting or item pieces
    // off, it is invalidate(Dirty::paint).
    void mark_items_moved();
    void outsets_follow_window(const std::type_info& declaring_type) noexcept {
        window_outsets_type_ = &declaring_type;
    }
    // The window frame from committed geometry: this
    // control's frame in its window as the last finished layout placed it,
    // never forcing the layout read barrier (window_frame does). For an
    // override of visual_outsets, which the root samples while laying out
    // and painting. Detached: composed up the chain, as window_frame.
    [[nodiscard]] ScaleFrame committed_window_frame() const noexcept;
    // Whether the framework's pointer-over fact (base_anatomy_states' hot)
    // holds for this control: the root sets it before the control's enter
    // and leave handlers run. False while no segment indexes the control.
    [[nodiscard]] bool pointer_over_in_surface() const noexcept;
    // The hint a typed-text field paints in light gray while it has focus,
    // is empty and has no placeholder: its own tooltip text, else that of
    // the nearest enclosing field_hint control it edits for (a
    // NumericUpDown's or an editable ComboBox's TextBox). Empty when this
    // control is not a field_hint, or no such text is set.
    [[nodiscard]] std::string field_hint_text() const;
    // Declares that this type's semantic virtual children may carry part
    // tooltips (publishes_item_tool_tips). Call it from the constructor.
    void set_publishes_item_tool_tips(bool publishes) noexcept {
        publishes_item_tool_tips_ = publishes;
    }
    void require_mutable() const;
    // Throws std::invalid_argument unless `child` is a live direct child of
    // this control: the check every child property read and write makes.
    void require_direct_child(const Control& child) const;
    // Called by remove_child and by the child's disposal while `child` is
    // still this control's child, just before it leaves: a container erases
    // what it stores for the child (its child property values), so a child
    // added again starts from the defaults. It may not mutate the tree.
    virtual void child_leaving(const Control& child) noexcept;
    // Layout is allowed to invoke application-overridable measurement. Such a
    // callback may legally mutate the retained tree, so layout authors must
    // iterate a strong identity snapshot and revalidate each identity before
    // publishing geometry. Children added during a callback are deliberately
    // picked up by the next bounded layout pass.
    [[nodiscard]] std::vector<Ptr> snapshot_layout_children() const;
    [[nodiscard]] bool is_current_layout_child(const Ptr& child) const noexcept;
    // Where the dock and anchor layout puts `child`, an undocked child, in
    // `client`: its anchor reference carried to `client`, or its requested
    // bounds before a sized layout took a reference. A scrolling container
    // measures its content by it, since a child anchored to an edge moves
    // with that edge and is never overflow, whatever its requested bounds.
    [[nodiscard]] Rect anchored_child_bounds(const Control& child, Rect client) const noexcept;
    // How far `child`, an undocked child, reaches in `client` on each axis,
    // from the control's origin: the client extent it needs not to be cut
    // off. On an axis it is anchored to the far edge of, it follows that
    // edge, so a narrower viewport (a scroll bar's share) moves it in: there
    // it needs its distances from the anchored edges and, anchored to the
    // far edge alone, its size; elsewhere, where it lies (the far edge of
    // anchored_child_bounds, its near edge no less than 0).
    [[nodiscard]] Size anchored_child_reach(const Control& child, Rect client) const noexcept;
    // Publish a parent-owned arranged slot without destroying the child's
    // authored/requested bounds. Every retained layout family uses this seam;
    // it is protected because application absolute positioning is expressed
    // through requested bounds or a public layout control.
    void set_child_layout(const Ptr& child, Rect bounds);
    void set_child_layout_collapsed(const Ptr& child, bool collapsed);
    // `display: contents` (layout study, stage B). A CSS container whose
    // item style lays a child out as contents marks it so (each layout,
    // before publishing slots) and lays out the child's children as its
    // own items, publishing their slots through it. `item` is a direct
    // child, or a descendant whose every ancestor below this control is
    // laid out as contents; both throw std::invalid_argument for any other
    // control. set_contents_item_layout sets the slot in `item`'s parent's
    // coordinates, as that parent's set_child_layout would.
    void mark_laid_out_as_contents(const Ptr& item, bool contents);
    void set_contents_item_layout(const Ptr& item, Rect bounds);
    // Containing blocks of absolutely positioned children (stage L, phase
    // L5; PLAN sections 2.5 and 3.3). A container reports each such child's
    // resolution (the window records containing_block_not_parent once per
    // change), registers the controls whose arrangement moves its children's
    // containing block (an empty list withdraws it), and reports a direct
    // child whose positioning changed, so that the containers that resolved
    // through it arrange again. Each does nothing while detached.
    void note_containing_block(const Control& child, const Control& ancestor);
    void set_containing_block_dependencies(std::span<const RuntimeId> watched);
    void notify_positioning_changed(const Control& child);
    // Custom retained layout controls establish their own child slots after
    // arranging only themselves. Calling the public base arrange would also
    // run the default Dock/Anchor engine and create competing layout owners.
    // Refused like arrange when called on a control other than the one the
    // window's layout pass is arranging.
    void arrange_self(Rect final_bounds) noexcept;
    // Framework chrome: what a control draws over its own content. A
    // control whose paints_overlay answers true has on_paint_overlay
    // recorded on its own and replayed after its descendants, above them
    // and within its own clip (in the control plane when the control lies
    // in the backplane), on every host; one that answers false has it
    // recorded after on_paint, beneath its descendants. Descendant replay
    // and hit testing are clipped to the local child viewport, letting a
    // retained scroll container reserve its bars without a platform HWND.
    virtual void on_paint_overlay(Painter& painter, Rect local_damage);
    // Whether on_paint_overlay draws above the descendants (see above). The
    // answer is the control's type's: the same for its whole life, as the
    // window's kept draw order places the overlay from it. False by
    // default.
    [[nodiscard]] virtual bool paints_overlay() const noexcept;
    // Where the overlay takes the pointer before the descendants: up to
    // maximum_overlay_hit_rectangles rectangles in local coordinates, filled
    // into `into`, their count returned (0 by default). A point in one hits
    // this control (when it is hit-testable) whatever child lies there, for
    // the pointer and for touch. The answer may change only together with a
    // Dirty::hit_test mark on the control.
    [[nodiscard]] virtual std::size_t overlay_hit_rectangles(
        std::span<Rect, maximum_overlay_hit_rectangles> into) const noexcept;
    // Published as visual_outsets is, under the same
    // contract: the answer may change only together with a mark on the
    // control or inside its arrange.
    [[nodiscard]] virtual Rect child_viewport_rectangle() const noexcept {
        return client_rectangle();
    }
    [[nodiscard]] bool prepare_command_activation();
    [[nodiscard]] bool focus_next_after_self();
    // The control focus_next_after_self would focus, without moving focus:
    // null when this control is not attached or nothing follows it.
    [[nodiscard]] Control::Ptr focus_target_after_self() const;
    [[nodiscard]] virtual bool perform_dialog_command();
    [[nodiscard]] virtual bool supports_dialog_command() const noexcept;
    [[nodiscard]] virtual DialogResult command_dialog_result() const noexcept;
    virtual void assign_cancel_dialog_result();
    [[nodiscard]] virtual bool mnemonic_matches(
        char32_t character) const noexcept;
    virtual bool process_mnemonic_self(char32_t character);
    virtual void notify_default(bool value);
    void define_bindable_property(BindableProperty property);
    // Property/state notifications are synchronous outside initialization.
    // During a nested BeginInit/EndInit scope, one latest-value publication is
    // retained per event and released only after the outer scope has committed
    // its accumulated invalidation. This prevents callbacks from observing or
    // re-entering a partially initialized native control.
    template <typename... EventArguments, typename... Values>
    void publish_change(Event<EventArguments...>& event, Values&&... values) {
        using Publication = detail::DeferredEventPublication<
            Event<EventArguments...>, std::decay_t<Values>...>;
        Publication publication(event,
            std::decay_t<Values>(std::forward<Values>(values))...);
        if (initialization_depth_ == 0U) {
            // Keep the same argument snapshot without wrapping a synchronous
            // publication in std::function. Its small-buffer policy differs
            // between standard libraries and may allocate even for scalars.
            publication();
            return;
        }
        publish_change(static_cast<const void*>(&event), std::move(publication));
    }
    // Language/object adapters may use Control solely as the retained lifetime
    // and PropertyGrid owner. They clear the stock visual schema before
    // defining the foreign object's own inert descriptors.
    void clear_bindable_properties();
    virtual void on_attached_to_window();
    virtual void on_attachment_committed() noexcept;
    // Last noexcept callback while the former Window is still available.
    // Controls use it to retire window-owned resources before detachment.
    virtual void on_detaching_from_window(SurfaceRoot& former_window) noexcept;
    virtual void on_detached_from_window() noexcept;
    // Derived disposal hooks that retain child controls must finish through
    // this base implementation; it owns the mutation-free child detach path.
    void on_dispose() noexcept override;

    // What a control's kept layout was made under (S5): the process's
    // property-write epoch, the control's layout revision (advanced by every
    // invalidation of the control and by advance_layout_revision), its
    // client rectangle and its text scale. A kept layout whose key differs
    // from the current one is made again.
    struct GUI_FORMS_API LayoutKey final {
        std::uint64_t property_epoch{};
        std::uint64_t revision{};
        Rect client{};
        double text_scale{};
        friend bool operator==(const LayoutKey& left, const LayoutKey& right) noexcept {
            return left.property_epoch == right.property_epoch && left.revision == right.revision &&
                   left.client == right.client && left.text_scale == right.text_scale;
        }
    };
    [[nodiscard]] LayoutKey layout_key() const;
    // Called after writing a field a kept layout reads that is neither a
    // property cell nor a collection cell, before the next layout read.
    void advance_layout_revision() noexcept { ++detail::tracker::writable_layout_generations(*this).layout_revision; }

private:
    friend struct detail::StateFlipAccess;
    // add_child and insert_child: validates, then inserts child at index
    // counted from the top.
    void attach_child(Ptr child, std::size_t index);
    // The theme the control takes without its own override: its parent's,
    // else its window's, else the default theme.
    [[nodiscard]] const Theme& inherited_theme() const noexcept;
    // The theme the control was given, before any fallback: the nearest
    // override, else the window's application theme, else the default.
    [[nodiscard]] const Theme& chosen_theme() const noexcept;
    // Writes W404 for `property` of this control.
    void warn_inline_colour(std::string_view property) const;
    // Writes W405 clear_control_paints_face: a control declared clear
    // painted a full-face fill of its own. Once per control: the presenter
    // keeps whether it was written, in its slot of the record.
    void write_clear_face_warning() const noexcept;
    // Records a change of the control's own style facts (classes, inline
    // style, look, theme): advances its style revision and generation, and
    // leaves whether the change owes a layout to the settle
    // (settle_style_layout, from SurfaceRoot::settle_touch), which decides
    // once from the final state. Nothing resolves at the write.
    void refresh_text_font() noexcept;
    // Records a change of the window's media (a colour scheme switch) for
    // the settle's decision, as refresh_text_font records a style write,
    // without advancing the style revision: the control's style facts are
    // unchanged. True where a decision is owed (the theme answered the
    // control's primary font, or it holds arrangement answers); the caller
    // then marks the control's style so its settle decides. False, and
    // nothing recorded, for any other control.
    [[nodiscard]] bool record_media_change() noexcept;
    // The settle's decision for the style writes recorded since the last
    // one (refresh_text_font): Dirty::layout where the primary font, or a
    // registered arrangement property (StylePropertyUse::arrangement),
    // resolves differently from the answer that stood before the first of
    // them (each is a layout input), else Dirty::none. Nothing recorded,
    // or no answer given before the writes: Dirty::none.
    [[nodiscard]] Dirty settle_style_layout() noexcept;
    // Whether a style write waits for the settle's decision.
    [[nodiscard]] bool style_layout_owed() const noexcept { return last_text_font_.settle_owed; }
    // Resolves the theme's content effect for the control again
    // (Theme::control_content_effect) into theme_content_effect_, keeping
    // the shared effect where the new one is equal. Called by the window
    // where the control's paint damage is owed, before the damage is
    // measured, so the damage spreads by the new reach.
    void refresh_theme_content_effect();
    // Whether the control's theme or its window's user theme has rules with
    // ancestor compounds (CompiledThemeRules::uses_ancestors).
    [[nodiscard]] bool reads_ancestors() const noexcept;
    // Invalidates every descendant's style, paint and font, after a change
    // to this control's classes that rules with ancestor compounds read.
    void restyle_descendants();
    // P12b: compiles again, against `theme`, each inline style of this
    // subtree that defines custom properties and was compiled against
    // another theme, appending each to `restyles` uninstalled; a control
    // below this one with an override of its own keeps its theme and is
    // passed over with its subtree. False, the diagnostics appended, at the
    // first that does not compile.
    [[nodiscard]] bool collect_inline_restyles(const Theme& theme, std::vector<detail::InlineRestyle>& restyles,
                                               std::vector<ThemeCompileDiagnostic>& diagnostics);
    // Installs restyles collected by collect_inline_restyles, with no user
    // code run between (their controls are alive).
    static void commit_inline_restyles(std::vector<detail::InlineRestyle>& restyles);
    // On attachment to a window: an inline style defining custom
    // properties compiled against another theme than the one now in effect
    // is compiled again. One that no longer compiles is kept as it was,
    // with one line written to stderr naming the control and the first
    // error: the theme's rules reading its names then keep the theme's
    // definitions (CompiledThemeRules::theme_serial differs).
    void refresh_inline_style();
    // The fixed points of a composite look (detail::CompositeLook::
    // prepare): prepares this control's look for the theme in effect, or,
    // for the subtree form, every look of this subtree for each control's
    // theme in effect, holding that compilation. Called on attachment, when
    // a window shows a theme and when a theme override changes; never from
    // the cascade. release_composite_look drops the hold (detachment,
    // destruction, another look).
    void prepare_composite_look();
    void release_composite_look() noexcept;
    void prepare_composite_looks();
    // Whether the theme sheet must compile now that the control is attached:
    // it waits, or was compiled into other resources.
    [[nodiscard]] bool theme_sheet_due() const noexcept;
    // Compiles the sheet into the attached window's resources, applies it
    // and raises theme_sheet_compiled; marks it pending without resources.
    bool compile_theme_sheet();
    // Raises the target phase's raisers for an event handed to one control
    // (src/core/control/control/control_input_access.hpp).
    friend class detail::ControlInputAccess;
    // The root's reads, writes and hooks (holders SurfaceRoot and Window),
    // and the control's tracker record (ControlTreeAccess::record).
    friend class detail::ControlTreeAccess;
    // A content region's gather request (control_container_access.hpp).
    friend class detail::ControlContainerAccess;
    // A geometry container's record (geometry_access.hpp).
    friend class detail::ControlGeometryAccess;
    // A content region's first pending item since its last gather: asks the
    // window to gather this control's regions after its next layout. False,
    // asking nothing, while detached or initializing.
    [[nodiscard]] bool request_content_gather();
    // The property capabilities reach the hooks below
    // through ControlStorageAccess (control_storage_access.hpp).
    friend class detail::ControlStorageAccess;
    // The capabilities' hooks, one pair per property, chosen by the cell's
    // type: prepare_write runs before the compare (require_mutable first,
    // then the value's checks; it may adjust the value), written after the
    // store (the touch, side effects, the change event through
    // publish_change, and the on_<property>_changed virtual where Windows
    // Forms has OnXChanged). A refused value throws from prepare_write and
    // changes nothing.
    void prepare_write(const decltype(name)& cell, std::string& value);
    void written(const decltype(name)& cell);
    void prepare_write(const decltype(visible)& cell, bool& value);
    void written(const decltype(visible)& cell);
    void prepare_write(const decltype(enabled)& cell, bool& value);
    void written(const decltype(enabled)& cell);
    void prepare_write(const decltype(auto_size)& cell, bool& value);
    void written(const decltype(auto_size)& cell);
    void prepare_write(const decltype(causes_validation)& cell, bool& value);
    void written(const decltype(causes_validation)& cell);
    void prepare_write(const decltype(tool_tip_text)& cell, std::string& value);
    void written(const decltype(tool_tip_text)& cell);
    void prepare_write(const decltype(cursor)& cell, stxlib::Optional<CursorKind>& value);
    void written(const decltype(cursor)& cell);
    void prepare_write(const decltype(back_color)& cell, stxlib::Optional<Color>& value);
    void written(const decltype(back_color)& cell);
    void prepare_write(const decltype(fore_color)& cell, stxlib::Optional<Color>& value);
    void written(const decltype(fore_color)& cell);
    // ic: Requires finite(incoming.width) and finite(incoming.height) and incoming.width >= 0 and incoming.height >= 0
    // ic: and incoming.width <= largest_extent and incoming.height <= largest_extent and (maximum_size.width <= 0 or
    // ic: incoming.width <= maximum_size.width) and (maximum_size.height <= 0 or incoming.height <=
    // ic: maximum_size.height), else failure invalid_argument, unchanged.
    void prepare_write(const decltype(minimum_size)& cell, Size& value);
    void written(const decltype(minimum_size)& cell);
    // ic: Requires finite(incoming.width) and finite(incoming.height) and incoming.width >= 0 and incoming.height >= 0
    // ic: and incoming.width <= largest_extent and incoming.height <= largest_extent and (incoming.width <= 0 or
    // ic: incoming.width >= minimum_size.width) and (incoming.height <= 0 or incoming.height >= minimum_size.height),
    // ic: else failure invalid_argument, unchanged.
    void prepare_write(const decltype(maximum_size)& cell, Size& value);
    void written(const decltype(maximum_size)& cell);
    void prepare_write(const decltype(viewport_fit)& cell, ViewportFit& value);
    void written(const decltype(viewport_fit)& cell);
    void prepare_write(const decltype(design_size)& cell, Size& value);
    void written(const decltype(design_size)& cell);
    void prepare_write(const decltype(margin)& cell, Insets& value);
    void written(const decltype(margin)& cell);
    void prepare_write(const decltype(padding)& cell, Insets& value);
    void written(const decltype(padding)& cell);
    void prepare_write(const decltype(dock)& cell, DockStyle& value);
    void written(const decltype(dock)& cell);
    void prepare_write(const decltype(anchor)& cell, AnchorStyles& value);
    void written(const decltype(anchor)& cell);
    void prepare_write(const decltype(justify_self)& cell, SelfAlignment& value);
    void written(const decltype(justify_self)& cell);
    void prepare_write(const decltype(align_self)& cell, SelfAlignment& value);
    void written(const decltype(align_self)& cell);
    void prepare_write(const decltype(auto_size_mode)& cell, AutoSizeMode& value);
    void written(const decltype(auto_size_mode)& cell);
    void prepare_write(const decltype(layout_direction)& cell, LayoutDirection& value);
    void written(const decltype(layout_direction)& cell);
    void prepare_write(const decltype(tab_index)& cell, std::uint32_t& value);
    void written(const decltype(tab_index)& cell);
    void prepare_write(const decltype(tab_stop)& cell, bool& value);
    void written(const decltype(tab_stop)& cell);
    void prepare_write(const decltype(allow_drop)& cell, bool& value);
    void written(const decltype(allow_drop)& cell);
    void prepare_write(const decltype(hit_test_transparent)& cell, bool& value);
    void written(const decltype(hit_test_transparent)& cell);
    void prepare_write(const decltype(accessible_name)& cell, std::string& value);
    void written(const decltype(accessible_name)& cell);
    void prepare_write(const decltype(accessible_description)& cell, std::string& value);
    void written(const decltype(accessible_description)& cell);
    // The help fields are views onto help_fields_: each write checks the
    // value as the locale reader does (check_locale_value; refused, it
    // throws std::invalid_argument and changes nothing), then stores it and
    // invalidates semantics; reads return the program's value, never a
    // translation (translation design: getters return program values).
    void write_view(const decltype(help_line)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(help_line)& cell) const;
    void write_view(const decltype(help)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(help)& cell) const;
    void write_view(const decltype(keywords)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(keywords)& cell) const;
    // Stores one help field through `slot` (a member of ControlHelpFields),
    // making or releasing help_fields_.
    void write_help_field(std::string detail::ControlHelpFields::* slot, LocaleField field, std::string incoming);
    // language, required and landmark are views onto semantic_facts_: each
    // write goes through the set_semantic_* setter of its fact (which
    // validates and marks semantics), each read returns the fact or its
    // default while no facts are held.
    void write_view(const decltype(language)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(language)& cell) const;
    void write_view(const decltype(required)& cell, bool incoming);
    [[nodiscard]] bool read_view(const decltype(required)& cell) const;
    void write_view(const decltype(landmark)& cell, SemanticLandmark incoming);
    [[nodiscard]] SemanticLandmark read_view(const decltype(landmark)& cell) const;
    void prepare_write(const decltype(ceremonial)& cell, bool& value);
    void written(const decltype(ceremonial)& cell);
    void write_view(const decltype(tag)& cell, std::any incoming);
    [[nodiscard]] std::any read_view(const decltype(tag)& cell) const;
    void prepare_write(const decltype(focusable)& cell, bool& value);
    void written(const decltype(focusable)& cell);
    // show_focus_ring holds the program's value over the type's own. A
    // changed value places the window's ring again and marks nothing else.
    void write_view(const decltype(show_focus_ring)& cell, bool incoming);
    [[nodiscard]] bool read_view(const decltype(show_focus_ring)& cell) const;
    // Stores the program's value, or drops it (none).
    void author_focus_ring(stxlib::Optional<bool> value);
    void focus_ring_value_changed();
    void write_view(const decltype(double_buffered)& cell, bool incoming);
    [[nodiscard]] bool read_view(const decltype(double_buffered)& cell) const;
    void prepare_write(const decltype(classes)& cell, std::vector<std::string>& value);
    void written(const decltype(classes)& cell);
    // Reports an opaque engine face's cover (report_opaque_cover).
    friend GUI_FORMS_API void paint_part_with_built_in_recipe(Painter& painter, const Control& control, const PartPaint& part,
                                                const SurfaceMaterial* resolved_material);
    // The guidance providers' text and help request (control_provider_access.hpp).
    friend class detail::ControlProviderAccess;

    void clear_dirty(Dirty dirty) noexcept;
    // Adds `dirty` to this control's own flags and, when it carries
    // Dirty::measure, advances the measure generation. Every addition of
    // own dirtiness goes through here so the measure cache cannot outlive
    // the invalidation that made it stale.
    void add_dirty(Dirty dirty) noexcept;
    // Advances the paint-mark count for a paint kind and, for a style kind,
    // the content-mark count and the process's style epoch.
    void note_paint_and_content_marks(Dirty added) noexcept;
    void advance_measure_generation() noexcept;
    void set_provider_error(std::uint64_t provider_id, std::string error);
    void clear_provider_error(std::uint64_t provider_id);
    void set_provider_help(std::uint64_t provider_id, std::string description);
    void clear_provider_help(std::uint64_t provider_id);
    // The node of a provider's message (ErrorProvider's glyph), which the
    // control's node names as error_by and described_by while the
    // provider's error stands; empty clears it.
    void set_provider_error_node(std::uint64_t provider_id, std::string stable_id);
    // The facts record, made on the first write.
    [[nodiscard]] detail::ControlSemanticFacts& writable_semantic_facts();
    [[nodiscard]] bool perform_validation(Control* destination, bool bulk);
    [[nodiscard]] virtual AutoValidate authored_auto_validate() const noexcept {
        return AutoValidate::inherit;
    }
    // The table entry named `registered` (a registered name), or null.
    // The instance registry's registration only (not the table's entries).
    [[nodiscard]] const BindableProperty* find_bindable_property(
        std::string_view name) const;
    [[nodiscard]] std::uint64_t subtree_size() const noexcept;
    [[nodiscard]] bool initialization_blocked() const noexcept;
    void verify_dispose_thread() override;
    void paint_authored_surface(Painter& painter, Rect bounds) const;
    // Fills `bounds` with this control's own background color, unless it
    // has none or the window is in forced high contrast.
    void paint_back_color(Painter& painter, Rect bounds) const;
    void paint_owned_decorations(Painter& painter, Rect bounds,
                                 OwnerDecorationLayer layer) const;
    // The control border's state (control.cpp), allocated while a border
    // is set, and its timer's target, which observes the control.
    struct ActiveBorderState;
    struct ActiveBorderTick;
    // Paints the border after the control's content, resolving its pose
    // and starting or stopping its timer. Called by the window's paint.
    void paint_layout_outline(Painter& painter) const;
    void paint_active_border(Painter& painter);
    // One timer tick: the border's time moves to `now` and the control
    // repaints. False when there is no border.
    bool on_active_border_tick(FrameTime now);
    // The visual outsets as painted: visual_outsets() with the surface
    // material's, the active border's and the owner decorations' reach.
    // Asked each time, not sampled: they depend on the arranged size, which
    // the root's arrange pass changes and reads (arrange_dirty_recursive)
    // before any mark of the control, and on live states and the resolved
    // look, so a sample taken at the control's last paint mark or style
    // place could be older than the answer a reader asks for.
    [[nodiscard]] Insets effective_visual_outsets() const noexcept;
    void validate_authored_surface_material_images(
        const SurfaceMaterial& material) const;
    void publish_change(const void* event_key,
                        std::function<void()> publication);
    // A keyed publication called at once outside initialization (audit S6):
    // only a publication kept for end_init is wrapped in std::function.
    // Publication is a named function object taking no arguments.
    template <typename Publication>
    void publish_change(const void* event_key, Publication&& publication) {
        if (initialization_depth_ == 0U) {
            publication();
            return;
        }
        publish_change(event_key, std::function<void()>(std::forward<Publication>(publication)));
    }
    void disconnect_control_events() noexcept;
    static void restore_to_previous_parent(const Ptr& child, const Ptr& previous_parent,
                                           stxlib::Optional<std::size_t> previous_index) noexcept;
    // attach_child's depth check, after its cycle check and before any
    // change: throws ControlTreeDepthError when `child`'s subtree, put
    // under this control at `depth` levels (this control's own level, the
    // root being one), would pass maximum_control_tree_depth.
    void require_nesting_room(Control& child, std::size_t depth);
    // The exact height of `root`'s subtree, in levels (a leaf is one),
    // walked in fixed storage of one frame per level; refreshes every
    // visited control's subtree_height_bound_ to its exact height. A
    // subtree deeper than the storage (which attach_child never builds)
    // reports maximum_control_tree_depth + 1.
    [[nodiscard]] static std::size_t measure_subtree_height(Control& root) noexcept;
    // After a child of height `child_height` joins this control: raises
    // this control's and its ancestors' subtree_height_bound_ where the
    // child makes it higher, stopping at the first that already covers it.
    void raise_height_bounds(std::size_t child_height) noexcept;
    // A vector that ends the views lent from it at each change (a plain
    // std::vector outside the sanitizer tree).
    using ChildList = detail::LendingVector<Ptr>;
    // The destructor's teardown of `children`, a dying control's child
    // list, one level at a time in fixed storage, so destroying a tree
    // never nests a destructor call per level (control.cpp).
    static void release_children_iteratively(ChildList& children) noexcept;
    [[nodiscard]] static bool tab_order_less(const Ptr& left,
                                             const Ptr& right) noexcept;
    static void collect_tab_order_controls(const Control& owner,
                                           std::vector<Ptr>& ordered);
    static void apply_subtree_dirty(Control& control, Dirty requested_dirty);
    static void collect_mnemonic_candidates(const Ptr& control,
                                            char32_t character,
                                            std::vector<Ptr>& candidates);
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        dock_style_property_enum();
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        anchor_styles_property_enum();
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        self_alignment_property_enum();
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        auto_size_mode_property_enum();
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        layout_direction_property_enum();
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        right_to_left_property_enum();
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor>
        landmark_property_enum();
    // The right_to_left property: layout_direction in RightToLeft's
    // spelling. Setting it writes layout_direction.
    [[nodiscard]] BindingValue right_to_left_property_value() const;
    void set_right_to_left_property_value(const BindingValue& value);
    // The classes property: a collection of text, one item per class in
    // order. Setting it refuses an invalid name as the classes capability does.
    [[nodiscard]] BindingValue classes_property_value() const;
    void set_classes_property_value(const BindingValue& value);
    // The cursor property: "inherit" (no cursor of its own) or a kind.
    [[nodiscard]] BindingValue cursor_property_value() const;
    void set_cursor_property_value(const BindingValue& value);
    // back_color and fore_color as nullable color properties: null for no
    // color of the control's own, and setting null clears it.
    [[nodiscard]] BindingValue back_color_property_value() const;
    void set_back_color_property_value(const BindingValue& value);
    [[nodiscard]] BindingValue fore_color_property_value() const;
    void set_fore_color_property_value(const BindingValue& value);
    [[nodiscard]] static BindingValue current_enum_property_value(
        std::shared_ptr<const PropertyEnumDescriptor> enumeration,
        std::int64_t value);

    struct DeferredInitializationChange final {
        const void* event_key{};
        std::function<void()> publication;
    };
    using ProviderTextMap = std::map<std::uint64_t, std::string>;
    using BindablePropertyMap = std::map<std::string, BindableProperty>;
    using DeferredInitializationChangeList =
        std::vector<DeferredInitializationChange>;

    static std::atomic<std::uint64_t> next_runtime_id_;
    // The process-wide inherited-value generation (InheritedValues):
    // starts at 1, so a control that never computed its values (generation
    // 0) is never current. Advanced by every write of an inherited input,
    // on any thread; a control on another thread then only computes its
    // values again. Relaxed: each control is read and written on its own
    // thread, which also made the write.
    // It stays process-wide for controls in a segment too. A per-segment
    // stamp would also have to tell a stamp made in a loose tree from one
    // made in the segment the control was then attached to (a moved subtree
    // keeps its stamps), and the resolver keys its kept tables on the same
    // generation (kept_resolutions_of); neither was shown to invalidate
    // everything the process-wide counter does.
    static std::atomic<std::uint64_t> inherited_generation_;
    static void advance_inherited_generation() noexcept;
    [[nodiscard]] static std::uint64_t current_inherited_generation() noexcept;
    RuntimeId runtime_id_;
    StableId stable_id_;
    std::any tag_;
    // The help fields' storage (ControlHelpFields), absent while all three
    // are empty. Owned; released with the control.
    std::unique_ptr<detail::ControlHelpFields> help_fields_;
    WeakPtr parent_;
    // The parent as an observing pointer (audit A7), set and cleared with
    // parent_: the parent owns this control through children_, so the
    // pointer is valid exactly while the link is. Ancestor walks that run
    // no callbacks step through it instead of locking parent_ per level.
    Control* parent_link_{};
    ChildList children_;
    // An upper bound on this control's subtree height in levels (a leaf is
    // one), so attach_child can check the depth limit without walking the
    // child's subtree. Written on the control's thread only, by
    // attach_child (raise_height_bounds raises the new parent's chain) and
    // by measure_subtree_height (exact, for the subtree it walks). A
    // removal, a disposal or a re-parent leaves the old chain's bounds
    // high rather than walking it; a stale bound only sends the next
    // attachment's check to the exact measurement, never past the limit.
    std::size_t subtree_height_bound_{1U};
    // See children_revision(); advanced with every change of children_.
    std::uint64_t children_revision_{};
    // The parent's children_revision_ at this control's add_child: a child
    // walk that began at an earlier revision leaves a child added since to
    // a following pass, as the copied child list it replaced did (N84).
    std::uint64_t added_at_revision_{};
    // The inherited values (audit N87), kept as of `generation`, a value of
    // the process-wide inherited-value generation (control.cpp), which
    // every write of an input advances: visible, enabled, cursor, colors,
    // ceremonial, a theme override, layout collapse, a
    // disposal and every change of a parent. A read whose generation is
    // older computes them again from the parent's, so a read costs one
    // step, not a walk to the root. `theme_override` is the nearest theme
    // override at or above the control (null for none); its owner keeps
    // it, and dropping it advances the generation.
    // The values live in the record's granted section
    // (tracker::GrantedValues), written only by inherited_values(), on the
    // control's thread.
    using InheritedValues = detail::tracker::GrantedValues;
    // Set by stop_inherited_colours: the parent's back_color and fore_color
    // are not inherited here.
    bool stops_inherited_colours_{};
    // show_focus_ring: the program's value (none until it writes one), and
    // the control type's own.
    stxlib::Optional<bool> authored_focus_ring_{};
    bool type_focus_ring_{true};
    [[nodiscard]] const InheritedValues& inherited_values() const noexcept;
    // property_descriptors' list, gathered (the public call adds the
    // corrupted-size check around it).
    [[nodiscard]] std::vector<PropertyDescriptor> collect_property_descriptors() const;
    // The resolved direction (effective_layout_direction), kept eagerly:
    // refresh_resolved_direction updates it for a subtree whenever
    // layout_direction is written or the control's ancestors change, so it
    // is always the value the tree gives. announced_direction_ is the
    // value the last right_to_left_changed told; the two differ only
    // between a refresh and its announcement, or while a reparenting holds
    // the announcement (holds_direction_announcement_: the removal from
    // the previous parent announces nothing, the attachment announces the
    // net change). A new control resolves left to right.
    LayoutDirection resolved_direction_{LayoutDirection::left_to_right};
    LayoutDirection announced_direction_{LayoutDirection::left_to_right};
    bool holds_direction_announcement_{};
    // How far refresh_resolved_direction walks: only below controls whose
    // resolved value changed, or the whole subtree (a reparenting, whose
    // held removal may have left descendants unannounced).
    enum class DirectionWalk : std::uint8_t {
        changed_branches,
        whole_subtree,
    };
    // Refreshes resolved_direction_ for this control and its descendants,
    // preorder on an explicit stack (no recursion per level), and appends
    // each control whose resolved and announced values differ to
    // `announcements`, in announcement order. Runs no callbacks.
    void refresh_resolved_direction(DirectionWalk walk, std::vector<Ptr>& announcements);
    // Invalidates and announces (on_right_to_left_changed) each control of
    // `announcements` that is alive and still unannounced, in order.
    static void announce_direction_changes(const std::vector<Ptr>& announcements);
    // The surface root whose segment indexes this control's record (the
    // segment's owner), or null while no segment does. Unchecked: the
    // control's own reads, as its root pointer's were; borrowed copies are
    // lent through the segment link (attached_surface_root).
    [[nodiscard]] SurfaceRoot* attached_root() const noexcept;
    // The type constants (tracker::TypeConstants): sampled into the
    // record's own section when a segment first indexes the control
    // (sample_type_constants, called by the root at attach), and read inline
    // from there (ControlTreeAccess::type_constants). checked_type_constants
    // is the slow path, taken only while not yet sampled (the virtuals'
    // answers) or with published checking on (a sampled read compared with
    // the virtuals).
    void sample_type_constants() noexcept;
    [[nodiscard]] const detail::tracker::TypeConstants& checked_type_constants() const noexcept;
    [[nodiscard]] detail::tracker::TypeConstants asked_type_constants() const noexcept;
    // The published states: sampled
    // from anatomy_states() and the paint facts by the root at the settle of
    // a paint mark and at its hover and focus changes that mark no paint
    // (ControlTreeAccess::sample_published_states). Read by
    // published_anatomy_states: inside the paint pass the sample, outside
    // it, or while none is held, the virtual; with published checking on,
    // a sample read in the paint pass is compared with the virtual and a
    // difference fails fast. A sample that throws leaves none held.
    void sample_published_states();
    [[nodiscard]] AnatomyStateSet published_anatomy_states() const;
    // A remembered variant made current: its sample becomes
    // the published states, the routines not run.
    void adopt_published_states(AnatomyStateSet states) noexcept;
    // The geometry reports (tracker::Own::visual_outsets, child_viewport;
    // stage C, 2.2): sampled from effective_visual_outsets() and
    // child_viewport_rectangle() by the root (ControlTreeAccess::
    // sample_geometry_reports) and by arrange_self when it commits bounds.
    // Read by published_visual_outsets and published_child_viewport: in the
    // paint pass the sample, outside it, or while none is held, the
    // virtuals; with published checking on, a sample read in the paint pass
    // is compared with the virtual and a difference fails fast.
    void sample_geometry_reports() noexcept;
    // Published checking at the handover: fails fast when a
    // published fact held (the states, the outsets, the child viewport)
    // differs from the virtual's answer now, in the words the paint pass's
    // own checks use.
    void check_published_facts() const;
    // Under published checking, fails fast naming `hook` when this
    // control's root is presenting: the root's call sites of
    // control code (ControlTreeAccess's hooks) are wrapped with it.
    void check_not_presenting(std::string_view hook) const noexcept;
    [[nodiscard]] Insets published_visual_outsets() const noexcept;
    [[nodiscard]] Rect published_child_viewport() const noexcept;
    // invalidate_subtree's work, with the subtree mark's states-only kind
    // (stage C, 2.6: written(enabled) marks enablement).
    void invalidate_subtree_marked(Dirty dirty, detail::tracker::StateOnlyMark states_only);
    // The facts in the header of the segment that indexes this control, or
    // null while none does.
    [[nodiscard]] const detail::tracker::SurfaceFacts* surface_facts() const noexcept;
    // A style fact of this control changed, or a child came or went: the
    // style generation of the segment that indexes this control advances.
    // Nothing for a control no segment indexes.
    void advance_style_generation() const noexcept;
    // The type declarations (CONTROL_SIZE.md): the three type pointers
    // together, then the lone bools, so they pack into 32 bytes.
    // The type follow_framework_states named, or null; the control follows
    // when it is the control's own dynamic type (sampled into
    // tracker::TypeConstants::follows_framework_states).
    const std::type_info* following_type_{};
    // The type paint_declared_parts named, or null (sampled into
    // tracker::TypeConstants::paints_declared_parts).
    const std::type_info* declared_parts_type_{};
    // The type outsets_follow_window named, or null; sampled, as
    // following_type_, into tracker::TypeConstants::outsets_follow_window.
    const std::type_info* window_outsets_type_{};
    // Control::set_gesture_input; counted by the root it is attached to.
    bool gesture_input_{};
    // decline_enablement_following was called.
    bool enablement_declined_{};
    // Control::set_touch_action: packs beside the two bools above.
    TouchAction touch_action_{TouchAction::automatic};
    // dispatcher_mutex_ guards dispatcher_state_: BeginInvoke reads it from a
    // worker while the UI thread attaches or detaches this control.
    mutable Mutex dispatcher_mutex_;
    std::shared_ptr<detail::DispatcherState> dispatcher_state_;
    Rect requested_bounds_{};
    Rect arranged_bounds_{};
    // The layout slot and the collapsed flag a container grants this control
    // live in the record's granted section (tracker::Granted).
    struct AnchorReference final {
        Rect bounds;
        Rect client;
    };
    stxlib::Optional<AnchorReference> anchor_reference_;
    // Drops the anchor reference and, when the control is undocked and it
    // and its attached parent are arranged, captures the current one.
    void recapture_anchor_reference();
    Point auto_scroll_offset_{};
    // Whether the arrange the pass last called reached Control::arrange
    // (layout_resize_response's default) is kept in two halves, one writer
    // each: the root's count of arranges it called (RootRecords::
    // arrange_calls) and the control's mark of that count when
    // Control::arrange ran (Own::dock_arrange_mark).
    // The dirty marks and the layout transaction are the root's records
    // (RootRecords::dirty, layout_suspend_depth, layout_deferred, the two
    // request revisions); the measure generation and the layout revision
    // are the record's layout section.
    // The paint plane, in two halves: the control's authored plane
    // (Own::paint_plane) and the plane the root placed it on
    // (RootRecords::placed_plane).
    // The content effects (set_content_effect): the one set in code and the
    // theme's (refresh_theme_content_effect, where the control's paint
    // damage is owed). The reach of the one last painted, which lets a
    // smaller or removed effect still damage what the larger one spread
    // over, is the root's record (tracker::RootRecords).
    std::shared_ptr<const PaintGroupEffect> content_effect_{};
    std::shared_ptr<const PaintGroupEffect> theme_content_effect_{};
    // Whether this is its window's hovered control: the root's record
    // (RootRecords::pointer_over).
    // resize_redraw is on by default (unlike Windows Forms): a control
    // repaints all of itself when its size changes unless it, or its
    // application, clears it, or it overrides paint_depends_on_size.
    ControlStyles styles_{ControlStyles::resize_redraw |
                          ControlStyles::standard_click |
                          ControlStyles::standard_double_click |
                          ControlStyles::selectable};
    std::shared_ptr<const detail::ControlInlineStyle> inline_style_;
    // Ends inline_style() views whenever inline_style_ is replaced.
    GUI_FORMS_NO_UNIQUE_ADDRESS detail::BorrowLender inline_style_lender_{};
    CursorImagesPtr cursor_images_;
    std::shared_ptr<const Theme> theme_override_;
    // The composite look (look_rules); null for most controls. The serial
    // of the theme whose compilation this control holds (CompositeLook::
    // prepare, release), 0 for none.
    std::shared_ptr<detail::CompositeLook> composite_look_;
    std::uint64_t composite_look_held_{};
    // The theme sheet, its compiled theme and its event; null until a sheet
    // or a subscription needs them (one pointer on every control).
    std::unique_ptr<detail::ControlThemeSheet> theme_sheet_;
    std::optional<SurfaceMaterial> authored_surface_material_;
    bool back_color_warned_{};
    bool fore_color_warned_{};
    // The last answer resolved_text_font gave from the theme, and the font
    // it was asked with. It is not consulted to answer: every ask resolves.
    // settle_style_layout compares a new answer with it to report a change.
    // `answered` is false until the theme answers, and after code takes
    // the font (set_font_from_code). `settle_owed` is the mark a style
    // write records (refresh_text_font); while it stands the record keeps
    // the answer from before the write, so a read between the write and
    // the settle does not hide the change from the settle's decision.
    struct LastTextFont final {
        bool answered{};
        bool settle_owed{};
        FontSpec own{};
        ResolvedFont resolved{};
    };
    mutable LastTextFont last_text_font_{};
    // The text classes read (bit n for TextClass n; reads_text_class).
    mutable std::uint8_t text_classes_read_{};
    // The class `font` belongs to, by the theme's typography tokens.
    [[nodiscard]] TextClass text_class_of_font(const FontSpec& font) const noexcept;
    // `authored` admitted and scaled for `text_class`.
    [[nodiscard]] FontSpec classed_font(FontSpec authored, TextClass text_class) const noexcept;
    bool font_from_code_{};
    // Laid out as `display: contents` by its parent (laid_out_as_contents).
    bool laid_out_as_contents_{};
    // A geometry container's own geometry (FlexPanel, GridPanel and
    // BlockPanel point it at their member store, once, at construction, so
    // it lives exactly as long as the control) and how to place it in the
    // client area; null for every other control (layout study 9.5).
    const detail::GeometryStore* held_geometry_{};
    detail::GeometryClientOffset geometry_offset_{};
    // The relation facts the parent's geometry last wrote for this
    // control, and the store that wrote them: read only while the parent
    // still holds that store (ControlGeometryAccess::facts).
    GeometryFacts geometry_facts_{};
    const detail::GeometryStore* geometry_facts_owner_{};
    // The form-operator facts its container last wrote (gui-study items 18
    // and 19), and that container: read only while it is still the parent
    // (ControlGeometryAccess::operator_facts).
    OperatorFacts operator_facts_{};
    const Control* operator_facts_owner_{};
    std::vector<OwnerDecorationRecipe> owned_decorations_;
    std::unique_ptr<ActiveBorderState> active_border_{};
    ControlVisualStatus visual_status_{ControlVisualStatus::normal};
    // set_specimen_states: empty unless a palette or test shows states.
    AnatomyStateSet specimen_states_{};
    ToolTipPresentation tool_tip_presentation_{ToolTipPresentation::bubble};
    bool publishes_item_tool_tips_{};
    std::shared_ptr<CommandTarget> command_target_;
    // Ordered by provider identity so semantic traces remain byte-for-byte
    // deterministic when multiple nonvisual providers extend one control.
    ProviderTextMap provider_errors_;
    ProviderTextMap provider_help_;
    SemanticDialogButton semantic_dialog_button_{SemanticDialogButton::none};
    std::unique_ptr<detail::ControlSemanticFacts> semantic_facts_{};
    Event<Dirty, bool> initialization_completed_;
    Event<const std::string&> name_changed_;
    Event<const std::string&> tool_tip_text_changed_;
    Event<bool> visible_changed_;
    Event<bool> enabled_changed_;
    Event<bool> right_to_left_changed_;
    Event<bool> causes_validation_changed_;
    Event<bool> auto_size_changed_;
    Event<ControlValidationEvent&> validating_;
    Event<> validated_;
    Event<const PointerEvent&> pointer_observed_;
    Event<const PointerEvent&> pointer_preview_observed_;
    // The WinForms mouse events (mouse_down and the rest), made on first
    // access; null while nobody has asked for one.
    struct MouseEvents final : public LibraryAllocated {
        Event<const MouseEventArgs&> mouse_down;
        Event<const MouseEventArgs&> mouse_up;
        Event<const MouseEventArgs&> mouse_move;
        Event<const MouseEventArgs&> mouse_wheel;
        Event<> mouse_enter;
        Event<> mouse_hover;
        Event<> mouse_leave;
        Event<> mouse_capture_changed;
        Event<> click;
        Event<const MouseEventArgs&> mouse_click;
        Event<> double_click;
        Event<const MouseEventArgs&> mouse_double_click;
        Event<ContextMenuRequest&> context_menu_requested;
        Event<const GestureEventArgs&> gesture;
    };
    MouseEvents& mouse_events();
    std::unique_ptr<MouseEvents> mouse_events_{};
    // The Windows Forms key events, made on first access; null while
    // nobody has asked for one.
    struct KeyEvents final : public LibraryAllocated {
        Event<PreviewKeyDownEventArgs&> preview_key_down;
        Event<KeyEventArgs&> key_down;
        Event<KeyPressEventArgs&> key_press;
        Event<KeyEventArgs&> key_up;
    };
    KeyEvents& key_events();
    std::unique_ptr<KeyEvents> key_events_{};
    // The relative pointer events, made on first access; null while nobody
    // has asked for one.
    struct RelativePointerEvents final : public LibraryAllocated {
        Event<RelativePointerEventArgs&> relative_pointer;
        Event<const RelativePointerEnded&> relative_pointer_ended;
    };
    RelativePointerEvents& relative_pointer_events();
    std::unique_ptr<RelativePointerEvents> relative_pointer_events_{};
    Event<bool> focus_observed_;
    Event<Rect> arranged_bounds_changed_;
    Event<HelpRequestEvent&> help_requested_;
    BindablePropertyMap bindable_properties_;
    mutable std::unique_ptr<ControlBindingsCollection> data_bindings_;
    // The form bindings' links, in the order they were made. Declared after
    // the events they subscribe to, so they end first.
    std::vector<std::unique_ptr<PropertyLink>> property_links_;
    Dirty pending_initialization_dirty_{Dirty::none};
    std::uint64_t initialization_depth_{};
    bool pending_initialization_subtree_{};
    DeferredInitializationChangeList pending_initialization_changes_;
    // The lifecycle guard is the root's record (RootRecords::
    // lifecycle_notification).
    // One stored measure_for_layout answer. A generation of zero is never
    // current, so a value-initialized entry is empty.
    struct MeasureCacheEntry final {
        LayoutConstraint constraint{};
        Size result{};
        std::uint64_t generation{};
    };
    // Slots: min-content width, max-content width, and two for every other
    // query, replaced oldest first.
    static constexpr std::size_t measure_cache_capacity = 4U;
    std::array<MeasureCacheEntry, measure_cache_capacity> measure_cache_{};
    std::size_t measure_cache_next_general_slot_{2U};
    // The window layout pass in which this control last answered a miss,
    // and how many misses it answered in that pass.
    std::uint64_t measure_pass_sequence_{};
    std::uint64_t measure_pass_callbacks_{};

    enum class RegisteredProperty : std::uint8_t {
        name,
        visible,
        enabled,
        auto_size,
        causes_validation,
        bounds,
        minimum_size,
        maximum_size,
        design_size,
        margin,
        padding,
        auto_scroll_offset,
        dock,
        anchor,
        justify_self,
        align_self,
        auto_size_mode,
        layout_direction,
        tab_index,
        tab_stop,
        allow_drop,
        hit_test_transparent,
        accessible_name,
        accessible_description,
        help_line,
        help,
        keywords,
        language,
        required,
        landmark,
        tool_tip_text,
        cursor,
        classes,
        back_color,
        fore_color,
        focusable,
        show_focus_ring,
        right_to_left,
        // The control border (active_border.hpp) as properties (the owner's
        // approval of 2026-11-13, roadmap row 3.1).
        active_border,
        active_border_color,
        active_border_alternate_color,
        active_border_width,
        active_border_offset,
        active_border_corner_radius,
        active_border_motion,
        active_border_frequency,
    };

    // The control border's properties (RegisteredProperty::active_border
    // to active_border_frequency) over set_active_border, which validates:
    // `active_border` is whether the control has a border (true sets the
    // current one, or the default border); each other property reads the
    // border's field (the default border's while there is none), and
    // writing it sets the border with that field changed, so writing any
    // border field shows the border. A value active_border_valid refuses
    // throws std::invalid_argument and changes nothing. The colors are
    // nullable: null is the theme's accent for the color and the lit
    // color made transparent for the alternate.
    [[nodiscard]] static constexpr bool active_border_property(RegisteredProperty property) noexcept {
        return property == RegisteredProperty::active_border || property == RegisteredProperty::active_border_color ||
               property == RegisteredProperty::active_border_alternate_color ||
               property == RegisteredProperty::active_border_width ||
               property == RegisteredProperty::active_border_offset ||
               property == RegisteredProperty::active_border_corner_radius ||
               property == RegisteredProperty::active_border_motion ||
               property == RegisteredProperty::active_border_frequency;
    }
    [[nodiscard]] BindingValue active_border_property_value(RegisteredProperty property) const;
    void set_active_border_property_value(RegisteredProperty property, const BindingValue& value);
    [[nodiscard]] static std::shared_ptr<const PropertyEnumDescriptor> active_border_motion_property_enum();
    // The table's serialized predicate for a border property: while the
    // control has a border, `active_border` serializes, and each field when
    // it differs from the default border's.
    template <RegisteredProperty Property>
    [[nodiscard]] static bool active_border_serialized(const Component& owner);

    // show_focus_ring serializes, and is local, once a program wrote it.
    [[nodiscard]] static bool show_focus_ring_serialized(const Component& owner);
    [[nodiscard]] static PropertyValueOrigin show_focus_ring_origin(const Component& owner);

    // Control's table operations over the adapters below (study section
    // 14): one entry per migrated property, built by
    // control_property_entries.
    [[nodiscard]] static PropertyDescriptor registered_descriptor(RegisteredProperty property);
    template <RegisteredProperty Property>
    [[nodiscard]] static const PropertyDescriptor& describe_registered();
    template <RegisteredProperty Property>
    [[nodiscard]] static BindingValue read_registered(const Component& owner);
    template <RegisteredProperty Property>
    static void write_registered(Component& owner, const BindingValue& value);
    template <RegisteredProperty Property>
    static void reset_registered(Component& owner);
    template <RegisteredProperty Property>
    [[nodiscard]] static SubscriptionToken connect_registered(Component& owner, Component& subscriber,
                                                              std::function<void()> changed);

    template <RegisteredProperty Property>
    struct RegisteredPropertyGetter final {
        const Control* control{};

        BindingValue operator()() const {
            if constexpr (Property == RegisteredProperty::name) {
                return BindingValue{(*control).name.read()};
            } else if constexpr (Property == RegisteredProperty::visible) {
                return BindingValue{(*control).visible.read()};
            } else if constexpr (Property == RegisteredProperty::enabled) {
                return BindingValue{(*control).enabled.read()};
            } else if constexpr (Property == RegisteredProperty::auto_size) {
                return BindingValue{(*control).auto_size.read()};
            } else if constexpr (
                Property == RegisteredProperty::causes_validation) {
                return BindingValue{(*control).causes_validation.read()};
            } else if constexpr (Property == RegisteredProperty::bounds) {
                return BindingValue{(*control).requested_bounds_};
            } else if constexpr (
                Property == RegisteredProperty::minimum_size) {
                return BindingValue{(*control).minimum_size.read()};
            } else if constexpr (
                Property == RegisteredProperty::maximum_size) {
                return BindingValue{(*control).maximum_size.read()};
            } else if constexpr (
                Property == RegisteredProperty::design_size) {
                return BindingValue{(*control).design_size.read()};
            } else if constexpr (Property == RegisteredProperty::margin) {
                return BindingValue{(*control).margin.read()};
            } else if constexpr (Property == RegisteredProperty::padding) {
                return BindingValue{(*control).padding.read()};
            } else if constexpr (
                Property == RegisteredProperty::auto_scroll_offset) {
                return BindingValue{(*control).auto_scroll_offset_};
            } else if constexpr (Property == RegisteredProperty::dock) {
                return Control::current_enum_property_value(
                    Control::dock_style_property_enum(),
                    static_cast<std::int64_t>((*control).dock.read()));
            } else if constexpr (Property == RegisteredProperty::anchor) {
                return Control::current_enum_property_value(
                    Control::anchor_styles_property_enum(),
                    static_cast<std::int64_t>((*control).anchor.read()));
            } else if constexpr (Property == RegisteredProperty::justify_self) {
                return Control::current_enum_property_value(
                    Control::self_alignment_property_enum(),
                    static_cast<std::int64_t>((*control).justify_self.read()));
            } else if constexpr (Property == RegisteredProperty::align_self) {
                return Control::current_enum_property_value(
                    Control::self_alignment_property_enum(),
                    static_cast<std::int64_t>((*control).align_self.read()));
            } else if constexpr (
                Property == RegisteredProperty::auto_size_mode) {
                return Control::current_enum_property_value(
                    Control::auto_size_mode_property_enum(),
                    static_cast<std::int64_t>((*control).auto_size_mode.read()));
            } else if constexpr (
                Property == RegisteredProperty::layout_direction) {
                return Control::current_enum_property_value(
                    Control::layout_direction_property_enum(),
                    static_cast<std::int64_t>((*control).layout_direction.read()));
            } else if constexpr (Property == RegisteredProperty::tab_index) {
                return BindingValue{static_cast<std::uint64_t>(
                    (*control).tab_index.read())};
            } else if constexpr (Property == RegisteredProperty::tab_stop) {
                return BindingValue{(*control).tab_stop.read()};
            } else if constexpr (Property == RegisteredProperty::focusable) {
                return BindingValue{(*control).focusable.read()};
            } else if constexpr (Property == RegisteredProperty::show_focus_ring) {
                return BindingValue{(*control).show_focus_ring.read()};
            } else if constexpr (Property == RegisteredProperty::allow_drop) {
                return BindingValue{(*control).allow_drop.read()};
            } else if constexpr (
                Property == RegisteredProperty::hit_test_transparent) {
                return BindingValue{(*control).hit_test_transparent.read()};
            } else if constexpr (
                Property == RegisteredProperty::accessible_name) {
                return BindingValue{(*control).accessible_name.read()};
            } else if constexpr (
                Property == RegisteredProperty::tool_tip_text) {
                return BindingValue{(*control).tool_tip_text.read()};
            } else if constexpr (Property == RegisteredProperty::help_line) {
                return BindingValue{(*control).help_line.read()};
            } else if constexpr (Property == RegisteredProperty::help) {
                return BindingValue{(*control).help.read()};
            } else if constexpr (Property == RegisteredProperty::keywords) {
                return BindingValue{(*control).keywords.read()};
            } else if constexpr (Property == RegisteredProperty::language) {
                return BindingValue{(*control).language.read()};
            } else if constexpr (Property == RegisteredProperty::required) {
                return BindingValue{(*control).required.read()};
            } else if constexpr (Property == RegisteredProperty::landmark) {
                return Control::current_enum_property_value(
                    Control::landmark_property_enum(),
                    static_cast<std::int64_t>((*control).landmark.read()));
            } else if constexpr (Property == RegisteredProperty::cursor) {
                return (*control).cursor_property_value();
            } else if constexpr (Property == RegisteredProperty::classes) {
                return (*control).classes_property_value();
            } else if constexpr (Property == RegisteredProperty::back_color) {
                return (*control).back_color_property_value();
            } else if constexpr (Property == RegisteredProperty::fore_color) {
                return (*control).fore_color_property_value();
            } else if constexpr (Property == RegisteredProperty::right_to_left) {
                return (*control).right_to_left_property_value();
            } else if constexpr (Control::active_border_property(Property)) {
                return (*control).active_border_property_value(Property);
            } else {
                static_assert(
                    Property == RegisteredProperty::accessible_description);
                return BindingValue{(*control).accessible_description.read()};
            }
        }
    };

    template <RegisteredProperty Property>
    struct RegisteredPropertySetter final {
        Control* control{};

        void operator()(const BindingValue& value) const {
            if constexpr (Property == RegisteredProperty::name) {
                const std::optional<std::string> converted =
                    as_type(value, types::string);
                if (!converted) {
                    throw std::invalid_argument("Name binding requires text");
                }
                (*control).name = *converted;
            } else if constexpr (Property == RegisteredProperty::visible) {
                const std::optional<bool> converted =
                    as_type(value, types::boolean);
                if (!converted) {
                    throw std::invalid_argument(
                        "Visible binding requires Boolean");
                }
                (*control).visible = *converted;
            } else if constexpr (Property == RegisteredProperty::enabled) {
                const std::optional<bool> converted =
                    as_type(value, types::boolean);
                if (!converted) {
                    throw std::invalid_argument(
                        "Enabled binding requires Boolean");
                }
                (*control).enabled = *converted;
            } else if constexpr (Property == RegisteredProperty::auto_size) {
                (*control).auto_size = std::get<bool>(value);
            } else if constexpr (
                Property == RegisteredProperty::causes_validation) {
                (*control).causes_validation = std::get<bool>(value);
            } else if constexpr (Property == RegisteredProperty::bounds) {
                (*control).set_requested_bounds(std::get<Rect>(value));
            } else if constexpr (
                Property == RegisteredProperty::minimum_size) {
                (*control).minimum_size = std::get<Size>(value);
            } else if constexpr (
                Property == RegisteredProperty::maximum_size) {
                (*control).maximum_size = std::get<Size>(value);
            } else if constexpr (
                Property == RegisteredProperty::design_size) {
                (*control).design_size = std::get<Size>(value);
            } else if constexpr (Property == RegisteredProperty::margin) {
                (*control).margin = std::get<Insets>(value);
            } else if constexpr (Property == RegisteredProperty::padding) {
                (*control).padding = std::get<Insets>(value);
            } else if constexpr (
                Property == RegisteredProperty::auto_scroll_offset) {
                (*control).set_auto_scroll_offset(std::get<Point>(value));
            } else if constexpr (Property == RegisteredProperty::dock) {
                (*control).dock = static_cast<DockStyle>(
                    std::get<PropertyEnumValue>(value).value);
            } else if constexpr (Property == RegisteredProperty::anchor) {
                (*control).anchor = static_cast<AnchorStyles>(
                    std::get<PropertyEnumValue>(value).value);
            } else if constexpr (Property == RegisteredProperty::justify_self) {
                (*control).justify_self = static_cast<SelfAlignment>(
                    std::get<PropertyEnumValue>(value).value);
            } else if constexpr (Property == RegisteredProperty::align_self) {
                (*control).align_self = static_cast<SelfAlignment>(
                    std::get<PropertyEnumValue>(value).value);
            } else if constexpr (
                Property == RegisteredProperty::auto_size_mode) {
                (*control).auto_size_mode = static_cast<AutoSizeMode>(
                    std::get<PropertyEnumValue>(value).value);
            } else if constexpr (
                Property == RegisteredProperty::layout_direction) {
                (*control).layout_direction = static_cast<LayoutDirection>(
                    std::get<PropertyEnumValue>(value).value);
            } else if constexpr (Property == RegisteredProperty::tab_index) {
                const std::uint64_t index = std::get<std::uint64_t>(value);
                if (index > std::numeric_limits<std::uint32_t>::max()) {
                    throw std::out_of_range(
                        "GUI.Forms TabIndex exceeds UInt32");
                }
                (*control).tab_index = static_cast<std::uint32_t>(index);
            } else if constexpr (Property == RegisteredProperty::tab_stop) {
                (*control).tab_stop = std::get<bool>(value);
            } else if constexpr (Property == RegisteredProperty::focusable) {
                (*control).focusable = std::get<bool>(value);
            } else if constexpr (Property == RegisteredProperty::show_focus_ring) {
                (*control).show_focus_ring = std::get<bool>(value);
            } else if constexpr (Property == RegisteredProperty::allow_drop) {
                (*control).allow_drop = std::get<bool>(value);
            } else if constexpr (
                Property == RegisteredProperty::hit_test_transparent) {
                (*control).hit_test_transparent = std::get<bool>(value);
            } else if constexpr (
                Property == RegisteredProperty::accessible_name) {
                (*control).accessible_name = std::get<std::string>(value);
            } else if constexpr (
                Property == RegisteredProperty::tool_tip_text) {
                const std::optional<std::string> converted =
                    as_type(value, types::string);
                if (!converted) {
                    throw std::invalid_argument(
                        "ToolTipText binding requires text");
                }
                (*control).tool_tip_text = *converted;
            } else if constexpr (Property == RegisteredProperty::help_line) {
                (*control).help_line = std::get<std::string>(value);
            } else if constexpr (Property == RegisteredProperty::help) {
                (*control).help = std::get<std::string>(value);
            } else if constexpr (Property == RegisteredProperty::keywords) {
                (*control).keywords = std::get<std::string>(value);
            } else if constexpr (Property == RegisteredProperty::language) {
                (*control).language = std::get<std::string>(value);
            } else if constexpr (Property == RegisteredProperty::required) {
                (*control).required = std::get<bool>(value);
            } else if constexpr (Property == RegisteredProperty::landmark) {
                const std::int64_t choice = std::get<PropertyEnumValue>(value).value;
                if (choice < 0 || choice > static_cast<std::int64_t>(SemanticLandmark::region)) {
                    throw std::invalid_argument("GUI.Forms landmark is not a landmark");
                }
                (*control).landmark = static_cast<SemanticLandmark>(choice);
            } else if constexpr (Property == RegisteredProperty::cursor) {
                (*control).set_cursor_property_value(value);
            } else if constexpr (Property == RegisteredProperty::classes) {
                (*control).set_classes_property_value(value);
            } else if constexpr (Property == RegisteredProperty::back_color) {
                (*control).set_back_color_property_value(value);
            } else if constexpr (Property == RegisteredProperty::fore_color) {
                (*control).set_fore_color_property_value(value);
            } else if constexpr (Property == RegisteredProperty::right_to_left) {
                (*control).set_right_to_left_property_value(value);
            } else if constexpr (Control::active_border_property(Property)) {
                (*control).set_active_border_property_value(Property, value);
            } else {
                static_assert(
                    Property == RegisteredProperty::accessible_description);
                (*control).accessible_description = std::get<std::string>(value);
            }
        }
    };

    struct RegisteredPropertyChangeRelay final {
        std::function<void()> changed;

        // Runs inside an event handler, behind the event's gate; the
        // registration's callable is application code, gated as one.
        template <typename Value>
        void operator()(const Value&) const {
            detail::call_out_last_gated("control.property_changed", changed);
        }
    };

    template <RegisteredProperty Property>
    struct RegisteredPropertyConnector final {
        Control* control{};

        SubscriptionToken operator()(Component& owner,
                                     std::function<void()> changed) const {
            RegisteredPropertyChangeRelay relay{std::move(changed)};
            if constexpr (Property == RegisteredProperty::name) {
                return (*control).name_changed_.subscribe(owner,
                                                          std::move(relay));
            } else if constexpr (Property == RegisteredProperty::visible) {
                return (*control).visible_changed_.subscribe(
                    owner, std::move(relay));
            } else if constexpr (Property == RegisteredProperty::enabled) {
                return (*control).enabled_changed_.subscribe(
                    owner, std::move(relay));
            } else if constexpr (Property == RegisteredProperty::auto_size) {
                return (*control).auto_size_changed_.subscribe(
                    owner, std::move(relay));
            } else if constexpr (
                Property == RegisteredProperty::tool_tip_text) {
                return (*control).tool_tip_text_changed_.subscribe(
                    owner, std::move(relay));
            } else {
                static_assert(
                    Property == RegisteredProperty::causes_validation);
                return (*control).causes_validation_changed_.subscribe(
                    owner, std::move(relay));
            }
        }
    };
};

// A control's stable identity as make_control takes it, with where the call
// was made: the conversion from StableId runs at the caller, so its default
// source location is the caller's (gui-study item 17).
struct GUI_FORMS_API LocatedStableId final {
    // Implicit by design: it converts at make_control's call site.
    LocatedStableId(StableId value, std::source_location site = std::source_location::current())
        : id(std::move(value)), where(site) {}
    StableId id;
    std::source_location where;
};

template <typename ControlType, typename... Arguments>
[[nodiscard]] std::shared_ptr<ControlType> make_control(LocatedStableId stable_id,
                                                        Arguments&&... arguments) {
    static_assert(std::is_base_of_v<Control, ControlType>);
    std::shared_ptr<ControlType> control = gui_forms::detail::make_library_shared<ControlType>(
        std::move(stable_id.id), std::forward<Arguments>(arguments)...);
#if !defined(NDEBUG)
    // Debug builds record the caller for the semantic snapshot (item 17).
    (*control).note_creation_site(stable_id.where);
#endif
    // Retained compound controls cannot safely establish parent links from
    // their constructor because Control::add_child intentionally requires a
    // live shared owner for cycle checks. A type may opt into this bounded
    // post-construction step; ordinary leaf controls pay no runtime cost.
    if constexpr (ControlType::initialize_tree_after_construction) {
        (*control).initialize_control_tree();
    }
    return control;
}

} // namespace gui_forms
