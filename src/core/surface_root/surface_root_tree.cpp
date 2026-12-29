#include "../collections/vector.hpp"
#include "gui_forms/detail/environment.hpp"
#include "../collections/array.hpp"
#include "../control/control/control_tree_access.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../failure/fail_fast.hpp"
#include "model_sign/model_sign_state.hpp"
#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/help/help_request/help_request.hpp"
#include "gui_forms/semantics/contracts/semantic_contracts.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "tool_tips/tool_tip_presenter.hpp"
#include "../semantics/relations/semantic_relations.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "../dispatcher/state/dispatcher_state.hpp"
#include "../failure/proven_calls.hpp"
#include "../drag_engine/drag_engine.hpp"
#include "../display/chunk/display_chunk.hpp"
#include "../image/picture_decode_queue.hpp"
#include "../resources/page_files/page_file_requests.hpp"
#include "../display/frame_plan/frame_plan.hpp"
#include "../display/paint_list/paint_list_writer.hpp"
#include "engines/engine_recorders.hpp"
#include "../control/control/control_tree_walk.hpp"
#include "../tracker/parts/specified_parts.hpp"
#include "../tracker/presenter/presenter_records.hpp"
#include "../display/recording_painter/recording_painter.hpp"
#include "../display/replay/replay_display_chunk.hpp"
#include "../scheduler/request/scheduled_frame_request.hpp"
#include "accelerator/accelerator_attachment.hpp"
#include "overlay/overlay_attachment.hpp"
#include "interaction/interaction_state.hpp"
#include "../control/control/inline_restyle.hpp"
#include "../engine/theme_compiler/control_inline_style.hpp"
#include "../host/session/session_directory.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <iterator>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <stxlib/inline_vector.hpp>
#include <stxlib/threads.hpp>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace gui_forms {

namespace {

// The control a record the segment holds belongs to; null for a slot
// released since (the segment answered null).
[[nodiscard]] Control* control_in(detail::tracker::Record* record) noexcept {
    if (record == nullptr) {
        return nullptr;
    }
    Control& control = detail::ControlTreeAccess::control_of(*record);
    return &control;
}

// The tracker link of `control`: the segment that indexes it and its slot
// there, which the root writes at attach and clears at detach and forget.
[[nodiscard]] detail::tracker::Link& tracker_link(Control& control) noexcept {
    detail::tracker::Record& record = detail::ControlTreeAccess::record(control);
    detail::tracker::Link& link = detail::tracker::link_of(record);
    return link;
}

// Whether the invalidation trace is on (SurfaceRoot::invalidation_traced):
// the layout mark's own line is part of it.
bool layout_invalidation_traced() noexcept {
    return SurfaceRoot::invalidation_traced();
}

// Whether GUI_FORMS_TRACE_PRESS was set when the first press was traced:
// then every primary press's trace (SurfaceRoot::last_press_trace) is also
// written to stderr, one line. Read once, as above.
bool press_traced() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return false;
#else
    static const bool traced = gui_forms::detail::environment_value("GUI_FORMS_TRACE_PRESS") != nullptr;
    return traced;
#endif
}

const char* press_outcome_name(PressOutcome outcome) noexcept {
    switch (outcome) {
    case PressOutcome::no_target: return "no_target";
    case PressOutcome::preview_handled: return "preview_handled";
    case PressOutcome::focus_refused: return "focus_refused";
    case PressOutcome::delivered: return "delivered";
    case PressOutcome::none:
    default: return "none";
    }
}

constexpr std::uint32_t maximum_layout_passes = 4;
constexpr std::uint32_t maximum_semantic_snapshot_passes = 4;
// A hit test repeats while a hit-test callback changes the tree under it
// (audit B11: its own bound, no longer the semantic snapshot's).
constexpr std::uint32_t maximum_hit_test_passes = 4;

[[nodiscard]] stxlib::Optional<char32_t> physical_mnemonic(
    std::uint32_t physical_key) noexcept {
    // USB HID keyboard usages are contiguous for A-Z and for 1-9,0.
    if (physical_key >= 0x04U && physical_key <= 0x1DU) {
        return stxlib::Optional<char32_t>::of(U'a' + static_cast<char32_t>(physical_key - 0x04U));
    }
    if (physical_key >= 0x1EU && physical_key <= 0x26U) {
        return stxlib::Optional<char32_t>::of(U'1' + static_cast<char32_t>(physical_key - 0x1EU));
    }
    if (physical_key == 0x27U) {
        return stxlib::Optional<char32_t>::of(U'0');
    }
    return stxlib::Optional<char32_t>::none();
}

// The position after `visited` (found at `position`) in `parent`'s child
// list, for a walk that indexes the live list instead of copying it (audit
// N84). When the list changed since `revision` (a callback added, removed
// or reordered children), the walk goes on after `visited` where it now
// stands, or at `position` when it left the list; `revision` takes the
// list's new revision.
std::size_t next_child_position(const Control& parent, const Control* visited, std::size_t position,
                                std::uint64_t& revision) noexcept {
    if (parent.children_revision() == revision) {
        return position + 1U;
    }
    revision = parent.children_revision();
    const Control::ChildView children = parent.children();
    for (std::size_t index = 0U; index < children.size(); ++index) {
        if (children[index].get() == visited) {
            return index + 1U;
        }
    }
    return position;
}

// `control`'s arranged bounds placed through its parent's window frame
// (stage VA: a uniform scale and a translation).
Rect placed_bounds(const Control& control, const ScaleFrame& parent_frame) noexcept {
    // The committed bounds: a descent reads them as they are, never laying
    // out (arranged_bounds() would).
    const Rect arranged = control.committed_arranged_bounds();
    const Rect placed = frame_to_outer(parent_frame, arranged);
    return placed;
}

// `control`'s window frame, from its parent's: its position, at the
// parent's scale.
ScaleFrame local_frame_at(const Control& control, const ScaleFrame& parent_frame) noexcept {
    const Rect arranged = control.committed_arranged_bounds();
    const ScaleFrame position{Point{arranged.x, arranged.y}, 1.0};
    const ScaleFrame frame = compose_frames(parent_frame, position);
    return frame;
}

// The frame `control`'s children are placed through, from its own window
// frame: its content frame inside it (identity unless the window carries
// out a contain or cover of its viewport).
ScaleFrame children_frame_at(const Control& control, const ScaleFrame& local_frame) noexcept {
    const ScaleFrame frame = compose_frames(local_frame, control.content_frame());
    return frame;
}

// `outsets` (logical units of a control) as long as they are seen through a
// frame of `scale`, never shorter than they are: a damage grown by them
// stays on the safe side under a contain, and covers them under a cover.
Insets outsets_at_scale(Insets outsets, double scale) noexcept {
    const double factor = std::max(scale, 1.0);
    const Insets scaled{outsets.left * factor, outsets.top * factor, outsets.right * factor, outsets.bottom * factor};
    return scaled;
}

// Whether `candidate` is `root` or inside it. Walks up from the candidate
// (audit N78): the cost is the candidate's depth, not the root's subtree.
bool contains_control(const Control::Ptr& root, const Control::Ptr& candidate) {
    if (!root || !candidate) {
        return false;
    }
    if (root == candidate) {
        return true;
    }
    const bool inside = (*root).contains(*candidate);
    return inside;
}

bool single_allowed_effect(DragEffect effect, DragEffect allowed) noexcept {
    return effect != DragEffect::none &&
           (effect == DragEffect::copy || effect == DragEffect::move ||
            effect == DragEffect::link) &&
           has_drag_effect(allowed, effect);
}

// Whether the window that `lifetime` named when `presenting` was read has
// since been destroyed: a raiser closed it. Nothing of the SurfaceRoot may be
// touched then (A-gf-core-17-F1).
bool window_destroyed(const detail::WindowLifetime& lifetime, const Window* presenting) noexcept {
    const bool destroyed = lifetime.window != presenting;
    return destroyed;
}

// A drag route's result from its event alone, for a route whose window a
// raiser destroyed.
DragDispatchResult drag_result_of(const DragEvent& event) noexcept {
    DragDispatchResult result;
    result.handled = event.handled;
    if (single_allowed_effect(event.accepted_effect, event.allowed_effects)) {
        result.accepted_effect = event.accepted_effect;
    }
    return result;
}

double bounded_visual_outset(double value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0, 16384.0) : 0.0;
}

// `bounds` (window coordinates) grown by the bounded `outsets`.
Rect visual_bounds_at(Rect bounds, Insets outsets) noexcept {
    const Insets bounded{bounded_visual_outset(outsets.left), bounded_visual_outset(outsets.top),
                         bounded_visual_outset(outsets.right), bounded_visual_outset(outsets.bottom)};
    const Rect result{bounds.x - bounded.left, bounds.y - bounded.top,
                      bounds.width + bounded.left + bounded.right,
                      bounds.height + bounded.top + bounded.bottom};
    return result;
}

// Along one axis at `scale`: whether every device pixel that painting
// clipped to [from, to) can touch lies among the pixels an opaque fill of
// [cover_from, cover_to) paints. Painting rounds each edge to the nearest
// device pixel, halves upward (owner decision L-Q8, detail::snap_device_edge);
// an edge within a 64th of a pixel of a half is taken both ways, which
// absorbs the rounding of translated coordinates. No pixel lies beyond
// `extent`.
bool cover_spans_axis(const double cover_from, const double cover_to, const double from, const double to,
                      const double scale, const double extent) noexcept {
    constexpr double tolerance = 1.0 / 64.0;
    const double first = std::max(0.0, std::floor(from * scale + 0.5 - tolerance));
    const double end = std::min(std::ceil(extent * scale), std::floor(to * scale + 0.5 + tolerance));
    if (end <= first) {
        return true;
    }
    const double covered_first = std::floor(cover_from * scale + 0.5 + tolerance);
    const double covered_end = std::floor(cover_to * scale + 0.5 - tolerance);
    const bool spans = covered_first <= first && end <= covered_end;
    return spans;
}

// Whether an opaque fill of `cover` paints every device pixel that painting
// clipped to `damage` can touch, in a client area of `client` at `scale`.
bool cover_spans(const Rect cover, const Rect damage, const double scale, const Size client) noexcept {
    if (!cover.finite() || !damage.finite() || !std::isfinite(scale) || scale <= 0.0) {
        return false;
    }
    const bool across = cover_spans_axis(cover.left(), cover.right(), damage.left(), damage.right(), scale,
                                         client.width);
    const bool down = cover_spans_axis(cover.top(), cover.bottom(), damage.top(), damage.bottom(), scale,
                                       client.height);
    return across && down;
}

[[nodiscard]] bool current_semantic_identity(
    const Control::Ptr& control, const Control* expected_parent,
    const SurfaceRoot* owner) noexcept {
    return control && (*control).is_alive() &&
           (*control).attached_surface_root() == owner &&
           (*control).parent().get() == expected_parent;
}

// One level of a walk over a control's virtual semantic children: the
// list being walked and the next node in it.
struct VirtualNodeFrame final {
    std::vector<SemanticNode>* nodes{nullptr};
    std::size_t next{0U};
};

// Open frames, innermost last; a push past the depth refuses.
using VirtualNodeFrames = stxlib::InlineVector<VirtualNodeFrame, maximum_virtual_semantic_depth>;

// Checks a control's virtual children before they join the snapshot, in
// fixed storage of one frame per level (HOUSE_STYLE section 1): every
// stable ID, and the panel a node names as controlled, follow the StableId
// segment rule like a control's (hosts and theme selectors address them
// the same way), and no node nests past maximum_virtual_semantic_depth.
// Then gives each node published with runtime ID zero the one its stable
// ID gives, so every node of a snapshot has a nonzero runtime ID (hosts
// keep zero for the window's own object). No stable ID repeats within the
// control: every host keys a published node by the control and the node's
// ID, so a repeat would make a node its ancestor's object, its own parent
// (audit 2026-12-20 L05-007); unique here, the key is unique in every host.
// Throws std::invalid_argument naming the publishing control, before
// assigning any runtime ID.
void validate_virtual_children(const Control& owner, std::vector<SemanticNode>& roots) {
    VirtualNodeFrames frames{};
    std::vector<std::string_view> seen{};
    for (std::int32_t pass = 0; pass < 2; ++pass) {
        const bool assigning = pass == 1;
        frames.clear();
        static_cast<void>(frames.push(VirtualNodeFrame{&roots, 0U}));
        for (VirtualNodeFrame* top = frames.last(); top != nullptr; top = frames.last()) {
            VirtualNodeFrame& frame = *top;
            if (frame.next == (*frame.nodes).size()) {
                frames.remove_last();
                continue;
            }
            SemanticNode& node = (*frame.nodes)[frame.next];
            ++frame.next;
            if (assigning) {
                if (node.runtime_id == 0U) {
                    node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
                }
            } else {
                const bool valid = valid_stable_id(node.stable_id) &&
                                   (node.controlled_panel.empty() || valid_stable_id(node.controlled_panel));
                if (!valid) {
                    const std::string_view shown = valid_stable_id(node.stable_id)
                        ? std::string_view(node.controlled_panel) : std::string_view(node.stable_id);
                    throw std::invalid_argument("GUI.Forms control \"" + std::string(owner.stable_id().value()) +
                                                "\" published a semantic node ID \"" +
                                                std::string(shown.substr(0U, 80U)) +
                                                "\" that is not '.'-separated segments of lowercase ASCII letters "
                                                "and digits joined by single '-'");
                }
                seen.push_back(node.stable_id);
                if (!node.children.empty() && frames.full()) {
                    throw std::invalid_argument("GUI.Forms control \"" + std::string(owner.stable_id().value()) +
                                                "\" published semantic nodes nested deeper than " +
                                                std::to_string(maximum_virtual_semantic_depth) + " levels");
                }
            }
            if (node.children.empty()) {
                continue;
            }
            static_cast<void>(frames.push(VirtualNodeFrame{&node.children, 0U}));
        }
        if (!assigning) {
            std::sort(seen.begin(), seen.end());
            const std::vector<std::string_view>::const_iterator repeated = std::adjacent_find(seen.begin(), seen.end());
            if (repeated != seen.end()) {
                throw std::invalid_argument("GUI.Forms control \"" + std::string(owner.stable_id().value()) +
                                            "\" published the semantic node ID \"" +
                                            std::string((*repeated).substr(0U, 80U)) +
                                            "\" more than once; a control's node IDs are unique");
            }
        }
    }
}

// Focus held by controls that the semantic tree does not publish as nodes of
// their own and that therefore belong to the node of their nearest exposed
// ancestor: a composite's inner editor, splitter or other part.
struct HiddenFocus final {
    // A hidden control that can take focus now (focusable, visible, enabled).
    bool focusable{};
    // The focused control is a hidden one.
    bool focused{};
};

// Records `control` itself as a hidden control.
void note_hidden_control(const Control::Ptr& control, const Control::Ptr& focused, HiddenFocus& hidden) {
    if ((*control).focusable.read() && (*control).eligible_for_input()) {
        hidden.focusable = true;
    }
    if (control == focused) {
        hidden.focused = true;
    }
}

// Records every visible control below `control`, all of which are hidden
// because `control`'s node does not include its descendants.
void note_hidden_subtree(const Control::Ptr& control, const Control::Ptr& focused, HiddenFocus& hidden) {
    stx::Vector<Control::Ptr> pending = stx::Vector<Control::Ptr>::snapshot((*control).children());
    while (!pending.empty()) {
        const Control::Ptr current = pending.take_last();
        if (!current || !(*current).is_alive() || !(*current).effectively_visible()) {
            continue;
        }
        note_hidden_control(current, focused, hidden);
        const Control::ChildView children = (*current).children();
        if (pending.append(std::span<const Control::Ptr>(children.data(), children.size())).failed()) {
            throw std::bad_alloc();
        }
    }
}

// Marks every node of `nodes` (a control's virtual children) and below whose
// bounds lie wholly outside `shown`, the window region the publishing
// control shows its content in. Bounded by maximum_virtual_semantic_depth,
// which validate_virtual_children checked.
// recursion-bound: maximum_virtual_semantic_depth; stack 96 bytes per level
void mark_clipped_virtual_nodes(std::vector<SemanticNode>& nodes, Rect shown) noexcept {
    for (SemanticNode& node : nodes) {
        if (!node.bounds.empty() && Rect::intersection(node.bounds, shown).empty()) {
            node.clipped = true;
        }
        mark_clipped_virtual_nodes(node.children, shown);
    }
}

// Adds the actions the window publishes itself (semantic_types.hpp): custom
// on a node with custom actions, scroll on a node that scrolls.
void add_window_actions(SemanticNode& node) {
    const bool customs = !node.custom_actions.empty() &&
                         std::find(node.actions.begin(), node.actions.end(), SemanticAction::custom) == node.actions.end();
    if (customs) {
        node.actions.push_back(SemanticAction::custom);
    }
    const bool scrolls = semantic_node_scrolls(node) &&
                         std::find(node.actions.begin(), node.actions.end(), SemanticAction::scroll) == node.actions.end();
    if (scrolls) {
        node.actions.push_back(SemanticAction::scroll);
    }
}

// add_window_actions over a control's virtual children and below. Bounded by
// maximum_virtual_semantic_depth, which validate_virtual_children checked.
// recursion-bound: maximum_virtual_semantic_depth; stack 64 bytes per level
void add_virtual_window_actions(std::vector<SemanticNode>& nodes) {
    for (SemanticNode& node : nodes) {
        add_window_actions(node);
        add_virtual_window_actions(node.children);
    }
}

// Radio buttons are grouped by their container, as in Windows Forms: a
// container with no role of its own whose nodes are all radio buttons
// publishes the radio_group role (append_semantic_nodes). A container with
// a role of its own, or with other nodes beside its radio buttons, keeps
// its node (if any) and holds its radio buttons in a radio_group node:
// this one, a virtual node named after the container, put where the first
// of them was. `radios` holds the positions in `children` of the radio
// buttons' nodes, ascending.
void group_radio_buttons(const Control& container, std::span<const std::size_t> radios,
                         std::vector<SemanticNode>& children, std::size_t& count) {
    SemanticNode group;
    const std::string_view container_id = container.stable_id().value();
    group.stable_id = container_id.empty() ? std::to_string(container.runtime_id().value) : std::string(container_id);
    group.stable_id += ".radio-group";
    group.runtime_id = virtual_semantic_runtime_id(group.stable_id);
    group.role = SemanticRole::radio_group;
    group.states = SemanticState::visible;
    if (container.effectively_enabled()) {
        group.states |= SemanticState::enabled;
    }
    group.clipped = true;
    group.children.reserve(radios.size());
    for (const std::size_t position : radios) {
        SemanticNode& radio = children[position];
        group.bounds = Rect::united(group.bounds, radio.bounds);
        group.clipped = group.clipped && radio.clipped;
        group.children.push_back(std::move(radio));
    }
    // Moved-from nodes leave from the back, so each position still names
    // its node when it is erased.
    for (std::size_t index = radios.size(); index > 1U; --index) {
        // index: index runs from radios.size() down to 2.
        children.erase(children.begin() + static_cast<std::ptrdiff_t>(radios[index - 1U]));
    }
    children[radios[0]] = std::move(group);
    ++count;
}

// The virtual node `stable_id` among `nodes` and their descendants; null
// for none. Adopted control nodes below a virtual node are searched too.
// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; 48 bytes per level
SemanticNode* find_virtual_node(std::vector<SemanticNode>& nodes, std::string_view stable_id) noexcept {
    for (SemanticNode& node : nodes) {
        if (node.stable_id == stable_id) {
            return &node;
        }
        SemanticNode* const found = find_virtual_node(node.children, stable_id);
        if (found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

// A direct child control's nodes, descendants[first, first + length), that
// its parent places under one of its virtual children (parent_id).
struct AdoptedRange final {
    std::size_t first{};
    std::size_t length{};
    std::string parent_id;
};

// Moves each adopted range out of `descendants` into the virtual node it
// names (Control::semantic_virtual_parent_of), last range first so the
// earlier ranges keep their places; the radio positions follow, and a radio
// moved away leaves them. A range naming no virtual node stays.
void adopt_into_virtual_nodes(std::vector<AdoptedRange>& ranges,
                              std::vector<SemanticNode>& virtual_children,
                              std::vector<SemanticNode>& descendants,
                              std::vector<std::size_t>& radios) {
    for (std::size_t index = ranges.size(); index > 0U; --index) {
        // index: index runs from ranges.size() down to 1.
        const AdoptedRange& range = ranges[index - 1U];
        SemanticNode* const parent = find_virtual_node(virtual_children, range.parent_id);
        if (parent == nullptr || range.length == 0U) {
            continue;
        }
        const std::ptrdiff_t first = static_cast<std::ptrdiff_t>(range.first);
        const std::ptrdiff_t end = first + static_cast<std::ptrdiff_t>(range.length);
        // Each range was recorded over descendants, and the later ranges left first.
        // index: [first, end) still lies in descendants.
        const std::vector<SemanticNode>::iterator range_begin = descendants.begin() + first;
        // index: as above.
        const std::vector<SemanticNode>::iterator range_end = descendants.begin() + end;
        (*parent).children.insert((*parent).children.end(), std::make_move_iterator(range_begin),
                                  std::make_move_iterator(range_end));
        descendants.erase(range_begin, range_end);
        std::vector<std::size_t> kept{};
        for (const std::size_t radio : radios) {
            if (radio < range.first) {
                kept.push_back(radio);
            } else if (radio >= range.first + range.length) {
                kept.push_back(radio - range.length);
            }
        }
        radios = std::move(kept);
    }
}

// Appends `control`'s semantic node, or, for a control that is not exposed,
// the nodes below it, to `destination`. `hidden` receives the focus held by
// `control` and the controls below it when they publish no node of their
// own, for the nearest exposed ancestor's node; an exposed control's node
// takes the focus of its own hidden controls and reports nothing upward.
// `shown` is the window region the ancestors leave visible (their child
// viewports, intersected); a node wholly outside it is clipped.
// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 1200 bytes per level
void append_semantic_nodes(const Control::Ptr& control,
                           const Control* expected_parent,
                           const SurfaceRoot* owner,
                           const Control::Ptr& focused,
                           std::vector<SemanticNode>& destination,
                           std::size_t& count,
                           HiddenFocus& hidden,
                           Rect shown) {
    if (!current_semantic_identity(control, expected_parent, owner) ||
        !(*control).effectively_visible()) {
        return;
    }
    SemanticDescriptor descriptor = (*control).semantic_descriptor();
    if (!current_semantic_identity(control, expected_parent, owner)) {
        return;
    }
    (*control).apply_provider_semantics(descriptor);
    const ScaleFrame seen = (*control).window_frame();
    const Rect own_bounds = frame_to_outer(seen, (*control).client_rectangle());
    const Rect inner_shown = Rect::intersection(shown, frame_to_outer(seen, detail::ControlTreeAccess::child_viewport_rectangle(*control)));
    std::vector<SemanticNode> descendants;
    HiddenFocus inner;
    // Where in `descendants` the nodes of the direct child radio buttons are.
    std::vector<std::size_t> radios;
    // The children's nodes that go under a virtual child of this control.
    std::vector<AdoptedRange> adopted;
    if (!descriptor.exposed || descriptor.include_descendants) {
        std::uint64_t revision = (*control).children_revision();
        for (std::size_t position = 0U; position < (*control).children().size();) {
            const Control::Ptr child = (*control).children()[position];
            if (current_semantic_identity(child, control.get(), owner)) {
                const std::size_t before = descendants.size();
                append_semantic_nodes(child, control.get(), owner, focused,
                                      descendants, count, inner, inner_shown);
                std::string adopter = (*control).semantic_virtual_parent_of(*child);
                if (!adopter.empty() && descendants.size() > before) {
                    adopted.push_back(AdoptedRange{.first = before,
                                                   .length = descendants.size() - before,
                                                   .parent_id = std::move(adopter)});
                }
                const bool radio = descendants.size() == before + 1U &&
                                   descendants.back().runtime_id == (*child).runtime_id().value &&
                                   descendants.back().role == SemanticRole::radio_button;
                if (radio) {
                    radios.push_back(before);
                }
            }
            position = next_child_position(*control, child.get(), position, revision);
        }
        if (!current_semantic_identity(control, expected_parent, owner)) {
            return;
        }
        std::vector<SemanticNode> virtual_children =
            (*control).semantic_virtual_children();
        if (!current_semantic_identity(control, expected_parent, owner)) {
            return;
        }
        validate_virtual_children(*control, virtual_children);
        (*control).apply_provider_child_semantics(virtual_children);
        add_virtual_window_actions(virtual_children);
        mark_clipped_virtual_nodes(virtual_children, inner_shown);
        adopt_into_virtual_nodes(adopted, virtual_children, descendants, radios);
        count += virtual_children.size();
        descendants.insert(descendants.end(),
                            std::make_move_iterator(virtual_children.begin()),
                            std::make_move_iterator(virtual_children.end()));
    }
    // The radio buttons' container is their group (group_radio_buttons): it
    // publishes the radio_group role when it has no role of its own (it
    // publishes no node, or a generic one) and holds nothing but them; else
    // a radio_group node holds them below its own, beside its other nodes.
    if (!radios.empty() && descriptor.role != SemanticRole::radio_group) {
        const bool roleless = !descriptor.exposed || descriptor.role == SemanticRole::generic;
        if (roleless && radios.size() == descendants.size()) {
            descriptor.exposed = true;
            descriptor.role = SemanticRole::radio_group;
        } else {
            group_radio_buttons(*control, radios, descendants, count);
        }
    }
    if (!descriptor.exposed) {
        // The nodes take the place of this control's, so its language
        // reaches those that set none, as it would through its node.
        if (!descriptor.language.empty()) {
            for (SemanticNode& descendant : descendants) {
                if (descendant.language.empty()) {
                    descendant.language = descriptor.language;
                }
            }
        }
        destination.insert(destination.end(),
                           std::make_move_iterator(descendants.begin()),
                           std::make_move_iterator(descendants.end()));
        note_hidden_control(control, focused, hidden);
        if (inner.focusable) {
            hidden.focusable = true;
        }
        if (inner.focused) {
            hidden.focused = true;
        }
        return;
    }
    if (!descriptor.include_descendants) {
        note_hidden_subtree(control, focused, inner);
    }
    SemanticNode node;
    node.runtime_id = (*control).runtime_id().value;
    node.stable_id = std::string((*control).stable_id().value());
    node.role = descriptor.role;
    node.name = descriptor.name;
    node.value = descriptor.value;
    node.description = descriptor.description;
    node.numeric_value = descriptor.numeric_value;
    node.minimum_value = descriptor.minimum_value;
    node.maximum_value = descriptor.maximum_value;
    node.position_in_set = descriptor.position_in_set;
    node.set_size = descriptor.set_size;
    // A run's member publishes its place in the run (gui-study item 19)
    // unless its control publishes a set of its own.
    const OperatorFacts operated = read_operator_facts(*control);
    if (operated.run_size != 0U && node.position_in_set.absent() && node.set_size.absent()) {
        node.position_in_set = stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(operated.run_position));
        node.set_size = stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(operated.run_size));
    }
    node.has_popup = descriptor.has_popup;
    node.controlled_panel = descriptor.controlled_panel;
    node.orientation = descriptor.orientation;
    node.level = descriptor.level;
    node.modal = descriptor.modal;
    node.row_index = descriptor.row_index;
    node.column_index = descriptor.column_index;
    node.row_count = descriptor.row_count;
    node.column_count = descriptor.column_count;
    node.access_key = descriptor.access_key;
    node.small_step = descriptor.small_step;
    node.large_step = descriptor.large_step;
    node.text_selection = descriptor.text_selection;
    node.multiline = descriptor.multiline;
    node.announces_on_appearance = descriptor.announces_on_appearance;
    node.unit = descriptor.unit;
    node.labelled_by = descriptor.labelled_by;
    node.validation_message = descriptor.validation_message;
    node.dialog_button = descriptor.dialog_button;
    node.label_for = descriptor.label_for;
    node.placeholder = descriptor.placeholder;
    node.assertive = descriptor.assertive;
    node.shortcuts = std::move(descriptor.shortcuts);
    node.language = std::move(descriptor.language);
    node.current_length = descriptor.current_length;
    node.maximum_length = descriptor.maximum_length;
    node.described_by = std::move(descriptor.described_by);
    node.error_by = std::move(descriptor.error_by);
    node.controlled_nodes = std::move(descriptor.controlled_nodes);
    node.item_status = std::move(descriptor.item_status);
    node.item_type = std::move(descriptor.item_type);
    node.landmark = descriptor.landmark;
    node.peripheral = descriptor.peripheral;
    node.custom_actions = std::move(descriptor.custom_actions);
    node.scroll = descriptor.scroll;
    // The command's chords as its window binds them now, so a rebinding
    // reaches the node at the next settle (item 3).
    if (owner != nullptr) {
        (*owner).replace_command_shortcuts(*control, node.shortcuts);
    }
    // Debug builds: where the control was made (item 17).
    const char* const made_in = (*control).creation_file();
    if (made_in != nullptr) {
        node.source_file = made_in;
        node.source_line = (*control).creation_line();
    }
    // The window's accept and cancel buttons are its dialog's, whatever
    // their control publishes (M9: the core no longer walks the controls).
    if (owner != nullptr && node.dialog_button == SemanticDialogButton::none) {
        if (control == (*owner).accept_button()) {
            node.dialog_button = SemanticDialogButton::accept;
        } else if (control == (*owner).cancel_button()) {
            node.dialog_button = SemanticDialogButton::cancel;
        }
    }
    node.tool_tip = (*control).tool_tip_text.read();
    node.bounds = own_bounds;
    node.effective_scale = seen.scale;
    node.clipped = !own_bounds.empty() && Rect::intersection(own_bounds, shown).empty();
    if (!current_semantic_identity(control, expected_parent, owner)) {
        return;
    }
    node.states |= descriptor.states;
    if ((*control).effectively_enabled()) {
        node.states |= SemanticState::enabled;
    }
    node.states |= SemanticState::visible;
    // A node is focusable when its control is, or when a control it hides
    // (one that publishes no node of its own) can take focus; it is focused
    // while focus is on its control or on such a hidden control.
    if ((*control).focusable.read() || inner.focusable) {
        node.states |= SemanticState::focusable;
    }
    if (control == focused || inner.focused) {
        node.states |= SemanticState::focused;
    }
    node.actions = descriptor.actions;
    add_window_actions(node);
    node.children = std::move(descendants);
    destination.push_back(std::move(node));
    ++count;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
bool dispatch_semantic_child_action(Control::Ptr control,
                                    std::string_view stable_id,
                                    SemanticAction action,
                                    std::string_view value) {
    if (!control || !(*control).effectively_visible() ||
        !(*control).effectively_enabled()) {
        return false;
    }
    SurfaceRoot* const owner = (*control).attached_surface_root();
    // A custom action the control set for one of its children runs its
    // binding (item 11); one it lists no longer is refused there and
    // offered to the control's own handler.
    if (action == SemanticAction::custom && owner != nullptr &&
        (*control).perform_semantic_child_custom_action(*owner, stable_id, value)) {
        return true;
    }
    if (!(*control).is_alive() || (*control).attached_surface_root() != owner) {
        return false;
    }
    // Held: `control` is held by value; `owner` is compared after, never read.
    if (detail::call_out_held_to(&Control::on_semantic_child_action, *control, stable_id, action, value)) {
        return true;
    }
    if (!(*control).is_alive() || (*control).attached_surface_root() != owner) {
        return false;
    }
    const stx::Vector<Control::Ptr> children = stx::Vector<Control::Ptr>::snapshot((*control).children());
    for (const Control::Ptr& child : children.view()) {
        if (!child || !(*child).is_alive() || (*child).parent() != control ||
            (*child).attached_surface_root() != owner) {
            continue;
        }
        if (dispatch_semantic_child_action(child, stable_id, action, value)) {
            return true;
        }
    }
    return false;
}

// Whether `control` is the F6 region `region` or lies inside it.
bool region_holds(const Control& region, const Control& control) noexcept {
    const bool held = &region == &control || region.contains(control);
    return held;
}

// Whether two F6 regions are the same control or one is inside the other,
// which the region list refuses.
bool regions_nest(const Control& first, const Control& second) noexcept {
    const bool nest = region_holds(first, second) || region_holds(second, first);
    return nest;
}

// Marks the control the layout pass is arranging, for the life of its
// arrange and on_layout calls (SurfaceRoot::refuse_arrange_outside_slot):
// it restores the mark it found on every exit. It borrows the window's
// mark field.
struct ArrangingMark final {
    const Control*& control;
    const Control* previous_control{};

    ~ArrangingMark() { control = previous_control; }
};

// Marks the control whose display chunk is being recorded, for the theme
// engine (T2 E6), for the life of one recording: it restores the marks it
// found on every exit. It borrows the window's two mark fields.
struct RecordingMark final {
    const Control*& control;
    detail::RecordingPainter*& painter;
    const Control* previous_control{};
    detail::RecordingPainter* previous_painter{};

    ~RecordingMark() {
        control = previous_control;
        painter = previous_painter;
    }
};

// The events a window raises through the C ABI (SurfaceRoot::append_interactions),
// in declaration order, then the later additions in the order they came
// (interaction_at's indices never move). The rest of Window's events stay
// C++-only until a consumer needs them; declaring one later is a minor ABI
// addition.
constexpr stx::Array<InteractionDeclaration, 12> window_interactions{{
    {.name = "active_changed", .payload = "bool", .mutable_payload = false},
    {.name = "backdrop_changed", .payload = "WindowBackdropGrant", .mutable_payload = false},
    {.name = "dialog_result_changed", .payload = "DialogResult", .mutable_payload = false},
    {.name = "focused_control_changed", .payload = "FocusedControlChange", .mutable_payload = false},
    {.name = "help_requested", .payload = "HelpRequestEvent", .mutable_payload = true},
    {.name = "key_down", .payload = "KeyEventArgs", .mutable_payload = true},
    {.name = "key_press", .payload = "KeyPressEventArgs", .mutable_payload = true},
    {.name = "key_state_changed", .payload = "KeyStateChange", .mutable_payload = false},
    {.name = "key_up", .payload = "KeyEventArgs", .mutable_payload = true},
    {.name = "presentation_changed", .payload = "PresentationSettings", .mutable_payload = false},
    {.name = "theme_changed", .payload = "Theme", .mutable_payload = false},
    // Since C ABI 1.6: the multiple document interface (DK decisions 60 to 63).
    {.name = "mdi_child_activate", .payload = "MdiChildActivation", .mutable_payload = false},
}};

// A slot moved at the same size (layout-on-change): the placed box and the
// granted slot have exactly the same extent and another origin. Exact, as
// the slot is copied into the box when it is placed: a placement makes them
// equal, so the pass converges.
[[nodiscard]] bool moved_at_same_size(const Rect placed, const Rect granted) noexcept {
    const bool same_size = placed.width == granted.width && placed.height == granted.height;
    const bool moved = placed.x != granted.x || placed.y != granted.y;
    return same_size && moved;
}

} // namespace

void SurfaceRoot::FocusChangePublication::operator()() const {
    if (!control ||
        (focused ? !(*root).eligible(control)
                 : (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, (*root).segment())))) {
        return;
    }
    (*root).metrics_.record_callback_emitted();
    // A raiser may destroy the root itself (a focus_observed handler that
    // closes the window): the root is read only while its lifetime record
    // still names the window it named before the raisers.
    const std::shared_ptr<detail::WindowLifetime> lifetime = (*root).lifetime_;
    Window* const presenting = (*lifetime).window;
    // Gaining focus: on_enter, on_focus_changed, on_got_focus (its base
    // raises focus_observed). Losing it: on_focus_changed, on_lost_focus,
    // on_leave. A raiser may dispose the control; nothing more runs then.
    const detail::CallOutCaller caller = detail::CallOutCaller::of_window(lifetime, presenting);
    if (focused && !detail::call_out_to(caller, &detail::ControlTreeAccess::on_enter, *control)) {
        return;
    }
    if (!(*control).is_alive()) {
        return;
    }
    if (!detail::call_out_to(caller, &Control::on_focus_changed, *control, focused)) {
        return;
    }
    if ((*control).is_alive()) {
        if (focused) {
            if (!detail::call_out_to(caller, &detail::ControlTreeAccess::on_got_focus, *control)) {
                return;
            }
        } else {
            if (!detail::call_out_to(caller, &detail::ControlTreeAccess::on_lost_focus, *control)) {
                return;
            }
        }
    }
    if (!focused && (*control).is_alive() &&
        !detail::call_out_to(caller, &detail::ControlTreeAccess::on_leave, *control)) {
        return;
    }
    if (window_destroyed(*lifetime, presenting) || !(*control).is_alive()) {
        return;
    }
    if (!focused || (*root).eligible(control)) {
        const Dirty invalidation = detail::ControlTreeAccess::type_constants(*control).focus_invalidation;
        // A type whose focus change marks no paint is sampled here: its
        // published states hold focused and focus_visible (stage B, 2.5).
        if (!has_dirty(invalidation, Dirty::paint)) {
            detail::ControlTreeAccess::sample_published_states(*control);
            detail::ControlTreeAccess::sample_geometry_reports(*control);
        }
        // The paint part is a state mark, decided at the settle (stage C,
        // 2.6); the other kinds (semantics, accessibility) stay marks.
        (*control).invalidate(without_dirty(invalidation, Dirty::paint));
        if (has_dirty(invalidation, Dirty::paint) && (*control).is_alive()) {
            (*root).mark_states(*control);
        }
        if (focused) {
            (*root).reveal_focused(control);
        }
    } else {
        (*root).focused_.reset();
        (*root).note_focused_record(nullptr);
        detail::ControlTreeAccess::sample_published_states(*control);
        detail::ControlTreeAccess::sample_geometry_reports(*control);
    }
}

void SurfaceRoot::reveal_focused(const Control::Ptr& control) {
    // A control the window already shows whole is revealed: no pane moves.
    // Without this, the walk below hands each outer scroller the inner
    // scroller it found (so a tap on a button inside a pane scrolled to its
    // corner brought the whole pane into an outer view), and a control
    // larger than a viewport was glided to its start.
    if (shown_whole(*control)) {
        return;
    }
    Control::Ptr revealed = control;
    for (Control::Ptr ancestor = (*control).parent(); ancestor; ancestor = (*ancestor).parent()) {
        if (!(*ancestor).is_alive() || !detail::ControlTreeAccess::indexed_by(*ancestor, segment())) {
            return;
        }
        const bool scrolls = (*ancestor).reveal_focused_descendant(*revealed);
        if (scrolls) {
            revealed = ancestor;
        }
    }
}

void SurfaceRoot::FocusScopePublication::operator()() const {
    if (!owner || !(*owner).is_alive() || !detail::ControlTreeAccess::indexed_by(*owner, (*root).segment())) {
        return;
    }
    gui_forms::detail::call_out_last((*root).focus_scope_changed_, change);
}

void SurfaceRoot::PointerCapturePublication::operator()() const {
    if (!owner || !(*owner).is_alive() || !detail::ControlTreeAccess::indexed_by(*owner, (*root).segment())) {
        return;
    }
    gui_forms::detail::call_out_last((*root).pointer_capture_changed_, change);
}

void SurfaceRoot::ControlAvailabilityPublication::operator()() const {
    if (!control || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, (*root).segment())) {
        return;
    }
    gui_forms::detail::call_out_last((*root).control_availability_changed_, change);
}

template <typename InputEvent>
void SurfaceRoot::DeferredInputVisitor::operator()(InputEvent&& event) const {
    using EventType =
        std::remove_cv_t<std::remove_reference_t<InputEvent>>;
    if constexpr (std::is_same_v<EventType, PointerEvent>) {
        static_cast<void>((*root).dispatch_pointer(std::move(event)));
    } else if constexpr (std::is_same_v<EventType, KeyEvent>) {
        static_cast<void>((*root).dispatch_key(std::move(event)));
    } else if constexpr (std::is_same_v<EventType, TextInputEvent>) {
        static_cast<void>((*root).dispatch_text(std::move(event)));
    } else if constexpr (std::is_same_v<EventType, DragEvent>) {
        static_cast<void>((*root).dispatch_drag(std::move(event)));
    } else if constexpr (std::is_same_v<EventType, HostRelativeMotionEvent>) {
        static_cast<void>((*root).dispatch_relative_motion(event));
    } else if constexpr (std::is_same_v<EventType, GestureEvent>) {
        static_cast<void>((*root).dispatch_gesture(std::move(event)));
    } else if (event.owner.value != 0U) {
        static_cast<void>((*root).perform_semantic_action(
            event.owner, event.stable_id, event.action, event.value));
    } else {
        static_cast<void>((*root).perform_semantic_action(
            event.stable_id, event.action, event.value));
    }
}

ImageLoadResult SurfaceRoot::load_png(std::span<const std::byte> encoded) {
    require_root_thread("PNG resource load");
    return (*resources_).load_png(encoded);
}

namespace {

// A picture's arrival on the root's thread (load_png_async): its pixels
// loaded into the root's registry, then the caller told. The dispatcher
// runs it only while the root is alive and, owned, the owner is too.
struct PictureArrival final {
    SurfaceRoot* root{};
    std::shared_ptr<detail::DecodedPicture> picture{};
    SurfaceRoot::PngLoaded loaded{};

    void operator()() const {
        ImageLoadResult result = ImageLoadResult::failure((*picture).error);
        if ((*picture).error == ImageResourceError::none) {
            const std::uint64_t row_bytes = static_cast<std::uint64_t>((*picture).width) * 4U;
            result = (*root).load_bgra32_premultiplied((*picture).width, (*picture).height, row_bytes,
                                                       (*picture).pixels);
        }
        // The registry holds its own copy.
        (*picture).pixels = {};
        // The caller's exception goes on to the drain, which keeps it as
        // the work's fault (its channel); anything else fails fast.
        if (loaded) {
            detail::call_out_last_relaying("surface_root.png_loaded", loaded, result);
        }
    }
};

// Posts a decode's result from the queue's thread to the root's.
class PictureToRoot final : public detail::PictureDecodeDelivery {
public:
    PictureToRoot(std::shared_ptr<detail::DispatcherState> state, std::weak_ptr<const detail::DispatchOwner> owner,
                  const bool owned, SurfaceRoot* const root, SurfaceRoot::PngLoaded loaded)
        : state_(std::move(state)), owner_(std::move(owner)), owned_(owned), root_(root),
          loaded_(std::move(loaded)) {}

    void deliver(detail::DecodedPicture picture) noexcept override {
        try {
            PictureArrival arrival{};
            arrival.root = root_;
            arrival.picture = detail::make_library_shared<detail::DecodedPicture>(std::move(picture));
            arrival.loaded = std::move(loaded_);
            DispatchOperation operation{};
            // A closed or full dispatcher drops the picture: its window is
            // going, or the program has stopped draining its work.
            static_cast<void>(detail::post_dispatch_outcome(state_, owner_, owned_, std::move(arrival), false, true,
                                                            operation));
        } catch (const std::exception&) {
            // No room for the post: the picture is dropped, as a closed
            // window's would be.
        }
    }

private:
    std::shared_ptr<detail::DispatcherState> state_;
    std::weak_ptr<const detail::DispatchOwner> owner_;
    bool owned_{};
    SurfaceRoot* root_{};
    SurfaceRoot::PngLoaded loaded_;
};

// The root's held decodes sent to the queue as one batch, at the
// dispatcher turn after the one that asked for them
// (detail::flush_picture_decodes). The hold is the root's, and the root's
// dispatcher cancels this work before the root goes.
struct PictureDecodeFlush final {
    detail::PictureDecodeHold* held{};
    void operator()() const noexcept { detail::flush_picture_decodes(*held); }
};

} // namespace

void SurfaceRoot::load_png_async(std::vector<std::byte> encoded, PngLoaded loaded) {
    require_root_thread("PNG asynchronous load");
    load_png_async_for({}, false, std::move(encoded), nullptr, std::move(loaded));
}

void SurfaceRoot::load_png_async(const Control::Ptr& owner, std::vector<std::byte> encoded, PngLoaded loaded) {
    require_root_thread("PNG asynchronous load");
    if (!owner) {
        throw std::invalid_argument("GUI.Forms owned load_png_async requires a control");
    }
    load_png_async_for(owner, true, std::move(encoded), nullptr, std::move(loaded));
}

void SurfaceRoot::load_png_async(const Control::Ptr& owner, std::vector<std::byte> encoded,
                                 const PictureFitTarget& fit, PngLoaded loaded) {
    require_root_thread("PNG asynchronous load");
    if (!owner) {
        throw std::invalid_argument("GUI.Forms owned load_png_async requires a control");
    }
    load_png_async_for(owner, true, std::move(encoded), &fit, std::move(loaded));
}

void SurfaceRoot::load_png_async_for(std::weak_ptr<const detail::DispatchOwner> owner, const bool owned,
                                     std::vector<std::byte> encoded, const PictureFitTarget* const fit,
                                     PngLoaded loaded) {
    const ImageRegistryLimits limits = (*resources_).images().limits();
    std::unique_ptr<detail::PictureDecodeDelivery> delivery = std::make_unique<PictureToRoot>(
        dispatcher_state_, std::move(owner), owned, this, std::move(loaded));
    // Held until the next turn, so the pictures this turn asks for (files
    // that arrived together) decode side by side as one batch.
    if (!held_decodes_) {
        held_decodes_.reset(new detail::PictureDecodeHold());
    }
    detail::PictureDecodeHold& held = *held_decodes_;
    if (!detail::hold_picture_decode(held, encoded, limits, fit, delivery)) {
        return;
    }
    try {
        static_cast<void>(detail::post_dispatch(dispatcher_state_, {}, false, PictureDecodeFlush{&held}));
    } catch (const std::exception&) {
        // No turn to come (a closed or full dispatcher): sent now.
        detail::flush_picture_decodes(held);
    }
}

namespace {

// A page file's answer on the root's thread (request_page_file's owned
// form): handed to the caller and nothing else. The dispatcher runs it only
// while the root and the owner are alive and the owner is here.
struct PageFileArrival final {
    std::shared_ptr<PageFileAnswer> answer{};
    SurfaceRoot::PageFileLoaded loaded{};

    void operator()() const {
        // As PictureArrival: the drain keeps the caller's exception.
        if (loaded) {
            detail::call_out_last_relaying("surface_root.page_file_loaded", loaded, *answer);
        }
    }
};

// Posts a page file's answer from the page's main thread (or the
// requesting one) to the root's.
class PageFileToRoot final : public detail::PageFileDelivery {
public:
    PageFileToRoot(std::shared_ptr<detail::DispatcherState> state, std::weak_ptr<const detail::DispatchOwner> owner,
                   SurfaceRoot::PageFileLoaded loaded)
        : state_(std::move(state)), owner_(std::move(owner)), loaded_(std::move(loaded)) {}

    void deliver(PageFileAnswer answer) noexcept override {
        try {
            PageFileArrival arrival{};
            arrival.answer = detail::make_library_shared<PageFileAnswer>(std::move(answer));
            arrival.loaded = std::move(loaded_);
            DispatchOperation operation{};
            // A closed or full dispatcher drops the answer, as a picture's.
            static_cast<void>(detail::post_dispatch_outcome(state_, owner_, true, std::move(arrival), false, true,
                                                            operation));
        } catch (const std::exception&) {
            // No room for the post: the answer is dropped, as a closed
            // window's would be.
        }
    }

private:
    std::shared_ptr<detail::DispatcherState> state_;
    std::weak_ptr<const detail::DispatchOwner> owner_;
    SurfaceRoot::PageFileLoaded loaded_;
};

} // namespace

void SurfaceRoot::request_page_file(const Control::Ptr& owner, const std::string_view path, PageFileLoaded loaded) {
    require_root_thread("owned page file request");
    if (!owner) {
        throw std::invalid_argument("GUI.Forms owned request_page_file requires a control");
    }
    std::unique_ptr<detail::PageFileDelivery> delivery =
        std::make_unique<PageFileToRoot>(dispatcher_state_, owner, std::move(loaded));
    detail::request_page_file_for(path, std::move(delivery));
}

ImageLoadResult SurfaceRoot::load_bgra32_premultiplied(
    std::uint32_t width, std::uint32_t height, std::uint64_t row_bytes,
    std::span<const std::byte> pixels) {
    require_root_thread("BGRA resource load");
    return (*resources_).load_bgra32_premultiplied(
        width, height, row_bytes, pixels);
}

ImageLoadResult SurfaceRoot::replace_png(ImageId image,
                                    std::span<const std::byte> encoded) {
    require_root_thread("PNG resource replacement");
    // Repaints every window sharing the registry, this one included.
    ImageLoadResult result = (*resources_).replace_png(image, encoded);
    note_image_refusal("replace_png", image, result);
    return result;
}

void SurfaceRoot::note_image_refusal(std::string_view operation, ImageId image,
                                     const ImageLoadResult& result) noexcept {
    if (result.error != ImageResourceError::stale_image_id) {
        return;
    }
    metrics_.record_stale_image_refusals(operation, image.value, 1U);
}

namespace {

// Whether `chunk` draws `image` (an image, a region of one, or a pattern of
// one).
[[nodiscard]] bool chunk_draws_image(const detail::DisplayChunk& chunk, const ImageId image) noexcept {
    for (const detail::DisplayCommand& command : chunk.commands()) {
        switch (command.operation) {
        case detail::DisplayOperation::draw_image:
        case detail::DisplayOperation::draw_image_region:
        case detail::DisplayOperation::draw_image_region_sampled:
        case detail::DisplayOperation::draw_image_projected:
        case detail::DisplayOperation::fill_image_pattern:
            if (command.image == image) {
                return true;
            }
            break;
        // Every other operation draws no image.
        default: break;
        }
    }
    const detail::PaintList& list = chunk.paint_list();
    for (const detail::PaintItem& item : list.items()) {
        if (item.kind == detail::PaintItemKind::pixels && list.pixels(item).source == detail::PixelSource::image &&
            list.pixels(item).image == image) {
            return true;
        }
    }
    return false;
}

} // namespace

void SurfaceRoot::image_consumers(const ImageId image, std::vector<Control*>& consumers) const {
    // Who drew the image is recorded in each control's kept chunk: the
    // segment's live slots are read, no walk of the tree.
    for (std::uint32_t index = 0U; index < segment_.slot_count(); ++index) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) {
            continue;
        }
        Control& control = detail::ControlTreeAccess::control_of(*record);
        const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(control);
        if (chunk && chunk_draws_image(*chunk, image)) {
            consumers.push_back(&control);
        }
    }
}

void SurfaceRoot::repaint_for_image_replacement(const ImageId image) {
    std::vector<Control*> consumers{};
    image_consumers(image, consumers);
    for (Control* const consumer : consumers) {
        const Rect bounds = paint_damage_bounds_of(*consumer);
        if (!bounds.empty()) {
            add_damage_all_planes(bounds);
        }
    }
    touch_paint();
}

void SurfaceRoot::relayout_for_resource_content() {
    // A public entry for the application's resources (stage C, 2.5: the
    // check its mark made).
    require_root_thread("resource relayout");
    if (root_ && (*root_).is_alive()) {
        mark_subtree_dirty(*root_, invalidation::resource_content);
    }
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            mark_subtree_dirty(*overlay_root, invalidation::resource_content);
        }
    }
}

void SurfaceRoot::repaint_for_image_removal(const ImageId image) {
    // A public entry for the application's resources (stage C, 2.5).
    require_root_thread("image removal repaint");
    // The controls whose kept chunk draws the dead ImageId are described
    // again, so it is never replayed into any renderer; the others keep
    // theirs.
    std::vector<Control*> consumers{};
    image_consumers(image, consumers);
    for (Control* const consumer : consumers) {
        mark_dirty(*consumer, Dirty::paint | Dirty::semantics);
    }
}

ImageLoadResult SurfaceRoot::replace_bgra32_premultiplied(
    ImageId image, std::uint32_t width, std::uint32_t height,
    std::uint64_t row_bytes, std::span<const std::byte> pixels,
    Control& consumer) {
    require_root_thread("scoped BGRA resource replacement");
    if (!detail::ControlTreeAccess::indexed_by(consumer, segment())) {
        throw std::invalid_argument(
            "scoped BGRA replacement requires an attached consumer");
    }
    ImageLoadResult result = (*resources_).registry().replace_bgra32_premultiplied(
        image, width, height, row_bytes, pixels);
    note_image_refusal("replace_bgra32_premultiplied", image, result);
    if (result) {
        mark_dirty(consumer, Dirty::paint | Dirty::semantics);
    }
    return result;
}

ImageLoadResult SurfaceRoot::update_bgra32_premultiplied(
    ImageId image, std::uint32_t width, std::uint32_t height,
    std::uint64_t row_bytes, std::span<const std::byte> pixels,
    Control& consumer) {
    require_root_thread("scoped live BGRA resource update");
    if (!detail::ControlTreeAccess::indexed_by(consumer, segment())) {
        throw std::invalid_argument(
            "scoped live BGRA update requires an attached consumer");
    }
    ImageLoadResult result = (*resources_).registry().update_bgra32_premultiplied(
        image, width, height, row_bytes, pixels);
    note_image_refusal("update_bgra32_premultiplied", image, result);
    if (result) {
        mark_dirty(consumer, Dirty::paint | Dirty::semantics);
    }
    return result;
}

ImageLoadResult SurfaceRoot::patch_bgra32_premultiplied(
    ImageId image, std::uint32_t x, std::uint32_t y,
    std::uint32_t width, std::uint32_t height,
    std::uint64_t source_row_bytes, std::span<const std::byte> pixels,
    Control& consumer, Rect local_damage) {
    require_root_thread("scoped BGRA resource patch");
    if (!detail::ControlTreeAccess::indexed_by(consumer, segment())) {
        throw std::invalid_argument(
            "scoped BGRA patch requires an attached consumer");
    }
    ImageLoadResult result = (*resources_).registry().patch_bgra32_premultiplied(
        image, x, y, width, height, source_row_bytes, pixels);
    note_image_refusal("patch_bgra32_premultiplied", image, result);
    if (result) {
        mark_paint_dirty(consumer, local_damage);
    }
    return result;
}

ImageLoadResult SurfaceRoot::replace_png(ImageId image,
                                    std::span<const std::byte> encoded,
                                    Control& consumer) {
    require_root_thread("scoped PNG resource replacement");
    if (!detail::ControlTreeAccess::indexed_by(consumer, segment())) {
        throw std::invalid_argument(
            "scoped PNG replacement requires an attached consumer");
    }
    ImageLoadResult result = (*resources_).registry().replace_png(image, encoded);
    note_image_refusal("replace_png", image, result);
    if (result) {
        mark_dirty(consumer, Dirty::paint | Dirty::semantics);
    }
    return result;
}

bool SurfaceRoot::remove_image(ImageId image) {
    require_root_thread("PNG resource removal");
    // Retires the paint of every window sharing the registry.
    const bool removed = (*resources_).remove_image(image);
    return removed;
}

AcceleratorToken SurfaceRoot::register_accelerator(
    Component& owner, KeyGesture gesture, std::function<bool()> callback,
    AcceleratorOptions options) {
    require_root_thread("accelerator registration");
    if (!owner.is_alive() || gesture.physical_key == 0U || !callback) {
        throw std::invalid_argument(
            "accelerator requires a live owner, physical key, and callback");
    }
    std::shared_ptr<gui_forms::detail::AcceleratorAttachment> attachment = gui_forms::detail::make_library_shared<detail::AcceleratorAttachment>(
        *this, owner, gesture, std::move(callback), options);
    accelerators_.push_back(attachment);
    owner.own_revocable(attachment);
    // A command's chords are its nodes' shortcuts (item 3): hosts read the
    // tree again.
    ++semantic_generation_;
    return AcceleratorToken(std::move(attachment));
}

void SurfaceRoot::replace_command_shortcuts(const Control& control, std::vector<std::string>& shortcuts) const {
    const detail::ControlSemanticFacts* const facts = control.semantic_facts();
    if (facts == nullptr) {
        return;
    }
    const std::shared_ptr<Component> command = (*facts).command.lock();
    if (!command) {
        return;
    }
    std::vector<std::string> bound{};
    for (const std::shared_ptr<gui_forms::detail::AcceleratorAttachment>& accelerator : accelerators_) {
        if (!(*accelerator).connected() || (*accelerator).owner() != command.get()) {
            continue;
        }
        const KeyGesture gesture = (*accelerator).gesture();
        std::string text = semantic_shortcut_text(gesture.physical_key, gesture.modifiers);
        if (!text.empty() && std::find(bound.begin(), bound.end(), text) == bound.end()) {
            bound.push_back(std::move(text));
        }
    }
    if (!bound.empty()) {
        shortcuts = std::move(bound);
    }
}

void SurfaceRoot::close_accelerator(
    detail::AcceleratorAttachment& accelerator) noexcept {
    AcceleratorList::iterator found = accelerators_.begin();
    while (found != accelerators_.end() &&
           (*found).get() != &accelerator) {
        ++found;
    }
    if (found == accelerators_.end()) {
        return;
    }
    (*(*found)).revoke();
    accelerators_.erase(found);
    ++semantic_generation_;
}

bool SurfaceRoot::offer_accelerators(const KeyEvent& event) {
    require_root_thread("accelerator offer");
    const bool taken = dispatch_accelerator(event, false);
    return taken;
}

bool SurfaceRoot::dispatch_accelerator(const KeyEvent& event, bool preemptive) {
    if (event.action != KeyAction::down) {
        return false;
    }
    // A callback may close and destroy this window: the offer ends there
    // (the caller tests the lifetime too).
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    const AcceleratorList snapshot = accelerators_;
    for (AcceleratorList::const_reverse_iterator iterator = snapshot.rbegin();
         iterator != snapshot.rend(); ++iterator) {
        const std::shared_ptr<gui_forms::detail::AcceleratorAttachment>& accelerator = *iterator;
        if (!accelerator || !(*accelerator).connected() ||
            (*accelerator).options().before_focused_route != preemptive ||
            (*accelerator).gesture().physical_key != event.physical_key ||
            (*accelerator).gesture().modifiers != event.modifiers) {
            continue;
        }
        Component* owner = (*accelerator).owner();
        if ((owner == nullptr) || !(*owner).is_alive()) {
            continue;
        }
        if ((*accelerator).invoke()) {
            return true;
        }
        if (window_destroyed(*lifetime, presenting)) {
            return false;
        }
    }
    return false;
}

OverlayToken SurfaceRoot::open_overlay(const Control::Ptr& owner,
                              const Control::Ptr& overlay,
                              OverlayOptions options) {
    require_root_thread("overlay attachment");
    const bool owner_available = owner && detail::ControlTreeAccess::indexed_by(*owner, segment()) &&
        (*owner).is_alive() && (*owner).effectively_visible() &&
        (!options.require_enabled_owner || (*owner).effectively_enabled());
    if (!owner_available) {
        throw std::logic_error(
            options.require_enabled_owner
                ? "GUI.Forms overlay requires an enabled, visible attached owner"
                : "GUI.Forms passive overlay requires a visible attached owner");
    }
    if (!overlay || detail::ControlTreeAccess::indexed(*overlay) || (*overlay).parent() || !(*overlay).is_alive()) {
        throw std::logic_error("GUI.Forms overlay must be a live detached root");
    }
    if (overlay_depth_of(owner) >= maximum_overlay_depth) {
        throw std::logic_error("GUI.Forms overlays nest at most maximum_overlay_depth deep");
    }
    // Overlays are window-owned roots, not children in the consumer's layout
    // vocabulary. Attaching one to root_ lets a TableLayoutPanelCompat, Flow panel,
    // or docking root assign it an application cell and silently collapse the
    // overlay. Keep it as a separate retained root while still registering the
    // subtree with this Window for lifetime, focus, semantics, and dispatch.
    attach_subtree(overlay, {});
    std::shared_ptr<gui_forms::detail::OverlayAttachment> attachment = gui_forms::detail::make_library_shared<detail::OverlayAttachment>(*this, owner, overlay, !options.require_enabled_owner, options.transient);
    // The metrics its content measures with: a read composes a presentation
    // written and not yet settled, so an overlay opened after the write is
    // not dismissed by that write's settle.
    (*attachment).note_opening_metrics(presentation_settings());
    overlays_.push_back(attachment);
    (*owner).own_revocable(attachment);
    return OverlayToken(std::move(attachment));
}

std::size_t SurfaceRoot::overlay_depth_of(const Control::Ptr& owner) const noexcept {
    std::size_t depth = 0U;
    Control::Ptr current = owner;
    while (current && depth <= maximum_overlay_depth) {
        Control::Ptr top = current;
        Control::Ptr above = (*top).parent();
        while (above) {
            top = above;
            above = (*top).parent();
        }
        if (top == root_) {
            return depth;
        }
        current = Control::Ptr{};
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& attachment : overlays_) {
            if ((*attachment).overlay() == top) {
                current = (*attachment).owner();
                break;
            }
        }
        if (!current) {
            return depth;
        }
        ++depth;
    }
    return depth;
}

// Closing an overlay detaches its subtree, which closes the overlays owned
// inside it; open_overlay keeps that nesting within maximum_overlay_depth.
// recursion-bound: maximum_overlay_depth; stack 176 bytes per level
void SurfaceRoot::close_overlay(detail::OverlayAttachment& overlay) noexcept {
    OverlayList::iterator found = overlays_.begin();
    while (found != overlays_.end() && (*found).get() != &overlay) {
        ++found;
    }
    if (found == overlays_.end()) {
        overlay.revoke();
        return;
    }
    if (overlay_close_depth_ >= maximum_overlay_depth) {
        detail::fail_fast("overlay.close_depth", "overlays nested past maximum_overlay_depth while closing");
    }
    ++overlay_close_depth_;
    const std::shared_ptr<gui_forms::detail::OverlayAttachment> attachment = *found;
    const Control::Ptr owner = (*attachment).owner();
    const Control::Ptr overlay_root = (*attachment).overlay();
    (*attachment).revoke(false);
    overlays_.erase(found);
    if (overlay_root && !(*overlay_root).parent() && detail::ControlTreeAccess::indexed_by(*overlay_root, segment()) &&
        overlay_root != root_ && !frame_phases_.within(detail::FramePhase::lifecycle_notification)) {
        try {
            detach_subtree(overlay_root);
        } catch (...) {
        }
    }
    // Publishing the close is the overlay's own event (already behind its
    // gate): a throw past it here is a defect, stopped at the gate.
    // A closed handler that destroyed the window: nothing of it is touched.
    const bool survived = detail::call_failing_fast("overlay.publish_closed", &SurfaceRoot::publish_overlay_closed,
                                                    *this, owner, attachment);
    if (!survived) {
        return;
    }
    --overlay_close_depth_;
}

bool SurfaceRoot::publish_overlay_closed(const Control::Ptr& owner,
                                         const std::shared_ptr<detail::OverlayAttachment>& attachment) {
    // The attachment is held by the caller; the window is the caller.
    const detail::CallOutCaller caller = call_out_caller();
    const detail::BoundMemberFunction<
        void (detail::OverlayAttachment::*)()> publish_closed(
            *attachment, &detail::OverlayAttachment::publish_closed);
    if (owner && (*owner).is_alive() && detail::ControlTreeAccess::indexed_by(*owner, segment())) {
        detail::ControlTreeAccess::publish_change(*owner, static_cast<const void*>(&(*attachment).closed()), publish_closed);
    } else {
        publish_closed();
    }
    const bool survived = caller.survived();
    return survived;
}

// recursion-bound: maximum_overlay_depth; stack 160 bytes per level
void SurfaceRoot::close_overlays_for_subtree(const Control::Ptr& control, PassiveOverlays passive) noexcept {
    stx::Vector<std::shared_ptr<detail::OverlayAttachment>> closing;
    // Disconnecting changes overlays_, so the closing ones are listed first;
    // a failure to allocate the list is reported and ends the process (STXC
    // A5; MEM52 deviation, fail-fast stop).
    try {
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            const bool kept = passive == PassiveOverlays::keep && (*overlay).passive();
            if (!kept && contains_control(control, (*overlay).owner())) {
                closing.append_or_throw(overlay);
            }
        }
    } catch (const std::exception& error) {
        detail::fail_fast("surface_root.close_overlays", error.what());
    }
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : closing.view()) {
        (*overlay).disconnect();
    }
}

Control::Ptr SurfaceRoot::find(std::string_view stable_id) const {
    const StableIdMap::const_iterator found = stable_ids_.find(stable_id);
    return found == stable_ids_.end() ? Control::Ptr{} : (*found).second.lock();
}

Control::Ptr SurfaceRoot::hit_test(Point position) {
    require_root_thread("hit test");
    // The target of the last pass: when no pass converges (callbacks kept
    // changing the tree), it is the hit against the tree as the last pass
    // left it, and the exhausted bound is counted
    // (callback_arbitration_retries with its limit flag) rather than
    // answering "nothing here" (audit B11).
    Control::Ptr last_target;
    for (std::uint32_t pass = 0U; pass < maximum_hit_test_passes; ++pass) {
        ensure_layout(true);
        // The outer band hits nothing, overlays included (owner,
        // 2026-11-08): a point in it reaches no control.
        if (band_contains(position)) {
            return {};
        }
        const std::uint64_t generation = semantic_generation_;
        Control::Ptr target;
        ControlList overlay_roots;
        overlay_roots.reserve(overlays_.size());
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            overlay_roots.push_back((*overlay).overlay());
        }
        for (ControlList::reverse_iterator overlay = overlay_roots.rbegin();
             overlay != overlay_roots.rend();
             ++overlay) {
            if (const Control::Ptr& overlay_root = *overlay;
                overlay_root && (*overlay_root).is_alive() && detail::ControlTreeAccess::indexed_by(*overlay_root, segment())) {
                target = hit_test_recursive(overlay_root, parent_frame_of(*overlay_root), position);
                if (target) {
                    break;
                }
            }
        }
        if (!target) {
            target = hit_test_recursive(root_, parent_frame_of(*root_), position);
        }
        if (generation == semantic_generation_) {
            return target;
        }
        metrics_.record_callback_arbitration_retry(pass + 1U == maximum_hit_test_passes);
        last_target = std::move(target);
    }
    if (last_target && (!(*last_target).is_alive() || !detail::ControlTreeAccess::indexed_by(*last_target, segment()))) {
        return {};
    }
    return last_target;
}

// --- Help asked of the window ----------------------------------------------

void SurfaceRoot::append_interactions(std::vector<InteractionDeclaration>& interactions) {
    interactions.insert(interactions.end(), window_interactions.begin(), window_interactions.end());
}

bool SurfaceRoot::request_help(bool keyboard_initiated) {
    verify_access("SurfaceRoot::request_help");
    HelpRequestEvent request{};
    const Control::Ptr root_control = root();
    if (root_control) {
        request.target_stable_id = std::string((*root_control).stable_id().value());
        const Rect bounds = (*root_control).absolute_bounds();
        request.position = {bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
    }
    request.keyboard_initiated = keyboard_initiated;
    // A handler may destroy the window: nothing of it is read once its
    // lifetime says it is gone.
    const std::weak_ptr<detail::WindowLifetime> watched = lifetime_;
    if (!detail::call_out_delivering(call_out_caller(), help_requested_, request)) {
        return request.handled;
    }
    if (request.handled) {
        return true;
    }
    // A handler that disposed the window (the C ABI's objects.dispose on a
    // window that has not run) leaves help_fallbacks_ freed: test before
    // the copy reads it (A-gf-abi-03-F1).
    const std::shared_ptr<detail::WindowLifetime> survived = watched.lock();
    if (!survived || (*survived).window == nullptr) {
        return false;
    }
    // Offered to a copy, skipping a provider a handler disposed meanwhile.
    const std::vector<detail::WindowHelpFallback*> offered = help_fallbacks_;
    for (detail::WindowHelpFallback* const fallback : offered) {
        const std::shared_ptr<detail::WindowLifetime> alive = watched.lock();
        if (!alive || (*alive).window == nullptr) {
            break;
        }
        const bool registered = std::find(help_fallbacks_.begin(), help_fallbacks_.end(), fallback) !=
                                help_fallbacks_.end();
        if (!registered) {
            continue;
        }
        if ((*fallback).offer_window_help(request)) {
            return true;
        }
    }
    return request.handled;
}

void SurfaceRoot::add_help_fallback(detail::WindowHelpFallback& fallback) {
    help_fallbacks_.push_back(&fallback);
}

void SurfaceRoot::remove_help_fallback(const detail::WindowHelpFallback& fallback) noexcept {
    const std::vector<detail::WindowHelpFallback*>::iterator found =
        std::find(help_fallbacks_.begin(), help_fallbacks_.end(), &fallback);
    if (found != help_fallbacks_.end()) {
        help_fallbacks_.erase(found);
    }
}

Control::Ptr SurfaceRoot::focus_target_of(const Control::Ptr& control) {
    Control::Ptr current = control;
    for (std::size_t depth = 0U; current && depth < focus_target_depth; ++depth) {
        const Control::Ptr inner = (*current).focus_target();
        if (!inner || inner == current) {
            break;
        }
        // Only a descendant: the parent chain from the target reaches
        // the composite.
        bool descendant = false;
        for (Control::Ptr above = (*inner).parent(); above; above = (*above).parent()) {
            if (above == current) {
                descendant = true;
                break;
            }
        }
        if (!descendant) {
            break;
        }
        current = inner;
    }
    return current;
}

Control::Ptr SurfaceRoot::active_control() const {
    const Control::Ptr focused = focused_.lock();
    if (!focused) {
        return nullptr;
    }
    Control::Ptr active = focused;
    for (Control::Ptr above = (*focused).parent(); above; above = (*above).parent()) {
        if (focus_target_of(above) == focused) {
            active = above;
        }
    }
    return active;
}

bool SurfaceRoot::control_focused(const Control::Ptr& control) const {
    const Control::Ptr focused = focused_.lock();
    if (!focused || !control) {
        return false;
    }
    const bool held = focus_target_of(control) == focused;
    return held;
}

// recursion-bound: maximum_control_tree_depth; stack 240 bytes per level
bool SurfaceRoot::request_focus(const Control::Ptr& control) {
    require_root_thread("focus mutation");
    // A composite field gives focus to its edit part (Control::focus_target).
    const Control::Ptr target = focus_target_of(control);
    if (target != control) {
        const bool moved = request_focus(target);
        return moved;
    }
    if (control && (!eligible(control) || !(*control).focusable.read())) {
        return false;
    }
    if (control && !focus_allowed_by_active_scope(control)) {
        metrics_.record_focus_scope_rejection();
        return false;
    }
    Control::Ptr previous = focused_.lock();
    if (previous == control) {
        return true;
    }
    if (validating_) {
        ++validation_reentrant_requests_rejected_;
        return false;
    }
    if (previous && (!control || (*control).causes_validation.read())) {
        AutoValidate mode = AutoValidate::enable_prevent_focus_change;
        for (Control::Ptr current = previous; current; current = (*current).parent()) {
            const AutoValidate authored = detail::ControlTreeAccess::authored_auto_validate(*current);
            if (authored != AutoValidate::inherit) {
                mode = authored;
                break;
            }
        }
        if (mode != AutoValidate::disable) {
            const bool valid = validate_focus_transition(previous, control, mode);
            if (!valid && mode == AutoValidate::enable_prevent_focus_change &&
                focused_.lock() == previous && eligible(previous)) {
                ++validation_focus_moves_blocked_;
                return false;
            }
        }
    }
    // Validation handlers may dispose, detach, hide, or disable either end.
    // Re-evaluate both endpoints before publishing any focus notification.
    if (previous && (!(*previous).is_alive() || detail::ControlTreeAccess::surface_root(*previous) != this)) {
        previous.reset();
        focused_.reset();
        note_focused_record(nullptr);
    }
    if (control && (!eligible(control) || !(*control).focusable.read() ||
                    !focus_allowed_by_active_scope(control))) {
        return false;
    }
    // The publications' handlers may destroy this root: nothing of it is
    // read once its lifetime record no longer names the window.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    // Before the previous control hears it loses focus, so the host sends
    // nothing more for the composition it ends.
    end_composition_for_focus(control);
    if (previous) {
        focused_.reset();
        note_focused_record(nullptr);
        detail::ControlTreeAccess::publish_change(*previous, static_cast<const void*>(&detail::ControlTreeAccess::focus_observed_(*previous)),
            FocusChangePublication{this, previous, false});
        if (window_destroyed(*lifetime, presenting)) {
            return false;
        }
    }
    if (control && eligible(control) && (*control).focusable.read()) {
        focused_ = control;
        note_focused_record(control.get());
        // Focus that moved on is not given back to a withdrawn control.
        withdrawn_focus_.reset();
        last_focus_traversal_ = pending_focus_traversal_;
        remember_region_focus(control);
        detail::ControlTreeAccess::publish_change(*control, static_cast<const void*>(&detail::ControlTreeAccess::focus_observed_(*control)),
            FocusChangePublication{this, control, true});
        if (window_destroyed(*lifetime, presenting)) {
            return false;
        }
    }
    metrics_.record_focus_transition();
    FocusedControlChange moved{};
    if (previous) {
        moved.previous_id = (*previous).runtime_id();
    }
    const Control::Ptr current = focused_.lock();
    if (current) {
        moved.current_id = (*current).runtime_id();
        moved.stable_id = std::string((*current).stable_id().value());
    }
    // A toast holds while focus is inside it and moves clear of focus.
    note_window_toast_inputs(true);
    // The presenter's tooltip event may destroy the window.
    if (tool_tips_) {
        (*tool_tips_).focus_changed(current);
    }
    if (window_destroyed(*lifetime, presenting)) {
        return false;
    }
    // Focus moving outside the relative pointer's owner gives the pointer
    // back, before the change is announced.
    end_relative_pointer_for_focus(current);
    if (window_destroyed(*lifetime, presenting)) {
        return false;
    }
    detail::call_out_last(focused_control_changed_, moved);
    return true;
}

void SurfaceRoot::set_focus_cue_visible(bool visible) {
    if (focus_cue_visible_ == visible) {
        return;
    }
    // The focused control's state mark (below) repaints what it draws from
    // the cue: the cue is part of its framework key (framework_key_of), so a
    // kept specification written under the other cue is never presented. A
    // composite whose edit part holds focus (TokenBox, ButtonTextBox,
    // SearchField) draws its look from the cue too, with no cue bit in its
    // key: it takes a paint mark.
    const Control::Ptr focused = focused_.lock();
    focus_cue_visible_ = visible;
    publish_surface_facts();
    if (focused && (*focused).is_alive() &&
        detail::ControlTreeAccess::surface_root(*focused) == this) {
        if (!detail::call_out_to(call_out_caller(), &Control::on_focus_cue_changed, *focused, visible)) {
            return;
        }
    }
    if (focused && (*focused).is_alive() &&
        detail::ControlTreeAccess::surface_root(*focused) == this) {
        if (!detail::call_out_to(call_out_caller(), &detail::ControlTreeAccess::on_change_ui_cues, *focused, visible)) {
            return;
        }
    }
    if (focused && (*focused).is_alive() &&
        detail::ControlTreeAccess::surface_root(*focused) == this) {
        // A state mark, decided at the settle (stage C, 2.6).
        mark_states(*focused);
        for (Control::Ptr above = (*focused).parent(); above; above = (*above).parent()) {
            if (focus_target_of(above) == focused) {
                (*above).invalidate(Dirty::paint);
            }
        }
    }
}

void SurfaceRoot::set_accept_button(const Control::Ptr& control) {
    require_root_thread("accept button mutation");
    if (control && ((*control).attached_surface_root() != this || !(*control).is_alive() ||
                    !detail::ControlTreeAccess::supports_dialog_command(*control))) {
        throw std::invalid_argument(
            "GUI.Forms accept button must be a live dialog command in its Window");
    }
    Control::Ptr existing = accept_button_.lock();
    if (existing == control) {
        return;
    }
    if (existing && (*existing).is_alive()) {
        detail::ControlTreeAccess::notify_default(*existing, false);
    }
    try {
        if (control) {
            detail::ControlTreeAccess::notify_default(*control, true);
        }
    } catch (...) {
        if (existing && (*existing).is_alive()) {
            detail::ControlTreeAccess::notify_default(*existing, true);
        }
        throw;
    }
    accept_button_ = control;
}

void SurfaceRoot::set_cancel_button(const Control::Ptr& control) {
    require_root_thread("cancel button mutation");
    if (control && ((*control).attached_surface_root() != this || !(*control).is_alive() ||
                    !detail::ControlTreeAccess::supports_dialog_command(*control))) {
        throw std::invalid_argument(
            "GUI.Forms cancel button must be a live dialog command in its Window");
    }
    if (control) {
        detail::ControlTreeAccess::assign_cancel_dialog_result(*control);
        if ((*control).attached_surface_root() != this || !(*control).is_alive() ||
            !detail::ControlTreeAccess::supports_dialog_command(*control)) {
            throw std::logic_error(
                "GUI.Forms cancel button became unavailable during assignment");
        }
    }
    cancel_button_ = control;
}

DialogKeySnapshot SurfaceRoot::dialog_key_snapshot() const noexcept {
    return {mnemonic_attempts_, mnemonics_handled_, accept_attempts_,
            accept_handled_, cancel_attempts_, cancel_handled_,
            dialog_command_rejections_, mnemonic_candidates_,
            mnemonic_collisions_, mnemonic_cycles_};
}

void SurfaceRoot::set_dialog_result(DialogResult result) {
    require_root_thread("dialog result mutation");
    switch (result) {
    case DialogResult::none:
    case DialogResult::ok:
    case DialogResult::cancel:
    case DialogResult::abort:
    case DialogResult::retry:
    case DialogResult::ignore:
    case DialogResult::yes:
    case DialogResult::no:
    case DialogResult::try_again:
    case DialogResult::continue_:
        // A defined value: validated, stored below.
        break;
    default:
        throw std::invalid_argument("Window DialogResult is not a defined value");
    }
    if (dialog_result_ == result) {
        return;
    }
    dialog_result_ = result;
    gui_forms::detail::call_out_last(dialog_result_changed_, dialog_result_);
}

namespace {

// Whether keyboard traversal may stop at `control`: a focusable Tab stop
// with a laid-out area. Nothing with no visible area takes the focus, as
// nothing invisible takes a press (a 0x0 list inside an overlay stayed a
// Tab stop, b58). A control awaiting its layout (attached, shown or resized
// since the last pass, or in a window not yet laid out) has no area yet to
// judge: it stays a stop, so focus chosen before the first layout (a modal
// layer focusing its content as it shows) lands as it did. Traversal
// settles nothing: a settle inside it ran handlers mid-traversal (a font
// dialog reopened from its closed handler lost its new layer before its
// focus scope began, b67). So while touches wait for the settle
// (`marks_current` false) an empty area may be one not yet marked, and
// the control stays a stop; once settled, its marks and area are judged.
bool traversal_stop(const Control& control, bool marks_current) noexcept {
    if (!control.focusable.read() || !control.tab_stop.read()) {
        return false;
    }
    const Dirty marks = detail::ControlTreeAccess::root_dirty(control);
    if (!marks_current || has_dirty(marks, Dirty::measure) || has_dirty(marks, Dirty::arrange)) {
        return true;
    }
    const Rect area = control.committed_arranged_bounds();
    const bool shown = area.width > 0.0 && area.height > 0.0;
    return shown;
}

} // namespace

bool SurfaceRoot::tab_order_less(const Control::Ptr& left,
                            const Control::Ptr& right) noexcept {
    if (!left) {
        return false;
    }
    if (!right) {
        return true;
    }
    return (*left).tab_index.read() < (*right).tab_index.read();
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void SurfaceRoot::collect_focus_candidates(const Control::Ptr& control,
                                      ControlList& result,
                                      bool focusable_only) const {
    if (!control || !eligible(control)) {
        return;
    }
    if (!focusable_only || traversal_stop(*control, !settle_pending())) {
        result.push_back(control);
    }
    ControlList children(detail::ControlTreeAccess::children_(*control).begin(),
                         detail::ControlTreeAccess::children_(*control).end());
    std::stable_sort(children.begin(), children.end(), tab_order_less);
    for (const Control::Ptr& child : children) {
        collect_focus_candidates(child, result, focusable_only);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 144 bytes per level
void SurfaceRoot::collect_mnemonic_candidates(const Control::Ptr& control,
                                         const Control::Ptr& root,
                                         char32_t character,
                                         ControlList& result) const {
    if (!control || !eligible(control) || !contains_control(root, control)) {
        return;
    }
    if (detail::ControlTreeAccess::mnemonic_matches(*control, character)) {
        result.push_back(control);
    }
    ControlList children(detail::ControlTreeAccess::children_(*control).begin(),
                         detail::ControlTreeAccess::children_(*control).end());
    std::stable_sort(children.begin(), children.end(), tab_order_less);
    for (const Control::Ptr& child : children) {
        collect_mnemonic_candidates(child, root, character, result);
    }
}

bool SurfaceRoot::move_focus_after(const Control::Ptr& origin) {
    require_root_thread("mnemonic focus traversal");
    if (!origin || detail::ControlTreeAccess::surface_root(*origin) != this) {
        return false;
    }
    const Control::Ptr scope = active_focus_scope_root();
    const Control::Ptr traversal_root = scope ? scope : root_;
    if (!contains_control(traversal_root, origin)) {
        return false;
    }

    ControlList ordered;
    collect_focus_candidates(traversal_root, ordered, false);
    const ControlList::iterator found =
        std::find(ordered.begin(), ordered.end(), origin);
    if (found == ordered.end()) {
        return false;
    }
    for (ControlList::iterator current = std::next(found);
         current != ordered.end(); ++current) {
        if (traversal_stop(*(*current), !settle_pending()) && request_focus(*current)) {
            return true;
        }
    }
    return false;
}

Control::Ptr SurfaceRoot::focus_target_after(const Control& origin) const {
    if (detail::ControlTreeAccess::surface_root(origin) != this) {
        return Control::Ptr{};
    }
    const Control::Ptr scope = active_focus_scope_root();
    const Control::Ptr traversal_root = scope ? scope : root_;
    ControlList ordered;
    collect_focus_candidates(traversal_root, ordered, false);
    bool after_origin = false;
    for (const Control::Ptr& candidate : ordered) {
        if (after_origin && traversal_stop(*candidate, !settle_pending())) {
            return candidate;
        }
        if (candidate.get() == &origin) {
            after_origin = true;
        }
    }
    return Control::Ptr{};
}

bool SurfaceRoot::validate_command_activation(const Control::Ptr& destination) {
    require_root_thread("dialog command activation");
    if (!destination || !eligible(destination) ||
        !focus_allowed_by_active_scope(destination)) {
        return false;
    }
    const Control::Ptr previous = focused_.lock();
    if (!previous || previous == destination ||
        !(*destination).causes_validation.read()) {
        return true;
    }
    if (validating_) {
        ++validation_reentrant_requests_rejected_;
        return false;
    }
    AutoValidate mode = AutoValidate::enable_prevent_focus_change;
    for (Control::Ptr current = previous; current; current = (*current).parent()) {
        const AutoValidate authored = detail::ControlTreeAccess::authored_auto_validate(*current);
        if (authored != AutoValidate::inherit) {
            mode = authored;
            break;
        }
    }
    if (mode == AutoValidate::disable) {
        return true;
    }
    const bool accepted = validate_focus_transition(previous, destination, mode);
    return accepted || mode == AutoValidate::enable_allow_focus_change;
}

bool SurfaceRoot::dispatch_mnemonic(char32_t character) {
    ++mnemonic_attempts_;
    const Control::Ptr scope = active_focus_scope_root();
    const Control::Ptr start = scope ? scope : root_;
    if (!start) {
        return false;
    }

    ControlList candidates;
    collect_mnemonic_candidates(start, start, character, candidates);
    mnemonic_candidates_ += candidates.size();
    if (candidates.size() > 1U) {
        ++mnemonic_collisions_;
    }
    if (candidates.empty()) {
        mnemonic_cursor_.reset();
        mnemonic_cursor_character_ = 0;
        return false;
    }

    const char32_t folded = character >= U'A' && character <= U'Z'
        ? character + (U'a' - U'A') : character;
    std::size_t first{};
    if (candidates.size() > 1U && mnemonic_cursor_character_ == folded) {
        if (const Control::Ptr prior = mnemonic_cursor_.lock()) {
            const ControlList::iterator found =
                std::find(candidates.begin(), candidates.end(), prior);
            if (found != candidates.end()) {
                first = (static_cast<std::size_t>(
                    std::distance(candidates.begin(), found)) + 1U) %
                    candidates.size();
                ++mnemonic_cycles_;
            }
        }
    }

    for (std::size_t offset = 0U; offset < candidates.size(); ++offset) {
        const std::size_t index = (first + offset) % candidates.size();
        const Control::Ptr& candidate = candidates[index];
        if (!candidate || !eligible(candidate) ||
            !contains_control(start, candidate)) {
            continue;
        }
        if (detail::ControlTreeAccess::process_mnemonic_self(*candidate, character)) {
            mnemonic_cursor_ = candidate;
            mnemonic_cursor_character_ = folded;
            ++mnemonics_handled_;
            metrics_.record_activation();
            return true;
        }
    }
    return false;
}

bool SurfaceRoot::dispatch_dialog_button(bool accept) {
    std::uint64_t& attempts = accept ? accept_attempts_ : cancel_attempts_;
    std::uint64_t& handled = accept ? accept_handled_ : cancel_handled_;
    ++attempts;
    Control::Ptr target = accept ? accept_button_.lock() : cancel_button_.lock();
    if (!target || !eligible(target) || !focus_allowed_by_active_scope(target)) {
        return false;
    }
    if (!detail::ControlTreeAccess::perform_dialog_command(*target)) {
        ++dialog_command_rejections_;
        // A live target owned this dialog key even when its validation gate
        // rejected activation. Do not leak it to another mnemonic or host.
        return true;
    }
    ++handled;
    metrics_.record_activation();
    return true;
}

bool SurfaceRoot::dispatch_dialog_key(const KeyEvent& event) {
    if (event.action != KeyAction::down || event.repeat) {
        return false;
    }
    const bool alt = has_modifier(event.modifiers, Modifier::alt);
    const bool control = has_modifier(event.modifiers, Modifier::control);
    const bool meta = has_modifier(event.modifiers, Modifier::meta);
    if (alt && !control && !meta) {
        const stxlib::Optional<char32_t> character =
            physical_mnemonic(event.physical_key);
        if (character.present()) {
            return dispatch_mnemonic(*character.value());
        }
    }
    if (!alt && !control && !meta) {
        if (event.physical_key == PhysicalKey::enter) {
            return dispatch_dialog_button(true);
        }
        if (event.physical_key == PhysicalKey::escape) {
            return dispatch_dialog_button(false);
        }
    }
    return false;
}

bool SurfaceRoot::validate_control(const Control::Ptr& control,
                              Control* destination, bool bulk) {
    require_root_thread("control validation");
    if (!control || !eligible(control)) {
        return true;
    }
    if (validating_) {
        ++validation_reentrant_requests_rejected_;
        return false;
    }
    validating_ = true;
    struct Reset final {
        bool& value;
        ~Reset() { value = false; }
    } reset{validating_};
    ++validation_attempts_;
    if (bulk) {
        ++validation_bulk_controls_visited_;
    }
    const bool accepted = detail::ControlTreeAccess::perform_validation(*control, destination, bulk);
    if (accepted) {
        ++validation_succeeded_;
    } else {
        ++validation_cancelled_;
    }
    return accepted;
}

bool SurfaceRoot::validate_children(const Control::Ptr& container,
                               ValidationConstraints constraints) {
    require_root_thread("child validation");
    if (!container || !eligible(container)) {
        return true;
    }
    if (validating_) {
        ++validation_reentrant_requests_rejected_;
        return false;
    }
    constexpr std::uint8_t known = static_cast<std::uint8_t>(
        ValidationConstraints::immediate_children |
        ValidationConstraints::selectable |
        ValidationConstraints::enabled |
        ValidationConstraints::visible |
        ValidationConstraints::tab_stop);
    if ((static_cast<std::uint8_t>(constraints) & ~known) != 0U) {
        throw std::invalid_argument(
            "GUI.Forms ValidationConstraints contains unknown flags");
    }
    validating_ = true;
    struct Reset final {
        bool& value;
        ~Reset() { value = false; }
    } reset{validating_};

    bool accepted = true;
    validate_children_recursive(
        container, container, constraints, accepted);
    return accepted;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 176 bytes per level
void SurfaceRoot::validate_children_recursive(
    const Control::Ptr& parent, const Control::Ptr& container,
    ValidationConstraints constraints, bool& accepted) {
    const stx::Vector<Control::Ptr> children = stx::Vector<Control::Ptr>::snapshot((*parent).children());
    for (const Control::Ptr& child : children.view()) {
        if (!child || !(*child).is_alive() ||
            (*child).attached_surface_root() != this ||
            (*child).parent() != parent) {
            continue;
        }
        bool selected = true;
        if (has_validation_constraint(
                constraints, ValidationConstraints::selectable)) {
            selected = (*child).focusable.read() &&
                       (*child).has_style(ControlStyles::selectable);
        }
        if (has_validation_constraint(
                constraints, ValidationConstraints::enabled)) {
            selected = selected && (*child).effectively_enabled();
        }
        if (has_validation_constraint(
                constraints, ValidationConstraints::visible)) {
            selected = selected && (*child).effectively_visible();
        }
        if (has_validation_constraint(
                constraints, ValidationConstraints::tab_stop)) {
            selected = selected && (*child).tab_stop.read();
        }
        if (selected) {
            ++validation_attempts_;
            ++validation_bulk_controls_visited_;
            const bool valid =
                detail::ControlTreeAccess::perform_validation(*child, container.get(), true);
            if (valid) {
                ++validation_succeeded_;
            } else {
                ++validation_cancelled_;
            }
            accepted = valid && accepted;
        }
        if (!(*child).is_alive() || (*child).attached_surface_root() != this ||
            (*child).parent() != parent) {
            continue;
        }
        if (!has_validation_constraint(
                constraints, ValidationConstraints::immediate_children)) {
            validate_children_recursive(
                child, container, constraints, accepted);
        }
    }
}

ValidationSnapshot SurfaceRoot::validation_snapshot() const noexcept {
    return {validation_attempts_, validation_succeeded_, validation_cancelled_,
            validation_focus_moves_blocked_,
            validation_reentrant_requests_rejected_,
            validation_bulk_controls_visited_, validating_};
}

bool SurfaceRoot::validate_focus_transition(const Control::Ptr& previous,
                                       const Control::Ptr& destination,
                                       AutoValidate mode) {
    std::unordered_set<const Control*> destination_ancestors;
    for (Control::Ptr current = destination; current; current = (*current).parent()) {
        destination_ancestors.insert(current.get());
    }
    validating_ = true;
    struct Reset final {
        bool& value;
        ~Reset() { value = false; }
    } reset{validating_};
    bool accepted = true;
    for (Control::Ptr current = previous;
         current && !destination_ancestors.contains(current.get());
         current = (*current).parent()) {
        if (!(*current).is_alive() || detail::ControlTreeAccess::surface_root(*current) != this) {
            break;
        }
        ++validation_attempts_;
        const bool valid = detail::ControlTreeAccess::perform_validation(*current, destination.get(), false);
        if (valid) {
            ++validation_succeeded_;
        } else {
            ++validation_cancelled_;
        }
        accepted = valid && accepted;
        if (!valid && mode == AutoValidate::enable_prevent_focus_change) {
            break;
        }
    }
    return accepted;
}

FocusScopeId SurfaceRoot::begin_focus_scope(const Control::Ptr& root,
                                       const Control::Ptr& preferred_focus,
                                       FocusScopeOptions options) {
    require_root_thread("focus-scope entry");
    if (!root || !eligible(root)) {
        throw std::logic_error(
            "GUI.Forms focus scope requires an eligible attached root");
    }
    for (FocusScopeList::reverse_iterator current = focus_scopes_.rbegin();
         current != focus_scopes_.rend();
         ++current) {
        if (!(*current).active) {
            continue;
        }
        if ((*current).options.contain_focus) {
            const Control::Ptr containing_root = (*current).root.lock();
            bool contained = contains_control(containing_root, root);
            // Window-owned overlay roots are outside the layout tree. They belong
            // to a containing scope only through their registered live owner.
            // This permits a ComboBox inside a dialog without allowing unrelated
            // controls or arbitrary overlays to escape modal focus containment.
            for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
                if (contains_control((*overlay).overlay(), root) &&
                    contains_control(containing_root, (*overlay).owner())) {
                    contained = true;
                    break;
                }
            }
            if (!contained) {
                throw std::logic_error(
                    "GUI.Forms nested focus scope must remain inside its containing scope");
            }
        }
        break;
    }
    if (focus_scope_depth() >= maximum_focus_scope_depth) {
        throw std::length_error("GUI.Forms focus-scope nesting limit reached");
    }
    if (preferred_focus &&
        (!contains_control(root, preferred_focus) || !eligible(preferred_focus) ||
         !(*preferred_focus).focusable.read())) {
        throw std::invalid_argument(
            "GUI.Forms preferred focus must be an eligible focusable scope descendant");
    }

    FocusScopeState state;
    state.id = FocusScopeId{next_focus_scope_id_++};
    if (!state.id) {
        state.id = FocusScopeId{next_focus_scope_id_++};
    }
    state.root = root;
    state.previous_focus = focused_;
    state.stable_id = std::string((*root).stable_id().value());
    state.root_id = (*root).runtime_id();
    state.options = options;
    focus_scopes_.push_back(state);
    // Whose dialog it is (M6): the model's only when its own call path
    // began the scope.
    detail::note_focus_scope_cause(root);
    ++semantic_generation_;
    // Every raiser below may close and destroy this window: nothing of it is
    // read after that (the scope's identity is the caller's own copy).
    const detail::CallOutCaller caller = call_out_caller();
    // A modal layer or menu over the window ends the pointer sequences in
    // progress (input order rule 5), and a relative pointer mode whose owner
    // it does not hold.
    break_pointer_sequences();
    if (!caller.survived()) {
        return state.id;
    }
    end_relative_pointer_for_scope(root);
    if (!caller.survived()) {
        return state.id;
    }

    const std::size_t depth = focus_scope_depth();
    metrics_.record_focus_scope_opened(depth);
    FocusScopeChange change;
    change.scope = state.id;
    change.root_id = state.root_id;
    change.stable_id = state.stable_id;
    change.depth = depth;
    change.opened = true;
    if (!detail::call_out(caller, focus_scope_changed_, change)) {
        return state.id;
    }
    if (tool_tips_) {
        (*tool_tips_).scope_changed();
    }
    if (!caller.survived()) {
        return state.id;
    }

    bool remains_active = false;
    for (const FocusScopeState& candidate : focus_scopes_) {
        if (candidate.id == state.id && candidate.active) {
            remains_active = true;
            break;
        }
    }
    if (!remains_active) {
        return state.id;
    }

    if (preferred_focus) {
        static_cast<void>(request_focus(preferred_focus));
    } else if (options.focus_first &&
               !contains_control(root, focused_.lock())) {
        static_cast<void>(move_focus(true));
    }
    return state.id;
}

bool SurfaceRoot::end_focus_scope(FocusScopeId scope,
                             FocusScopeCloseReason reason) {
    return end_focus_scope(scope, reason, {});
}

bool SurfaceRoot::end_focus_scope(FocusScopeId scope,
                             FocusScopeCloseReason reason,
                             const Control::Ptr& notification_owner) {
    require_root_thread("focus-scope exit");
    FocusScopeList::iterator found = focus_scopes_.begin();
    while (found != focus_scopes_.end() &&
           ((*found).id != scope || !(*found).active)) {
        ++found;
    }
    if (found == focus_scopes_.end()) {
        return false;
    }

    const FocusScopeId closed_id = (*found).id;
    const RuntimeId closed_root_id = (*found).root_id;
    const std::string closed_stable_id = (*found).stable_id;
    (*found).active = false;
    const bool closes_top = std::next(found) == focus_scopes_.end();

    // Focus handlers and the scope's own event may close and destroy this
    // window: nothing of it is read after that.
    const detail::CallOutCaller caller = call_out_caller();
    bool restored = false;
    if (closes_top) {
        Control::Ptr restoration;
        bool restoration_requested = false;
        while (!focus_scopes_.empty() && !focus_scopes_.back().active) {
            const FocusScopeState& removed = focus_scopes_.back();
            if (removed.options.restore_focus) {
                restoration = removed.previous_focus.lock();
                restoration_requested = true;
            }
            focus_scopes_.pop_back();
        }

        if (restoration_requested) {
            if (restoration && eligible(restoration) && (*restoration).focusable.read() &&
                focus_allowed_by_active_scope(restoration)) {
                restored = request_focus(restoration) &&
                           focused_.lock() == restoration;
            } else if (const Control::Ptr active_root = active_focus_scope_root()) {
                if (!contains_control(active_root, focused_.lock())) {
                    static_cast<void>(move_focus(true));
                }
            } else {
                static_cast<void>(request_focus({}));
            }
        } else if (!focus_allowed_by_active_scope(focused_.lock())) {
            static_cast<void>(move_focus(true));
        }
    }
    if (!caller.survived()) {
        return true;
    }

    const std::size_t depth = focus_scope_depth();
    metrics_.record_focus_scope_closed(restored, depth);
    ++semantic_generation_;
    FocusScopeChange change;
    change.scope = closed_id;
    change.root_id = closed_root_id;
    change.stable_id = closed_stable_id;
    change.depth = depth;
    change.close_reason = reason;
    change.restored_focus = restored;
    if (notification_owner && (*notification_owner).is_alive() &&
        detail::ControlTreeAccess::indexed_by(*notification_owner, segment())) {
        // Scope closure is an identity-bearing stream, not a scalar property.
        // Preserve every nested scope transition rather than coalescing all
        // Window scope notifications under one Event address.
        const std::shared_ptr<unsigned char> notification_key = gui_forms::detail::make_library_shared<std::uint8_t>();
        detail::ControlTreeAccess::publish_change(*notification_owner, static_cast<const void*>(notification_key.get()),
            FocusScopePublication{
                this, notification_owner, notification_key, change});
    } else {
        detail::call_out_last(focus_scope_changed_, change);
    }
    return true;
}

std::size_t SurfaceRoot::focus_scope_depth() const noexcept {
    std::size_t depth = 0U;
    for (const FocusScopeState& state : focus_scopes_) {
        depth += state.active ? 1U : 0U;
    }
    return depth;
}

Control::Ptr SurfaceRoot::active_focus_scope_root() const noexcept {
    for (FocusScopeList::const_reverse_iterator current = focus_scopes_.rbegin();
         current != focus_scopes_.rend();
         ++current) {
        if ((*current).active) {
            return (*current).root.lock();
        }
    }
    return {};
}

bool SurfaceRoot::focus_allowed_by_active_scope(
    const Control::Ptr& control) const noexcept {
    for (FocusScopeList::const_reverse_iterator current = focus_scopes_.rbegin();
         current != focus_scopes_.rend();
         ++current) {
        if (!(*current).active) {
            continue;
        }
        if (!(*current).options.contain_focus || !control) {
            return true;
        }
        return contains_control((*current).root.lock(), control);
    }
    return true;
}

std::vector<Control::Ptr> SurfaceRoot::focus_candidates(
    const Control::Ptr& scope_root) const {
    ControlList result;
    collect_focus_candidates(scope_root, result, true);
    return result;
}

stxlib::Optional<Rect> SurfaceRoot::text_input_caret() {
    require_root_thread("text input caret");
    const Control::Ptr focused = focused_.lock();
    if (!focused || !eligible(focused)) {
        return stxlib::Optional<Rect>::none();
    }
    // In the control's coordinates, then through its window frame, so the
    // input method's window follows a contained control (stage VA).
    const stxlib::Optional<Rect> local = (*focused).text_input_caret();
    Rect own{0.0, 0.0, 1.0, detail::ControlTreeAccess::arranged_bounds_(*focused).height};
    if (local.present()) {
        own = *local.value();
    }
    const Rect caret = (*focused).rectangle_to_window(own);
    return stxlib::Optional<Rect>::of(caret);
}

bool SurfaceRoot::move_focus(bool forward) {
    require_root_thread("focus traversal");
    const Control::Ptr scope_root = active_focus_scope_root();
    ControlList candidates =
        focus_candidates(scope_root ? scope_root : root_);
    if (candidates.empty()) {
        return false;
    }
    const Control::Ptr current = focused_.lock();
    const ControlList::iterator found =
        std::find(candidates.begin(), candidates.end(), current);
    if (!focus_wraps_ && found != candidates.end()) {
        const bool at_last = found + 1 == candidates.end();
        const bool at_first = found == candidates.begin();
        if ((forward && at_last) || (!forward && at_first)) {
            return false;
        }
    }
    std::size_t index = 0;
    if (found == candidates.end()) {
        index = forward ? 0U : candidates.size() - 1U;
    } else if (forward) {
        index = (static_cast<std::size_t>(found - candidates.begin()) + 1U) %
                candidates.size();
    } else {
        const std::size_t current_index =
            static_cast<std::size_t>(found - candidates.begin());
        index = current_index == 0U ? candidates.size() - 1U
                                   : current_index - 1U;
    }
    pending_focus_traversal_ = forward ? FocusTraversal::forward : FocusTraversal::backward;
    // Focus handlers may close and destroy this window: the traversal mark
    // is written back only while it lives.
    const detail::CallOutCaller caller = call_out_caller();
    const bool moved = request_focus(candidates[index]);
    if (!caller.survived()) {
        return moved;
    }
    pending_focus_traversal_ = FocusTraversal::none;
    return moved;
}

void SurfaceRoot::set_focus_regions(std::vector<Control::Ptr> regions) {
    require_root_thread("focus region mutation");
    for (std::size_t index = 0; index < regions.size(); ++index) {
        const Control::Ptr& region = regions[index];
        if (!region || !(*region).is_alive() || detail::ControlTreeAccess::surface_root(*region) != this) {
            throw std::invalid_argument("GUI.Forms focus regions must be attached to this Window");
        }
        for (std::size_t other = 0; other < index; ++other) {
            if (regions_nest(*regions[other], *region)) {
                throw std::invalid_argument("GUI.Forms focus regions must be distinct and not nested");
            }
        }
    }
    std::vector<FocusRegion> next;
    next.reserve(regions.size());
    const Control::Ptr focused = focused_.lock();
    for (const Control::Ptr& region : regions) {
        FocusRegion entry;
        entry.region = region;
        if (focused && region_holds(*region, *focused)) {
            entry.remembered = focused;
        }
        next.push_back(std::move(entry));
    }
    focus_regions_.swap(next);
}

std::vector<Control::Ptr> SurfaceRoot::focus_regions() const {
    std::vector<Control::Ptr> regions;
    regions.reserve(focus_regions_.size());
    for (const FocusRegion& entry : focus_regions_) {
        const Control::Ptr region = entry.region.lock();
        if (region) {
            regions.push_back(region);
        }
    }
    return regions;
}

bool SurfaceRoot::add_focus_region(const Control::Ptr& region) {
    require_root_thread("focus region mutation");
    if (!region || !(*region).is_alive() || detail::ControlTreeAccess::surface_root(*region) != this) {
        return false;
    }
    for (const FocusRegion& entry : focus_regions_) {
        const Control::Ptr existing = entry.region.lock();
        if (!existing) {
            continue;
        }
        if (regions_nest(*existing, *region)) {
            return false;
        }
    }
    FocusRegion entry;
    entry.region = region;
    const Control::Ptr focused = focused_.lock();
    if (focused && region_holds(*region, *focused)) {
        entry.remembered = focused;
    }
    focus_regions_.push_back(std::move(entry));
    return true;
}

void SurfaceRoot::remember_region_focus(const Control::Ptr& control) {
    for (FocusRegion& entry : focus_regions_) {
        const Control::Ptr region = entry.region.lock();
        if (region && region_holds(*region, *control)) {
            entry.remembered = control;
        }
    }
}

// Focuses the region's remembered control while it is still inside the
// region and can take focus, or else the region's first Tab stop.
bool SurfaceRoot::focus_into_region(const FocusRegion& entry) {
    const Control::Ptr region = entry.region.lock();
    if (!region || !(*region).is_alive() || detail::ControlTreeAccess::surface_root(*region) != this || !eligible(region)) {
        return false;
    }
    const Control::Ptr remembered = entry.remembered.lock();
    const bool remembered_usable = remembered && (*remembered).is_alive() &&
        detail::ControlTreeAccess::surface_root(*remembered) == this && region_holds(*region, *remembered);
    if (remembered_usable && request_focus(remembered)) {
        return true;
    }
    const ControlList candidates = focus_candidates(region);
    for (const Control::Ptr& candidate : candidates) {
        if (request_focus(candidate)) {
            return true;
        }
    }
    return false;
}

void SurfaceRoot::note_window_toast_inputs(bool focus_moved) {
    Window* const window = (*lifetime_).window;
    if (window == nullptr || static_cast<SurfaceRoot*>(window) != this) {
        return;
    }
    (*window).note_toast_inputs(focus_moved);
}

Control::Ptr SurfaceRoot::window_toast_region() const noexcept {
    const Window* const window = (*lifetime_).window;
    if (window == nullptr || static_cast<const SurfaceRoot*>(window) != this) {
        return Control::Ptr{};
    }
    Control::Ptr region = (*window).toast_focus_region();
    return region;
}

bool SurfaceRoot::move_focus_region(bool forward) {
    require_root_thread("focus region traversal");
    if (!focus_scopes_.empty()) {
        return false;
    }
    // The regions as declared when the traversal starts: each attempt's
    // request_focus runs application handlers, which may declare other
    // regions (set_focus_regions swaps the list), so the walk keeps its own
    // copy and never indexes the live list past a handler (A-gf-core-17-F2).
    std::vector<FocusRegion> regions = focus_regions_;
    // The toast that shows is a region after the declared ones, so its
    // action is reachable from the keyboard (WCAG 2.1.1). With none
    // declared, the rest of the window is the other region, entered at the
    // control focus left for the toast.
    const Control::Ptr focused = focused_.lock();
    const Control::Ptr toast = window_toast_region();
    const bool focus_in_toast = toast && focused && region_holds(*toast, *focused);
    if (toast) {
        if (regions.empty() && root_) {
            FocusRegion rest{};
            rest.region = root_;
            rest.remembered = toast_return_focus_;
            regions.push_back(std::move(rest));
        }
        FocusRegion entry{};
        entry.region = toast;
        regions.push_back(std::move(entry));
        if (!focus_in_toast) {
            toast_return_focus_ = focused;
        }
    }
    if (regions.empty()) {
        return false;
    }
    const std::size_t count = regions.size();
    // The region holding the focused control, if any: searched from the
    // last, so the toast's layer is found before a region that may hold it.
    std::optional<std::size_t> current{};
    for (std::size_t remaining = count; remaining > 0U && focused; --remaining) {
        const std::size_t index = remaining - 1U;
        const Control::Ptr region = regions[index].region.lock();
        if (region && region_holds(*region, *focused)) {
            current = index;
            break;
        }
    }
    // The regions are tried one after another from `origin`, wrapping: from
    // inside a region, each other region once, starting beside it; from
    // outside every region, all of them, from the first (forward) or the
    // last (backward), as if leaving a region just before the first or just
    // after the last.
    std::size_t origin = forward ? count - 1U : 0U;
    std::size_t attempts = count;
    if (current) {
        origin = *current;
        attempts = count - 1U;
    }
    for (std::size_t step = 0; step < attempts; ++step) {
        const std::size_t index = forward ? (origin + 1U + step) % count : (origin + count - 1U - step) % count;
        if (focus_into_region(regions[index])) {
            return true;
        }
    }
    return false;
}

void SurfaceRoot::capture_pointer(const Control::Ptr& control, std::uint64_t pointer_id) {
    require_root_thread("pointer capture");
    if (control && !eligible(control)) {
        throw std::logic_error("GUI.Forms cannot capture pointer to a foreign control");
    }
    std::uint64_t pointer = pointer_id;
    if (pointer == 0) {
        pointer = control && captured_.lock() == control ? captured_pointer_id_ : pressed_pointer_id_;
    }
    change_pointer_capture(control, pointer == 0 ? 1 : pointer, false);
}

void SurfaceRoot::release_pointer() {
    require_root_thread("pointer capture release");
    change_pointer_capture({}, 0, false);
}

void SurfaceRoot::change_pointer_capture(const Control::Ptr& control,
                                    std::uint64_t pointer_id,
                                    bool revoked) {
    const Control::Ptr previous = captured_.lock();
    if (previous == control && (!control || captured_pointer_id_ == pointer_id)) {
        return;
    }
    if (control) {
        captured_ = control;
        captured_pointer_id_ = pointer_id;
    } else {
        captured_.reset();
        captured_pointer_id_ = 0;
    }
    if (previous && host_services_ != nullptr) { (*host_services_).revoke_cursor_interaction(); }
    // The losing control's handler and the drag it ends (a client's end
    // raising its change event) may close and destroy this window: nothing
    // of it is read after that.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    // WinForms' MouseCaptureChanged, on the control losing the capture;
    // after the MouseUp when a primary release ends it.
    if (previous && previous != control) {
        if (defer_capture_changed_) {
            deferred_capture_changed_ = previous;
        } else {
            // A capture lost before the release ends the sequence: the
            // press's click is forgotten (input order rule 5). A revocation
            // (the subtree turned ineligible) forgets and counts the press
            // itself after this, so it only marks the break here; resetting
            // the press here would hide it from press_revocations.
            if (revoked) {
                ++input_sequence_breaks_;
            } else {
                break_pointer_sequences();
            }
            // A control that is being disposed is not told, as a focus
            // publication tells it nothing (FocusChangePublication): it can
            // no longer change, and an override that invalidates throws
            // DisposedError out of the noexcept disposal that revoked the
            // capture (dispose_subtree), which ends the process (state hunt:
            // MonthCalendar and Plot3DView disposed while pressed).
            if ((*previous).is_alive() &&
                !detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                     &detail::ControlTreeAccess::on_mouse_capture_changed, *previous)) {
                return;
            }
            if (window_destroyed(*lifetime, presenting)) {
                return;
            }
        }
    }
    if (revoked && previous) {
        metrics_.record_capture_revocation();
    }
    // A drag whose subject lost the capture ends (the engine ignores the
    // release it makes itself). A primary release frees the capture before
    // the release reaches the subject, which then ends the drag itself.
    if (previous && previous != control && drag_engine_ && !defer_capture_changed_) {
        (*drag_engine_).note_capture_lost(*previous);
        if (window_destroyed(*lifetime, presenting)) {
            return;
        }
    }
    PointerCaptureChange change;
    change.captured = static_cast<bool>(control);
    change.control_id = control ? (*control).runtime_id() : RuntimeId{};
    change.stable_id = control ? std::string((*control).stable_id().value()) : std::string{};
    change.pointer_id = control ? pointer_id : 0;
    const Control::Ptr publication_owner = control ? control : previous;
    if (publication_owner) {
        detail::ControlTreeAccess::publish_change(*publication_owner, static_cast<const void*>(&pointer_capture_changed_),
            PointerCapturePublication{this, publication_owner, change});
    } else {
        gui_forms::detail::call_out_last(pointer_capture_changed_, change);
    }
}

bool SurfaceRoot::dispatch_pointer(PointerEvent event) {
    require_root_thread("pointer dispatch");
    ShadowFrameCall shadow_frame(ShadowFrameKind::input_dispatch, (*root_).stable_id().value(), "pointer", 0U);
    const bool handled = dispatch_pointer_in_frame(std::move(event));
    shadow_frame.returned();
    return handled;
}

bool SurfaceRoot::dispatch_pointer_in_frame(PointerEvent event) {
    if (routines_running()) {
        return defer_input(DeferredInput{std::move(event)});
    }
    // A press gives a ring Show me lent back to focus (point_out).
    if (event.action == PointerAction::down) {
        clear_pointed_out();
    }
    metrics_.record_input();
    // A raiser below (a hover crossing, the route, the mouse events) may
    // close and destroy this window; each stops as soon as it has.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    // An event nobody stamped carries its dispatch time
    // (PointerEvent::timestamp_nanoseconds).
    if (event.timestamp_nanoseconds == 0U) {
        const FrameTime stamped = input_now();
        event.timestamp_nanoseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(stamped.time_since_epoch()).count());
    }
    // A press or a wheel that is not the fling's own ends a running touch
    // fling before it is routed (window_touch_pan.cpp).
    if (touch_pan_.fling && !touch_pan_.dispatching) {
        interrupt_touch_fling(event);
    }
    if (scroll_snap_.snap && !scroll_snap_.dispatching) {
        interrupt_scroll_snap(event);
    }
    // A confined or locked relative pointer takes buttons and the wheel as
    // its samples (no routing, no derived clicks); free mode routes on.
    if (relative_pointer_.hold && relative_pointer_takes_pointer(event)) {
        return true;
    }
    // The input state sees the event before any control does.
    detail::InteractionState& interaction = interaction_state();
    interaction.note_pointer(event);
    const FrameTime input_time = input_now();
    const PointerSettings& pointer_settings = presentation_settings().pointer;
    note_engine_pointer(event);
    if (event.action == PointerAction::down &&
        event.button == PointerButton::primary) {
        // The focus cue's handlers may close and destroy this window.
        set_focus_cue_visible(false);
        if (window_destroyed(*lifetime, presenting)) {
            return true;
        }
    }
    PointerHit hit{};
    if (event.action == PointerAction::move) {
        hit = take_pointer_hit(event.position, pointer_source(event.pointer_id));
        Control::Ptr next_hover = hit.target;
        Control::Ptr previous_hover = hovered_.lock();
        if (previous_hover != next_hover) {
            if (previous_hover && eligible(previous_hover)) {
                PointerEvent leave = event;
                leave.action = PointerAction::leave;
                leave.button = PointerButton::none;
                leave.phase = EventPhase::target;
                leave.handled = false;
                metrics_.record_callback_emitted();
                set_pointer_over(*previous_hover, false);
                // MouseLeave carries the control's own handling of the
                // crossing (its override) and then the subscribers, before
                // the observers of the raw leave.
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_mouse_leave, *previous_hover)) {
                    return true;
                }
                if ((*previous_hover).is_alive()) {
                    detail::ControlTreeAccess::publish_change(*previous_hover, detail::ControlTreeAccess::pointer_observed_(*previous_hover), leave);
                    if (window_destroyed(*lifetime, presenting)) {
                        return true;
                    }
                }
            }
            hovered_ = next_hover;
            interaction.hover_entered(next_hover, event.position, input_time, pointer_settings);
            if (next_hover && eligible(next_hover)) {
                PointerEvent enter = event;
                enter.action = PointerAction::enter;
                enter.button = PointerButton::none;
                enter.phase = EventPhase::target;
                enter.handled = false;
                metrics_.record_callback_emitted();
                set_pointer_over(*next_hover, true);
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_mouse_enter, *next_hover)) {
                    return true;
                }
                if ((*next_hover).is_alive()) {
                    detail::ControlTreeAccess::publish_change(*next_hover, detail::ControlTreeAccess::pointer_observed_(*next_hover), enter);
                    if (window_destroyed(*lifetime, presenting)) {
                        return true;
                    }
                }
            }
        } else {
            interaction.hover_moved(event.position, input_time, pointer_settings);
        }
        note_window_toast_inputs(false);
        if (tool_tips_) {
            (*tool_tips_).pointer_moved(event.position, hovered_.lock(), input_time);
            if (window_destroyed(*lifetime, presenting)) {
                return true;
            }
        }
    } else if (event.action == PointerAction::down && tool_tips_) {
        (*tool_tips_).pointer_pressed();
        if (window_destroyed(*lifetime, presenting)) {
            return true;
        }
    } else if (event.action == PointerAction::leave) {
        // The pointer left the window: nothing is hovered until it returns,
        // and the control it was over is no longer hot: its MouseLeave
        // (its own handling, then the subscribers). The leave is then
        // routed through the preview and bubble phases as before; its
        // target phase raises nothing.
        if (Control::Ptr previous_hover = hovered_.lock()) {
            set_pointer_over(*previous_hover, false);
            if (eligible(previous_hover)) {
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_mouse_leave, *previous_hover)) {
                    return true;
                }
            }
        }
        hovered_.reset();
        interaction.hover_entered({}, event.position, input_time, pointer_settings);
        note_window_toast_inputs(false);
        if (tool_tips_) {
            (*tool_tips_).pointer_left();
        }
        if (window_destroyed(*lifetime, presenting)) {
            return true;
        }
    }
    sync_hover_wake();
    Control::Ptr pressed_for_release;
    Control::Ptr target;
    const std::uint64_t sequence_breaks = input_sequence_breaks_;
    bool click_suppressed = false;
    const bool handled = route_pointer(event, pressed_for_release, target, hit, click_suppressed);
    if (window_destroyed(*lifetime, presenting)) {
        return true;
    }
    // A touch pan's wheel feeds its fling (window_touch_pan.cpp).
    if (event.action == PointerAction::wheel && pointer_source(event.pointer_id) == PointerSource::touch) {
        note_touch_wheel(event);
    }
    // A precise scroll at rest may snap (ScrollSnap, window_touch_pan.cpp);
    // the note reads declarations and schedules frames, running no handler.
    if (event.action == PointerAction::wheel && !scroll_snap_.dispatching) {
        note_scroll_rest(event, target);
    }
    if (detail::route_observed()) {
        report_route(true, static_cast<std::uint8_t>(event.action),
                                               static_cast<std::uint32_t>(event.button), event.position,
                                               target.get(), handled);
    }
    raise_mouse_events(event, target, pressed_for_release, hit, click_suppressed, sequence_breaks);
    return handled;
}

SurfaceRoot::PointerHit SurfaceRoot::take_pointer_hit(Point position, PointerSource source) {
    PointerHit hit{};
    // A touch may select a target through its owned padding; a click hits
    // what is drawn.
    hit.target = owned_band_applies(source) ? touch_hit_test(position) : hit_test(position);
    hit.position = position;
    hit.source = source;
    hit.semantic_generation = semantic_generation_;
    hit.layout_pass = layout_pass_sequence_;
    hit.mutation = mutation_sequence_;
    hit.taken = true;
    return hit;
}

Control::Ptr SurfaceRoot::reuse_pointer_hit(PointerHit& hit, Point position, PointerSource source) {
    const bool current = hit.taken && hit.source == source && hit.position.x == position.x &&
                         hit.position.y == position.y &&
                         hit.semantic_generation == semantic_generation_ &&
                         hit.layout_pass == layout_pass_sequence_ && hit.mutation == mutation_sequence_ &&
                         !layout_dirty_ && (!hit.target || detail::ControlTreeAccess::indexed_by(*hit.target, segment()));
    if (!current) {
        hit = take_pointer_hit(position, source);
    }
    return hit.target;
}

bool SurfaceRoot::route_pointer(PointerEvent& event, Control::Ptr& pressed_for_release, Control::Ptr& target_out,
                                PointerHit& hit, bool& click_suppressed) {
    Control::Ptr target = captured_.lock();
    if (!target && event.action == PointerAction::wheel) {
        target = wheel_latch_target(event);
    }
    // A touch pan's first wheel goes to the control its settle found to
    // pan that axis (settle_touch_action), which the latch then keeps.
    if (!target && event.action == PointerAction::wheel && event.wheel_phase == WheelPhase::began) {
        target = touch_pan_target(event);
    }
    if (!target) {
        target = reuse_pointer_hit(hit, event.position, pointer_source(event.pointer_id));
    }
    if (event.action == PointerAction::wheel && event.wheel_phase == WheelPhase::began) {
        wheel_latch_ = target;
    }
    const bool primary_press = event.action == PointerAction::down && event.button == PointerButton::primary;
    if (!target) {
        if (primary_press) {
            trace_press(event, nullptr, nullptr, PressOutcome::no_target);
        }
        return false;
    }

    // A release callback may synchronously open a modal window. Relinquish both
    // retained and platform capture before user code runs so that the modal can
    // receive its first pointer message. Keep a strong reference to the
    // pressed control for the later click qualification.
    const bool primary_release = event.action == PointerAction::up &&
        event.button == PointerButton::primary;
    // Every handler below may close and destroy this window: the route ends
    // there, as dispatch_pointer_in_frame then sees.
    const detail::CallOutCaller caller = call_out_caller();
    if (primary_release) {
        pressed_for_release = pressed_.lock();
        pressed_.reset();
        defer_capture_changed_ = true;
        release_pointer();
        if (!caller.survived()) {
            return true;
        }
        defer_capture_changed_ = false;
    }
    // The secondary and middle buttons click too (WinForms' Click on any
    // button); their presses hold no capture.
    const bool other_button = event.button == PointerButton::secondary || event.button == PointerButton::middle;
    const std::size_t other_index = event.button == PointerButton::middle ? 1U : 0U;
    if (other_button && event.action == PointerAction::up) {
        pressed_for_release = pressed_other_[other_index].lock();
        pressed_other_[other_index].reset();
    }

    const std::vector<Control::Ptr> route = route_to(target);
    event.phase = EventPhase::preview;
    for (const std::shared_ptr<gui_forms::Control>& control : route) {
        if (!eligible(control)) {
            continue;
        }
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(caller, &Control::on_pointer_preview, *control, event)) {
            return true;
        }
        // A handler may dispose its own control (audit A6).
        if ((*control).is_alive()) {
            detail::ControlTreeAccess::publish_change(*control, detail::ControlTreeAccess::pointer_preview_observed_(*control), event);
            if (!caller.survived()) {
                return true;
            }
        }
        if (event.handled) {
            if (primary_press) {
                trace_press(event, target.get(), control.get(), PressOutcome::preview_handled);
            }
            return true;
        }
    }

    if (!eligible(target)) {
        return event.handled;
    }

    if (event.action == PointerAction::down &&
        event.button == PointerButton::primary) {
        // The focus change's handlers may destroy this window: the route
        // ends there, as dispatch_pointer_in_frame then sees.
        const std::shared_ptr<detail::WindowLifetime> focus_lifetime = lifetime_;
        Window* const focus_presenting = (*focus_lifetime).window;
        const bool accepts_press = !(*target).focusable.read() || request_focus(target);
        if (window_destroyed(*focus_lifetime, focus_presenting)) {
            return true;
        }
        if (!accepts_press) {
            // Prevent-mode validation rejects the input transaction that
            // attempted to enter this focusable target. In particular, a
            // Button must not publish Click after focus validation failed.
            event.handled = true;
            trace_press(event, target.get(), nullptr, PressOutcome::focus_refused);
            return true;
        }
        if (eligible(target)) {
            pressed_ = target;
            pressed_pointer_id_ = event.pointer_id == 0 ? 1 : event.pointer_id;
            capture_pointer(target, pressed_pointer_id_);
        }
    }
    if (other_button && event.action == PointerAction::down) {
        pressed_other_[other_index] = target;
    }

    if (eligible(target)) {
        if (primary_press) {
            trace_press(event, target.get(), nullptr, PressOutcome::delivered);
        }
        target_out = target;
        event.phase = EventPhase::target;
        metrics_.record_callback_emitted();
        const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
        Window* const presenting = (*lifetime).window;
        const bool suppress_click = raise_pointer_target(*target, event);
        // A raiser may close this window (a subscriber's dialog OK).
        if ((*lifetime).window != presenting) {
            return true;
        }
        click_suppressed = event.action == PointerAction::up && suppress_click;
        // A handler may dispose its own control (audit A6).
        if ((*target).is_alive()) {
            detail::ControlTreeAccess::publish_change(*target, detail::ControlTreeAccess::pointer_observed_(*target), event);
            // Its subscribers run at once and may close this window, as in
            // the preview phase.
            if (!caller.survived()) {
                return true;
            }
        }
    }
    if (!event.handled) {
        event.phase = EventPhase::bubble;
        for (ControlList::const_reverse_iterator iterator = route.rbegin();
             iterator != route.rend(); ++iterator) {
            if (*iterator == target || !eligible(*iterator)) {
                continue;
            }
            metrics_.record_callback_emitted();
            if (!detail::call_out_to(caller, &Control::on_pointer_bubble, *(*iterator), event)) {
                return true;
            }
            if (event.handled) {
                break;
            }
        }
    }
    return event.handled;
}

Control::Ptr SurfaceRoot::gesture_target(const GestureEvent& event) {
    Control::Ptr target = captured_.lock();
    if (target) {
        return target;
    }
    const bool own_gesture = event.kind == GestureKind::smart_magnify;
    if (!own_gesture && event.gesture_phase != GesturePhase::began) {
        target = gesture_latch_.lock();
        if (target && !eligible(target)) {
            target.reset();
        }
    }
    if (!target) {
        target = hit_test(event.position);
    }
    if (!own_gesture && event.gesture_phase == GesturePhase::began) {
        gesture_latch_ = target;
    }
    return target;
}

bool SurfaceRoot::dispatch_gesture(GestureEvent event) {
    require_root_thread("gesture dispatch");
    if (routines_running()) {
        return defer_input(DeferredInput{std::move(event)});
    }
    metrics_.record_input();
    if (event.timestamp_nanoseconds == 0U) {
        const FrameTime stamped = input_now();
        event.timestamp_nanoseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(stamped.time_since_epoch()).count());
    }
    const Control::Ptr target = gesture_target(event);
    // The gesture's last event goes to its latched control and then
    // releases the latch.
    if (gesture_phase_final(event.gesture_phase)) {
        gesture_latch_.reset();
    }
    if (!target || !eligible(target)) {
        return false;
    }
    // A handler may close and destroy this window: its lifetime record then
    // names no window, and nothing more is raised.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    // Target first, then the ancestors nearest first (route_to lists the
    // root first and the target last).
    const std::vector<Control::Ptr> route = route_to(target);
    event.handled = false;
    for (std::vector<Control::Ptr>::const_reverse_iterator iterator = route.rbegin(); iterator != route.rend();
         ++iterator) {
        const Control::Ptr& control = *iterator;
        if (!eligible(control)) {
            continue;
        }
        event.phase = control == target ? EventPhase::target : EventPhase::bubble;
        const Rect bounds = (*control).absolute_bounds();
        GestureEventArgs arguments = gesture_event_arguments(event, Point{bounds.x, bounds.y});
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                 &detail::ControlTreeAccess::on_gesture, *control, arguments)) {
            return true;
        }
        if (arguments.handled) {
            event.handled = true;
            break;
        }
    }
    return event.handled;
}

void SurfaceRoot::trace_press(const PointerEvent& event, const Control* target, const Control* handled_by,
                              PressOutcome outcome) {
    press_trace_.presses = press_trace_.presses + 1U;
    press_trace_.position = event.position;
    press_trace_.outcome = outcome;
    press_trace_.target_stable_id.clear();
    press_trace_.target_control_id.clear();
    press_trace_.handled_by.clear();
    if (target != nullptr) {
        press_trace_.target_stable_id = std::string((*target).stable_id().value());
        press_trace_.target_control_id = std::string((*target).anatomy().control_id);
    }
    if (handled_by != nullptr) {
        press_trace_.handled_by = std::string((*handled_by).stable_id().value());
    }
    if (!press_traced()) {
        return;
    }
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fprintf(stderr, "gui-forms-press: %s target=%s (%s) handled-by=%s at %.1f,%.1f\n",
                                   press_outcome_name(outcome), press_trace_.target_stable_id.c_str(),
                                   press_trace_.target_control_id.c_str(), press_trace_.handled_by.c_str(), event.position.x,
                                   event.position.y));
}

void SurfaceRoot::report_route(bool pointer, std::uint8_t action, std::uint32_t code, Point position,
                               const Control* target, bool handled) const noexcept {
    try {
        detail::RouteRecord record{};
        record.kind = pointer ? detail::RouteKind::pointer : detail::RouteKind::key;
        record.action = action;
        record.code = code;
        record.x = position.x;
        record.y = position.y;
        if (target != nullptr) {
            record.target_stable_id = std::string((*target).stable_id().value());
            record.target_control_id = std::string((*target).anatomy().control_id);
        }
        record.handled = handled;
        detail::notify_route(*this, record);
    } catch (...) {
        // Out of memory: the trace misses one event; the route is unchanged.
    }
}

// Scroll latching (WheelPhase): the control a gesture's later events go to.
// A new gesture, an event outside any gesture, and the gesture's last event
// (cancelled, momentum_ended) release the latch; the last event still goes
// to the latched control. Returns null, routing by hit test, without a
// latch or when the latched control is no longer eligible.
Control::Ptr SurfaceRoot::wheel_latch_target(const PointerEvent& event) {
    Control::Ptr latched = wheel_latch_.lock();
    switch (event.wheel_phase) {
    case WheelPhase::changed:
    case WheelPhase::ended:
    case WheelPhase::momentum:
        // Within a gesture: the latch holds.
        break;
    case WheelPhase::cancelled:
    case WheelPhase::momentum_ended:
        wheel_latch_.reset();
        break;
    case WheelPhase::none:
    case WheelPhase::began:
    default:
        wheel_latch_.reset();
        latched.reset();
        break;
    }
    if (latched && !eligible(latched)) {
        latched.reset();
    }
    return latched;
}

MouseEventArgs SurfaceRoot::mouse_event_arguments(const Control& target, const PointerEvent& event) const {
    // WinForms' MouseEventArgs: the press's click count (the release
    // carries the count of the press it ends), the control-relative
    // position and the wheel delta; then the routed event's own fields.
    const ScaleFrame frame = target.window_frame();
    const std::uint32_t press_clicks = interaction_ ? (*interaction_).last_click_count() : 0U;
    const MouseEventArgs arguments = gui_forms::mouse_event_arguments(event, frame, press_clicks);
    return arguments;
}

bool SurfaceRoot::pointer_seen() const noexcept {
    const bool seen = interaction_ && (*interaction_).pointer_seen();
    return seen;
}

PointerLocation SurfaceRoot::pointer_location() const noexcept {
    PointerLocation location{};
    if (!pointer_seen()) {
        return location;
    }
    location.window_position = (*interaction_).pointer_position();
    location.location = location.window_position;
    location.inside = (*interaction_).pointer_inside();
    return location;
}

bool SurfaceRoot::raise_pointer_target(Control& target, PointerEvent& event) {
    MouseEventArgs arguments = mouse_event_arguments(target, event);
    const detail::CallOutCaller caller = call_out_caller();
    switch (event.action) {
    case PointerAction::down:
        // Nothing of the root is read after the switch (the event and the
        // arguments are the caller's): survival is the caller's to check.
        static_cast<void>(detail::call_out_to(caller, &detail::ControlTreeAccess::on_mouse_down, target, arguments));
        break;
    case PointerAction::up:
        // Nothing of the root is read after the switch (the event and the
        // arguments are the caller's): survival is the caller's to check.
        static_cast<void>(detail::call_out_to(caller, &detail::ControlTreeAccess::on_mouse_up, target, arguments));
        break;
    case PointerAction::move:
        // Nothing of the root is read after the switch (the event and the
        // arguments are the caller's): survival is the caller's to check.
        static_cast<void>(detail::call_out_to(caller, &detail::ControlTreeAccess::on_mouse_move, target, arguments));
        break;
    case PointerAction::wheel:
        // Nothing of the root is read after the switch (the event and the
        // arguments are the caller's): survival is the caller's to check.
        static_cast<void>(detail::call_out_to(caller, &detail::ControlTreeAccess::on_mouse_wheel, target, arguments));
        break;
    case PointerAction::enter:
    case PointerAction::leave:
    default:
        // The hover tracking raises MouseEnter and MouseLeave.
        break;
    }
    event.handled = arguments.handled;
    return arguments.suppress_click;
}

void SurfaceRoot::raise_mouse_events(const PointerEvent& event, const Control::Ptr& target,
                                     const Control::Ptr& pressed_for_release, PointerHit& hit,
                                     bool click_suppressed, std::uint64_t sequence_breaks) {
    // A click handler may close and destroy this window (a dialog's OK):
    // its lifetime record then names no window, and nothing more is raised.
    // The record is held so it outlives the window; it is checked after
    // every handler.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    if (target && event.action == PointerAction::up) {
        raise_release_clicks(event, *target, pressed_for_release, hit, click_suppressed, sequence_breaks);
        if ((*lifetime).window != presenting) {
            return;
        }
    }
    // MouseCaptureChanged on the control a primary release took the
    // capture from, after the release's events (or the rest of them were
    // dropped): the capture's end is physical and always reported.
    const Control::Ptr lost_capture = deferred_capture_changed_.lock();
    deferred_capture_changed_.reset();
    if (lost_capture && (*lost_capture).is_alive()) {
        detail::call_out_last_to(&detail::ControlTreeAccess::on_mouse_capture_changed, *lost_capture);
    }
}

void SurfaceRoot::break_pointer_sequences() noexcept {
    ++input_sequence_breaks_;
    pressed_.reset();
    for (Control::WeakPtr& pressed : pressed_other_) {
        pressed.reset();
    }
}

bool SurfaceRoot::click_sequence_intact(const Control::Ptr& pressed, std::uint64_t sequence_breaks,
                                        const std::shared_ptr<detail::WindowLifetime>& lifetime,
                                        const Window* presenting) const noexcept {
    const bool intact = (*lifetime).window == presenting && input_sequence_breaks_ == sequence_breaks &&
                        eligible(pressed);
    return intact;
}

void SurfaceRoot::raise_release_clicks(const PointerEvent& event, Control& target,
                                       const Control::Ptr& pressed_for_release, PointerHit& hit,
                                       bool click_suppressed, std::uint64_t sequence_breaks) {
    // A release over the control the same button pressed is its click, for
    // any button as in WinForms (unless the control raises clicks for the
    // primary button only, as ButtonBase does): Click and MouseClick, or
    // DoubleClick and MouseDoubleClick for a press the host counted as a
    // double-click's second on a control with standard_click and
    // standard_double_click (that press raises no Click). The window's
    // rules see each before the control's subscribers (the owner's Q-C5);
    // a rule that consumes one keeps it from them, and a consumed Click
    // also from on_activate. A primary Click is followed by on_activate.
    // All of them follow the MouseUp the route raised (rule 2), none when
    // that MouseUp set suppress_click (rule 3; handled only ends the route), and the rest are dropped once the
    // sequence breaks (rule 5: click_sequence_intact after every handler).
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    MouseEventArgs args = mouse_event_arguments(target, event);
    const Control::Ptr released_over = reuse_pointer_hit(hit, event.position, pointer_source(event.pointer_id));
    const bool primary = event.button == PointerButton::primary;
    const bool clicked = !click_suppressed && pressed_for_release && pressed_for_release == released_over &&
                         click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting) &&
                         (primary || !detail::ControlTreeAccess::type_constants(*pressed_for_release).clicks_primary_button_only);
    if (!clicked) {
        return;
    }
    Control& control = *pressed_for_release;
    // As in WinForms, DoubleClick needs both StandardClick and
    // StandardDoubleClick.
    const bool double_clicked = args.clicks >= 2U && control.has_style(ControlStyles::standard_click) &&
                                control.has_style(ControlStyles::standard_double_click);
    const bool single_clicked = !double_clicked && control.has_style(ControlStyles::standard_click);
    if (double_clicked) {
        const bool double_click_consumed = offer_mouse_rules(detail::MouseRuleEvent::double_click, control, nullptr);
        if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
            return;
        }
        if (!double_click_consumed) {
            if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                     &detail::ControlTreeAccess::on_double_click, control)) {
                return;
            }
            if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
                return;
            }
        }
        const bool consumed = offer_mouse_rules(detail::MouseRuleEvent::mouse_double_click, control, &args);
        if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
            return;
        }
        if (!consumed) {
            detail::call_out_last_to(&detail::ControlTreeAccess::on_mouse_double_click, control, args);
        }
        return;
    }
    if (!single_clicked) {
        return;
    }
    const bool click_consumed = offer_mouse_rules(detail::MouseRuleEvent::click, control, nullptr);
    if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
        return;
    }
    if (!click_consumed) {
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                 &detail::ControlTreeAccess::on_click, control)) {
            return;
        }
        if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
            return;
        }
    }
    const bool consumed = offer_mouse_rules(detail::MouseRuleEvent::mouse_click, control, &args);
    if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
        return;
    }
    if (!consumed) {
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                 &detail::ControlTreeAccess::on_mouse_click, control, args)) {
            return;
        }
        if (!click_sequence_intact(pressed_for_release, sequence_breaks, lifetime, presenting)) {
            return;
        }
    }
    if (!click_consumed && primary) {
        metrics_.record_callback_emitted();
        metrics_.record_activation();
        detail::call_out_last_to(&Control::on_activate, control);
    }
}

bool SurfaceRoot::offer_mouse_rules(detail::MouseRuleEvent event, Control& control, const MouseEventArgs* arguments) {
    if (offer_mouse_rules_ == nullptr) {
        return false;
    }
    // Held for the offer: a rule's action may close and destroy this window,
    // which must not end the rule set while it evaluates.
    const std::shared_ptr<RuleSet> rules = rules_;
    const bool consumed = offer_mouse_rules_(*rules, event, control, arguments);
    return consumed;
}

bool SurfaceRoot::dispatch_key(KeyEvent event) {
    require_root_thread("key dispatch");
    ShadowFrameCall shadow_frame(ShadowFrameKind::input_dispatch, (*root_).stable_id().value(), "key", 0U);
    const bool handled = dispatch_key_in_frame(std::move(event));
    shadow_frame.returned();
    return handled;
}

bool SurfaceRoot::dispatch_key_in_frame(KeyEvent event) {
    if (routines_running()) {
        return defer_input(DeferredInput{std::move(event)});
    }
    const bool key_down = event.action == KeyAction::down;
    // A key gives a ring Show me lent back to focus (point_out).
    if (key_down) {
        clear_pointed_out();
    }
    // A raiser below (key_state_changed, the popup's route, the relative
    // pointer's end, the drag, the key route) may close and destroy this
    // window: nothing of it is read once its lifetime says it is gone, and
    // the key counts as taken.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    // The input state sees the key before any control does; a change of a
    // key's held state is raised raw (key_state_changed) before any route
    // can consume the key.
    const bool state_changed = interaction_state().note_key(event, input_now());
    if (state_changed) {
        KeyStateChange change;
        change.key_code = key_code_from_physical_key(event.physical_key);
        change.physical_key = event.physical_key;
        change.scan_code = event.scan_code;
        change.modifiers = event.modifiers;
        change.down = key_down;
        if (!detail::call_out(detail::CallOutCaller::of_window(lifetime, presenting), key_state_changed_, change)) {
            return true;
        }
    }
    // A lifted drop-down or picker's Popup window takes the key first.
    const bool forwarded = popup_input_forward_ != nullptr && (*popup_input_forward_).forward_key(event);
    if (forwarded || window_destroyed(*lifetime, presenting)) {
        return true;
    }
    // Escape ends a relative pointer mode, and the key goes no further.
    if (relative_pointer_takes_key(event) || window_destroyed(*lifetime, presenting)) {
        return true;
    }
    // A running drag takes the keys it uses (Escape; the keyboard mode's
    // arrows, Tab and Enter) before the rules and the focused control.
    if ((drag_engine_ && (*drag_engine_).key(event)) || window_destroyed(*lifetime, presenting)) {
        return true;
    }
    const bool escape = key_down && event.physical_key == PhysicalKey::escape;
    const std::uint8_t key_action = static_cast<std::uint8_t>(event.action);
    const std::uint32_t key_code = event.physical_key;
    const bool handled = route_key(std::move(event));
    if (detail::route_observed() && !window_destroyed(*lifetime, presenting)) {
        const Control::Ptr focused = focused_.lock();
        report_route(false, key_action, key_code, Point{}, focused.get(), handled);
    }
    // A key_down handler or the focused control's own handling that closed
    // the window leaves tool_tips_ freed (hostile_handlers, destroy_window).
    if (window_destroyed(*lifetime, presenting)) {
        return handled;
    }
    // Escape dismisses a bubble. Any other key may have moved the keyboard
    // within the focused control, or shown the focus cue: the presenter
    // looks at what focus is on again.
    if (escape && tool_tips_) {
        (*tool_tips_).escape_pressed();
    } else if (key_down && tool_tips_) {
        (*tool_tips_).key_handled();
    }
    return handled;
}

bool SurfaceRoot::route_key(KeyEvent event) {
    metrics_.record_input();
    // Held before the first raiser: the focus cue's handlers
    // (on_focus_cue_changed, on_change_ui_cues) may close and destroy this
    // window, and a closed window routes the key no further.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    if (event.action == KeyAction::down) {
        set_focus_cue_visible(true);
        if (window_destroyed(*lifetime, presenting)) {
            return false;
        }
        // A new key's text is its own: an earlier suppression has lapsed.
        suppress_key_text_ = false;
    }
    // The window's key rules run before the control route (the owner's
    // Q-C5); a consuming rule ends the key. The set is held for the offer:
    // a rule's action may close and destroy this window.
    if (offer_key_rules_ != nullptr) {
        const std::shared_ptr<RuleSet> rules = rules_;
        const bool consumed = offer_key_rules_(*rules, event);
        if (consumed) {
            return true;
        }
        // A closed window routes the key no further.
        if ((*lifetime).window != presenting) {
            return false;
        }
    }
    // PreviewKeyDown on the focused control: is_input_key makes the key the
    // control's rather than a dialog key.
    bool input_key = false;
    Control::Ptr target = focused_.lock();
    if (event.action == KeyAction::down && target && eligible(target)) {
        PreviewKeyDownEventArgs preview;
        preview.key_code = key_code_from_physical_key(event.physical_key);
        preview.physical_key = event.physical_key;
        preview.modifiers = event.modifiers;
        preview.repeat = event.repeat;
        // Counted where the event has subscribers, as before the raiser.
        if (detail::ControlTreeAccess::key_events_(*target)) {
            metrics_.record_callback_emitted();
        }
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                 &detail::ControlTreeAccess::on_preview_key_down, *target, preview)) {
            return true;
        }
        input_key = preview.is_input_key;
    }
    // The command keys (ProcessCmdKey) come before the key events. An
    // accelerator's callback may close the window and still report the key
    // unhandled.
    if (focus_scopes_.empty() && dispatch_accelerator(event, true)) {
        return true;
    }
    if (window_destroyed(*lifetime, presenting)) {
        return true;
    }
    // The window's KeyPreview.
    bool closed = false;
    if (raise_window_key(event, closed)) {
        return true;
    }
    if (closed) {
        return true;
    }
    target = focused_.lock();
    if (!target || !eligible(target)) {
        return finish_unhandled_key(event, input_key);
    }
    const std::vector<Control::Ptr> route = route_to(target);
    event.phase = EventPhase::preview;
    for (const std::shared_ptr<gui_forms::Control>& control : route) {
        if (!eligible(control)) {
            continue;
        }
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting), &Control::on_key_preview, *control, event) || event.handled) {
            return true;
        }
    }
    if (!eligible(target)) {
        return event.handled;
    }
    // The target phase: KeyDown or KeyUp on the focused control, whose
    // override handles the key after its base raised the event.
    event.phase = EventPhase::target;
    if (raise_control_key(*target, event, closed)) {
        return true;
    }
    if (closed || !eligible(target)) {
        return true;
    }
    if (!event.handled) {
        event.phase = EventPhase::bubble;
        for (ControlList::const_reverse_iterator iterator = route.rbegin();
             iterator != route.rend(); ++iterator) {
            if (*iterator == target || !eligible(*iterator)) {
                continue;
            }
            metrics_.record_callback_emitted();
            if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting), &Control::on_key_bubble, *(*iterator), event)) {
                return true;
            }
            if (event.handled) {
                break;
            }
        }
    }
    if (event.handled) {
        return true;
    }
    return finish_unhandled_key(event, input_key);
}

bool SurfaceRoot::raise_window_key(const KeyEvent& event, bool& closed) {
    KeyEventArgs arguments = key_event_arguments(event);
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    const detail::CallOutCaller caller = detail::CallOutCaller::of_window(lifetime, presenting);
    const bool survived = event.action == KeyAction::down ? detail::call_out(caller, key_down_, arguments)
                                                          : detail::call_out(caller, key_up_, arguments);
    if (!survived) {
        closed = true;
        return true;
    }
    // suppress_key_press cancels the key's KeyPress and text (input order
    // rule 3; handled only ends the route), except inside a composition,
    // whose commit is the input method's.
    if (arguments.suppress_key_press && !composition_.present()) {
        suppress_key_text_ = true;
    }
    const bool handled = arguments.handled || arguments.suppress_key_press;
    return handled;
}

bool SurfaceRoot::raise_control_key(Control& control, const KeyEvent& event, bool& closed) {
    KeyEventArgs arguments = key_event_arguments(event);
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    // Counted where the events have subscribers, as before the raisers,
    // and once for the control's own handling (the target phase).
    if (detail::ControlTreeAccess::key_events_(control)) {
        metrics_.record_callback_emitted();
    }
    metrics_.record_callback_emitted();
    const detail::CallOutCaller caller = detail::CallOutCaller::of_window(lifetime, presenting);
    const bool survived = event.action == KeyAction::down
                              ? detail::call_out_to(caller, &detail::ControlTreeAccess::on_key_down, control, arguments)
                              : detail::call_out_to(caller, &detail::ControlTreeAccess::on_key_up, control, arguments);
    if (!survived) {
        closed = true;
        return true;
    }
    // suppress_key_press cancels the key's KeyPress and text (input order
    // rule 3; handled only ends the route), except inside a composition,
    // whose commit is the input method's.
    if (arguments.suppress_key_press && !composition_.present()) {
        suppress_key_text_ = true;
    }
    const bool handled = arguments.handled || arguments.suppress_key_press;
    return handled;
}

void SurfaceRoot::release_held_keys() {
    if (!interaction_) {
        return;
    }
    const detail::InteractionState::HeldKeys released = (*interaction_).copy_held_keys();
    (*interaction_).deactivated();
    suppress_key_text_ = false;
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    for (const HeldKey& held : released) {
        const std::uint32_t physical_key = held.physical_key;
        KeyStateChange change;
        change.key_code = key_code_from_physical_key(physical_key);
        change.physical_key = physical_key;
        change.released_by_deactivation = true;
        if (!detail::call_out(detail::CallOutCaller::of_window(lifetime, presenting),
                              key_state_changed_, change)) {
            return;
        }
        KeyEventArgs arguments;
        arguments.key_code = change.key_code;
        arguments.physical_key = physical_key;
        arguments.released_by_deactivation = true;
        if (!detail::call_out(detail::CallOutCaller::of_window(lifetime, presenting), key_up_, arguments)) {
            return;
        }
        const Control::Ptr focused = focused_.lock();
        if (focused && (*focused).is_alive()) {
            KeyEventArgs control_arguments;
            control_arguments.key_code = change.key_code;
            control_arguments.physical_key = physical_key;
            control_arguments.released_by_deactivation = true;
            if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                     &detail::ControlTreeAccess::on_key_up, *focused, control_arguments)) {
                return;
            }
        }
    }
}

bool SurfaceRoot::is_key_down(std::uint32_t physical_key) const noexcept {
    if (!interaction_) {
        return false;
    }
    const bool held = (*interaction_).holds(physical_key);
    return held;
}

bool SurfaceRoot::finish_unhandled_key(const KeyEvent& event, bool input_key) {
    // An accelerator's callback may close and destroy this window and still
    // report the key unhandled: nothing of the root is read then.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    if (dispatch_accelerator(event, false)) {
        return true;
    }
    if (window_destroyed(*lifetime, presenting)) {
        return true;
    }
    // A key the focused control claimed (is_input_key) is not a dialog key.
    if (input_key) {
        return false;
    }
    const bool traversal_key = event.action == KeyAction::down &&
        event.physical_key == PhysicalKey::tab;
    // F6 and Shift+F6 cycle the focus regions; other modifiers leave F6 to
    // the application.
    const bool region_key = event.action == KeyAction::down &&
        event.physical_key == PhysicalKey::f6 &&
        (event.modifiers == Modifier::none || event.modifiers == Modifier::shift);
    const bool forward =
        (static_cast<std::uint8_t>(event.modifiers) &
         static_cast<std::uint8_t>(Modifier::shift)) == 0U;
    if (dispatch_dialog_key(event)) {
        return true;
    }
    if (traversal_key) {
        return move_focus(forward);
    }
    if (region_key) {
        return move_focus_region(forward);
    }
    return false;
}

bool SurfaceRoot::resume_unhandled_key(const Control::Ptr& from, KeyEvent event) {
    require_root_thread("key dispatch");
    // The key was counted as input when it first reached this root.
    if (!from || !eligible(from)) {
        return false;
    }
    const std::vector<Control::Ptr> route = route_to(from);
    event.phase = EventPhase::bubble;
    event.handled = false;
    for (ControlList::const_reverse_iterator iterator = route.rbegin();
         iterator != route.rend(); ++iterator) {
        if (*iterator == from || !eligible(*iterator)) {
            continue;
        }
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(call_out_caller(), &Control::on_key_bubble, *(*iterator), event) || event.handled) {
            return true;
        }
    }
    const bool handled = finish_unhandled_key(event, false);
    return handled;
}

bool SurfaceRoot::dispatch_text(TextInputEvent event) {
    require_root_thread("text dispatch");
    ShadowFrameCall shadow_frame(ShadowFrameKind::input_dispatch, (*root_).stable_id().value(), "text", 0U);
    const bool handled = dispatch_text_in_frame(std::move(event));
    shadow_frame.returned();
    return handled;
}

bool SurfaceRoot::dispatch_text_in_frame(TextInputEvent event) {
    if (routines_running()) {
        return defer_input(DeferredInput{std::move(event)});
    }
    metrics_.record_input();
    if (popup_input_forward_ != nullptr && (*popup_input_forward_).forward_text(event)) {
        return true;
    }
    // An input method's marked text passes to the control untouched: no
    // KeyPress, no suppression, until the composition commits. Marked text
    // opens the composition in the focused control; the commit (text, not
    // composing) or the cancel (composing, empty) ends it. While it is open
    // its control receives all three, whichever control has focus.
    const bool marked = event.composing && !event.text_utf8.empty();
    const bool cancel = event.composing && event.text_utf8.empty();
    const bool was_open = composition_.present();
    Control::Ptr composer{};
    if (const Composition* const open = composition_.value(); open != nullptr) {
        composer = (*open).owner.lock();
    }
    if (marked && !was_open) {
        composition_.set(Composition{focused_});
        composer = focused_.lock();
    } else if (!marked && was_open) {
        composition_.reset();
    }
    // A cancel with no composition open has nothing to cancel (the host's
    // end notice after end_composition_for_focus ended it here).
    if (cancel && !was_open) {
        return false;
    }
    if (!event.composing && !event.text_utf8.empty()) {
        if (suppress_key_text_) {
            suppress_key_text_ = false;
            return true;
        }
        KeyPressEventArgs press;
        press.text = event.text_utf8;
        press.key_char = single_key_char(event.text_utf8);
        const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
        Window* const presenting = (*lifetime).window;
        if (!detail::call_out(detail::CallOutCaller::of_window(lifetime, presenting), key_press_, press) ||
            press.handled) {
            return true;
        }
        const Control::Ptr pressed_target = was_open ? composer : focused_.lock();
        if (pressed_target && eligible(pressed_target)) {
            // Counted where the event has subscribers, as before the raiser.
            if (detail::ControlTreeAccess::key_events_(*pressed_target)) {
                metrics_.record_callback_emitted();
            }
            if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                     &detail::ControlTreeAccess::on_key_press, *pressed_target, press) ||
                press.handled) {
                return true;
            }
        }
    }
    Control::Ptr target = composer ? composer : (was_open ? Control::Ptr{} : focused_.lock());
    if (!target || !eligible(target)) {
        return false;
    }
    metrics_.record_callback_emitted();
    if (!detail::call_out_to(call_out_caller(), &Control::on_text_input, *target, event)) {
        return event.handled;
    }
    return event.handled;
}

void SurfaceRoot::end_composition_for_focus(const Control::Ptr& focused) noexcept {
    const Composition* const open = composition_.value();
    if (open == nullptr) {
        return;
    }
    const Control::Ptr owner = (*open).owner.lock();
    if (owner && owner == focused) {
        return;
    }
    composition_.reset();
    if (host_services_ != nullptr) {
        (*host_services_).end_composition();
    }
}

DeferredInputSnapshot SurfaceRoot::deferred_input_snapshot() const noexcept {
    return {deferred_inputs_.size(), maximum_deferred_inputs,
            deferred_inputs_received_, deferred_inputs_delivered_,
            deferred_input_moves_coalesced_,
            deferred_drag_overs_coalesced_, deferred_inputs_rejected_,
            deferred_inputs_abandoned_, deferred_input_faults_,
            deferred_input_drains_, deferred_input_drain_queued(),
            draining_deferred_input_};
}

bool SurfaceRoot::defer_input(DeferredInput input) {
    if (gui_forms::PointerEvent* pointer = std::get_if<PointerEvent>(&input);
        (pointer != nullptr) && (*pointer).action == PointerAction::move &&
        !deferred_inputs_.empty()) {
        if (gui_forms::PointerEvent* previous =
                std::get_if<PointerEvent>(&deferred_inputs_.back());
            (previous != nullptr) && (*previous).action == PointerAction::move &&
            (*previous).pointer_id == (*pointer).pointer_id) {
            *previous = std::move(*pointer);
            ++deferred_inputs_received_;
            ++deferred_input_moves_coalesced_;
            return true;
        }
    }
    if (gui_forms::DragEvent* drag = std::get_if<DragEvent>(&input);
        (drag != nullptr) && (*drag).action == DragAction::over &&
        !deferred_inputs_.empty()) {
        if (gui_forms::DragEvent* previous =
                std::get_if<DragEvent>(&deferred_inputs_.back());
            (previous != nullptr) && (*previous).action == DragAction::over &&
            (*previous).session_id == (*drag).session_id) {
            *previous = std::move(*drag);
            ++deferred_inputs_received_;
            ++deferred_drag_overs_coalesced_;
            return true;
        }
    }
    if (deferred_inputs_.size() >= maximum_deferred_inputs) {
        ++deferred_inputs_rejected_;
        return false;
    }
    deferred_inputs_.push_back(std::move(input));
    ++deferred_inputs_received_;
    return true;
}

void SurfaceRoot::schedule_deferred_input_drain() noexcept {
    if (deferred_inputs_.empty() || deferred_input_drain_queued() ||
        draining_deferred_input_ || routines_running()) {
        return;
    }
    try {
        const detail::BoundMemberFunction<void (SurfaceRoot::*)()> drain(
            *this, &SurfaceRoot::drain_deferred_input);
        deferred_input_drain_operation_ = begin_invoke(drain);
    } catch (...) {
        deferred_input_drain_operation_ = {};
        ++deferred_input_faults_;
        deferred_inputs_abandoned_ += deferred_inputs_.size();
        deferred_inputs_.clear();
    }
}

void SurfaceRoot::drain_deferred_input() {
    require_root_thread("deferred input drain");
    deferred_input_drain_operation_ = {};
    if (routines_running()) {
        schedule_deferred_input_drain();
        return;
    }
    if (draining_deferred_input_ || deferred_inputs_.empty()) {
        return;
    }

    draining_deferred_input_ = true;
    // A drained event's handler may close and destroy this window (a
    // deferred click that closes its dialog): after each, the drain stops,
    // touching nothing, when it has (A-gf-core-17-F1).
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    std::exception_ptr first_fault;
    while (!deferred_inputs_.empty()) {
        DeferredInput input = std::move(deferred_inputs_.front());
        deferred_inputs_.pop_front();
        bool delivered = false;
        try {
            std::visit(DeferredInputVisitor{this}, std::move(input));
            delivered = true;
        } catch (...) {
            if (!first_fault) {
                first_fault = std::current_exception();
            }
        }
        if (window_destroyed(*lifetime, presenting)) {
            if (first_fault) {
                std::rethrow_exception(first_fault);
            }
            return;
        }
        if (delivered) {
            ++deferred_inputs_delivered_;
        } else {
            ++deferred_input_faults_;
        }
    }
    draining_deferred_input_ = false;
    ++deferred_input_drains_;
    if (!deferred_inputs_.empty()) {
        schedule_deferred_input_drain();
    }
    if (first_fault) {
        std::rethrow_exception(first_fault);
    }
}

void SurfaceRoot::abandon_deferred_input() noexcept {
    static_cast<void>(deferred_input_drain_operation_.cancel());
    deferred_input_drain_operation_ = {};
    deferred_inputs_abandoned_ += deferred_inputs_.size();
    deferred_inputs_.clear();
}

void SurfaceRoot::abandon_deferred_drag() noexcept {
    const std::size_t before = deferred_inputs_.size();
    std::deque<DeferredInput>::iterator input = deferred_inputs_.begin();
    while (input != deferred_inputs_.end()) {
        if (std::holds_alternative<DragEvent>(*input)) {
            input = deferred_inputs_.erase(input);
        } else {
            ++input;
        }
    }
    deferred_inputs_abandoned_ += before - deferred_inputs_.size();
    if (deferred_inputs_.empty() && deferred_input_drain_queued()) {
        static_cast<void>(deferred_input_drain_operation_.cancel());
        deferred_input_drain_operation_ = {};
    }
}

Control::Ptr SurfaceRoot::drop_target_at(Point position) {
    for (Control::Ptr target = hit_test(position); target; target = (*target).parent()) {
        if (eligible(target) && (*target).allow_drop.read()) {
            return target;
        }
    }
    return {};
}

DragDispatchResult SurfaceRoot::route_drag(const Control::Ptr& target, DragEvent event) {
    DragDispatchResult result;
    if (!target || !eligible(target) || !(*target).allow_drop.read()) {
        return result;
    }
    // A raiser may close and destroy this window (a drop that closes its
    // dialog): after each, the route returns what the event holds, touching
    // nothing of the window (A-gf-core-17-F1).
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    const std::vector<Control::Ptr> route = route_to(target);
    event.phase = EventPhase::preview;
    for (const std::shared_ptr<gui_forms::Control>& control : route) {
        if (!eligible(control)) {
            continue;
        }
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting), &Control::on_drag_preview, *control, event)) {
            return drag_result_of(event);
        }
        if (event.handled) {
            break;
        }
    }
    if (!event.handled && eligible(target) && (*target).allow_drop.read()) {
        event.phase = EventPhase::target;
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting), &Control::on_drag, *target, event)) {
            return drag_result_of(event);
        }
        // The per-action raiser, after the target's on_drag.
        if (eligible(target)) {
            switch (event.action) {
            case DragAction::enter:
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_drag_enter, *target, event)) {
                    return drag_result_of(event);
                }
                break;
            case DragAction::over:
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_drag_over, *target, event)) {
                    return drag_result_of(event);
                }
                break;
            case DragAction::drop:
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_drag_drop, *target, event)) {
                    return drag_result_of(event);
                }
                break;
            case DragAction::leave:
                if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting),
                                         &detail::ControlTreeAccess::on_drag_leave, *target, event)) {
                    return drag_result_of(event);
                }
                break;
            default:
                // A future action has no raiser yet.
                break;
            }
            if (window_destroyed(*lifetime, presenting)) {
                return drag_result_of(event);
            }
        }
    }
    if (!event.handled) {
        event.phase = EventPhase::bubble;
        for (ControlList::const_reverse_iterator iterator = route.rbegin();
             iterator != route.rend(); ++iterator) {
            if (*iterator == target || !eligible(*iterator)) {
                continue;
            }
            metrics_.record_callback_emitted();
            if (!detail::call_out_to(detail::CallOutCaller::of_window(lifetime, presenting), &Control::on_drag_bubble, *(*iterator), event)) {
                return drag_result_of(event);
            }
            if (event.handled) {
                break;
            }
        }
    }
    result = drag_result_of(event);
    return result;
}

void SurfaceRoot::merge_drag_route(DragDispatchResult& aggregate,
                              const Control::Ptr& target,
                              DragEvent event) {
    const DragDispatchResult current = route_drag(target, std::move(event));
    aggregate.handled = aggregate.handled || current.handled;
    if (current.accepted_effect != DragEffect::none) {
        aggregate.accepted_effect = current.accepted_effect;
    }
}

void SurfaceRoot::leave_drag_target(const DragEvent& event,
                               DragDispatchResult& aggregate) {
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    const Control::Ptr previous = drag_target_.lock();
    if (previous) {
        DragEvent leave = event;
        leave.action = DragAction::leave;
        leave.accepted_effect = DragEffect::none;
        leave.handled = false;
        merge_drag_route(aggregate, previous, std::move(leave));
        // The leave's raisers may have destroyed the window.
        if (window_destroyed(*lifetime, presenting)) {
            return;
        }
    }
    drag_target_.reset();
}

DragDispatchResult SurfaceRoot::dispatch_drag(DragEvent event) {
    require_root_thread("drag dispatch");
    ShadowFrameCall shadow_frame(ShadowFrameKind::input_dispatch, (*root_).stable_id().value(), "drag", 0U);
    const DragDispatchResult result = dispatch_drag_in_frame(std::move(event));
    shadow_frame.returned();
    return result;
}

DragDispatchResult SurfaceRoot::dispatch_drag_in_frame(DragEvent event) {
    if (routines_running()) {
        const std::uint64_t session = event.session_id;
        const DragEffect allowed = event.allowed_effects;
        const bool retained =
            defer_input(DeferredInput{std::move(event)});
        const DragEffect prior =
            drag_session_id_ == session &&
                    single_allowed_effect(drag_last_accepted_effect_, allowed)
                ? drag_last_accepted_effect_
                : DragEffect::none;
        return {retained, retained ? prior : DragEffect::none,
                retained, !retained};
    }
    metrics_.record_input();

    // The routes' raisers may close and destroy this window (a drop that
    // closes its dialog): after each, the session fields are left alone
    // when it has (A-gf-core-17-F1).
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    DragDispatchResult aggregate;

    if (event.action == DragAction::leave) {
        if (drag_session_id_ == event.session_id) {
            leave_drag_target(event, aggregate);
            if (window_destroyed(*lifetime, presenting)) {
                return aggregate;
            }
            drag_session_id_ = 0;
            drag_last_accepted_effect_ = DragEffect::none;
        }
        return aggregate;
    }

    if (drag_session_id_ != 0 && drag_session_id_ != event.session_id) {
        leave_drag_target(event, aggregate);
        if (window_destroyed(*lifetime, presenting)) {
            return aggregate;
        }
        drag_session_id_ = 0;
        drag_last_accepted_effect_ = DragEffect::none;
    }
    if (drag_session_id_ == 0) {
        drag_session_id_ = event.session_id;
    }

    Control::Ptr candidate = drop_target_at(event.position);
    Control::Ptr previous = drag_target_.lock();
    if (candidate != previous) {
        leave_drag_target(event, aggregate);
        if (window_destroyed(*lifetime, presenting)) {
            return aggregate;
        }
        if (candidate) {
            drag_target_ = candidate;
            DragEvent enter = event;
            enter.action = DragAction::enter;
            enter.accepted_effect = DragEffect::none;
            enter.handled = false;
            merge_drag_route(aggregate, candidate, std::move(enter));
            if (window_destroyed(*lifetime, presenting)) {
                return aggregate;
            }
        }
    }

    const DragAction action = event.action;
    if (action == DragAction::over && candidate) {
        event.accepted_effect = DragEffect::none;
        event.handled = false;
        merge_drag_route(aggregate, candidate, std::move(event));
        if (window_destroyed(*lifetime, presenting)) {
            return aggregate;
        }
    } else if (action == DragAction::drop && candidate) {
        event.accepted_effect = DragEffect::none;
        event.handled = false;
        merge_drag_route(aggregate, candidate, std::move(event));
        if (window_destroyed(*lifetime, presenting)) {
            return aggregate;
        }
        drag_target_.reset();
        drag_session_id_ = 0;
    } else if (action == DragAction::drop) {
        drag_target_.reset();
        drag_session_id_ = 0;
    }
    if (action == DragAction::drop) {
        drag_last_accepted_effect_ = DragEffect::none;
    } else {
        drag_last_accepted_effect_ = aggregate.accepted_effect;
    }
    return aggregate;
}

void SurfaceRoot::cancel_drag() noexcept {
    drag_target_.reset();
    drag_session_id_ = 0;
    drag_last_accepted_effect_ = DragEffect::none;
    abandon_deferred_drag();
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void SurfaceRoot::attach_subtree_state(const Control::Ptr& control,
                                  const Control::WeakPtr& parent,
                                  ControlList& attached) {
    // Listed first, so that a failure past this point is undone by the
    // caller's rollback of `attached`.
    attached.push_back(control);
    // The type constants, once, when a segment first indexes the control;
    // and the control is placed on the plane it asks for.
    detail::ControlTreeAccess::sample_type_constants(*control);
    if (detail::ControlTreeAccess::type_constants(*control).outsets_follow_window) {
        window_following_outsets_ = true;
    }
    detail::ControlTreeAccess::placed_plane(*control) = (*control).paint_plane();
    detail::tracker::Link& link = tracker_link(*control);
    link.slot = segment_.assign(detail::ControlTreeAccess::record(*control), (*control).runtime_id().value);
    // What the resolver found of the window's activity was found under
    // another root's facts.
    detail::tracker::writable_activity_reading(detail::ControlTreeAccess::record(*control)).free_at_content_marks = 0U;
    link.segment = &segment_;
    if (detail::ControlTreeAccess::root_display_chunk(*control)) {
        ++display_cache_entries_;
    }
    if (detail::ControlTreeAccess::gesture_input_(*control)) {
        ++gesture_input_controls_;
    }
    // A request deferred while detached commits in this root's passes.
    if (detail::ControlTreeAccess::root_layout_deferred(*control)) {
        list_layout_deferred(*control);
    }
    {
        const stxlib::ScopedLock lock(detail::ControlTreeAccess::dispatcher_mutex_(*control));
        detail::ControlTreeAccess::dispatcher_state_(*control) = dispatcher_state_;
    }
    detail::ControlTreeAccess::parent_(*control) = parent;
    detail::ControlTreeAccess::parent_link_(*control) = parent.lock().get();
    // What describing it needs and whether it hides itself (E-1): its frame
    // scale from its parent's, written before its children's (pre-order).
    // Out of view is known once it is arranged.
    detail::ControlTreeAccess::root_frame_scale(*control) = frame_scale_from_parent(*control);
    segment_.set_shown_bit(link.slot, detail::tracker::ShownBit::hidden, hidden_now(*control));
    detail::ControlTreeAccess::root_lifecycle_notification(*control) = true;
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        attach_subtree_state(child, control, attached);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 112 bytes per level
bool SurfaceRoot::detach_subtree_state(const Control::Ptr& control,
                                  ControlList& detached) {
    detail::ControlTreeAccess::root_lifecycle_notification(*control) = true;
    detached.push_back(control);
    // The control's part records go with it; their handles become stale.
    const std::size_t released = engine_parts_.release_control(detail::ControlTreeAccess::stable_id_(*control).value());
    if (released > 0U) {
        metrics_.record_engine_parts_released(released, engine_parts_.record_count());
    }
    // So do its motion values: they jump to their ends, without listeners.
    motion_clock_.release_owner(*control);
    erase_containing_block_entries((*control).runtime_id());
    // Its content regions' pending items go: no window gathers them now.
    static_cast<void>((*control).fold_content_regions());
    if (!detail::call_out_to(call_out_caller(),
                             &detail::ControlTreeAccess::on_detaching_from_window, *control, *this)) {
        return false;
    }
    // Detached, the control shows no theme: its look's compilation is no
    // longer held for it.
    detail::ControlTreeAccess::release_composite_look(*control);
    // The window's frame of its children goes with it (stage VA). The
    // deferred-layout listing goes with the slot (its release).
    detail::ControlTreeAccess::root_content_frame(*control) = ScaleFrame{};
    if (detail::ControlTreeAccess::root_display_chunk(*control) && display_cache_entries_ > 0U) {
        --display_cache_entries_;
    }
    if (detail::ControlTreeAccess::gesture_input_(*control) && gesture_input_controls_ > 0U) {
        --gesture_input_controls_;
    }
    // The header names no record its segment lets go of. The detach revoked
    // the focus first, but a focus_observed handler raised by that
    // revocation may focus a control of the subtree again before its state
    // is detached here.
    if (segment_.surface_facts().focused == &detail::ControlTreeAccess::record(*control)) {
        note_focused_record(nullptr);
    }
    detail::tracker::Link& link = tracker_link(*control);
    segment_.release(link.slot);
    link.slot = {};
    link.segment = nullptr;
    {
        const stxlib::ScopedLock lock(detail::ControlTreeAccess::dispatcher_mutex_(*control));
        detail::ControlTreeAccess::dispatcher_state_(*control).reset();
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        if (!detach_subtree_state(child, detached)) {
            return false;
        }
    }
    return true;
}

void SurfaceRoot::forget_destroyed_subtree(Control& root) noexcept {
    // Walked in fixed storage (the depth rule): this runs in a destructor.
    // `root` is forgotten whatever it records; below it, only controls
    // still registered here, and their subtrees.
    detail::SubtreeWalk walk(root);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        Control& control = *current;
        if (current != &root && !detail::ControlTreeAccess::indexed_by(control, segment())) {
            walk.skip_children();
            continue;
        }
        const std::size_t released = engine_parts_.release_control(detail::ControlTreeAccess::stable_id_(control).value());
        if (released > 0U) {
            metrics_.record_engine_parts_released(released, engine_parts_.record_count());
        }
        motion_clock_.release_owner(control);
        erase_containing_block_entries(control.runtime_id());
        if (detail::ControlTreeAccess::root_display_chunk(control) && display_cache_entries_ > 0U) {
            --display_cache_entries_;
        }
        if (detail::ControlTreeAccess::gesture_input_(control) && gesture_input_controls_ > 0U) {
            --gesture_input_controls_;
        }
        // The header names no record its segment lets go of.
        if (segment_.surface_facts().focused == &detail::ControlTreeAccess::record(control)) {
            note_focused_record(nullptr);
        }
        detail::tracker::Link& link = tracker_link(control);
        segment_.release(link.slot);
        link.slot = {};
        link.segment = nullptr;
        {
            const stxlib::ScopedLock lock(detail::ControlTreeAccess::dispatcher_mutex_(control));
            detail::ControlTreeAccess::dispatcher_state_(control).reset();
        }
    }
}

bool SurfaceRoot::collect_inline_restyles(const Theme& theme, std::vector<detail::InlineRestyle>& restyles,
                                     std::vector<ThemeCompileDiagnostic>& diagnostics) const {
    if (root_ && !detail::ControlTreeAccess::theme_override_(*root_)) {
        if (!detail::ControlTreeAccess::collect_inline_restyles(*root_, theme, restyles, diagnostics)) {
            return false;
        }
    }
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = (*overlay).overlay();
        if (!overlay_root || detail::ControlTreeAccess::theme_override_(*overlay_root)) {
            continue;
        }
        if (!detail::ControlTreeAccess::collect_inline_restyles(*overlay_root, theme, restyles, diagnostics)) {
            return false;
        }
    }
    return true;
}

void SurfaceRoot::commit_inline_restyles(std::vector<detail::InlineRestyle>& restyles) {
    detail::ControlTreeAccess::commit_inline_restyles(restyles);
}

void SurfaceRoot::attach_subtree(const Control::Ptr& control, const Control::WeakPtr& parent) {
    require_root_thread("visual-tree attachment");
    register_subtree(control);
    ControlList controls;
    ControlList notified;
    detail::FramePhaseScope notifying(frame_phases_, detail::FramePhase::lifecycle_notification);
    try {
        attach_subtree_state(control, parent, controls);
        // A settle takes at most one index per slot; reserving once per
        // attachment (doubling) keeps the settle from growing the storage
        // without reallocating it for every attached control (audit N82).
        // Only the incoming buffer: an attach made while a settle reads its
        // batch (a geometry report's handler) must not move that batch.
        const std::size_t slots = segment_.slot_count();
        if (settle_indices_.capacity() < slots &&
            settle_indices_.reserve_incoming(std::max(slots, settle_indices_.capacity() * 2U)).failed()) {
            throw std::bad_alloc();
        }
        // The theme in effect may have changed with the window or the parent
        // (P12b).
        for (const Control::Ptr& current : controls) {
            detail::ControlTreeAccess::refresh_inline_style(*current);
        }
        // Composite looks are compiled for the theme in effect here, before
        // anything resolves them.
        for (const Control::Ptr& current : controls) {
            detail::ControlTreeAccess::prepare_composite_look(*current);
        }
        // Rules with ancestor compounds read the new ancestors (selector
        // step 4): a style write is recorded; the subtree's paint and
        // layout are marked below, whose settle lays it out.
        for (const Control::Ptr& current : controls) {
            if (detail::ControlTreeAccess::reads_ancestors(*current)) {
                detail::ControlTreeAccess::refresh_text_font(*current);
            }
        }
        for (const Control::Ptr& current : controls) {
            notified.push_back(current);
            if (detail::ControlTreeAccess::authored_surface_material_(*current)) {
                detail::ControlTreeAccess::validate_authored_surface_material_images(*current, *detail::ControlTreeAccess::authored_surface_material_(*current));
            }
            if (!detail::call_out_to(call_out_caller(), &detail::ControlTreeAccess::on_attached_to_window, *current)) {
                notifying.abandon();
                return;
            }
        }
    } catch (...) {
        for (ControlList::reverse_iterator current = controls.rbegin();
             current != controls.rend(); ++current) {
            if (detail::ControlTreeAccess::root_display_chunk(*(*current)) && display_cache_entries_ > 0U) {
                --display_cache_entries_;
            }
            if (detail::ControlTreeAccess::gesture_input_(*(*current)) && gesture_input_controls_ > 0U) {
                --gesture_input_controls_;
            }
            detail::tracker::Link& link = tracker_link(*(*current));
            segment_.release(link.slot);
            link.slot = {};
            link.segment = nullptr;
            {
                const stxlib::ScopedLock lock(detail::ControlTreeAccess::dispatcher_mutex_(*(*current)));
                detail::ControlTreeAccess::dispatcher_state_(*(*current)).reset();
            }
        }
        for (ControlList::reverse_iterator current = notified.rbegin();
             current != notified.rend(); ++current) {
            if (!detail::call_out_to(call_out_caller(),
                                     &detail::ControlTreeAccess::on_detached_from_window, *(*current))) {
                notifying.abandon();
                throw;
            }
        }
        for (const Control::Ptr& current : controls) {
            detail::ControlTreeAccess::root_lifecycle_notification(*current) = false;
        }
        notifying.end();
        unregister_subtree(control);
        metrics_.set_population(stable_ids_.size(), stable_ids_.size());
        throw;
    }
    for (const Control::Ptr& current : controls) {
        if (!detail::call_out_to(call_out_caller(), &detail::ControlTreeAccess::on_attachment_committed, *current)) {
            notifying.abandon();
            return;
        }
    }
    for (const Control::Ptr& current : controls) {
        detail::ControlTreeAccess::root_lifecycle_notification(*current) = false;
    }
    notifying.end();
    metrics_.set_population(stable_ids_.size(), stable_ids_.size());
    // The attached subtree's flags are its own; above it, only its ancestor
    // chain gains them (audit N77).
    static_cast<void>(recompute_subtree_dirty(control));
    if (const Control::Ptr attached_parent = detail::ControlTreeAccess::parent_(*control).lock()) {
        refresh_ancestor_summaries(*attached_parent);
    }
    update_display_cache_metrics();
    mark_draw_order_stale();
    // With the style kind: an attached control resolves in its new place
    // (resolve_owed) and owes its description (describe_owed), both set at
    // the subtree mark's settle.
    mark_subtree_dirty(*control, invalidation::visual_tree | Dirty::style);
    // A subtree attached again (an overlay opened a second time, a child
    // put back) describes equal to the chunks it kept from before, so
    // collect adds nothing and its place would never be drawn: the menu
    // opened but did not show. As for a subtree shown again
    // (refresh_hidden), its place is the explicit region: where it was
    // painted and where it is. A first attachment has painted nowhere and
    // is damaged where its arrange places it.
    add_subtree_damage(control);
    touch_paint();
    // Theme sheets set while detached, or compiled into other resources,
    // compile once the attachment is committed. A handler of their event
    // may change the tree, so each is checked again before it compiles.
    ControlList sheets;
    for (const Control::Ptr& current : controls) {
        if (detail::ControlTreeAccess::theme_sheet_due(*current)) {
            sheets.push_back(current);
        }
    }
    for (const Control::Ptr& current : sheets) {
        if (detail::ControlTreeAccess::indexed_by(*current, segment()) && detail::ControlTreeAccess::theme_sheet_due(*current)) {
            static_cast<void>(detail::ControlTreeAccess::compile_theme_sheet(*current));
        }
    }
}

// recursion-bound: maximum_overlay_depth; stack 96 bytes per level
void SurfaceRoot::detach_subtree(const Control::Ptr& control) {
    require_root_thread("visual-tree detachment");
    mark_draw_order_stale();
    clear_dialog_targets_for_subtree(control);
    // Each of the three below runs application code (an overlay's closed
    // event, a focus scope's end, focus and capture publications) that may
    // close and destroy this window: the detach ends there.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    close_overlays_for_subtree(control, PassiveOverlays::close);
    if (window_destroyed(*lifetime, presenting)) {
        return;
    }
    close_focus_scopes_for_subtree(control);
    if (window_destroyed(*lifetime, presenting)) {
        return;
    }
    revoke_interaction_for_subtree(control, true);
    if (window_destroyed(*lifetime, presenting)) {
        return;
    }
    if (!detail::ControlTreeAccess::indexed_by(*control, segment())) {
        return;
    }
    // The subtree's pending touches settle while its controls still have
    // their place, so their damage and ancestor marks land where they were.
    settle_dirty();
    const Rect old_bounds = absolute_bounds_of(*control);
    // A live detach damages where the subtree was; a window being destroyed
    // presents nothing again (release_tree).
    if (!releasing_tree_) {
        add_subtree_damage(control);
    }
    unregister_subtree(control);
    ControlList controls;
    detail::FramePhaseScope notifying(frame_phases_, detail::FramePhase::lifecycle_notification);
    if (!detach_subtree_state(control, controls)) {
        notifying.abandon();
        return;
    }
    for (ControlList::reverse_iterator current = controls.rbegin();
         current != controls.rend(); ++current) {
        if (!detail::call_out_to(call_out_caller(), &detail::ControlTreeAccess::on_detached_from_window, *(*current))) {
            notifying.abandon();
            return;
        }
        detail::ControlTreeAccess::root_lifecycle_notification(*(*current)) = false;
    }
    notifying.end();
    touch_paint();
    ++semantic_generation_;
    metrics_.record_dirty_mark(old_bounds.area());
    metrics_.set_population(stable_ids_.size(), stable_ids_.size());
    update_display_cache_metrics();
}

void SurfaceRoot::dispose_subtree(const Control::Ptr& control) noexcept {
    // Teardown from a noexcept path (Window disposal, a control's Dispose):
    // the steps call application code (on_detached_from_window overrides)
    // and allocate (the detached list, the damage records), so they run
    // behind the fail-fast gate. An exception is a defect, reported and
    // ending the process (STXC A5, class (b); allocation failure is the
    // MEM52 deviation), never escaping a function that must not throw.
    detail::call_failing_fast("surface_root.dispose_subtree", &SurfaceRoot::dispose_subtree_steps, *this, control);
}

void SurfaceRoot::dispose_subtree_steps(const Control::Ptr& control) {
    clear_dialog_targets_for_subtree(control);
    if (control == root_) {
        abandon_deferred_input();
    }
    const std::uint64_t disposal_count = detail::ControlTreeAccess::subtree_size(*control);
    revoke_focus_scopes_for_subtree(control);
    revoke_interaction_for_subtree(control, false);
    const Rect old_bounds = absolute_bounds_of(*control);
    add_subtree_damage(control);
    unregister_subtree(control);
    ControlList controls;
    detail::FramePhaseScope notifying(frame_phases_, detail::FramePhase::lifecycle_notification);
    if (!detach_subtree_state(control, controls)) {
        notifying.abandon();
        return;
    }
    for (ControlList::reverse_iterator current = controls.rbegin();
         current != controls.rend(); ++current) {
        if (!detail::call_out_to(call_out_caller(), &detail::ControlTreeAccess::on_detached_from_window, *(*current))) {
            notifying.abandon();
            return;
        }
        detail::ControlTreeAccess::root_lifecycle_notification(*(*current)) = false;
    }
    notifying.end();
    Control::Ptr refreshed_parent;
    if (std::shared_ptr<gui_forms::Control> visual_parent = detail::ControlTreeAccess::parent_(*control).lock()) {
        refreshed_parent = visual_parent;
        const detail::ControlTreeAccess::ChildList::iterator found =
            std::find(detail::ControlTreeAccess::children_(*visual_parent).begin(),
                      detail::ControlTreeAccess::children_(*visual_parent).end(), control);
        if (found != detail::ControlTreeAccess::children_(*visual_parent).end()) {
            detail::ControlTreeAccess::children_(*visual_parent).erase(found);
            ++detail::ControlTreeAccess::children_revision_(*visual_parent);
        }
        // Explicit child disposal is also a structural mutation of its live
        // parent. Retire the parent's retained layout/paint chunk now; merely
        // setting the Window-level dirty booleans leaves recursive layout with
        // no dirty node to visit and composites cannot reconcile their model.
        if ((*visual_parent).is_alive()) {
            mark_dirty(*visual_parent, invalidation::visual_tree);
        }
    }
    detail::ControlTreeAccess::parent_(*control).reset();
    detail::ControlTreeAccess::parent_link_(*control) = nullptr;
    detail::ControlTreeAccess::advance_inherited_generation();
    touch_paint();
    layout_dirty_ = true;
    hit_test_dirty_ = true;
    ++semantic_generation_;
    metrics_.record_dirty_mark(old_bounds.area());
    metrics_.record_disposal(disposal_count);
    metrics_.set_population(stable_ids_.size(), stable_ids_.size());
    // Only the parent's ancestor chain loses the disposed subtree's flags
    // (audit N77).
    if (refreshed_parent && detail::ControlTreeAccess::indexed_by(*refreshed_parent, segment())) {
        refresh_ancestor_summaries(*refreshed_parent);
    }
    update_display_cache_metrics();
}

void SurfaceRoot::clear_dialog_targets_for_subtree(
    const Control::Ptr& control) noexcept {
    if (!control) {
        return;
    }
    if (Control::Ptr accept = accept_button_.lock();
        contains_control(control, accept)) {
        if ((*accept).is_alive()) {
            try { detail::ControlTreeAccess::notify_default(*accept, false); } catch (...) {}
        }
        accept_button_.reset();
    }
    if (contains_control(control, cancel_button_.lock())) {
        cancel_button_.reset();
    }
}

void SurfaceRoot::revoke_interaction_for_subtree(const Control::Ptr& control,
                                            bool notify_focus) {
    // The focus publication and the capture's end run application code that
    // may destroy this root: the rest of the revocation reads it, so it ends
    // there.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    Control::Ptr focused = focused_.lock();
    if (contains_control(control, focused)) {
        focused_.reset();
        note_focused_record(nullptr);
        metrics_.record_focus_transition();
        metrics_.record_focus_revocation();
        plan_focus_succession(control, focused);
        if (notify_focus && focused && (*focused).is_alive()) {
            detail::ControlTreeAccess::publish_change(*focused, static_cast<const void*>(&detail::ControlTreeAccess::focus_observed_(*focused)),
                FocusChangePublication{this, focused, false});
            if (window_destroyed(*lifetime, presenting)) {
                return;
            }
        }
    }
    if (contains_control(control, captured_.lock())) {
        // Teardown that publishes the capture's end to application code: an
        // exception from a listener is reported and ends the process (STXC
        // A5, class (b)).
        detail::call_failing_fast("surface_root.dispose_capture", &SurfaceRoot::change_pointer_capture, *this,
                                  Control::Ptr{}, std::uint64_t{0U}, true);
        if (window_destroyed(*lifetime, presenting)) {
            return;
        }
    }
    end_relative_pointer_for_subtree(control);
    if (contains_control(control, pressed_.lock())) {
        pressed_.reset();
        metrics_.record_press_revocation();
    }
    for (Control::WeakPtr& other : pressed_other_) {
        if (contains_control(control, other.lock())) {
            other.reset();
        }
    }
    if (contains_control(control, hovered_.lock())) {
        forget_hover();
    }
    if (contains_control(control, drag_target_.lock())) {
        cancel_drag();
    }
}

void SurfaceRoot::close_focus_scopes_for_subtree(const Control::Ptr& control) {
    stx::Vector<FocusScopeId> closing;
    closing.reserve_or_throw(focus_scopes_.size());
    for (const FocusScopeState& state : focus_scopes_) {
        if (state.active && contains_control(control, state.root.lock())) {
            closing.append_or_throw(state.id);
        }
    }
    // A scope's end runs focus handlers and its closed event, which may
    // close and destroy this window: the next scope is not ended then.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    for (FocusScopeId scope : closing.view()) {
        static_cast<void>(end_focus_scope(scope, FocusScopeCloseReason::owner_unavailable, control));
        if (window_destroyed(*lifetime, presenting)) {
            return;
        }
    }
}

void SurfaceRoot::revoke_focus_scopes_for_subtree(
    const Control::Ptr& control) noexcept {
    std::size_t closed = 0;
    FocusScopeList::iterator state = focus_scopes_.begin();
    while (state != focus_scopes_.end()) {
        const bool remove = (*state).active &&
            contains_control(control, (*state).root.lock());
        if (remove) {
            ++closed;
            state = focus_scopes_.erase(state);
        } else {
            ++state;
        }
    }
    while (closed-- > 0U) {
        metrics_.record_focus_scope_closed(false, focus_scope_depth());
    }
}

void SurfaceRoot::plan_focus_succession(const Control::Ptr& removed, const Control::Ptr& focused) {
    focus_succession_.reset();
    // The window's own root withdrawn is restore_focus's: no successor.
    if (!removed || !focused || removed == root_) {
        return;
    }
    const Control::Ptr scope = active_focus_scope_root();
    const Control::Ptr traversal_root = scope ? scope : root_;
    SuccessionWalk walk{};
    collect_succession_candidates(traversal_root, removed, walk);
    PendingSuccession pending{};
    pending.removed_id = (*focused).runtime_id();
    pending.removed_stable_id = std::string((*focused).stable_id().value());
    if (walk.removed_seen) {
        const std::size_t count = walk.candidates.size();
        pending.candidates.reserve(count);
        for (std::size_t index = walk.removed_at; index < count; ++index) {
            pending.candidates.push_back(walk.candidates[index]);
        }
        for (std::size_t index = walk.removed_at; index > 0U; --index) {
            // index: index runs from removed_at down to 1; removed_at < candidates.size().
            pending.candidates.push_back(walk.candidates[index - 1U]);
        }
    }
    focus_succession_ = std::move(pending);
}

// The walk collect_focus_candidates makes, except that the removed subtree
// is not entered and its place is kept: it may already be ineligible (a
// disable or hide) or still eligible (a detach in progress).
// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void SurfaceRoot::collect_succession_candidates(const Control::Ptr& control, const Control::Ptr& removed,
                                                SuccessionWalk& walk) const {
    if (!control) {
        return;
    }
    if (control == removed) {
        walk.removed_at = walk.candidates.size();
        walk.removed_seen = true;
        return;
    }
    if (!eligible(control)) {
        return;
    }
    if (traversal_stop(*control, !settle_pending())) {
        walk.candidates.push_back(control);
    }
    ControlList children(detail::ControlTreeAccess::children_(*control).begin(),
                         detail::ControlTreeAccess::children_(*control).end());
    std::stable_sort(children.begin(), children.end(), tab_order_less);
    for (const Control::Ptr& child : children) {
        collect_succession_candidates(child, removed, walk);
    }
}

bool SurfaceRoot::succession_target(const Control::Ptr& control) const {
    if (!control || !(*control).is_alive() || detail::ControlTreeAccess::surface_root(*control) != this) {
        return false;
    }
    const Control::Ptr scope = active_focus_scope_root();
    const Control::Ptr traversal_root = scope ? scope : root_;
    const bool takes = eligible(control) && (*control).focusable.read() &&
                       contains_control(traversal_root, control) && focus_allowed_by_active_scope(control);
    return takes;
}

bool SurfaceRoot::settle_focus_succession() {
    // Taken first: a removal the handlers make plans its own succession.
    std::optional<PendingSuccession> owed = std::move(focus_succession_);
    focus_succession_.reset();
    // Focus given elsewhere since the removal has settled it.
    if (!owed || focused_.lock()) {
        return true;
    }
    const PendingSuccession& pending = *owed;
    FocusSuccession succession{};
    succession.removed_id = pending.removed_id;
    succession.removed_stable_id = pending.removed_stable_id;
    for (const Control::WeakPtr& candidate : pending.candidates) {
        const Control::Ptr live = candidate.lock();
        if (succession_target(live)) {
            succession.proposed = live;
            break;
        }
    }
    succession.successor = succession.proposed;
    const detail::CallOutCaller caller = call_out_caller();
    // own token: call_out_caller() is this root's own cell, the presenting window's lifetime (of_window).
    if (!detail::call_out(caller, focus_successor_proposed_, succession)) {
        return false;
    }
    // A handler that gave focus itself, or removed more, has decided.
    if (focused_.lock() || focus_succession_.has_value()) {
        return true;
    }
    const Control::Ptr chosen = succession.successor;
    if (chosen && chosen != succession.proposed && succession_target(chosen) && request_focus(chosen)) {
        return caller.survived();
    }
    if (!caller.survived()) {
        return false;
    }
    // The proposal, then the candidates after it, as they stand now.
    for (const Control::WeakPtr& candidate : pending.candidates) {
        const Control::Ptr live = candidate.lock();
        if (!succession_target(live)) {
            continue;
        }
        const bool moved = request_focus(live);
        if (!caller.survived()) {
            return false;
        }
        if (moved || focused_.lock()) {
            return true;
        }
    }
    return true;
}

Control::Ptr SurfaceRoot::restore_focus() {
    require_root_thread("focus restore");
    const Control::Ptr focused = focused_.lock();
    if (focused && eligible(focused)) {
        return focused;
    }
    const Control::Ptr withdrawn = withdrawn_focus_.lock();
    if (!withdrawn || !(*withdrawn).is_alive() || !detail::ControlTreeAccess::indexed_by(*withdrawn, segment())) {
        withdrawn_focus_.reset();
        return focused_.lock();
    }
    // Still disabled or hidden: kept for a later restore.
    if (!eligible(withdrawn) || !(*withdrawn).focusable.read()) {
        return focused_.lock();
    }
    const bool moved = request_focus(withdrawn);
    if (moved) {
        withdrawn_focus_.reset();
    }
    const Control::Ptr current = focused_.lock();
    return current;
}

void SurfaceRoot::remember_withdrawn_focus(const Control::Ptr& control) {
    // Only the window's own withdrawal (its root disabled or hidden, as
    // Form.Enabled = false) is remembered: a control inside the window that
    // is disabled loses focus for good, as in Windows Forms.
    if (control != root_) {
        return;
    }
    const Control::Ptr focused = focused_.lock();
    if (focused) {
        withdrawn_focus_ = focused;
    }
}

void SurfaceRoot::on_eligibility_restored(const Control::Ptr& control) {
    require_root_thread("eligibility mutation");
    if (focused_.lock()) {
        return;
    }
    const Control::Ptr withdrawn = withdrawn_focus_.lock();
    if (!withdrawn || !contains_control(control, withdrawn)) {
        return;
    }
    static_cast<void>(restore_focus());
}

void SurfaceRoot::on_eligibility_changed(const Control::Ptr& control) {
    require_root_thread("eligibility mutation");
    remember_withdrawn_focus(control);
    close_overlays_for_subtree(control, PassiveOverlays::close);
    close_focus_scopes_for_subtree(control);
    revoke_interaction_for_subtree(control, true);
}

void SurfaceRoot::on_enabled_withdrawn(const Control::Ptr& control) {
    require_root_thread("eligibility mutation");
    remember_withdrawn_focus(control);
    close_overlays_for_subtree(control, PassiveOverlays::keep);
    close_focus_scopes_for_subtree(control);
    revoke_interaction_for_subtree(control, true);
}

void SurfaceRoot::on_hit_test_transparency_changed(const Control::Ptr& control) {
    require_root_thread("hit-test transparency mutation");
    if (!control) {
        return;
    }
    if (contains_control(control, captured_.lock())) {
        change_pointer_capture({}, 0, true);
    }
    if (contains_control(control, pressed_.lock())) {
        pressed_.reset();
        metrics_.record_press_revocation();
    }
    for (Control::WeakPtr& other : pressed_other_) {
        if (contains_control(control, other.lock())) {
            other.reset();
        }
    }
    if (contains_control(control, hovered_.lock())) {
        forget_hover();
    }
    if (contains_control(control, drag_target_.lock())) {
        cancel_drag();
    }
}

void SurfaceRoot::set_pointer_over(Control& control, bool over) {
    if (detail::ControlTreeAccess::root_pointer_over(control) == over) {
        return;
    }
    detail::ControlTreeAccess::root_pointer_over(control) = over;
    const std::span<const AnatomyState> declared = (*detail::ControlTreeAccess::type_constants(control).anatomy).states;
    const bool reads_hot = std::find(declared.begin(), declared.end(), AnatomyState::hot) != declared.end();
    if (reads_hot) {
        // A state mark, decided at the settle (stage C, 2.6).
        mark_states(control);
        return;
    }
    // Not marked, but base_anatomy_states reports hot for every type: the
    // published states follow the fact (stage B, 2.5). The geometry reports
    // are not sampled here: they stand on the resolved parts, whose keys
    // hold no state the type does not declare, so the hover moves none of
    // them; a write that does move them settles a touch that samples them
    // (stage C, 2.2). Sampling here resolved at the write, between a write
    // and its settle (a reparent's stale table read by the next hover).
    detail::ControlTreeAccess::sample_published_states(control);
}

void SurfaceRoot::forget_hover() {
    const Control::Ptr previous_hover = hovered_.lock();
    hovered_.reset();
    if (!previous_hover) {
        return;
    }
    // The fact ends as a pointer leaving ends it: a state mark, or a sample
    // for a type that does not read hot (stage B, 2.5); a control this root
    // no longer indexes only loses the fact.
    if ((*previous_hover).is_alive() && detail::ControlTreeAccess::indexed_by(*previous_hover, segment_)) {
        set_pointer_over(*previous_hover, false);
        return;
    }
    detail::ControlTreeAccess::root_pointer_over(*previous_hover) = false;
}

void SurfaceRoot::publish_control_availability(Control& control) {
    require_root_thread("control availability publication");
    if (!control.is_alive() || !detail::ControlTreeAccess::indexed_by(control, segment())) {
        return;
    }
    // Every visibility and collapse write publishes here (E-1).
    refresh_hidden(control);
    const ControlAvailabilityChange change{
        control.runtime_id(), std::string(control.stable_id().value()),
        control.effectively_visible(), control.effectively_enabled()};
    const std::shared_ptr<gui_forms::Control> retained = control.shared_from_this();
    detail::ControlTreeAccess::publish_change(control, static_cast<const void*>(&control_availability_changed_),
        ControlAvailabilityPublication{this, retained, change});
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 144 bytes per level
void SurfaceRoot::collect_subtree_registration(
    const Control::Ptr& control, ControlList& controls,
    std::unordered_set<std::string>& local_ids) {
        if (!(*control).is_alive()) {
            throw std::logic_error("GUI.Forms cannot attach a disposed control");
        }
        const std::string id(detail::ControlTreeAccess::stable_id_(*control).value());
        if (!local_ids.insert(id).second || stable_ids_.contains(id)) {
            throw std::logic_error("GUI.Forms duplicate stable ID: " + id);
        }
        controls.push_back(control);
        for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
            collect_subtree_registration(child, controls, local_ids);
        }
}

// Audit A9: whether `control`'s subtree can be registered here, checked
// before a reparent takes the child from its previous parent. An identity
// already registered to the same control (a move within this window) is not
// a clash. Throws std::logic_error as collect_subtree_registration does.
void SurfaceRoot::validate_subtree_registration(const Control& control) const {
    std::unordered_set<std::string_view> local_ids;
    stx::Vector<const Control*> pending{};
    pending.append_or_throw(&control);
    while (!pending.empty()) {
        const Control* const current = pending.take_last();
        if (!(*current).is_alive()) {
            throw std::logic_error("GUI.Forms cannot attach a disposed control");
        }
        const std::string_view id = detail::ControlTreeAccess::stable_id_(*current).value();
        const StableIdMap::const_iterator registered = stable_ids_.find(id);
        const bool clash = registered != stable_ids_.end() && (*registered).second.lock().get() != current;
        if (!local_ids.insert(id).second || clash) {
            throw std::logic_error("GUI.Forms duplicate stable ID: " + std::string(id));
        }
        for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*current)) {
            if (child) {
                pending.append_or_throw(child.get());
            }
        }
    }
}

void SurfaceRoot::register_subtree(const Control::Ptr& control) {
    ControlList controls;
    std::unordered_set<std::string> local_ids;
    collect_subtree_registration(control, controls, local_ids);
    for (const std::shared_ptr<gui_forms::Control>& current : controls) {
        stable_ids_.emplace(std::string(detail::ControlTreeAccess::stable_id_(*current).value()), current);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 80 bytes per level
void SurfaceRoot::unregister_subtree(const Control::Ptr& control) {
    const StableIdMap::const_iterator registered = stable_ids_.find(detail::ControlTreeAccess::stable_id_(*control).value());
    if (registered != stable_ids_.end()) {
        stable_ids_.erase(registered);
    }
    for (const std::shared_ptr<gui_forms::Control>& child : detail::ControlTreeAccess::children_(*control)) {
        unregister_subtree(child);
    }
}

void SurfaceRoot::mark_dirty(Control& control, Dirty requested_dirty, const bool damages) {
    // No check of its own (stage C, 2.5): every caller is behind a checked
    // entry (Control::invalidate's require_mutable, or the root's own).
    if (has_dirty(requested_dirty, Dirty::measure)) {
        requested_dirty |= Dirty::arrange;
    }
    detail::ControlTreeAccess::add_dirty(control, requested_dirty);
    detail::ControlTreeAccess::root_subtree_dirty(control) |= requested_dirty;
    // A paint-only mark moves no hit (a hover's hot look, for one).
    if (without_dirty(requested_dirty, Dirty::paint) != Dirty::none) {
        ++mutation_sequence_;
    }
    const bool layout_requested = has_dirty(requested_dirty, Dirty::layout);
    const bool paint_requested = has_dirty(requested_dirty, Dirty::paint);
    const detail::tracker::PendingTouch owed{requested_dirty, layout_requested, paint_requested && damages};
    segment_.touch(detail::ControlTreeAccess::link_slot(control), requested_dirty, owed);
    metrics_.record_mutation();
    // The mark is counted now; its damage area when it settles.
    metrics_.record_dirty_mark(0.0);

    if (layout_requested) {
        note_layout_request(control, requested_dirty);
    }
    if (has_dirty(requested_dirty, Dirty::hit_test)) {
        hit_test_dirty_ = true;
    }
    // Accessibility is the semantic tree's platform publication (owner
    // ruling D4): either kind retires the published snapshot.
    if (has_dirty(requested_dirty, Dirty::semantics | Dirty::accessibility)) {
        ++semantic_generation_;
    }
    if (paint_requested) {
        touch_paint();
    }
    if (laying_out() || routines_running()) {
        settle_dirty();
    }
}

void SurfaceRoot::note_layout_request(Control& control, const Dirty requested_dirty) {
    static std::atomic<std::uint64_t> traced_layout_invalidations{};
    if (layout_invalidation_traced()) {
        const std::uint64_t sequence =
            traced_layout_invalidations.fetch_add(1U,
                std::memory_order_relaxed) + 1U;
        if (sequence <= 2048U) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr,
                                  "gui-forms-layout-dirty=%" PRIu64 "|control:%.*s|flags:%u\n",
                                  static_cast<std::uint64_t>(sequence),
                                  static_cast<std::int32_t>(control.stable_id().value().size()),
                                  control.stable_id().value().data(),
                                  static_cast<std::uint32_t>(requested_dirty)));
        }
    }
    layout_dirty_ = true;
    if (laying_out()) {
        second_layout_pass_requested_ = true;
        // Layout liveness: a control asking for its own layout again
        // from the layout callback that is computing it.
        if (layout_arranging_ == &control) {
            arranging_dirtied_itself_ = true;
        }
        if (layout_measuring_ == &control) {
            report_layout_liveness(control, LayoutDiagnosticCode::layout_invalidated_in_measure);
        }
    }
    // Paint reads the kept layout; it never changes it.
    if (routines_running()) {
        report_layout_liveness(control, LayoutDiagnosticCode::layout_invalidated_in_paint);
    }
}

void SurfaceRoot::settle_style_layout(Control& control, detail::tracker::PendingTouch& owed) {
    // The style writes' decision (Control::settle_style_layout), made once
    // from the control's final state and always taken, so the record ends
    // here; a layout owed is marked as a write marks it (mark_dirty).
    const Dirty decided = detail::ControlTreeAccess::settle_style_layout(control);
    if (decided == Dirty::none) {
        return;
    }
    // The root's font is every descendant's `rem` (layout study, stage B):
    // when it moves, the containers whose lengths use rem lay out again,
    // and only they. The walk runs on a root font change alone.
    if (!control.parent()) {
        mark_root_font_users(control);
    }
    if ((owed.requested & Dirty::layout) == Dirty::layout) {
        return;
    }
    detail::ControlTreeAccess::add_dirty(control, Dirty::layout);
    detail::ControlTreeAccess::root_subtree_dirty(control) |= Dirty::layout;
    ++mutation_sequence_;
    layout_dirty_ = true;
    if (laying_out()) {
        second_layout_pass_requested_ = true;
    }
    owed.requested |= Dirty::layout;
    owed.marks_layout_ancestors = true;
}

void SurfaceRoot::mark_root_font_users(Control& root) {
    detail::SubtreeWalk walk(root);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        if (current == &root || !(*current).uses_root_font_units()) {
            continue;
        }
        mark_unit_user(*current);
    }
}

void SurfaceRoot::mark_device_pixel_users(Control& root) {
    detail::SubtreeWalk walk(root);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        if (!(*current).uses_device_pixel_units()) {
            continue;
        }
        mark_unit_user(*current);
    }
}

void SurfaceRoot::mark_unit_user(Control& control) {
    // Marked as a write marks a layout (mark_dirty): the control, the
    // subtree flags up to the root, and the ancestors its size reaches.
    detail::ControlTreeAccess::add_dirty(control, Dirty::layout);
    detail::ControlTreeAccess::root_subtree_dirty(control) |= Dirty::layout;
    for (Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr;
         ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= Dirty::layout;
    }
    mark_layout_ancestors(control);
    note_suspended_layout_request(control);
    ++mutation_sequence_;
    layout_dirty_ = true;
    if (laying_out()) {
        second_layout_pass_requested_ = true;
    }
}

void SurfaceRoot::note_content_gather(Control& control) {
    require_root_thread("content region mutation");
    if (!detail::ControlTreeAccess::indexed_by(control, segment())) {
        throw std::invalid_argument("a content region gather requires an attached control");
    }
    if (pending_content_gathers_.push_copy(detail::ControlTreeAccess::link_slot(control)).failed()) {
        throw std::bad_alloc();
    }
    metrics_.record_mutation();
    touch_paint();
}

void SurfaceRoot::gather_content_regions() {
    if (gathering_regions_ || pending_content_gathers_.empty()) {
        return;
    }
    gathering_regions_ = true;
    struct Reset final {
        bool& value;
        ~Reset() { value = false; }
    } reset{gathering_regions_};
    // One batch: a gather that notes again lists for the next gather.
    // A slot released since its note belongs to a detached control, whose
    // regions were folded at the detach.
    const stxlib::View<detail::tracker::Slot> gathers = pending_content_gathers_.take();
    for (std::size_t position = 0U; position < gathers.count(); ++position) {
        Control* const control = control_in(segment_.record_at(gathers[position]));
        if (control == nullptr) {
            continue;
        }
        (*control).gather_content_regions();
    }
    settle_dirty();
}

namespace {

// A localized mark reaching an edge of the client rectangle reaches the
// control's visual outsets on that side too: invalidate(Rect) is clamped to
// the client rectangle, so no control can name what it draws beyond it (a
// part's shadow, a drag layer's), and what it changes at its edge it changes
// there as well. Without this the damage left stale pixels in the outsets,
// and published checking read the change there as undeclared.
Rect reach_visual_edges(const Rect local, const Rect client, const Insets outsets) noexcept {
    constexpr double edge_tolerance = 1.0e-9;
    double left = local.x;
    double top = local.y;
    double right = local.right();
    double bottom = local.bottom();
    if (left <= client.x + edge_tolerance) {
        left = client.x - std::max(0.0, outsets.left);
    }
    if (top <= client.y + edge_tolerance) {
        top = client.y - std::max(0.0, outsets.top);
    }
    if (right >= client.right() - edge_tolerance) {
        right = client.right() + std::max(0.0, outsets.right);
    }
    if (bottom >= client.bottom() - edge_tolerance) {
        bottom = client.bottom() + std::max(0.0, outsets.bottom);
    }
    const Rect reached{left, top, right - left, bottom - top};
    return reached;
}

} // namespace

void SurfaceRoot::mark_paint_dirty(Control& control, Rect local_damage) {
    // No check of its own (stage C, 2.5): reached from Control::invalidate
    // (require_mutable) and the root's checked resource patch.
    if (!detail::ControlTreeAccess::indexed_by(control, segment())) {
        throw std::invalid_argument(
            "localized paint mutation requires an attached control");
    }
    const Rect client = control.client_rectangle();
    local_damage = Rect::intersection(local_damage, client);
    if (local_damage.empty()) {
        return;
    }
    local_damage = reach_visual_edges(local_damage, client, detail::ControlTreeAccess::effective_visual_outsets(control));

    // The only allocation of the mark, before anything changes.
    if (pending_local_damage_.push_copy(PendingLocalDamage{detail::ControlTreeAccess::link_slot(control), local_damage})
            .failed()) {
        throw std::bad_alloc();
    }
    // A localized mark is a change of some row's look, unless it is a
    // scroll copy's band (stage C, 2.9): no row is kept then.
    if (scroll_bands_ != &control) {
        detail::tracker::SpecifiedParts* const specification =
            detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
        if (specification != nullptr) {
            (*specification).note_localized_mark(local_damage);
        }
    }
    detail::ControlTreeAccess::root_dirty(control) |= Dirty::paint;
    detail::ControlTreeAccess::root_subtree_dirty(control) |= Dirty::paint;
    const detail::tracker::PendingTouch owed{Dirty::paint, false, false};
    segment_.touch(detail::ControlTreeAccess::link_slot(control), Dirty::paint, owed);
    metrics_.record_mutation();
    metrics_.record_dirty_mark(0.0);
    touch_paint();
    if (laying_out() || routines_running()) {
        settle_dirty();
    }
}

void SurfaceRoot::mark_child_layout_slot(Control& control, const bool moved_only) {
    // No check of its own (stage C, 2.5): reached from Control::
    // set_child_layout (require_mutable) and the root's checked entries.
    constexpr Dirty effects = Dirty::arrange | Dirty::hit_test |
                              Dirty::semantics | Dirty::accessibility;
    // A move (a scroll's translation, a sibling's growth that shifts it)
    // leaves the control's layout inputs as they were: its own arrange mark
    // is not set, only the subtree flag that brings the pass to it, which
    // places it (arrange_dirty_recursive). A mark already standing stays.
    const Dirty own = moved_only ? without_dirty(effects, Dirty::arrange) : effects;
    detail::ControlTreeAccess::root_dirty(control) |= own;
    detail::ControlTreeAccess::root_subtree_dirty(control) |= effects;
    // The suspended-layout notes and the ancestors' flags are owed, the
    // layout ancestors are not: the slot's parent is laying out already.
    const detail::tracker::PendingTouch owed{effects, false, false};
    segment_.touch(detail::ControlTreeAccess::link_slot(control), effects, owed);
    layout_dirty_ = true;
    hit_test_dirty_ = true;
    ++semantic_generation_;
    if (laying_out() || routines_running()) {
        settle_dirty();
    }
}

// The drag engine's live region (roadmap 2.1, phase E4): once the window has
// made its engine, the latest drag announcement names a live region below
// the root control's node (a top-level node when the root publishes none,
// as under a modal scope or for an unexposed root), so a screen reader
// hears each step and the end. It is always
// present from then on, so a reader knows it before it changes; it covers
// the window and takes no action. The engine invalidates the root's
// semantics whenever the text changes.
void SurfaceRoot::append_drag_announcements(SemanticSnapshot& snapshot) const {
    if (!drag_engine_ || !root_) {
        return;
    }
    SemanticNode region{};
    region.stable_id = std::string((*root_).stable_id().value()) + ".drag-announcements";
    region.runtime_id = virtual_semantic_runtime_id(region.stable_id);
    region.role = SemanticRole::live_region;
    region.name = std::string((*drag_engine_).announcement());
    region.bounds = (*root_).absolute_bounds();
    region.states = SemanticState::visible | SemanticState::enabled;
    const std::uint64_t root_runtime_id = (*root_).runtime_id().value;
    SemanticNode* holder = nullptr;
    for (SemanticNode& node : snapshot.roots) {
        if (node.runtime_id != root_runtime_id) {
            continue;
        }
        holder = &node;
        break;
    }
    if (holder != nullptr) {
        (*holder).children.push_back(std::move(region));
    } else {
        snapshot.roots.push_back(std::move(region));
    }
    ++snapshot.node_count;
}

void SurfaceRoot::clear_semantic_dirt(const std::vector<Control::Ptr>& roots) noexcept {
    for (const Control::Ptr& root : roots) {
        if (!root || !(*root).is_alive() || !detail::ControlTreeAccess::indexed_by(*root, segment())) {
            continue;
        }
        detail::SubtreeWalk walk(*root);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            detail::ControlTreeAccess::clear_dirty(*current, Dirty::semantics | Dirty::accessibility);
        }
    }
}

void SurfaceRoot::diagnose_focused_semantics(const SemanticSnapshot& snapshot) {
#if !defined(NDEBUG)
    // The deepest focused node, in preorder over a work list.
    const SemanticNode* focused = nullptr;
    stx::Vector<const SemanticNode*> pending{};
    for (const SemanticNode& root : snapshot.roots) {
        pending.append_or_throw(&root);
    }
    while (!pending.empty()) {
        const SemanticNode* const node = pending.take_last();
        if (has_semantic_state((*node).states, SemanticState::focused)) {
            focused = node;
        }
        for (const SemanticNode& child : (*node).children) {
            pending.append_or_throw(&child);
        }
    }
    const std::uint64_t identity = focused != nullptr ? (*focused).runtime_id : 0U;
    if (identity == diagnosed_focus_) {
        return;
    }
    diagnosed_focus_ = identity;
    if (focused == nullptr) {
        return;
    }
    const bool generic = (*focused).role == SemanticRole::generic;
    const bool nameless = (*focused).name.empty();
    if (!generic && !nameless) {
        return;
    }
    ++semantic_author_diagnostics_;
    const std::string_view problem = generic && nameless ? "the generic role and an empty name"
                                     : generic           ? "the generic role"
                                                         : "an empty name";
    const std::string& made_in = (*focused).source_file;
    static_cast<void>(std::fprintf(stderr,
                                   "gui-forms: semantic diagnostic: focused '%.*s' publishes %.*s; give it a role "
                                   "and an accessible name (made at %s:%u)\n",
                                   static_cast<std::int32_t>((*focused).stable_id.size()), (*focused).stable_id.data(),
                                   static_cast<std::int32_t>(problem.size()), problem.data(),
                                   made_in.empty() ? "unknown" : made_in.c_str(),
                                   static_cast<unsigned int>((*focused).source_line)));
#else
    static_cast<void>(snapshot);
#endif
}

SemanticSnapshot SurfaceRoot::semantic_snapshot() {
    require_root_thread("semantic snapshot");
    if (frame_phases_.within(detail::FramePhase::semantic_snapshot)) {
        throw std::logic_error("GUI.Forms rejects recursive semantic snapshots");
    }
    const detail::FramePhaseScope snapshotting(frame_phases_, detail::FramePhase::semantic_snapshot);

    for (std::uint32_t pass = 0U;
         pass < maximum_semantic_snapshot_passes; ++pass) {
        ensure_layout(true);
        const std::uint64_t generation = semantic_generation_;
        SemanticSnapshot snapshot;
        snapshot.generation = generation;
        const Control::Ptr focused = focused_.lock();
        const Control::Ptr scoped = semantic_scope_root();
        std::vector<Control::Ptr> roots{scoped ? scoped : root_};
        roots.reserve(1U + overlays_.size());
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            // Under a dialog's scope an overlay is the dialog's when its owner
            // lies in the dialog or in an overlay that is (a menu opened from
            // a drop-down of the dialog); overlays_ holds owners first.
            bool belongs = !scoped;
            for (std::size_t index = 0U; index < roots.size() && !belongs; ++index) {
                belongs = contains_control(roots[index], (*overlay).owner());
            }
            if (belongs) {
                roots.push_back((*overlay).overlay());
            }
        }
        for (const Control::Ptr& root : roots) {
            if (!root || !(*root).is_alive() || !detail::ControlTreeAccess::indexed_by(*root, segment()) ||
                (root != scoped && (*root).parent())) {
                continue;
            }
            // Focus held by unexposed controls at the top of the tree has no
            // node above it to belong to.
            HiddenFocus unowned;
            // Overlays may lie anywhere in the client area; nothing above a
            // root clips it.
            const Rect unclipped{-1.0e9, -1.0e9, 2.0e9, 2.0e9};
            append_semantic_nodes(root, root == scoped ? (*root).parent().get() : nullptr, this, focused, snapshot.roots,
                                  snapshot.node_count, unowned, unclipped);
        }
        append_drag_announcements(snapshot);
        // Labels name their fields and tooltips name what has no name
        // (accessibility fit for 1.0.9, F1 and F2).
        // The relations of the gui-study handoff and every node's language,
        // the roots taking the window's locale (items 4, 6 and 7).
        const std::string_view window_language =
            root_ ? std::string_view((*root_).effective_locale().name) : std::string_view{};
        detail::complete_semantic_relations(snapshot.roots, window_language);
        if (generation == semantic_generation_) {
            // The stable pass covered every control of the walked trees: their
            // semantics and accessibility dirt is settled (stage C, 2.11 fix 1).
            clear_semantic_dirt(roots);
            diagnose_focused_semantics(snapshot);
#if !defined(NDEBUG)
            report_contract_defects(snapshot);
#endif
            return snapshot;
        }
        metrics_.record_callback_arbitration_retry(
            pass + 1U == maximum_semantic_snapshot_passes);
    }
    throw std::runtime_error(
        "GUI.Forms semantic snapshot did not converge within four passes");
}

void SurfaceRoot::report_contract_defects(const SemanticSnapshot& snapshot) {
    if (reported_contract_defects_.size() >= maximum_reported_contract_defects) {
        return;
    }
    std::vector<SemanticContractFinding> findings{};
    audit_semantic_contracts(snapshot, findings);
    for (const SemanticContractFinding& finding : findings) {
        if (reported_contract_defects_.size() >= maximum_reported_contract_defects) {
            return;
        }
        std::string key(finding.rule);
        key += '|';
        key += std::to_string(finding.runtime_id);
        key += '|';
        key += finding.stable_id;
        if (!reported_contract_defects_.insert(std::move(key)).second) {
            continue;
        }
        // The node is named by its stable ID; its creating source location
        // joins it once nodes record one (gui-study item 17).
        const std::string line = semantic_contract_finding_text(finding);
        // A debug report with nowhere else to go: standard error.
        static_cast<void>(std::fprintf(stderr, "gui-forms-semantics=contract|%s\n", line.c_str()));
    }
}

bool SurfaceRoot::perform_semantic_action(std::string_view stable_id,
                                     SemanticAction action,
                                     std::string_view value) {
    require_root_thread("semantic action");
    if (routines_running()) {
        return defer_input(DeferredInput{DeferredSemanticInput{
            std::string(stable_id), action, std::string(value)}});
    }
    const Control::Ptr control = find(stable_id);
    const Control::Ptr scoped = focus_allowed_by_active_scope(root_) ? Control::Ptr{} : active_focus_scope_root();
    // A control's action (its focus handlers, the menu it opens) may close
    // and destroy this window: nothing of it is read after that, and the
    // action counts as performed.
    const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
    Window* const presenting = (*lifetime).window;
    if (!control) {
        if (dispatch_semantic_child_action(scoped ? scoped : root_, stable_id, action, value) ||
            window_destroyed(*lifetime, presenting)) {
            return true;
        }
        ControlList overlay_roots;
        overlay_roots.reserve(overlays_.size());
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (!scoped || contains_control(scoped, (*overlay).owner())) { overlay_roots.push_back((*overlay).overlay()); }
        }
        for (ControlList::reverse_iterator overlay = overlay_roots.rbegin();
             overlay != overlay_roots.rend();
             ++overlay) {
            if (dispatch_semantic_child_action(*overlay, stable_id, action, value) ||
                window_destroyed(*lifetime, presenting)) {
                return true;
            }
        }
        return false;
    }
    if (!eligible(control)) {
        return false;
    }
    if (!focus_allowed_by_active_scope(control)) {
        if (!collapses_active_overlay(control, action)) {
            return false;
        }
    }
    if (action == SemanticAction::focus) {
        set_focus_cue_visible(true);
        if ((*control).focusable.read()) {
            const bool focused = request_focus(control);
            return focused;
        }
        // A control that cannot take focus itself, such as a composite over
        // an inner editor, decides in its own on_semantic_action where focus
        // goes. The action is performed only if focus then lies in the
        // control's subtree, so focus is still refused where nothing there
        // can take it.
        bool handled = false;
        if (!detail::call_out_for(detail::CallOutCaller::of_window(lifetime, presenting), handled, &Control::on_semantic_action, *control, action, value)) {
            return handled;
        }
        if (!handled || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
            return false;
        }
        const Control::Ptr now_focused = focused_.lock();
        const bool inside = contains_control(control, now_focused);
        return inside;
    }
    // The window's own actions (items 11 and 13): a scroll reaches the
    // control's scroll, as the user's would; a custom action runs the
    // binding the control lists now, and a stale ID is refused.
    if (action == SemanticAction::scroll) {
        SemanticScrollRequest request{};
        if (!parse_semantic_scroll_request(value, request)) {
            return false;
        }
        bool scrolled = false;
        if (!detail::call_out_for(detail::CallOutCaller::of_window(lifetime_, (*lifetime_).window), scrolled,
                                  &Control::on_semantic_scroll, *control, request)) {
            return false;
        }
        return scrolled;
    }
    if (action == SemanticAction::custom) {
        return (*control).perform_semantic_custom_action(*this, value);
    }
    return detail::call_out_last_to(&Control::on_semantic_action, *control, action, value);
}

bool SurfaceRoot::reveal_semantic_control(RuntimeId control_id) {
    require_root_thread("semantic reveal");
    if (routines_running()) {
        return false;
    }
    const Control::Ptr control = find_runtime_control(control_id);
    if (!control || !eligible(control)) {
        return false;
    }
    reveal_focused(control);
    return true;
}

bool SurfaceRoot::perform_semantic_action(RuntimeId control_id,
                                     std::string_view virtual_child,
                                     SemanticAction action,
                                     std::string_view value) {
    require_root_thread("semantic action");
    if (routines_running()) {
        return defer_input(DeferredInput{DeferredSemanticInput{
            std::string(virtual_child), action, std::string(value), control_id}});
    }
    const Control::Ptr control = find_runtime_control(control_id);
    if (!control) {
        return false;
    }
    if (virtual_child.empty()) {
        // Stable identities are unique within a window, so this reaches
        // `control` itself; a replaced control's successor is never found by
        // the old runtime identity.
        const std::string_view stable_id = (*control).stable_id().value();
        if (find(stable_id) != control) {
            return false;
        }
        const bool performed = perform_semantic_action(stable_id, action, value);
        return performed;
    }
    // The virtual child is published by `control` or, when the semantic tree
    // does not expose the control that publishes it, by a control inside it.
    if (!semantic_scope_reaches(control) && !collapses_active_overlay(control, action)) {
        return false;
    }
    const bool claimed = dispatch_semantic_child_action(control, virtual_child, action, value);
    return claimed;
}

SemanticTextResult SurfaceRoot::semantic_text_layout(RuntimeId control_id, SemanticTextLayout& layout) {
    require_root_thread("semantic text layout");
    layout.clear();
    if (routines_running()) {
        return SemanticTextResult::during_paint;
    }
    const Control::Ptr control = find_runtime_control(control_id);
    if (!control) {
        return SemanticTextResult::stale_identity;
    }
    SemanticTextResult result = SemanticTextResult::stale_identity;
    if (!detail::call_out_for(call_out_caller(), result, &Control::on_semantic_text_layout, *control, layout)) {
        return result;
    }
    if (result != SemanticTextResult::done) {
        layout.clear();
    }
    return result;
}

SemanticTextResult SurfaceRoot::set_semantic_text_selection(RuntimeId control_id, SemanticTextSelection selection) {
    require_root_thread("semantic text selection");
    if (routines_running()) {
        return SemanticTextResult::during_paint;
    }
    const Control::Ptr control = find_runtime_control(control_id);
    if (!control) {
        return SemanticTextResult::stale_identity;
    }
    if (!semantic_scope_reaches(control)) {
        return SemanticTextResult::outside_focus_scope;
    }
    return detail::call_out_last_to(&Control::on_set_semantic_text_selection, *control, selection);
}

// The segment indexes its live slots by runtime identity (audit
// N79), so a semantic action's lookup costs one hash probe, not a walk of
// the root and every overlay.
Control::Ptr SurfaceRoot::find_runtime_control(RuntimeId control) const {
    Control* const found = control_in(segment_.record_with_runtime_id(control.value));
    if (found == nullptr || !(*found).is_alive() || !detail::ControlTreeAccess::indexed_by(*found, segment())) {
        return {};
    }
    Control::Ptr result = (*found).shared_from_this();
    return result;
}

Control::Ptr SurfaceRoot::semantic_scope_root() const {
    for (FocusScopeList::const_reverse_iterator current = focus_scopes_.rbegin(); current != focus_scopes_.rend();
         ++current) {
        if (!(*current).active) {
            continue;
        }
        const Control::Ptr scope = (*current).root.lock();
        if (!(*current).options.contain_focus || !scope || contains_control(scope, root_)) {
            return Control::Ptr{};
        }
        bool transient = false;
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            transient = transient || ((*overlay).transient() && contains_control((*overlay).overlay(), scope));
        }
        if (!transient) {
            return scope;
        }
    }
    return Control::Ptr{};
}

bool SurfaceRoot::collapses_active_overlay(const Control::Ptr& control, const SemanticAction action) const {
    if (action != SemanticAction::collapse) {
        return false;
    }
    const Control::Ptr scoped = active_focus_scope_root();
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if ((*overlay).owner() == control && contains_control((*overlay).overlay(), scoped)) {
            return true;
        }
    }
    return false;
}

bool SurfaceRoot::semantic_scope_reaches(const Control::Ptr& control) const {
    const Control::Ptr scoped = focus_allowed_by_active_scope(root_) ? Control::Ptr{} : active_focus_scope_root();
    if (!scoped || contains_control(scoped, control)) {
        return true;
    }
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (contains_control(scoped, (*overlay).owner()) && contains_control((*overlay).overlay(), control)) {
            return true;
        }
    }
    return false;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void SurfaceRoot::apply_subtree_dirty(Control& control, const Dirty requested_dirty,
                                 double& requested_damage_area, const detail::tracker::StateOnlyMark states_only) {
    // A pending touch inside the subtree whose kinds the mark covers is
    // redone by this walk; its own settle would only repeat it.
    const detail::tracker::PendingTouch pending =
        segment_.pending_touch(detail::ControlTreeAccess::link_slot(control));
    Dirty pending_kinds = pending.requested | pending.subtree;
    // A style write waiting for its decision (settle_style_layout): a mark
    // that lays the control out answers it, so it is decided here and its
    // answer dropped; a mark that does not leaves the control's own touch
    // for its settle, which may owe a layout.
    if (detail::ControlTreeAccess::style_layout_owed(control)) {
        if ((requested_dirty & Dirty::layout) == Dirty::layout && has_dirty(requested_dirty, Dirty::style)) {
            static_cast<void>(detail::ControlTreeAccess::settle_style_layout(control));
        } else if (has_dirty(pending.requested, Dirty::style)) {
            pending_kinds |= Dirty::layout;
        }
    }
    // A paint mark of the control's own, pending or set, wins over a
    // states-only mark (stage C, 2.6).
    const bool own_paint = has_dirty(pending.requested, Dirty::paint) || has_dirty(pending.subtree, Dirty::paint) ||
                           has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint);
    const bool damage_covered = !pending.damages_bounds || has_dirty(requested_dirty, Dirty::paint);
    // A states-only walk redoes no real mark: the control's own touch stays
    // for its settle.
    // A pending state mark is covered only by a paint mark.
    if (states_only == detail::tracker::StateOnlyMark::none &&
        without_dirty(pending_kinds, requested_dirty) == Dirty::none && damage_covered &&
        (!pending.states || has_dirty(requested_dirty, Dirty::paint))) {
        segment_.forget(detail::ControlTreeAccess::link_slot(control));
    }
    // States only: the state mark's decision (settle_states), made here for
    // each descendant; a paint mark of its own stands. `decided` is a paint
    // mark the decision made, and only that one.
    Dirty applied = requested_dirty;
    bool decided = false;
    // An activity mark paints only the controls whose kept results may read
    // the window's activity (invalidation study C2): the resolver records
    // which do not (tracker::ActivityReading); the others keep their
    // pictures and take the mark's other kinds.
    if (states_only == detail::tracker::StateOnlyMark::activity && !own_paint &&
        has_dirty(requested_dirty, Dirty::paint) &&
        !detail::tracker::may_read_activity(detail::ControlTreeAccess::record(control))) {
        applied = without_dirty(requested_dirty, Dirty::paint);
        // Its published states follow the activity all the same, so that a
        // descendant's rule reads a current ancestor.
        detail::ControlTreeAccess::sample_published_states(control);
    } else if (states_only != detail::tracker::StateOnlyMark::none && !own_paint &&
        has_dirty(requested_dirty, Dirty::paint)) {
        if (settle_states(control, states_only)) {
            applied = without_dirty(requested_dirty, Dirty::paint);
        } else {
            decided = true;
        }
    }
    const std::uint64_t marks_before = detail::ControlTreeAccess::paint_mark_count(control);
    detail::ControlTreeAccess::add_dirty(control, applied);
    detail::ControlTreeAccess::root_subtree_dirty(control) |= applied;
    if (has_dirty(applied, Dirty::style)) {
        note_resolve_owed(control);
    }
    // The specification the pass writes for a decided paint mark is
    // remembered as asked (settle_states): the block accounts for that mark.
    // Any other subtree mark (an attachment, a style or theme mark) is not
    // the followed change's, and the specification it asks for drops the
    // variants.
    if (decided) {
        detail::tracker::SpecifiedParts* const specification =
            detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
        if (specification != nullptr) {
            (*specification).account_state_paint_mark(marks_before,
                                                      detail::ControlTreeAccess::paint_mark_count(control));
        }
    }
    if (has_dirty(requested_dirty, Dirty::layout) &&
        detail::ControlTreeAccess::root_layout_suspend_depth(control) != 0U) {
        detail::ControlTreeAccess::root_layout_deferred(control) = true;
        list_layout_deferred(control);
        ++detail::ControlTreeAccess::root_layout_requested_revision(control);
    }
    if (has_dirty(applied, Dirty::paint)) {
        // The published states first (stage B, 2.5), shown or not, so that
        // a descendant's rule reads a current ancestor, and before the
        // damage bounds, whose visual_outsets may resolve from them.
        detail::ControlTreeAccess::sample_published_states(control);
        sample_reports_and_view(control);
        note_describe_owed(control);
        // Audit B5: no fallback to requested_bounds_ (parent-relative, not a
        // window rectangle). Empty bounds are a control that paints nothing
        // or is not arranged; the arrange that places it damages where it
        // lands. The theme's content effect is resolved first, so the
        // damage spreads by its reach (the walk is pre-order: an ancestor's
        // is already current).
        refresh_content_effect(control);
        // Collected when described in retained presenting (E-3); placed
        // here on the reference path.
        if (!detail::retained_presenting()) {
            const Rect bounds = paint_damage_bounds_of(control);
            // Structural invalidation recomposes every plane so vacated
            // pixels cannot survive beneath a transparent or detached
            // control.
            const DamageCauseScope cause(*this, InvalidationCause::control, &control, "apply_subtree_dirty");
            add_damage_all_planes(bounds);
            requested_damage_area += bounds.area();
        }
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        apply_subtree_dirty(*child, requested_dirty, requested_damage_area, states_only);
    }
}

void SurfaceRoot::mark_subtree_dirty(Control& control, Dirty requested_dirty,
                                     const detail::tracker::StateOnlyMark states_only) {
    // No check of its own (stage C, 2.5): reached from Control::
    // invalidate_subtree (require_mutable) and the root's checked entries.
    if (has_dirty(requested_dirty, Dirty::measure)) {
        requested_dirty |= Dirty::arrange;
    }
    // The subtree's root stands for the subtree in the table; the walk over
    // the subtree, the ancestors and the damage wait for the settle
    // (settle_subtree).
    // A style mark reaches each control's content marks only at the settle
    // (apply_subtree_dirty). Until then the kept resolutions stand on the
    // process's inherited generation too (kept_resolutions_of), so it
    // advances now, at the write: a resolution read before the settle (a
    // window's scale, presentation or theme changed) is never a stale kept
    // one.
    if (has_dirty(requested_dirty, Dirty::style)) {
        detail::ControlTreeAccess::advance_inherited_generation();
    }
    detail::tracker::PendingTouch owed{};
    owed.subtree = requested_dirty;
    owed.subtree_states_only = states_only;
    segment_.touch(detail::ControlTreeAccess::link_slot(control), Dirty::none, owed);
    // Subtree mutation has the same semantic-generation contract as a
    // single-control mutation. Cached native accessibility trees must retire
    // hidden descendants even when their arranged geometry is unchanged.
    if (has_dirty(requested_dirty, Dirty::semantics | Dirty::accessibility)) {
        ++semantic_generation_;
    }
    metrics_.record_mutation();
    if (has_dirty(requested_dirty, Dirty::layout)) {
        layout_dirty_ = true;
        if (laying_out()) {
            second_layout_pass_requested_ = true;
        }
    }
    if (has_dirty(requested_dirty, Dirty::hit_test)) {
        hit_test_dirty_ = true;
    }
    if (has_dirty(requested_dirty, Dirty::paint)) {
        touch_paint();
    }
    // Counted now; the subtree's damage area when it settles.
    metrics_.record_dirty_mark(0.0);
    if (laying_out() || routines_running()) {
        settle_dirty();
    }
}

void SurfaceRoot::settle_subtree(Control& control, Dirty kinds, const detail::tracker::StateOnlyMark states_only) {
    // The order is mark_subtree_dirty's when it did this at the write.
    double requested_damage_area = 0.0;
    apply_subtree_dirty(control, kinds, requested_damage_area, states_only);
    for (Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= kinds;
        if (has_dirty(kinds, Dirty::layout) && detail::ControlTreeAccess::root_layout_suspend_depth(*ancestor) != 0U) {
            detail::ControlTreeAccess::root_layout_deferred(*ancestor) = true;
            list_layout_deferred(*ancestor);
            ++detail::ControlTreeAccess::root_layout_requested_revision(*ancestor);
        }
    }
    if (has_dirty(kinds, Dirty::layout)) {
        mark_layout_ancestors(control);
    }
    metrics_.record_requested_damage(requested_damage_area);
}

bool SurfaceRoot::covered_by_pending_subtree(const Control& control, Dirty kinds) const {
    for (const Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        const detail::tracker::PendingTouch pending =
            segment_.pending_touch(detail::ControlTreeAccess::link_slot(*ancestor));
        // A states-only subtree mark (activity, enablement) covers no real
        // mark below it: its walk may present variants where the
        // descendant's mark must run the routine (stage C, 2.6).
        if (pending.subtree_states_only != detail::tracker::StateOnlyMark::none) {
            continue;
        }
        if (without_dirty(kinds, pending.subtree) == Dirty::none) {
            return true;
        }
    }
    return false;
}

void SurfaceRoot::change_paint_plane(Control& control, PaintPlane plane) {
    require_root_thread("paint-plane mutation");
    const Rect bounds = paint_damage_bounds_of(control);
    const DamageCauseScope cause(*this, InvalidationCause::control, &control, "change_paint_plane");
    add_damage_all_planes(bounds);
    detail::ControlTreeAccess::placed_plane(control) = plane;
    mark_draw_order_stale();
    // A plane change moves overlay ownership (the live lane's cover).
    ++mutation_sequence_;
    const bool had_chunk = detail::ControlTreeAccess::root_display_chunk(control) != nullptr;
    detail::ControlTreeAccess::root_display_chunk(control).reset();
    note_display_chunk_change(control, had_chunk);
    mark_dirty(control, invalidation::paint_only);
    update_display_cache_metrics();
}

void SurfaceRoot::add_damage(Rect damage, PaintPlane plane) {
    // Damage outside the client area can never be painted. Recording it
    // would also keep the plane pending forever, because a paint retires a
    // plane only when its painted bounds contain the pending bounds.
    damage = Rect::intersection(damage, {0.0, 0.0, client_extent_.width(), client_extent_.height()});
    if (damage.empty()) {
        return;
    }
    sync_invalidation_overlay();
    if (invalidation_overlay_ != nullptr || invalidation_traced()) {
        note_damage_cause(damage, false);
    }
    DamageRegion& region = plane_damage_[paint_plane_index(plane)];
    const std::uint64_t compactions = region.compaction_count();
    const std::uint64_t collapses = region.collapse_count();
    region.add(damage);
    metrics_.record_damage_region(
        region.rectangle_count(), region.compaction_count() - compactions,
        region.collapse_count() - collapses);
    // damage_bounded: the plane was collapsed to its bounds because it
    // outgrew its rectangle capacity.
    if (region.collapse_count() != collapses) {
        metrics_.record_expectation_miss(HousekeepingExpectation::damage_bounded, DamageRegion::maximum_rectangles(),
                                         DamageRegion::maximum_rectangles() + 1U);
    }
    // Glass over the damaged backplane shows it changed (E9-B).
    if (plane == PaintPlane::backplane) {
        damage_backplane_readers(&damage);
    }
}

void SurfaceRoot::sync_invalidation_overlay() {
    const std::uint64_t generation = invalidation_overlay_default_generation();
    if (generation == invalidation_overlay_generation_) {
        return;
    }
    invalidation_overlay_generation_ = generation;
    const bool enabled = invalidation_overlay_setting_.value_or(invalidation_overlay_default());
    if (enabled && invalidation_overlay_ == nullptr) {
        invalidation_overlay_ = std::make_unique<InvalidationOverlay>();
    } else if (!enabled && invalidation_overlay_ != nullptr) {
        invalidation_overlay_.reset();
        invalidation_causes_.clear();
        overlay_redraws_.clear();
    }
}

void SurfaceRoot::set_invalidation_overlay(stxlib::Optional<bool> enabled) {
    require_root_thread("invalidation overlay setting");
    invalidation_overlay_setting_ = enabled;
    // Applied by the next sync, as a process switch change is.
    invalidation_overlay_generation_ = 0U;
    sync_invalidation_overlay();
}

// The overlay is made or dropped behind the refusing gate: making it can
// only run out of memory, a refusal noted for the turn; the reads then find
// no overlay.
bool SurfaceRoot::invalidation_overlay_enabled() noexcept {
    detail::call_refusing_fast("surface_root.invalidation_overlay", &SurfaceRoot::sync_invalidation_overlay, *this);
    return invalidation_overlay_ != nullptr;
}

InvalidationOverlay* SurfaceRoot::invalidation_overlay() noexcept {
    detail::call_refusing_fast("surface_root.invalidation_overlay", &SurfaceRoot::sync_invalidation_overlay, *this);
    return invalidation_overlay_.get();
}

void SurfaceRoot::record_presented_area(Rect bounds, InvalidationCause cause, std::string_view source) {
    trace_invalidation(cause, source, bounds, "record_presented_area");
    sync_invalidation_overlay();
    if (invalidation_overlay_ == nullptr) {
        return;
    }
    (*invalidation_overlay_).record(bounds, cause, source, InvalidationClock::now());
}

// Read once: a mark is a hot path, and getenv walks the environment on every
// call. The trace is a diagnostic switch for a whole run, so a variable set
// later in the process is not seen. A high-integrity build reads no
// environment variable (cmake/HighIntegrity.cmake): the trace is never on.
bool SurfaceRoot::invalidation_traced() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return false;
#else
    static const bool traced = gui_forms::detail::environment_value("GUI_FORMS_TRACE_INVALIDATION") != nullptr ||
                               gui_forms::detail::environment_value("GUI_FORMS_TRACE_LAYOUT_INVALIDATION") != nullptr;
    return traced;
#endif
}

void SurfaceRoot::trace_invalidation(const InvalidationCause cause, const std::string_view source, const Rect bounds,
                                     const std::string_view site) {
    if (!invalidation_traced() || bounds.empty()) {
        return;
    }
    stx::Array<char, 320> line{};
    const std::int32_t written = std::snprintf(
        line.data(), line.size(),
        "gui-forms-invalidation frame=%" PRIu64 " kind=%.*s control=%.*s rect=%.1f,%.1f,%.1f,%.1f site=%.*s",
        static_cast<std::uint64_t>(frame_.cycle.display_generation()),
        static_cast<std::int32_t>(invalidation_cause_name(cause).size()), invalidation_cause_name(cause).data(),
        static_cast<std::int32_t>(std::min<std::size_t>(source.size(), 96U)), source.data(), bounds.x, bounds.y,
        bounds.width, bounds.height, static_cast<std::int32_t>(std::min<std::size_t>(site.size(), 64U)), site.data());
    if (written <= 0) {
        return;
    }
    const std::size_t length = std::min(static_cast<std::size_t>(written), line.size() - 1U);
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fprintf(stderr, "%.*s\n", static_cast<std::int32_t>(length), line.data()));
    if (invalidation_trace_.size() >= maximum_invalidation_trace_lines) {
        invalidation_trace_.erase(invalidation_trace_.begin());
    }
    invalidation_trace_.emplace_back(line.data(), length);
}

void SurfaceRoot::note_damage_cause(Rect damage, bool presented_whole) {
    const std::string_view source =
        damage_source_ != nullptr ? (*damage_source_).stable_id().value() : std::string_view{};
    trace_invalidation(damage_cause_, source, damage,
                       damage_site_ != nullptr ? std::string_view(damage_site_) : std::string_view("add_damage"));
    // add_damage_all_planes notes one rectangle once a plane: keep one.
    if (!invalidation_causes_.empty()) {
        const InvalidationCauseRecord& last = invalidation_causes_.back();
        if (last.bounds == damage && last.cause == damage_cause_ && last.source == source &&
            last.presented_whole == presented_whole) {
            return;
        }
    }
    if (invalidation_causes_.size() >= maximum_invalidation_causes) {
        return;
    }
    InvalidationCauseRecord record{};
    record.bounds = damage;
    record.cause = damage_cause_;
    record.source = std::string(source);
    record.presented_whole = presented_whole;
    invalidation_causes_.push_back(std::move(record));
}

void SurfaceRoot::note_overlay_redraw(Rect bounds) {
    if (invalidation_overlay_ == nullptr || bounds.empty() || !bounds.finite()) {
        return;
    }
    if (overlay_redraws_.size() >= maximum_invalidation_causes) {
        return;
    }
    overlay_redraws_.push_back(bounds);
}

namespace {

// Whether `painted` lies inside one of the overlay's redraw areas, each
// grown by one unit for the host's alignment to whole points.
bool inside_overlay_redraw(Rect painted, std::span<const Rect> redraws) noexcept {
    for (const Rect& area : redraws) {
        const Rect grown{area.x - 1.0, area.y - 1.0, area.width + 2.0, area.height + 2.0};
        if (Rect::intersection(grown, painted) == painted) {
            return true;
        }
    }
    return false;
}

} // namespace

void SurfaceRoot::attribute_painted_damage(std::span<const Rect> painted) {
    // With the trace on and the overlay off, only the exposes are traced
    // here (the marks were traced as they were made).
    InvalidationOverlay* const overlay = invalidation_overlay_.get();
    const InvalidationClock::time_point now = InvalidationClock::now();
    if (overlay != nullptr) {
        (*overlay).expire(now);
        for (const InvalidationCauseRecord& record : invalidation_causes_) {
            if (record.presented_whole) {
                (*overlay).record(record.bounds, record.cause, record.source, now);
                continue;
            }
            for (const Rect& rectangle : painted) {
                const Rect shown = Rect::intersection(record.bounds, rectangle);
                if (!shown.empty()) {
                    (*overlay).record(shown, record.cause, record.source, now);
                }
            }
        }
    }
    for (const Rect& rectangle : painted) {
        bool asked = false;
        for (const InvalidationCauseRecord& record : invalidation_causes_) {
            if (record.presented_whole) {
                continue;
            }
            if (!Rect::intersection(record.bounds, rectangle).empty()) {
                asked = true;
                break;
            }
        }
        // An area the host drew only for the overlay's fade is no expose:
        // recording it would renew the outline it was fading.
        const std::span<const Rect> redraws(overlay_redraws_.data(), overlay_redraws_.size());
        if (!asked && !inside_overlay_redraw(rectangle, redraws)) {
            if (overlay != nullptr) {
                (*overlay).record(rectangle, InvalidationCause::host_expose, std::string_view{}, now);
            }
            trace_invalidation(InvalidationCause::host_expose, std::string_view{}, rectangle, "host paint");
        }
    }
    invalidation_causes_.clear();
    overlay_redraws_.clear();
    if (overlay == nullptr) {
        return;
    }
    fill_overlay_counters();
    fill_overlay_overflows();
}

namespace {

// One counters card line: snprintf into `line`, cut to the card's width.
// The card's font shows letters, digits and `. - : / ( ) # , ?` only.
using CounterLine = std::array<char, maximum_overlay_counter_characters + 1U>;

std::string_view counter_text(const CounterLine& line GUI_FORMS_LIFETIMEBOUND, std::int32_t written) noexcept {
    if (written <= 0) {
        return std::string_view{};
    }
    const std::size_t length = std::min(static_cast<std::size_t>(written), maximum_overlay_counter_characters);
    return std::string_view(line.data(), length);
}

std::uint64_t counter_value(const std::uint64_t value) noexcept {
    return value;
}

} // namespace

void SurfaceRoot::fill_overlay_counters() {
    const MetricsSnapshot figures = metrics_.snapshot();
    constexpr std::size_t line_count = 8U;
    stx::Array<CounterLine, line_count> lines{};
    stx::Array<std::string_view, line_count> views{};
    views.at<0>() = counter_text(lines.at<0>(), std::snprintf(lines.at<0>().data(), lines.at<0>().size(), "renderer %s",
                                                    figures.renderer_name.c_str()));
    views.at<1>() = counter_text(lines.at<1>(), std::snprintf(lines.at<1>().data(), lines.at<1>().size(),
                                                    "controls %" PRIu64 " ids %" PRIu64,
                                                    counter_value(figures.control_count),
                                                    counter_value(figures.stable_id_count)));
    views.at<2>() = counter_text(lines.at<2>(), std::snprintf(lines.at<2>().data(), lines.at<2>().size(),
                                                    "measure %" PRIu64 " arrange %" PRIu64,
                                                    counter_value(figures.measure_passes),
                                                    counter_value(figures.arrange_passes)));
    views.at<3>() = counter_text(lines.at<3>(), std::snprintf(lines.at<3>().data(), lines.at<3>().size(),
                                                    "paint %" PRIu64 " damage %" PRIu64,
                                                    counter_value(figures.paint_passes),
                                                    counter_value(figures.damage_rectangles_painted)));
    views.at<4>() = counter_text(lines.at<4>(), std::snprintf(lines.at<4>().data(), lines.at<4>().size(),
                                                    "input %" PRIu64 " focus %" PRIu64,
                                                    counter_value(figures.input_events),
                                                    counter_value(figures.focus_transitions)));
    views.at<5>() = counter_text(lines.at<5>(), std::snprintf(lines.at<5>().data(), lines.at<5>().size(),
                                                    "wake %" PRIu64 " ticks %" PRIu64,
                                                    counter_value(figures.scheduler_wakes),
                                                    counter_value(figures.ui_timer_ticks)));
    const double worst = static_cast<double>(figures.worst_present_duration_nanoseconds) / 1'000'000.0;
    views.at<6>() = counter_text(lines.at<6>(), std::snprintf(lines.at<6>().data(), lines.at<6>().size(),
                                                    "present %" PRIu64 " worst %.2f ms",
                                                    counter_value(figures.frames_presented), worst));
    // The visible-area guarantee's evidence (stage VA): overflows now, and
    // how many of them are unanswered (a healthy window shows 0).
    views.at<7>() = counter_text(lines.at<7>(), std::snprintf(lines.at<7>().data(), lines.at<7>().size(),
                                                    "overflow %" PRIu64 " open %" PRIu64,
                                                    counter_value(overflow_records_.count()),
                                                    counter_value(unanswered_overflow_count())));
    (*invalidation_overlay_).set_counters(std::span<const std::string_view>(views.data(), views.size()));
}

void SurfaceRoot::add_live_surface_damage(const Rect damage, const Control* const source) {
    const DamageCauseScope cause(*this, InvalidationCause::live_surface, source, "live_surface_cover_share");
    add_damage_all_planes(damage);
}

void SurfaceRoot::add_damage_all_planes(Rect damage) {
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        add_damage(damage, static_cast<PaintPlane>(index));
    }
}

void SurfaceRoot::add_resize_strip_damage(Rect before, Rect after, double band) {
    // A moving edge's band is redrawn on both sides of the move: the old
    // edge's border inside the larger extent, and the new edge's. The band
    // starts one logical unit further in, for anti-aliasing at a fractional
    // scale.
    const double reach = band > 0.0 ? std::ceil(band) + 1.0 : 0.0;
    const bool width_changed = before.width != after.width;
    const bool height_changed = before.height != after.height;
    const double inner_right = std::min(before.x + before.width, after.x + after.width);
    const double inner_bottom = std::min(before.y + before.height, after.y + after.height);
    const double shared_right = width_changed ? std::max(before.x, inner_right - reach) : inner_right;
    const double shared_bottom = height_changed ? std::max(before.y, inner_bottom - reach) : inner_bottom;
    const double outer_right = std::max(before.x + before.width, after.x + after.width);
    const double outer_bottom = std::max(before.y + before.height, after.y + after.height);
    // The strip right of the shared extent, full height, then the one
    // below it, shared width: together the larger extent minus the smaller.
    const Rect right{shared_right, before.y, outer_right - shared_right, outer_bottom - before.y};
    const Rect below{before.x, shared_bottom, shared_right - before.x, outer_bottom - shared_bottom};
    if (!right.empty()) {
        add_damage_all_planes(right);
    }
    if (!below.empty()) {
        add_damage_all_planes(below);
    }
}

void SurfaceRoot::damage_resized(Control& control, Rect old_bounds, Rect new_bounds, bool escalate,
                                 ResizeAxes relaid) {
    // Arrangement changes expose content below the moved control. The
    // compositor uses one target across ordered paint planes, so both the
    // vacated and occupied rectangles need full recomposition, except where
    // a control that kept its origin keeps its pixels (`escalate` false):
    // there only the strips between the two extents change. Its chunk is
    // recorded again at the new size either way (paint_recursive).
    // `control` and `relaid` are for the hot-paths strip rules (material
    // bands, viewports).
    static_cast<void>(relaid);
    const DamageCauseScope cause(*this, InvalidationCause::layout, &control, "damage_resized");
    const bool same_origin = old_bounds.x == new_bounds.x && old_bounds.y == new_bounds.y;
    // A control that paints nothing damages only what its children paint.
    if (same_origin && !detail::ControlTreeAccess::type_constants(control).paints_content) {
        for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
            add_subtree_damage(child);
        }
        return;
    }
    if (same_origin && !escalate) {
        add_resize_strip_damage(old_bounds, new_bounds, 0.0);
    } else {
        add_damage_all_planes(old_bounds);
        add_damage_all_planes(new_bounds);
    }
}

namespace {

// Whether `value` logical units is a whole number of device pixels.
bool whole_device_pixels(double value, double scale) noexcept {
    const double device = value * scale;
    return std::isfinite(device) && std::abs(device - std::round(device)) <= 1.0e-6;
}

bool device_aligned_rect(Rect rect, double scale) noexcept {
    return whole_device_pixels(rect.x, scale) && whole_device_pixels(rect.y, scale) &&
           whole_device_pixels(rect.width, scale) && whole_device_pixels(rect.height, scale);
}

} // namespace

bool SurfaceRoot::opaque_fill_covers(const Control& control, Rect clip) const {
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(control);
    if (!chunk || !(*chunk).opaque_cover()) {
        return false;
    }
    const Rect cover = *(*chunk).opaque_cover();
    const Rect window_cover = frame_to_outer(local_frame_of(control), cover);
    return window_cover.contains(clip);
}

std::optional<Rect> SurfaceRoot::opaque_cover_of(const Control& control) const {
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(control);
    if (!chunk || !(*chunk).opaque_cover() || has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint)) {
        return std::nullopt;
    }
    const ScaleFrame frame = local_frame_of(control);
    if (detail::ControlTreeAccess::root_recorded_frame_scale(control) != frame.scale) {
        return std::nullopt;
    }
    const Rect window_cover = frame_to_outer(frame, *(*chunk).opaque_cover());
    if ((*chunk).opaque_cover_seamed() && !device_aligned_rect(window_cover, scale_)) {
        return std::nullopt;
    }
    return window_cover;
}

bool SurfaceRoot::records_no_paint(const Control& control) const noexcept {
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(control);
    const bool presenting = segment_.presentation(detail::ControlTreeAccess::link_slot(control)) !=
                            detail::tracker::PresentRequest::none;
    const bool nothing = chunk && !has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint) && !presenting &&
                         (*chunk).commands().empty();
    return nothing;
}

void SurfaceRoot::take_scroll_copies(std::vector<ScrollCopy>& copies) {
    require_root_thread("scroll copy mutation");
    copies.insert(copies.end(), scroll_copies_.begin(), scroll_copies_.end());
    scroll_copies_.clear();
}

void SurfaceRoot::collect_overlay_paint(const Control::Ptr& control, Rect clip,
                                        std::vector<Rect>& crossing) const {
    if (!control) {
        return;
    }
    // In pre-order, in fixed storage (the depth rule); a disposed or hidden
    // control's subtree is skipped whole. Reading bounds changes no child
    // list.
    detail::SubtreeWalk walk(*control);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        if (!(*current).is_alive() || !(*current).visible.read()) {
            walk.skip_children();
            continue;
        }
        const Rect bounds = visual_bounds_of(*current, detail::ControlTreeAccess::effective_visual_outsets(*current));
        if (!Rect::intersection(bounds, clip).empty() && !records_no_paint(*current)) {
            crossing.push_back(bounds);
        }
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
bool SurfaceRoot::other_plane_crosses(const Control::Ptr& control, const Control& scroller,
                                      Rect clip, bool beneath_covered, std::vector<Rect>& crossing) const {
    if (!control || control.get() == &scroller || !(*control).is_alive() ||
        !detail::ControlTreeAccess::indexed_by(*control, segment()) || !(*control).visible.read()) {
        return false;
    }
    // The backplane is composed beneath the control plane, so beneath an
    // opaque fill covering the viewport: elsewhere it would not move with
    // the copy. The overlay plane is composed above it and repainted.
    const PaintPlane plane = detail::ControlTreeAccess::placed_plane(*control);
    if (plane != PaintPlane::control && !records_no_paint(*control)) {
        const Rect bounds = visual_bounds_of(*control, detail::ControlTreeAccess::effective_visual_outsets(*control));
        const bool crosses = !Rect::intersection(bounds, clip).empty();
        if (crosses && plane == PaintPlane::overlay) {
            crossing.push_back(bounds);
        }
        if (crosses && plane == PaintPlane::backplane && !beneath_covered) {
            return true;
        }
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        if (other_plane_crosses(child, scroller, clip, beneath_covered, crossing)) {
            return true;
        }
    }
    return false;
}

bool SurfaceRoot::request_scroll_copy(Control& scroller, Point offset) {
    require_root_thread("scroll copy mutation");
    // A bound on the copies one host frame applies; past it the viewport is
    // repainted, which is no slower than the copies would have been.
    constexpr std::size_t copy_limit = 16U;
    if (!scroll_copies_supported_ || !laying_out() || !detail::ControlTreeAccess::indexed_by(scroller, segment()) ||
        scroll_translating_ != nullptr || scroll_copies_.size() >= copy_limit) {
        return false;
    }
    if (!whole_device_pixels(offset.x, scale_) || !whole_device_pixels(offset.y, scale_) ||
        offset == Point{}) {
        return false;
    }
    // Under a contain or cover the offset is not the pixels' (stage VA):
    // the viewport is painted instead.
    if (local_frame_of(scroller).scale != 1.0) {
        return false;
    }
    // The visible part of the viewport: its child viewport within each
    // ancestor's and the client area.
    Rect clip = Rect::intersection(absolute_child_viewport_of(scroller),
                                   {0.0, 0.0, client_extent_.width(), client_extent_.height()});
    for (Control::Ptr ancestor = scroller.parent(); ancestor; ancestor = (*ancestor).parent()) {
        if (!(*ancestor).is_alive() || !detail::ControlTreeAccess::indexed_by(*ancestor, segment()) || !(*ancestor).visible.read()) {
            return false;
        }
        clip = Rect::intersection(clip, absolute_child_viewport_of(*ancestor));
    }
    if (clip.empty() || !device_aligned_rect(clip, scale_) || std::abs(offset.x) >= clip.width ||
        std::abs(offset.y) >= clip.height) {
        return false;
    }
    // The scroller's own paint beneath its children moves with them only
    // when it does not depend on its extent; its docked children stay put.
    if (!keeps_pixels_on_resize(scroller)) {
        return false;
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(scroller)) {
        if (!child || !(*child).is_alive() || !(*child).visible.read() ||
            (*child).dock.read() == DockStyle::none) {
            continue;
        }
        const Rect bounds = visual_bounds_of(*child, detail::ControlTreeAccess::effective_visual_outsets(*child));
        if (!Rect::intersection(bounds, clip).empty()) {
            return false;
        }
    }
    // Beneath the viewport, up to the first control whose opaque fill covers
    // it, every ancestor's paint must not depend on its extent and no earlier
    // sibling may cross it; above it, later siblings at every level that
    // cross it are repainted where they are and where the copy moves them.
    // An opaque solid fill of the scroller or an ancestor that covers the
    // viewport ends the search beneath: what that control paints over its
    // fill inside the viewport is its children's.
    scroll_overlay_crossings_.clear();
    const bool covered = opaque_fill_covers(scroller, clip);
    return accept_scroll_copy(scroller, clip, offset, covered, true);
}

bool SurfaceRoot::request_content_scroll(Control& owner, Rect local_area, Point offset) {
    require_root_thread("scroll copy mutation");
    // The bound request_scroll_copy keeps on one host frame's copies.
    constexpr std::size_t copy_limit = 16U;
    if (!scroll_copies_supported_ || routines_running() || !detail::ControlTreeAccess::indexed_by(owner, segment()) || !owner.is_alive() ||
        !owner.visible.read() || scroll_translating_ != nullptr || scroll_copies_.size() >= copy_limit) {
        return false;
    }
    if (!local_area.finite() || !whole_device_pixels(offset.x, scale_) ||
        !whole_device_pixels(offset.y, scale_) || offset == Point{}) {
        return false;
    }
    // Under a contain or cover the offset is not the pixels' (stage VA).
    if (local_frame_of(owner).scale != 1.0) {
        return false;
    }
    // Damage marked before the move lies where the pixels were: place it
    // now, so that the copy moves it with them.
    settle_dirty();
    // The visible part of the area: within the control, each ancestor's
    // child viewport and the client area.
    const ScaleFrame frame = local_frame_of(owner);
    const Rect area = Rect::intersection(local_area, owner.client_rectangle());
    Rect clip = Rect::intersection(frame_to_outer(frame, area), {0.0, 0.0, client_extent_.width(), client_extent_.height()});
    for (Control::Ptr ancestor = owner.parent(); ancestor; ancestor = (*ancestor).parent()) {
        if (!(*ancestor).is_alive() || !detail::ControlTreeAccess::indexed_by(*ancestor, segment()) || !(*ancestor).visible.read()) {
            return false;
        }
        clip = Rect::intersection(clip, absolute_child_viewport_of(*ancestor));
    }
    if (clip.empty() || !device_aligned_rect(clip, scale_) || std::abs(offset.x) >= clip.width ||
        std::abs(offset.y) >= clip.height) {
        return false;
    }
    // The owner's last paint must leave the area opaque, so that nothing
    // beneath it shows through the moved pixels.
    if (!opaque_fill_covers(owner, clip)) {
        return false;
    }
    // Its children are drawn over its paint and stay where they are: they
    // are repainted like overlays, where they are and where the copy moved
    // their pixels.
    scroll_overlay_crossings_.clear();
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(owner)) {
        collect_overlay_paint(child, clip, scroll_overlay_crossings_);
    }
    return accept_scroll_copy(owner, clip, offset, true, false);
}

bool SurfaceRoot::accept_scroll_copy(Control& source, Rect clip, Point offset, bool covered, bool translating) {
    const Control* node = &source;
    for (Control::Ptr parent = source.parent(); parent; parent = (*parent).parent()) {
        bool after = false;
        for (const Control::Ptr& sibling : detail::ControlTreeAccess::children_(*parent)) {
            if (sibling.get() == node) {
                after = true;
                continue;
            }
            if (!sibling || !(*sibling).is_alive() || !(*sibling).visible.read()) {
                continue;
            }
            if (!after && covered) {
                continue;
            }
            const Rect bounds = visual_bounds_of(*sibling, detail::ControlTreeAccess::effective_visual_outsets(*sibling));
            if (Rect::intersection(bounds, clip).empty()) {
                continue;
            }
            // A later sibling is repainted over the viewport like an overlay;
            // an earlier one beneath it would not move with the copy.
            if (!after) {
                return false;
            }
            scroll_overlay_crossings_.push_back(bounds);
        }
        if (!covered) {
            covered = opaque_fill_covers(*parent, clip);
            if (!covered && !keeps_pixels_on_resize(*parent)) {
                return false;
            }
        }
        node = parent.get();
    }
    // Other paint planes are composed before or after this one.
    // Overlays drawn into the viewport are repainted over it, where they
    // are and where the copy moves their pixels.
    if (other_plane_crosses(root_, source, clip, covered, scroll_overlay_crossings_)) {
        return false;
    }
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        if (overlay) {
            collect_overlay_paint((*overlay).overlay(), clip, scroll_overlay_crossings_);
        }
    }
    // Accepted. The damage already pending moves with the pixels; then the
    // band the copy exposed on each axis is damaged.
    for (DamageRegion& plane : plane_damage_) {
        if (plane.empty()) {
            continue;
        }
        plane = damage_after_scroll_copy(plane, clip, offset);
    }
    scroll_copies_.push_back(ScrollCopy{clip, offset});
    const DamageCauseScope cause(*this, InvalidationCause::scroll_copy, &source, "accept_scroll_copy");
    sync_invalidation_overlay();
    if (invalidation_overlay_ != nullptr || invalidation_traced()) {
        note_damage_cause(clip, true);
    }
    if (translating) {
        scroll_translating_ = &source;
        scroll_translation_ = offset;
    }
    const double band_x = offset.x < 0.0 ? clip.x + clip.width + offset.x : clip.x;
    const double band_y = offset.y < 0.0 ? clip.y + clip.height + offset.y : clip.y;
    if (offset.x != 0.0) {
        add_damage_all_planes(Rect{band_x, clip.y, std::abs(offset.x), clip.height});
    }
    if (offset.y != 0.0) {
        add_damage_all_planes(Rect{clip.x, band_y, clip.width, std::abs(offset.y)});
    }
    for (const Rect crossing : scroll_overlay_crossings_) {
        add_damage_all_planes(Rect::intersection(crossing, clip));
        const Rect moved{crossing.x + offset.x, crossing.y + offset.y, crossing.width, crossing.height};
        add_damage_all_planes(Rect::intersection(moved, clip));
    }
    scroll_overlay_crossings_.clear();
    touch_paint();
    return true;
}

bool SurfaceRoot::keeps_pixels_on_resize(const Control& control) const noexcept {
    if (control.paint_depends_on_size()) {
        return false;
    }
    if (!(detail::ControlTreeAccess::effective_visual_outsets(control) == Insets{})) {
        return false;
    }
    if (!(detail::ControlTreeAccess::root_last_painted_visual_outsets(control) == Insets{})) {
        return false;
    }
    if (!detail::ControlTreeAccess::owned_decorations_(control).empty()) {
        return false;
    }
    // A border around the box moves with its size, inside the box too.
    if (detail::ControlTreeAccess::active_border_(control)) {
        return false;
    }
    const bool surface_invariant = !detail::ControlTreeAccess::authored_surface_material_(control) ||
                                   surface_material_size_invariant(*detail::ControlTreeAccess::authored_surface_material_(control));
    return surface_invariant;
}

void SurfaceRoot::request_paint_wake() noexcept {
    present_wake_alone_ = false;
    if (paint_wake_.pending()) {
        ++frame_.paint_wakes_coalesced;
        return;
    }
    if (occluded_ || !paint_wake_.installed()) {
        return;
    }
    paint_wake_.arm();
    if (paint_wake_.call()) {
        ++frame_.paint_wakes_queued;
    } else {
        // Host wake seams are advisory and must never make a retained model
        // mutation fail. Clearing the coalescing bit permits a later mutation
        // or exposure transition to retry.
        paint_wake_.cancel();
    }
}

void SurfaceRoot::request_present_wake() noexcept {
    if (paint_wake_.pending()) {
        return;
    }
    request_paint_wake();
    present_wake_alone_ = paint_wake_.pending();
}

bool SurfaceRoot::present_wake_alone() const noexcept {
    const bool alone = present_wake_alone_ && !paint_pending();
    return alone;
}

void SurfaceRoot::request_schedule_wake() noexcept {
    if (frame_phases_.within(detail::FramePhase::frame_poll) || schedule_wake_.pending() ||
        !schedule_wake_.installed()) {
        return;
    }
    schedule_wake_.arm();
    if (!schedule_wake_.call()) {
        // Advisory, as the paint wake: a later request retries.
        schedule_wake_.cancel();
    }
}

void SurfaceRoot::acknowledge_paint_wake_if_damage_drained() noexcept {
    bool damage_remains = false;
    for (const DamageRegion& damage : plane_damage_) {
        if (!damage.empty()) {
            damage_remains = true;
            break;
        }
    }
    if (!damage_remains) {
        paint_wake_.acknowledge();
        painted_settling_revision_ = settling_revision_;
    }
}

void SurfaceRoot::touch_paint() noexcept {
    // A routine's touch while the engines describe is owed to the next
    // frame: the revision before the first such touch is the one this
    // frame renders.
    frame_.cycle.touch_paint(describing_now());
    if (ambient_wake_depth_ == 0U) {
        ++settling_revision_;
    }
    request_paint_wake();
}

PaintLeaseState SurfaceRoot::paint_lease_state() const noexcept {
    if (in_paint_pass()) {
        const PaintLeaseState rendering = frame_.cycle.dirty_after_render()
            ? PaintLeaseState::rendering_dirty
            : PaintLeaseState::rendering;
        return rendering;
    }
    // The routines run while the engines describe, inside the window's
    // paint frame (E-3): rendering, dirty once a routine has touched paint.
    if (describing_now()) {
        const PaintLeaseState describing = frame_.cycle.routine_touched()
            ? PaintLeaseState::rendering_dirty
            : PaintLeaseState::rendering;
        return describing;
    }
    const bool owed = paint_pending();
    if (owed && occluded_) {
        return PaintLeaseState::occluded_dirty;
    }
    if (owed) {
        return PaintLeaseState::dirty_queued;
    }
    // Nothing owed. A content revision past the rendered one changed nothing
    // a paint can reach (a control outside the client area), so it is not
    // queued; what remains is whether the last render has been presented.
    if (frame_.cycle.presented_revision() < frame_.cycle.rendered_revision()) {
        return PaintLeaseState::ready;
    }
    return PaintLeaseState::clean;
}

void SurfaceRoot::add_subtree_damage(const Control::Ptr& control) {
    // The subtree's damage is where it was painted: each reach is at least
    // the last painted one (own_effect_reach), so the theme's content effect
    // is not refreshed here. It is refreshed by the settle of the paint mark
    // that follows a move or a reframe (settle_touch, apply_subtree_dirty);
    // a subtree leaving the tree needs none. This damage may be added while
    // presenting (a control disposed from a host painter's callback), where
    // no control code may run (stage C, 2.3).
    const DamageCauseScope cause(*this, InvalidationCause::control, control.get(), "add_subtree_damage");
    const Rect covered = last_painted_bounds_of(*control);
    add_damage_all_planes(covered);
    const ScaleFrame placed = children_frame_at(*control, local_frame_of(*control));
    add_descendant_damage(*control, placed, covered, effect_reach_above(*control));
}

// Each descendant's paint bounds, placed through its parent's frame
// (`parent_frame`, the frame `parent`'s children are placed through); a
// rectangle inside `covered` (the subtree root's damage, already added)
// adds nothing to the damage's union, so only those leaving it are added.
// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 288 bytes per level
void SurfaceRoot::add_descendant_damage(const Control& parent, const ScaleFrame& parent_frame, Rect covered,
                                        double parent_reach) {
    for (const std::shared_ptr<gui_forms::Control>& child : detail::ControlTreeAccess::children_(parent)) {
        if (!child) {
            continue;
        }
        const Control& current = *child;
        const Rect placed = frame_to_outer(parent_frame, detail::ControlTreeAccess::arranged_bounds_(current));
        // Where it was painted, by its last paint's outsets: its current
        // look is not resolved here (last_painted_bounds_of).
        const Insets painted_outsets = outsets_at_scale(detail::ControlTreeAccess::root_last_painted_visual_outsets(current), parent_frame.scale);
        const Rect united = visual_bounds_at(placed, painted_outsets);
        // Spread by the effects above and at the child, as
        // paint_damage_bounds_of spreads a damage.
        const double reach = parent_reach + own_effect_reach(current) * std::max(parent_frame.scale, 1.0);
        Rect damage = united;
        if (reach > 0.0 && !united.empty()) {
            damage = Rect{united.x - reach, united.y - reach, united.width + 2.0 * reach,
                          united.height + 2.0 * reach};
        }
        if (!covered.contains(damage)) {
            add_damage_all_planes(damage);
        }
        const ScaleFrame placed_frame = local_frame_at(current, parent_frame);
        add_descendant_damage(current, children_frame_at(current, placed_frame), covered, reach);
    }
}

bool SurfaceRoot::settle_pending() const noexcept {
    const bool pending = segment_.any_pending() || !pending_local_damage_.empty();
    return pending;
}

void SurfaceRoot::settle_touch(Control& control, detail::tracker::PendingTouch owed) {
    // A state mark is decided now, once, from the control's final state
    // (stage C, 2.6). A paint mark pending, set or localized stands and the
    // state mark goes with it; else nothing, a presented variant, or a paint
    // mark made here.
    if (owed.states) {
        const detail::tracker::SpecifiedParts* const specification =
            detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
        const bool painted = has_dirty(owed.requested, Dirty::paint) ||
                             has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint) ||
                             (specification != nullptr && (*specification).localized_marked());
        if (!painted && !settle_states(control, detail::tracker::StateOnlyMark::none)) {
            const std::uint64_t marks_before = detail::ControlTreeAccess::paint_mark_count(control);
            detail::ControlTreeAccess::add_dirty(control, Dirty::paint);
            detail::ControlTreeAccess::root_subtree_dirty(control) |= Dirty::paint;
            owed.requested |= Dirty::paint;
            owed.damages_bounds = true;
            // This paint mark is the decision's: accounted for as asked
            // (settle_states), and no other.
            detail::tracker::SpecifiedParts* const remembering =
                detail::tracker::specified_parts_of(detail::ControlTreeAccess::record(control));
            if (remembering != nullptr) {
                (*remembering).account_state_paint_mark(marks_before,
                                                        detail::ControlTreeAccess::paint_mark_count(control));
            }
        }
    }
    // A style mark owes its layout decision (write, record, settle): the
    // write only recorded (Control::refresh_text_font). A primary font, or a
    // registered arrangement property, that resolves differently now is a
    // layout input and marks the control's layout here, before the
    // escalation reads the kinds (settle_style_layout).
    if (has_dirty(owed.requested, Dirty::style)) {
        settle_style_layout(control, owed);
    }
    // A container escalating some of the touch's kinds takes them as its
    // own subtree mark (decision 9); the control keeps its own flags, set
    // at the write, and the escalated walk covers its ancestors' flags.
    Dirty remaining = owed.requested;
    for (Control::Ptr ancestor = control.parent(); ancestor && remaining != Dirty::none;
         ancestor = (*ancestor).parent()) {
        const Dirty escalated = remaining & detail::ControlTreeAccess::type_constants(*ancestor).child_touch_escalation;
        if (escalated == Dirty::none) {
            continue;
        }
        settle_subtree(*ancestor, escalated);
        remaining = without_dirty(remaining, escalated);
    }
    if (remaining != owed.requested) {
        // Escalated paint is the container's whole damage.
        if (!has_dirty(remaining, Dirty::paint)) {
            owed.damages_bounds = false;
        }
        if (!has_dirty(remaining, Dirty::layout)) {
            owed.marks_layout_ancestors = false;
        }
        owed.requested = remaining;
    }
    // A paint mark the control keeps (an escalated one was sampled by its
    // container's subtree walk): the published states, before the damage
    // bounds below (stage B, 2.5). A state mark is sampled too where a paint
    // mark already standing won over it: a mark settled earlier in the frame
    // (a hit test's settle between a press and its release) left the paint
    // bit set with the states as they were then.
    if (has_dirty(owed.requested, Dirty::paint) || owed.states) {
        detail::ControlTreeAccess::sample_published_states(control);
    }
    // The geometry reports at every touch the control keeps (stage C, 2.2):
    // a mark of any kind may come with a change of them (a viewport's).
    sample_reports_and_view(control);
    // The frame's bits (E-1): a paint mark owes the description, a style
    // mark the resolution.
    if (has_dirty(owed.requested, Dirty::paint)) {
        note_describe_owed(control);
    }
    if (has_dirty(owed.requested, Dirty::style)) {
        note_resolve_owed(control);
    }
    // The order is mark_dirty's when it did this at the write.
    if (has_dirty(owed.requested, Dirty::layout)) {
        note_suspended_layout_request(control);
    }
    // An arrange alone keeps the control's size: the pass places it from
    // its slot (arrange_dirty_recursive) and no ancestor lays out again. A
    // measure may change its size, which its layout ancestors take.
    if (owed.marks_layout_ancestors && has_dirty(owed.requested, Dirty::measure)) {
        mark_layout_ancestors(control);
    }
    if (owed.requested != Dirty::none) {
        for (Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
            detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= owed.requested;
        }
    }
    if (owed.damages_bounds) {
        // Audit B5: as in mark_subtree's paint, no requested_bounds_
        // fallback. The theme's content effect first, as there.
        refresh_content_effect(control);
    }
    // In retained presenting a paint mark's region is collected when the
    // control is described (E-3, decision 6); the reference path keeps the
    // damage placed here.
    if (owed.damages_bounds && !detail::retained_presenting()) {
        const Rect bounds = paint_damage_bounds_of(control);
        const DamageCauseScope cause(*this, InvalidationCause::control, &control, "settle_touch");
        add_damage(bounds, detail::ControlTreeAccess::placed_plane(control));
        metrics_.record_requested_damage(bounds.area());
    }
}

void SurfaceRoot::settle_dirty() {
    // While presenting no control is sampled or written (stage C, 2.3): a
    // mark made then (a painter's callback during the replay) waits for the
    // next frame's settle.
    if (frame_phases_.within(detail::FramePhase::settling) || presenting_now() || !settle_pending()) {
        return;
    }
    const detail::FramePhaseScope settling(frame_phases_, detail::FramePhase::settling);
    // A host palette change recorded at the write takes force before any
    // part resolves.
    apply_host_high_contrast();
    // A hit slop setting recorded at its write takes force before the
    // arrange marks it made are applied.
    apply_hit_slop();
    // Each kind's touched indices, in index order; a control pending more
    // than one kind is settled at its first, and its later take_touch is
    // empty. A failure (a damage allocation) leaves the untaken touches
    // pending for the next settle.
    // Subtree marks first (study 3.5, step 1). A mark inside an enclosing
    // pending mark of the same kinds is dropped before any is applied, so
    // the outcome does not depend on index order; applying a mark forgets
    // the descendants' touches it covers, whose later take_touch is empty.
    // Each kind's indices are taken as one batch (audit H1's class): the
    // list has no iterators, and settling a control that attaches one (a
    // geometry report's handler) reserves only the list's incoming buffer
    // (attach_subtree), never the batch read here.
    settle_indices_.discard_pending();
    static_cast<void>(segment_.take(detail::tracker::DirtyKind::subtree, settle_indices_));
    const stxlib::View<std::uint32_t> subtree_marks = settle_indices_.take();
    for (std::size_t position = 0U; position < subtree_marks.count(); ++position) {
        const std::uint32_t index = subtree_marks[position];
        Control* const control = control_in(segment_.record_at_index(index));
        if (control == nullptr) {
            continue;
        }
        const detail::tracker::PendingTouch pending =
            segment_.pending_touch(detail::ControlTreeAccess::link_slot(*control));
        if (covered_by_pending_subtree(*control, pending.subtree)) {
            detail::tracker::PendingTouch reduced = segment_.take_touch(index);
            reduced.subtree = Dirty::none;
            segment_.touch(detail::ControlTreeAccess::link_slot(*control), Dirty::none, reduced);
        }
    }
    for (std::size_t position = 0U; position < subtree_marks.count(); ++position) {
        const std::uint32_t index = subtree_marks[position];
        Control* const control = control_in(segment_.record_at_index(index));
        if (control == nullptr) {
            continue;
        }
        detail::tracker::PendingTouch pending = segment_.take_touch(index);
        const Dirty kinds = pending.subtree;
        const detail::tracker::StateOnlyMark states_only = pending.subtree_states_only;
        pending.subtree = Dirty::none;
        pending.subtree_states_only = detail::tracker::StateOnlyMark::none;
        // The control's own touch stays for its kind's pass below.
        segment_.touch(detail::ControlTreeAccess::link_slot(*control), Dirty::none, pending);
        if (kinds != Dirty::none) {
            settle_subtree(*control, kinds, states_only);
        }
    }
    // Then each other kind's touched indices, in index order.
    for (std::size_t kind = 0U; kind < detail::tracker::dirty_kind_count; ++kind) {
        if (static_cast<detail::tracker::DirtyKind>(kind) == detail::tracker::DirtyKind::subtree) {
            continue;
        }
        settle_indices_.discard_pending();
        static_cast<void>(segment_.take(static_cast<detail::tracker::DirtyKind>(kind), settle_indices_));
        const stxlib::View<std::uint32_t> touched = settle_indices_.take();
        for (std::size_t position = 0U; position < touched.count(); ++position) {
            const std::uint32_t index = touched[position];
            const detail::tracker::PendingTouch owed = segment_.take_touch(index);
            Control* const control = control_in(segment_.record_at_index(index));
            if (control == nullptr) {
                continue;
            }
            settle_touch(*control, owed);
        }
    }
    // Localized damage after the controls' own, in mark order. A slot
    // released since its mark has nothing to place (a detach settles first,
    // so this is a slot released by a failed attach).
    // Drained in rounds until empty (audit H1): placing damage on the
    // backplane plane presents its readers again (damage_backplane_readers
    // -> mark_present_again), which lists their regions for the next round
    // of this drain, never under the entry being placed. A reader never
    // paints in the backplane plane (theme_engine: samples_backplane), so
    // its own region damages no reader and the rounds end. An entry is
    // popped once placed: a placement that throws leaves it, and the rest,
    // for the next settle.
    while (const PendingLocalDamage* const next = pending_local_damage_.front()) {
        const PendingLocalDamage pending = *next;
        const Control* const control = control_in(segment_.record_at(pending.slot));
        if (control == nullptr) {
            pending_local_damage_.pop_front(next);
            continue;
        }
        const ScaleFrame frame = local_frame_of(*control);
        const Rect placed = frame_to_outer(frame, pending.local_damage);
        // Spread by the content effects above it, as paint_damage_bounds_of.
        const double reach = effect_reach_above(*control) * std::max(frame.scale, 1.0);
        const Rect window_damage{placed.x - reach, placed.y - reach, placed.width + 2.0 * reach,
                                 placed.height + 2.0 * reach};
        const DamageCauseScope cause(*this, InvalidationCause::control, control, "settle_dirty");
        add_damage(window_damage, detail::ControlTreeAccess::placed_plane(*control));
        metrics_.record_requested_damage(window_damage.area());
        pending_local_damage_.pop_front(next);
    }
}

MetricsSnapshot SurfaceRoot::metrics_snapshot() {
    settle_dirty();
    const MetricsSnapshot snapshot = metrics_.snapshot();
    return snapshot;
}

void SurfaceRoot::reset_activity_metrics() {
    settle_dirty();
    metrics_.reset_activity();
}

void SurfaceRoot::settle_for_read(const detail::ReadSettle kind) {
    switch (kind) {
    case detail::ReadSettle::marks:
        // Off the root's thread a mark read changes nothing: the getter
        // returns the stored value, and the read is counted.
        if (!check_access()) {
            metrics_.record_wrong_thread_rejection();
            return;
        }
        settle_dirty();
        return;
    case detail::ReadSettle::geometry:
        ensure_layout(true);
        return;
    case detail::ReadSettle::layout_now:
        ensure_layout(false);
        return;
    }
    // An unnamed kind: the strongest read, the barrier.
    ensure_layout(true);
}

void SurfaceRoot::ensure_layout(bool read_barrier) {
    require_root_thread("layout");
    // No layout while presenting (stage C, 2.3): committed geometry, as
    // inside an update scope; a read that would have flushed is counted.
    // Nor while the engines describe (E-3): a routine's read barrier
    // returns committed geometry.
    if (presenting_now() || describing_now()) {
        if (layout_dirty_) {
            ++frame_.layout_reads_while_presenting;
        }
        return;
    }
    // Presentation written since the last composition is composed first,
    // once (pure: a geometry read lays out here, so no consequence runs;
    // the frame's settle runs those).
    if (presentation_owed_ && !laying_out()) {
        compose_owed_presentation();
    }
    settle_dirty();
    if (scale_settle_owed_ && !laying_out()) {
        // A window closed by an on_scale_settled override touches nothing
        // of itself afterwards.
        if (!settle_scale_change()) {
            return;
        }
        settle_dirty();
    }
    // The focus successor (item 14): after the removal's bookkeeping, before
    // layout; its handlers may change the tree, which settles again. Not
    // inside a semantic snapshot's own settle, where a handler could not
    // read semantics: the next settle moves focus.
    if (focus_succession_.has_value() && !laying_out() && !frame_phases_.within(detail::FramePhase::semantic_snapshot)) {
        if (!settle_focus_succession()) {
            return;
        }
        settle_dirty();
    }
    if (!(*root_).is_alive()) {
        layout_dirty_ = false;
        hit_test_dirty_ = false;
        return;
    }
    if (!layout_dirty_) {
        gather_content_regions();
        return;
    }
    if (read_barrier && update_depth_ > 0) {
        return;
    }
    if (laying_out()) {
        second_layout_pass_requested_ = true;
        return;
    }

    if (!has_any_runnable_layout_dirty()) {
        gather_content_regions();
        return;
    }

    metrics_.record_flush(read_barrier);
    ShadowFrameCall shadow_frame(ShadowFrameKind::layout_pass, (*root_).stable_id().value(), std::string_view{},
                                 layout_pass_sequence_ + 1U);
    flush_layout_in_frame();
    shadow_frame.returned();
}

// The settle's scale step. The owed flag is cleared first, so a scale
// change made by a callback owes a new step at the next settle. Each
// control's on_scale_settled is application code, run through the call-out
// primitive: the walk holds each control while it is called, stops at once
// when the window did not survive, and reads the child list live
// (child_count after each call), so a control that rebuilds its children
// here has the new ones called in the same step; a disposed control is
// skipped. Iterative: a work list in place of recursion.
bool SurfaceRoot::settle_scale_change() {
    scale_settle_owed_ = false;
    const double scale = scale_;
    const detail::CallOutCaller caller = call_out_caller();
    ControlList pending = overlay_roots_now();
    if (root_) {
        pending.push_back(root_);
    }
    while (!pending.empty()) {
        const Control::Ptr control = std::move(pending.back());
        pending.pop_back();
        if (!(*control).is_alive()) {
            continue;
        }
        bool survived = false;
        try {
            survived = detail::call_out_to(caller, &detail::ControlTreeAccess::on_scale_settled, *control, scale);
        } catch (...) {
            // A refused step (an override that ran out of memory rebuilding
            // for the new scale) is owed again: the window manager's retry
            // settles it whole, where before the step was lost and the
            // controls it had not reached kept the old scale's resources.
            scale_settle_owed_ = true;
            throw;
        }
        if (!survived) {
            return false;
        }
        if (!(*control).is_alive()) {
            continue;
        }
        // Children pushed last first, so the first child is called next.
        const std::size_t count = (*control).child_count();
        for (std::size_t index = count; index > 0U; --index) {
            Control::Ptr child = (*control).child_at(index - 1U);
            if (child) {
                pending.push_back(std::move(child));
            }
        }
    }
    // The physical lengths' logical size moved with the scale (gui-study
    // item 25): the controls whose last layout read one lay out again, and
    // only they, before this settle's layout pass.
    for (const Control::Ptr& overlay_root : overlay_roots_now()) {
        if ((*overlay_root).is_alive()) {
            mark_device_pixel_users(*overlay_root);
        }
    }
    if (root_ && (*root_).is_alive()) {
        mark_device_pixel_users(*root_);
    }
    return true;
}

SurfaceRoot::ControlList SurfaceRoot::overlay_roots_now() const {
    ControlList roots{};
    roots.reserve(overlays_.size());
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (Control::Ptr overlay_root = (*overlay).overlay()) {
            roots.push_back(std::move(overlay_root));
        }
    }
    return roots;
}

// The layout flush itself, inside ensure_layout's frame.
void SurfaceRoot::flush_layout_in_frame() {
    detail::FramePhaseScope laying(frame_phases_, detail::FramePhase::laying_out);
    scroll_translating_ = nullptr;
    // A new check: each owner is checked once in this flush.
    segment_.clear_marks(detail::tracker::SlotMark::viewport_check_queued);
    viewport_checks_.clear();
    self_dirtied_arranges_.clear();
    try {
        std::uint32_t pass = 0;
        do {
            ++layout_pass_sequence_;
            second_layout_pass_requested_ = false;
            std::uint64_t measure_visited = 0;
            std::uint64_t measured = 0;
            // The root in its slot (B.2a), or at its design size there when
            // it contains (stage VA); overlays keep the whole client.
            const Rect slot = root_layout_rectangle();
            const Size slot_size{slot.width, slot.height};
            measure_dirty_recursive(root_, slot_size, measure_visited, measured);
            // The overlay roots as they stand before the layout callbacks
            // run, held (audit M3): a callback that opens or closes an
            // overlay changes overlays_, never this walk. One opened meanwhile
            // is laid out by the next pass, which its attach requests.
            ControlList overlay_roots = overlay_roots_now();
            for (const Control::Ptr& overlay_root : overlay_roots) {
                measure_dirty_recursive(overlay_root, client_extent_.size(), measure_visited, measured);
            }
            metrics_.record_measure(measure_visited, measured);

            std::uint64_t arrange_visited = 0;
            std::uint64_t arranged = 0;
            arrange_dirty_recursive(root_, slot, arrange_visited, arranged);
            // A tooltip below a control follows it before the overlays are
            // arranged.
            if (tool_tips_) {
                (*tool_tips_).root_arranged();
            }
            overlay_roots = overlay_roots_now();
            for (const Control::Ptr& overlay_root : overlay_roots) {
                arrange_dirty_recursive(overlay_root, detail::ControlTreeAccess::requested_bounds_(*overlay_root),
                                        arrange_visited, arranged);
            }
            metrics_.record_arrange(arrange_visited, arranged);

            // The arrange descent summarised the flags it changed; the
            // listed layout requests commit (audit N85).
            commit_layout_requests();
            ++pass;
        } while (has_any_runnable_layout_dirty() &&
                 pass < maximum_layout_passes);
        ++layout_pass_sequence_;
        // A copy owed by a scroller the passes did not reach (detached, or
        // hidden since its scroll) is not made: it repaints when shown.
        owed_scroll_copies_.clear();
        // Every pass of this flush has placed what it will: the owners it
        // arranged are checked against their viewports (stage VA).
        check_viewports();

        if (has_any_runnable_layout_dirty()) {
            metrics_.record_pass_limit_hit();
            // The passes did not converge: the controls still dirty are
            // named once and their requests dropped, so the window keeps
            // the layout it reached rather than flushing again at every
            // frame and every geometry read (layout liveness).
            drop_unconverged_layout(root_);
            for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
                if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                    drop_unconverged_layout(overlay_root);
                }
            }
        }
        const bool overlay_layout_dirty = has_popup_layout_dirty();
        layout_dirty_ = has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*root_), Dirty::layout) ||
                        overlay_layout_dirty;
        hit_test_dirty_ = layout_dirty_;
        laying.end();
        // A flush may have moved a control whose outsets follow the window.
        refresh_window_following_outsets(false);
    } catch (...) {
        // A user layout callback may fail. Preserve dirty state for an
        // explicit later retry and always release the re-entry guard.
        static_cast<void>(recompute_subtree_dirty(root_));
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                static_cast<void>(recompute_subtree_dirty(overlay_root));
            }
        }
        layout_dirty_ = has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*root_), Dirty::layout) ||
                        has_popup_layout_dirty();
        hit_test_dirty_ = layout_dirty_;
        second_layout_pass_requested_ = false;
        layout_measuring_ = nullptr;
        arranging_dirtied_itself_ = false;
        laying.end();
        throw;
    }
    // The region gathers, after layout: damage needs final geometry.
    gather_content_regions();
}

std::vector<Control::Ptr> SurfaceRoot::route_to(const Control::Ptr& target) const {
    std::vector<Control::Ptr> route;
    for (Control::Ptr current = target; current; current = (*current).parent()) {
        route.push_back(current);
    }
    std::reverse(route.begin(), route.end());
    return route;
}

bool SurfaceRoot::overlay_hit(const Control& control, const ScaleFrame& local_frame, const Point window_position) const {
    std::array<Rect, maximum_overlay_hit_rectangles> rectangles{};
    const std::size_t count =
        std::min(detail::ControlTreeAccess::overlay_hit_rectangles(control, rectangles), rectangles.size());
    if (count == 0U) {
        return false;
    }
    const Point local = frame_to_inner(local_frame, window_position);
    for (std::size_t index = 0U; index < count; ++index) {
        if (rectangles[index].contains(local)) {
            return true;
        }
    }
    return false;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 224 bytes per level
Control::Ptr SurfaceRoot::hit_test_recursive(const Control::Ptr& control, const ScaleFrame& parent_frame,
                                        Point window_position) const {
    if (!eligible(control) || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
        return {};
    }
    Control* const retained_parent = detail::ControlTreeAccess::parent_(*control).lock().get();
    const Rect bounds = placed_bounds(*control, parent_frame);
    if (!bounds.contains(window_position)) {
        return {};
    }
    const Rect local_child_viewport = detail::ControlTreeAccess::child_viewport_rectangle(*control);
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
        return {};
    }
    const ScaleFrame local_frame = local_frame_at(*control, parent_frame);
    // Its overlay lies above its children and takes the pointer first
    // (Control::overlay_hit_rectangles).
    if (!(*control).hit_test_transparent.read() && overlay_hit(*control, local_frame, window_position)) {
        return control;
    }
    const Rect child_viewport = frame_to_outer(local_frame, local_child_viewport);
    if (child_viewport.contains(window_position)) {
        // Front to back over the live list (audit N84): a hit test runs no
        // callback that changes the tree, so it is not copied; the bound is
        // read again each step all the same.
        const ScaleFrame origin = children_frame_at(*control, local_frame);
        for (std::size_t position = detail::ControlTreeAccess::children_(*control).size(); position > 0U; --position) {
            if (position > detail::ControlTreeAccess::children_(*control).size()) {
                continue;
            }
            const Control::Ptr child = detail::ControlTreeAccess::children_(*control)[position - 1U];
            if (!child || !(*child).is_alive() ||
                detail::ControlTreeAccess::parent_link_(*child) != control.get() ||
                !detail::ControlTreeAccess::indexed_by(*child, segment())) {
                continue;
            }
            if (Control::Ptr target = hit_test_recursive(child, origin, window_position)) {
                if (!(*target).is_alive() || !detail::ControlTreeAccess::indexed_by(*target, segment())) {
                    continue;
                }
                return target;
            }
        }
    }
    // Back through the frame: the control tests its own, unscaled
    // coordinates.
    const Point local = frame_to_inner(local_frame, window_position);
    const bool hit = !(*control).hit_test_transparent.read() &&
                     (*control).hit_test_local(local);
    return hit && eligible(control) && detail::ControlTreeAccess::indexed_by(*control, segment()) &&
            detail::ControlTreeAccess::parent_(*control).lock().get() == retained_parent
        ? control : Control::Ptr{};
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 256 bytes per level
void SurfaceRoot::collect_touch_targets(const Control::Ptr& control, const ScaleFrame& parent_frame, Rect shown) {
    if (!eligible(control) || touch_index_.targets.size() >= maximum_hit_targets) {
        return;
    }
    const Rect bounds = placed_bounds(*control, parent_frame);
    const Rect seen = Rect::intersection(bounds, shown);
    const ScaleFrame local_frame = local_frame_at(*control, parent_frame);
    const Rect child_viewport =
        frame_to_outer(local_frame, detail::ControlTreeAccess::child_viewport_rectangle(*control));
    const Rect inner = Rect::intersection(child_viewport, seen);
    // Its overlay lies over its children: before them, each rectangle of it
    // a target of this control (Control::overlay_hit_rectangles).
    if (!seen.empty() && !(*control).hit_test_transparent.read()) {
        std::array<Rect, maximum_overlay_hit_rectangles> rectangles{};
        const std::size_t count = std::min(detail::ControlTreeAccess::overlay_hit_rectangles(*control, rectangles),
                                           rectangles.size());
        for (std::size_t index = 0U; index < count && touch_index_.targets.size() < maximum_hit_targets; ++index) {
            const Rect over = Rect::intersection(frame_to_outer(local_frame, rectangles[index]), seen);
            if (over.empty()) {
                continue;
            }
            HitTarget target{};
            target.bounds = over;
            touch_index_.targets.push_back(target);
            touch_index_.controls.push_back(control);
        }
    }
    // Children lie over their parent: front to back, before it.
    if (!inner.empty()) {
        const ScaleFrame origin = children_frame_at(*control, local_frame);
        for (std::size_t position = detail::ControlTreeAccess::children_(*control).size(); position > 0U; --position) {
            if (position > detail::ControlTreeAccess::children_(*control).size()) {
                continue;
            }
            // index: position is 1 to the children's count (checked above).
            const Control::Ptr child = detail::ControlTreeAccess::children_(*control)[position - 1U];
            if (!child || detail::ControlTreeAccess::parent_link_(*child) != control.get()) {
                continue;
            }
            collect_touch_targets(child, origin, inner);
        }
    }
    if (seen.empty() || (*control).hit_test_transparent.read() || touch_index_.targets.size() >= maximum_hit_targets) {
        return;
    }
    // Held: a const query the window makes of this control, which it holds.
    if (!detail::call_out_held_to(&Control::takes_touch_press, *control)) {
        return;
    }
    // The owned padding follows the visible box (owned_hit_padding, read
    // by the selection), in window units.
    HitTarget target{};
    target.bounds = seen;
    touch_index_.targets.push_back(target);
    touch_index_.controls.push_back(control);
}

void SurfaceRoot::lay_out_touch_index() {
    const bool current = touch_index_.built && touch_index_.semantic_generation == semantic_generation_ &&
                         touch_index_.layout_pass == layout_pass_sequence_ &&
                         touch_index_.mutation == mutation_sequence_ && !layout_dirty_;
    if (current) {
        return;
    }
    touch_index_.targets.clear();
    touch_index_.controls.clear();
    const Rect everywhere{-1.0e9, -1.0e9, 2.0e9, 2.0e9};
    // Overlays lie over the root, the last attached topmost.
    for (std::size_t position = overlays_.size(); position > 0U; --position) {
        // index: position runs from overlays_.size() down to 1.
        const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay = overlays_[position - 1U];
        const Control::Ptr overlay_root = overlay ? (*overlay).overlay() : Control::Ptr{};
        if (overlay_root && (*overlay_root).is_alive() && detail::ControlTreeAccess::indexed_by(*overlay_root, segment())) {
            collect_touch_targets(overlay_root, parent_frame_of(*overlay_root), everywhere);
        }
    }
    if (root_) {
        collect_touch_targets(root_, parent_frame_of(*root_), everywhere);
    }
    touch_index_.regions.resize(touch_index_.targets.size());
    static_cast<void>(assign_hit_padding(touch_index_.targets, touch_index_.regions));
    touch_index_.semantic_generation = semantic_generation_;
    touch_index_.layout_pass = layout_pass_sequence_;
    touch_index_.mutation = mutation_sequence_;
    touch_index_.built = true;
}

Control::Ptr SurfaceRoot::touch_hit_test(Point position) {
    const Control::Ptr direct = hit_test(position);
    if (band_contains(position)) {
        return direct;
    }
    // On an overlay that takes the pointer (Control::overlay_hit_rectangles)
    // the touch is its control's, as a pointer is.
    if (direct && overlay_hit(*direct, local_frame_of(*direct), position)) {
        return direct;
    }
    lay_out_touch_index();
    const stxlib::Optional<std::size_t> selected =
        select_touch_target(touch_index_.targets, touch_index_.regions, position, touch_scorer);
    const std::size_t* const index = selected.value();
    if (index == nullptr) {
        return direct;
    }
    const Control::Ptr chosen = touch_index_.controls[*index].lock();
    if (!eligible(chosen)) {
        return direct;
    }
    // On a touch target (or inside one: a button's label), the law decides
    // among the candidates, a neighbour's padding over this box included.
    // On a control that is no touch target, the padding reaches only over
    // what holds the chosen target (its parent, a container around it),
    // never over a control drawn across it that is no part of it.
    bool on_target = false;
    for (const Control* current = direct.get(); current != nullptr && !on_target;
         current = detail::ControlTreeAccess::parent_link_(*current)) {
        // Held: a const query the window makes of a control it holds.
        on_target = detail::call_out_held_to(&Control::takes_touch_press, *current);
    }
    if (direct && !on_target && !contains_control(direct, chosen)) {
        return direct;
    }
    return chosen;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 208 bytes per level
void SurfaceRoot::measure_dirty_recursive(const Control::Ptr& control,
                                     Size available,
                                     std::uint64_t& visited_nodes,
                                     std::uint64_t& callbacks) {
    if (!control || detail::ControlTreeAccess::root_layout_suspend_depth(*control) != 0U ||
        !has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*control), Dirty::measure)) {
        return;
    }
    ++visited_nodes;
    if (!(*control).is_alive() || !(*control).visible.read() ||
        detail::ControlTreeAccess::granted_layout_collapsed(*control)) {
        clear_layout_dirty_subtree(control);
        return;
    }

    const Size child_available{
        detail::ControlTreeAccess::requested_bounds_(*control).width > 0.0 ? detail::ControlTreeAccess::requested_bounds_(*control).width
                                               : available.width,
        detail::ControlTreeAccess::requested_bounds_(*control).height > 0.0 ? detail::ControlTreeAccess::requested_bounds_(*control).height
                                                : available.height};
    std::uint64_t revision = detail::ControlTreeAccess::children_revision_(*control);
    const std::uint64_t walk_start = revision;
    for (std::size_t position = 0U; position < detail::ControlTreeAccess::children_(*control).size();) {
        const Control::Ptr child = detail::ControlTreeAccess::children_(*control)[position];
        if (child && (*child).is_alive() && detail::ControlTreeAccess::parent_link_(*child) == control.get() &&
            detail::ControlTreeAccess::indexed_by(*child, segment()) && detail::ControlTreeAccess::added_at_revision_(*child) <= walk_start) {
            measure_dirty_recursive(child, child_available, visited_nodes, callbacks);
        }
        position = next_child_position(*control, child.get(), position, revision);
    }
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
        return;
    }
    if (has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::measure)) {
        detail::ControlTreeAccess::clear_dirty(*control, Dirty::measure);
        // A parent that asks its children its own questions while arranging
        // measures this control there; the dirtiness already emptied its
        // cache, so nothing stale is answered.
        const Control::Ptr parent = detail::ControlTreeAccess::parent_(*control).lock();
        if (parent && detail::ControlTreeAccess::type_constants(*parent).measures_children_in_arrange) {
            return;
        }
        try {
            // Kept in the control's measure cache, so its parent's arrange
            // asking the same question is answered without a callback. A
            // client size of infinity is admitted by resize but is no
            // layout constraint; it is measured uncached, as before.
            const LayoutConstraint constraint = layout_constraint_at_most(available);
            layout_measuring_ = control.get();
            if (valid_layout_constraint(constraint)) {
                static_cast<void>((*control).measure_for_layout(constraint));
            } else {
                // Held: the layout pass holds this window (window.destroyed_in_layout)
                // and `control` by value.
                static_cast<void>(detail::call_out_held_to(&Control::measure, *control, available));
            }
            layout_measuring_ = nullptr;
        } catch (...) {
            layout_measuring_ = nullptr;
            detail::ControlTreeAccess::add_dirty(*control, Dirty::measure | Dirty::arrange);
            detail::ControlTreeAccess::root_subtree_dirty(*control) |= Dirty::measure | Dirty::arrange;
            throw;
        }
        ++callbacks;
        if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
            return;
        }
        const Rect measured_at = detail::ControlTreeAccess::arranged_bounds_(*control);
        note_layout_run(*control, LayoutAuditKind::measure, Size{measured_at.width, measured_at.height});
    }
}

namespace {

// Whether `after` is `before` moved by `offset`, within rounding.
bool translated_by(Rect before, Rect after, Point offset) noexcept {
    constexpr double tolerance = 1.0e-6;
    return std::abs(after.x - (before.x + offset.x)) <= tolerance &&
           std::abs(after.y - (before.y + offset.y)) <= tolerance &&
           std::abs(after.width - before.width) <= tolerance &&
           std::abs(after.height - before.height) <= tolerance;
}

// The axes along which an arranged extent changed.
ResizeAxes resized_axes(Rect before, Rect after) noexcept {
    ResizeAxes changed = ResizeAxes::none;
    if (before.width != after.width) {
        changed |= ResizeAxes::horizontal;
    }
    if (before.height != after.height) {
        changed |= ResizeAxes::vertical;
    }
    return changed;
}

} // namespace

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 304 bytes per level
void SurfaceRoot::arrange_dirty_recursive(const Control::Ptr& control,
                                     Rect final_bounds,
                                     std::uint64_t& visited_nodes,
                                     std::uint64_t& callbacks) {
    if (!control || detail::ControlTreeAccess::root_layout_suspend_depth(*control) != 0U ||
        !has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*control), Dirty::arrange)) {
        return;
    }
    ++visited_nodes;
    if (!(*control).is_alive() || !(*control).visible.read() ||
        detail::ControlTreeAccess::granted_layout_collapsed(*control)) {
        clear_layout_dirty_subtree(control);
        // A hidden or collapsed owner's overflow records end (stage VA).
        if ((*control).is_alive()) {
            queue_viewport_check(*control);
        }
        return;
    }

    // The control's layout runs only when its inputs changed: its own
    // layout marks (a property, its content, its fonts and text metrics, a
    // descendant's measure) or the size of its slot. A slot moved at the
    // same size (mark_child_layout_slot) is a placement: the control's
    // origin follows the slot and its arrange is not called, so scrolling
    // and a sibling's shift never re-run a control's layout.
    const bool arrange_owed = has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::arrange);
    const Rect placed_from = detail::ControlTreeAccess::arranged_bounds_(*control);
    const bool place_owed = !arrange_owed && detail::ControlTreeAccess::granted_layout_slot(*control).present() &&
                            moved_at_same_size(placed_from, final_bounds);
    if (arrange_owed || place_owed) {
        const Rect old_bounds = visual_bounds_of(
            *control, detail::ControlTreeAccess::root_last_painted_visual_outsets(*control));
        const Rect old_arranged = detail::ControlTreeAccess::arranged_bounds_(*control);
        detail::ControlTreeAccess::clear_dirty(*control, Dirty::hit_test);
        if (place_owed) {
            Rect& arranged = detail::ControlTreeAccess::arranged_bounds_(*control);
            arranged.x = final_bounds.x;
            arranged.y = final_bounds.y;
            metrics_.record_layout_placement();
        }
        if (arrange_owed) {
        detail::ControlTreeAccess::clear_dirty(*control, Dirty::arrange);
        detail::ControlTreeAccess::note_arrange_called(*control);
        const Size arranged_from{old_arranged.width, old_arranged.height};
        {
            // While the control arranges, arranging any other control of
            // this window is refused: the descent below places each child
            // from its published slot, and would undo it.
            const ArrangingMark arranging{layout_arranging_, layout_arranging_};
            layout_arranging_ = control.get();
            arranging_dirtied_itself_ = false;
            try {
                // Held: the layout pass holds this window (window.destroyed_in_layout)
                // and `control` by value.
                detail::call_out_held_to(&Control::arrange, *control, final_bounds);
            } catch (...) {
                detail::ControlTreeAccess::root_dirty(*control) |= Dirty::arrange | Dirty::hit_test;
                detail::ControlTreeAccess::root_subtree_dirty(*control) |= Dirty::arrange | Dirty::hit_test;
                throw;
            }
            ++callbacks;
            if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
                if (scroll_translating_ == control.get()) {
                        scroll_translating_ = nullptr;
                    }
                    return;
            }
            if (!detail::call_out_to(call_out_caller(), &detail::ControlTreeAccess::on_layout, *control)) {
                    return;
                }
                if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
                if (scroll_translating_ == control.get()) {
                        scroll_translating_ = nullptr;
                    }
                    return;
            }
        }
        // A control that asked for its own layout again from this arrange
        // is arranged again once; asking again in the same bounds is a
        // loop, which ends here, keeping the geometry this arrange left.
        if (arranging_dirtied_itself_ && has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::layout)) {
            arranging_dirtied_itself_ = false;
            if (repeats_self_dirtied_arrange(*control, final_bounds)) {
                report_layout_liveness(*control, LayoutDiagnosticCode::layout_loop);
                detail::ControlTreeAccess::clear_dirty(*control, Dirty::layout);
            }
        }
        note_layout_run(*control, LayoutAuditKind::arrange, arranged_from);
        }
        // The visible-area check after the passes (stage VA): this control
        // as a viewport owner, and its parent, whose child it placed.
        queue_viewport_check(*control);
        if (const Control::Ptr placing_parent = detail::ControlTreeAccess::parent_(*control).lock()) {
            queue_viewport_check(*placing_parent);
        }
        // The resize registration (reduced M0.4): asked again whenever the
        // size changes, which costs one pass over the children that arrange
        // has just made, so no write has to keep it current. The first
        // arrange from no extent is not counted as a resize.
        const ResizeAxes resized = resized_axes(old_arranged, detail::ControlTreeAccess::arranged_bounds_(*control));
        ResizeAxes relaid = ResizeAxes::none;
        if (resized != ResizeAxes::none) {
            const ResizeAxes response = (*control).layout_resize_response();
            segment_.set_resize_response(detail::ControlTreeAccess::link_slot(*control), response);
            relaid = response & resized;
            const bool was_arranged = old_arranged.width > 0.0 || old_arranged.height > 0.0;
            if (relaid != ResizeAxes::none && was_arranged) {
                metrics_.record_resize_relayout();
            }
        }
        // The containers below whose absolutely positioned children were
        // placed against this control's box arrange in this same descent.
        if (!containing_block_watches_.empty() && detail::ControlTreeAccess::arranged_bounds_(*control) != old_arranged) {
            mark_containing_block_dependents(*control);
        }
        // The geometry reports as the arrange left them (stage C, 2.2): a
        // size change carries no paint mark, and the type's arrange may
        // have changed its viewport (which moves its subtree's draw
        // entries: sample_reports_and_view).
        sample_reports_and_view(*control);
        // A new committed size owes the description (E-1, decision 2); a
        // move alone does not (it is described in its own coordinates).
        const Rect new_arranged = detail::ControlTreeAccess::arranged_bounds_(*control);
        if (new_arranged.width != old_arranged.width || new_arranged.height != old_arranged.height) {
            note_describe_owed(*control);
        }
        // A control placed anew moves its subtree's entries (D-2).
        if (!(new_arranged == old_arranged)) {
            mark_draw_geometry_stale(*control);
        }
        const Rect new_bounds = visual_bounds_of(
            *control, detail::ControlTreeAccess::effective_visual_outsets(*control));
        // A scrolling child moved by its scroller's recorded copy keeps
        // its pixels in the copy (request_scroll_copy).
        const Control::Ptr arranged_parent = detail::ControlTreeAccess::parent_(*control).lock();
        const bool copied = scroll_translating_ != nullptr && arranged_parent.get() == scroll_translating_ &&
            translated_by(old_bounds, new_bounds, scroll_translation_);
        if (old_bounds != new_bounds) {
            if (!copied) {
                const bool escalate = !keeps_pixels_on_resize(*control);
                damage_resized(*control, old_bounds, new_bounds, escalate, relaid);
                touch_paint();
            }
            detail::ControlTreeAccess::publish_change(*control, detail::ControlTreeAccess::arranged_bounds_changed_(*control),
                                    new_bounds);
        }
    }
    // A scroll's owed copy, before the children it moved are placed (their
    // pixels are then in the copy).
    take_owed_scroll_copy(*control, arrange_owed);
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
        return;
    }
    std::uint64_t revision = detail::ControlTreeAccess::children_revision_(*control);
    const std::uint64_t walk_start = revision;
    for (std::size_t position = 0U; position < detail::ControlTreeAccess::children_(*control).size();) {
        const Control::Ptr child = detail::ControlTreeAccess::children_(*control)[position];
        if (child && (*child).is_alive() && detail::ControlTreeAccess::parent_link_(*child) == control.get() &&
            detail::ControlTreeAccess::indexed_by(*child, segment()) && detail::ControlTreeAccess::added_at_revision_(*child) <= walk_start) {
            arrange_dirty_recursive(
                child, detail::ControlTreeAccess::granted_layout_slot(*child).value_or(detail::ControlTreeAccess::requested_bounds_(*child)),
                visited_nodes, callbacks);
        }
        position = next_child_position(*control, child.get(), position, revision);
    }
    // A recorded scroll copy's children are arranged.
    if (scroll_translating_ == control.get()) {
        scroll_translating_ = nullptr;
    }
    // The subtree flags summarised on the way back up (audit N85): a
    // control the descent did not reach kept its flags, so a pass needs no
    // walk of the whole tree afterwards. Measure reaches only controls the
    // arrange descent reaches too (a measure mark carries arrange).
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
        return;
    }
    Dirty summary = detail::ControlTreeAccess::root_dirty(*control);
    for (const std::shared_ptr<gui_forms::Control>& child : detail::ControlTreeAccess::children_(*control)) {
        if (child) {
            summary |= detail::ControlTreeAccess::root_subtree_dirty(*child);
        }
    }
    detail::ControlTreeAccess::root_subtree_dirty(*control) = summary;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 48 bytes per level
bool SurfaceRoot::has_runnable_layout_dirty(
    const Control::Ptr& control) const noexcept {
    if (!control || detail::ControlTreeAccess::root_layout_suspend_depth(*control) != 0U ||
        !has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*control), Dirty::layout)) {
        return false;
    }
    if (has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::layout)) {
        return true;
    }
    // A slot moved at the same size carries no layout mark of its own
    // (mark_child_layout_slot), yet the pass owes its placement
    // (arrange_dirty_recursive's place_owed): it is runnable too.
    const stxlib::Optional<Rect>& slot = detail::ControlTreeAccess::granted_layout_slot(*control);
    if (slot.present()) {
        const Rect placed = detail::ControlTreeAccess::arranged_bounds_(*control);
        if (moved_at_same_size(placed, *slot.value())) {
            return true;
        }
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        if (has_runnable_layout_dirty(child)) {
            return true;
        }
    }
    return false;
}

bool SurfaceRoot::has_any_runnable_layout_dirty() const noexcept {
    if (has_runnable_layout_dirty(root_)) {
        return true;
    }
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        if (has_runnable_layout_dirty((*overlay).overlay())) {
            return true;
        }
    }
    return false;
}

bool SurfaceRoot::has_popup_layout_dirty() const noexcept {
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = (*overlay).overlay();
        if (overlay_root && has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*overlay_root), Dirty::layout)) {
            return true;
        }
    }
    return false;
}

void SurfaceRoot::mark_layout_ancestors(Control& control) noexcept {
    Control::Ptr ancestor = control.parent();
    while (ancestor) {
        Control::Ptr placing_parent = (*ancestor).parent();
        // A control laid out as contents has no box: its children are its
        // parent's items, so their measure marks pass on to the parent
        // (layout study, stage B).
        const bool size_can_change =
            (*ancestor).laid_out_as_contents() ||
            detail::ControlTreeAccess::type_constants(*ancestor).size_depends_on_content ||
            (placing_parent && detail::ControlTreeAccess::type_constants(*placing_parent).sizes_children_from_content);
        if (!size_can_change) {
            detail::ControlTreeAccess::add_dirty(*ancestor, Dirty::arrange);
            detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= Dirty::arrange;
            metrics_.record_layout_boundary_stop();
            return;
        }
        detail::ControlTreeAccess::add_dirty(*ancestor, Dirty::measure | Dirty::arrange);
        detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= Dirty::measure | Dirty::arrange;
        ancestor = std::move(placing_parent);
    }
}

void SurfaceRoot::clear_layout_diagnostics() noexcept {
    layout_diagnostics_.clear();
    dropped_layout_diagnostics_ = 0U;
}

void SurfaceRoot::owe_scroll_copy(Control& scroller, const Point moved) {
    const std::uint64_t id = scroller.runtime_id().value;
    bool added = false;
    for (OwedScrollCopy& owed : owed_scroll_copies_) {
        if (owed.scroller != id) {
            continue;
        }
        owed.moved = {owed.moved.x + moved.x, owed.moved.y + moved.y};
        added = true;
        break;
    }
    if (!added) {
        try {
            owed_scroll_copies_.push_back(OwedScrollCopy{id, moved});
        } catch (const std::bad_alloc&) {
            // No copy owed: the scroller repaints.
            scroller.invalidate(Dirty::paint);
            return;
        }
    }
    // The pass reaches the scroller (its subtree flag), whose own layout
    // stays unmarked.
    detail::ControlTreeAccess::root_subtree_dirty(scroller) |= Dirty::arrange;
    for (Control* ancestor = detail::ControlTreeAccess::parent_link_(scroller); ancestor != nullptr;
         ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= Dirty::arrange;
    }
    layout_dirty_ = true;
}

void SurfaceRoot::take_owed_scroll_copy(Control& scroller, const bool arranged) {
    if (owed_scroll_copies_.empty()) {
        return;
    }
    const std::uint64_t id = scroller.runtime_id().value;
    for (std::size_t index = 0U; index < owed_scroll_copies_.size(); ++index) {
        if (owed_scroll_copies_[index].scroller != id) {
            continue;
        }
        const Point moved = owed_scroll_copies_[index].moved;
        owed_scroll_copies_.erase(owed_scroll_copies_.begin() + static_cast<std::ptrdiff_t>(index));
        // A scroller arranged in this pass may have changed its viewport:
        // its pixels are not the ones to move.
        const bool copied = !arranged && (moved == Point{} || request_scroll_copy(scroller, moved));
        if (!copied) {
            scroller.invalidate(Dirty::paint);
        }
        return;
    }
}

void SurfaceRoot::set_layout_audit(const bool on) {
    require_root_thread("set_layout_audit");
    layout_audit_ = on;
    layout_runs_.clear();
    dropped_layout_runs_ = 0U;
}

std::vector<LayoutAuditRun> SurfaceRoot::take_layout_runs() {
    require_root_thread("take_layout_runs");
    std::vector<LayoutAuditRun> taken = std::move(layout_runs_);
    layout_runs_.clear();
    dropped_layout_runs_ = 0U;
    return taken;
}

void SurfaceRoot::note_layout_run(const Control& control, const LayoutAuditKind kind, const Size before) noexcept {
    if (!layout_audit_) {
        return;
    }
    if (layout_runs_.size() >= maximum_layout_runs) {
        ++dropped_layout_runs_;
        return;
    }
    try {
        const Rect after = detail::ControlTreeAccess::arranged_bounds_(control);
        LayoutAuditRun run{};
        run.stable_id = std::string(control.stable_id().value());
        run.runtime_id = control.runtime_id().value;
        run.kind = kind;
        run.before = before;
        run.after = {after.width, after.height};
        layout_runs_.push_back(std::move(run));
    } catch (const std::bad_alloc&) {
        // The id's copy or the list's growth: the run is counted as dropped.
        ++dropped_layout_runs_;
    } catch (const std::length_error&) {
        ++dropped_layout_runs_;
    }
}

void SurfaceRoot::record_layout_diagnostic(LayoutDiagnostic diagnostic) {
    if (layout_diagnostics_.size() >= maximum_layout_diagnostics) {
        ++dropped_layout_diagnostics_;
        return;
    }
    layout_diagnostics_.push_back(std::move(diagnostic));
}

void SurfaceRoot::report_layout_liveness(const Control& control, LayoutDiagnosticCode code) noexcept {
    const std::uint32_t bit = 1U << (static_cast<std::uint32_t>(code) -
                                     static_cast<std::uint32_t>(LayoutDiagnosticCode::layout_loop));
    try {
        std::uint32_t& reported = layout_liveness_reported_[control.runtime_id().value];
        if ((reported & bit) != 0U) {
            return;
        }
        reported |= bit;
        LayoutDiagnostic diagnostic{};
        diagnostic.code = code;
        diagnostic.severity = layout_diagnostic_severity(code);
        diagnostic.child = std::string(control.stable_id().value());
        record_layout_diagnostic(std::move(diagnostic));
    } catch (const std::exception&) {
        // Allocation (std::bad_alloc, or std::length_error from a string).
        ++dropped_layout_diagnostics_;
        return;
    }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    const std::string_view name = layout_diagnostic_code_name(code);
    const std::string_view id = control.stable_id().value();
    // Both are short names; a longer one is not printed (the diagnostic is kept).
    if (name.size() > static_cast<std::size_t>(INT_MAX) || id.size() > static_cast<std::size_t>(INT_MAX)) {
        return;
    }
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fprintf(stderr, "gui-forms: layout diagnostic %.*s: control '%.*s' (docs/user/layout.md, Retained layout)\n",
                                   static_cast<std::int32_t>(name.size()), name.data(), static_cast<std::int32_t>(id.size()), id.data()));
#endif
}

bool SurfaceRoot::repeats_self_dirtied_arrange(const Control& control, Rect bounds) {
    for (const SelfDirtiedArrange& entry : self_dirtied_arranges_) {
        if (entry.control == &control && entry.bounds == bounds) {
            return true;
        }
    }
    self_dirtied_arranges_.push_back(SelfDirtiedArrange{&control, bounds});
    return false;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 48 bytes per level
void SurfaceRoot::drop_unconverged_layout(const Control::Ptr& control) noexcept {
    if (!control || detail::ControlTreeAccess::root_layout_suspend_depth(*control) != 0U ||
        !has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*control), Dirty::layout)) {
        return;
    }
    if (has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::layout)) {
        report_layout_liveness(*control, LayoutDiagnosticCode::layout_not_converged);
        detail::ControlTreeAccess::clear_dirty(*control, Dirty::layout);
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        drop_unconverged_layout(child);
    }
    Dirty summary = detail::ControlTreeAccess::root_dirty(*control);
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(*control)) {
        if (child) {
            summary |= detail::ControlTreeAccess::root_subtree_dirty(*child);
        }
    }
    detail::ControlTreeAccess::root_subtree_dirty(*control) = summary;
}

bool SurfaceRoot::refuse_arrange_outside_slot(const Control& control) noexcept {
    if (layout_arranging_ == nullptr || layout_arranging_ == &control) {
        return false;
    }
    const Control& arranging = *layout_arranging_;
    metrics_.record_layout_arrange_refusal(control.stable_id().value(), arranging.stable_id().value());
    try {
        LayoutDiagnostic diagnostic{};
        diagnostic.code = LayoutDiagnosticCode::arrange_outside_slot;
        diagnostic.severity = layout_diagnostic_severity(diagnostic.code);
        diagnostic.child = std::string(control.stable_id().value());
        diagnostic.ancestor = std::string(arranging.stable_id().value());
        record_layout_diagnostic(std::move(diagnostic));
    } catch (const std::exception&) {
        // Allocation (std::bad_alloc, or std::length_error from a string).
        // Counted above; only the record is lost.
        ++dropped_layout_diagnostics_;
    }
    return true;
}

void SurfaceRoot::note_containing_block(const Control& child, const Control& ancestor) {
    const RuntimeId resolved = ancestor.runtime_id();
    const std::uint64_t key = child.runtime_id().value;
    const std::unordered_map<std::uint64_t, RuntimeId>::iterator found = containing_block_resolutions_.find(key);
    if (found != containing_block_resolutions_.end()) {
        if ((*found).second == resolved) {
            return;
        }
        (*found).second = resolved;
    } else {
        containing_block_resolutions_.emplace(key, resolved);
    }
    const Control::Ptr parent = child.parent();
    if (parent.get() == &ancestor) {
        return;
    }
    LayoutDiagnostic diagnostic{};
    diagnostic.code = LayoutDiagnosticCode::containing_block_not_parent;
    diagnostic.severity = layout_diagnostic_severity(diagnostic.code);
    diagnostic.child = std::string(child.stable_id().value());
    diagnostic.ancestor = std::string(ancestor.stable_id().value());
    record_layout_diagnostic(std::move(diagnostic));
}

std::size_t SurfaceRoot::containing_block_dependent_count(RuntimeId watched) const noexcept {
    const std::unordered_map<std::uint64_t, ContainingBlockWatch>::const_iterator found =
        containing_block_watches_.find(watched.value);
    if (found == containing_block_watches_.end()) {
        return 0U;
    }
    return (*found).second.dependents.size();
}

void SurfaceRoot::withdraw_containing_block_dependent(RuntimeId watched, RuntimeId dependent) noexcept {
    const std::unordered_map<std::uint64_t, ContainingBlockWatch>::iterator watch =
        containing_block_watches_.find(watched.value);
    if (watch == containing_block_watches_.end()) {
        return;
    }
    std::vector<ContainingBlockDependent>& dependents = (*watch).second.dependents;
    for (std::size_t index = 0U; index < dependents.size(); ++index) {
        if (dependents[index].id != dependent) {
            continue;
        }
        dependents[index] = std::move(dependents.back());
        dependents.pop_back();
        break;
    }
    if (dependents.empty() && !(*watch).second.overflowed) {
        containing_block_watches_.erase(watch);
    }
}

void SurfaceRoot::set_containing_block_dependencies(Control& dependent, std::span<const RuntimeId> watched) {
    const RuntimeId id = dependent.runtime_id();
    const std::unordered_map<std::uint64_t, std::vector<RuntimeId>>::iterator found =
        containing_block_paths_.find(id.value);
    if (found == containing_block_paths_.end() && watched.empty()) {
        return;
    }
    if (found != containing_block_paths_.end()) {
        const std::vector<RuntimeId>& registered = (*found).second;
        if (std::equal(registered.begin(), registered.end(), watched.begin(), watched.end())) {
            return;
        }
        for (const RuntimeId& old : registered) {
            withdraw_containing_block_dependent(old, id);
        }
        if (watched.empty()) {
            containing_block_paths_.erase(found);
            return;
        }
    }
    std::vector<RuntimeId>& path = containing_block_paths_[id.value];
    path.assign(watched.begin(), watched.end());
    const Control::WeakPtr observer = dependent.weak_from_this();
    for (const RuntimeId& watch_id : watched) {
        ContainingBlockWatch& watch = containing_block_watches_[watch_id.value];
        if (watch.overflowed) {
            continue;
        }
        if (watch.dependents.size() >= maximum_containing_block_dependents) {
            watch.overflowed = true;
            continue;
        }
        watch.dependents.push_back(ContainingBlockDependent{id, observer});
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 48 bytes per level
void SurfaceRoot::mark_subtree_arrange(Control& control) noexcept {
    constexpr Dirty effects = Dirty::arrange | Dirty::hit_test;
    detail::ControlTreeAccess::root_dirty(control) |= effects;
    detail::ControlTreeAccess::root_subtree_dirty(control) |= effects;
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (child) {
            mark_subtree_arrange(*child);
        }
    }
}

void SurfaceRoot::mark_containing_block_dependents(Control& watched) {
    const std::unordered_map<std::uint64_t, ContainingBlockWatch>::const_iterator found =
        containing_block_watches_.find(watched.runtime_id().value);
    if (found == containing_block_watches_.end()) {
        return;
    }
    constexpr Dirty effects = Dirty::arrange | Dirty::hit_test;
    const ContainingBlockWatch& watch = (*found).second;
    if (watch.overflowed) {
        // Below the watched control only: it has arranged already.
        for (const Control::Ptr& child : detail::ControlTreeAccess::children_(watched)) {
            if (child) {
                mark_subtree_arrange(*child);
            }
        }
        ++containing_block_subtree_arranges_;
    }
    // Each dependent is below the watched control: its own mark, and the
    // subtree marks from it up to the root, let the descent reach it.
    for (const ContainingBlockDependent& entry : watch.dependents) {
        const Control::Ptr dependent = entry.control.lock();
        if (!dependent || !(*dependent).is_alive() || !detail::ControlTreeAccess::indexed_by(*dependent, segment())) {
            continue;
        }
        detail::ControlTreeAccess::root_dirty(*dependent) |= effects;
        detail::ControlTreeAccess::root_subtree_dirty(*dependent) |= effects;
        note_suspended_layout_request(*dependent);
        for (Control* ancestor = detail::ControlTreeAccess::parent_link_(*dependent); ancestor != nullptr && ancestor != &watched;
             ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
            detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= effects;
        }
    }
    detail::ControlTreeAccess::root_subtree_dirty(watched) |= effects;
    for (Control* ancestor = detail::ControlTreeAccess::parent_link_(watched); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= effects;
    }
    layout_dirty_ = true;
    hit_test_dirty_ = true;
}

void SurfaceRoot::erase_containing_block_entries(RuntimeId control) noexcept {
    if (containing_block_resolutions_.empty() && containing_block_paths_.empty() &&
        containing_block_watches_.empty()) {
        return;
    }
    containing_block_resolutions_.erase(control.value);
    containing_block_watches_.erase(control.value);
    const std::unordered_map<std::uint64_t, std::vector<RuntimeId>>::iterator found =
        containing_block_paths_.find(control.value);
    if (found == containing_block_paths_.end()) {
        return;
    }
    for (const RuntimeId& watched : (*found).second) {
        withdraw_containing_block_dependent(watched, control);
    }
    containing_block_paths_.erase(found);
}

void SurfaceRoot::note_suspended_layout_request(Control& control) noexcept {
    for (Control* current = &control; current != nullptr;) {
        if (detail::ControlTreeAccess::root_layout_suspend_depth(*current) != 0U) {
            detail::ControlTreeAccess::root_layout_deferred(*current) = true;
            list_layout_deferred(*current);
            ++detail::ControlTreeAccess::root_layout_requested_revision(*current);
        }
        const Control::Ptr parent = detail::ControlTreeAccess::parent_(*current).lock();
        current = parent.get();
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 48 bytes per level
void SurfaceRoot::commit_layout_requests_recursive(
    const Control::Ptr& control) noexcept {
    if (!control || detail::ControlTreeAccess::root_layout_suspend_depth(*control) != 0U) {
        return;
    }
    for (const std::shared_ptr<gui_forms::Control>& child : detail::ControlTreeAccess::children_(*control)) {
        commit_layout_requests_recursive(child);
    }
    if (!has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*control), Dirty::layout) &&
        detail::ControlTreeAccess::root_layout_deferred(*control)) {
        detail::ControlTreeAccess::root_layout_committed_revision(*control) =
            detail::ControlTreeAccess::root_layout_requested_revision(*control);
        detail::ControlTreeAccess::root_layout_deferred(*control) = false;
    }
}

void SurfaceRoot::list_layout_deferred(Control& control) noexcept {
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    if (segment_.marked(slot, detail::tracker::SlotMark::layout_deferred_listed) ||
        !detail::ControlTreeAccess::indexed_by(control, segment())) {
        return;
    }
    if (layout_deferred_controls_.push_copy(control.weak_from_this()).failed()) {
        // The list cannot grow: the commit walks the trees instead.
        layout_deferred_list_failed_ = true;
        return;
    }
    segment_.set_mark(slot, detail::tracker::SlotMark::layout_deferred_listed);
}

void SurfaceRoot::commit_layout_requests() noexcept {
    if (layout_deferred_list_failed_) {
        layout_deferred_list_failed_ = false;
        commit_layout_requests_recursive(root_);
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            commit_layout_requests_recursive((*overlay).overlay());
        }
    }
    // One batch; a control still waiting is listed again for the next
    // commit (nothing here lists a new one, so the batch is the whole list).
    const stxlib::View<Control::WeakPtr> listed = layout_deferred_controls_.take();
    for (std::size_t index = 0U; index < listed.count(); ++index) {
        const Control::Ptr control = listed[index].lock();
        if (!control) {
            continue;
        }
        // A control listed here holds a live slot here with the mark set; a
        // detach released the slot, and its mark with it.
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(*control);
        if (!segment_.marked(slot, detail::tracker::SlotMark::layout_deferred_listed)) {
            continue;
        }
        if (!detail::ControlTreeAccess::root_layout_deferred(*control)) {
            segment_.reset_mark(slot, detail::tracker::SlotMark::layout_deferred_listed);
            continue;
        }
        bool suspended = false;
        for (const Control* current = control.get(); current != nullptr && !suspended;) {
            suspended = detail::ControlTreeAccess::root_layout_suspend_depth(*current) != 0U;
            const Control::Ptr parent = detail::ControlTreeAccess::parent_(*current).lock();
            current = parent.get();
        }
        if (suspended || has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*control), Dirty::layout)) {
            // A refusal walks the trees at the next commit instead.
            if (layout_deferred_controls_.push_copy(listed[index]).failed()) {
                layout_deferred_list_failed_ = true;
            }
            continue;
        }
        detail::ControlTreeAccess::root_layout_committed_revision(*control) = detail::ControlTreeAccess::root_layout_requested_revision(*control);
        detail::ControlTreeAccess::root_layout_deferred(*control) = false;
        segment_.reset_mark(slot, detail::tracker::SlotMark::layout_deferred_listed);
    }
    layout_deferred_controls_.discard_batch();
}

ScaleFrame SurfaceRoot::parent_frame_of(const Control& control) const {
    // Up the chain: each ancestor's content frame inside its position, so
    // the frame composes from the parent outwards; the root's frame above
    // the window's root (root_frame_, a contain of the root by its slot).
    ScaleFrame frame{};
    const Control* top = &control;
    for (const Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        const ScaleFrame position{Point{detail::ControlTreeAccess::arranged_bounds_(*ancestor).x, detail::ControlTreeAccess::arranged_bounds_(*ancestor).y}, 1.0};
        const ScaleFrame ancestor_frame = compose_frames(position, detail::ControlTreeAccess::root_content_frame(*ancestor));
        frame = compose_frames(ancestor_frame, frame);
        top = ancestor;
    }
    if (top == root_.get()) {
        frame = compose_frames(root_frame_, frame);
    }
    return frame;
}

ScaleFrame SurfaceRoot::local_frame_of(const Control& control) const {
    const ScaleFrame parent_frame = parent_frame_of(control);
    const ScaleFrame position{Point{detail::ControlTreeAccess::arranged_bounds_(control).x, detail::ControlTreeAccess::arranged_bounds_(control).y}, 1.0};
    const ScaleFrame frame = compose_frames(parent_frame, position);
    return frame;
}

void SurfaceRoot::refresh_ancestor_summaries(Control& first) noexcept {
    Control* current = &first;
    while (current != nullptr) {
        Dirty summary = detail::ControlTreeAccess::root_dirty(*current);
        for (const std::shared_ptr<gui_forms::Control>& child : detail::ControlTreeAccess::children_(*current)) {
            if (child) {
                summary |= detail::ControlTreeAccess::root_subtree_dirty(*child);
            }
        }
        if (summary == detail::ControlTreeAccess::root_subtree_dirty(*current)) {
            return;
        }
        detail::ControlTreeAccess::root_subtree_dirty(*current) = summary;
        // The observing link (audit A7): the parent is kept alive by its
        // own parent's child list (or by the surface root).
        current = detail::ControlTreeAccess::parent_link_(*current);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
Dirty SurfaceRoot::recompute_subtree_dirty(const Control::Ptr& control) noexcept {
    Dirty summary = detail::ControlTreeAccess::root_dirty(*control);
    for (const std::shared_ptr<gui_forms::Control>& child : detail::ControlTreeAccess::children_(*control)) {
        summary |= recompute_subtree_dirty(child);
    }
    detail::ControlTreeAccess::root_subtree_dirty(*control) = summary;
    return summary;
}

// The two clears walk in fixed storage (the depth rule); clearing flags
// changes no child list.
void SurfaceRoot::clear_layout_dirty_subtree(const Control::Ptr& control) noexcept {
    detail::SubtreeWalk walk(*control);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        detail::ControlTreeAccess::clear_dirty(*current, Dirty::layout | Dirty::hit_test);
        detail::ControlTreeAccess::clear_subtree_dirty(*current, Dirty::layout | Dirty::hit_test);
    }
}

void SurfaceRoot::clear_paint_dirty_subtree(const Control::Ptr& control) noexcept {
    detail::SubtreeWalk walk(*control);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        detail::ControlTreeAccess::clear_dirty(*current, Dirty::paint);
        detail::ControlTreeAccess::clear_subtree_dirty(*current, Dirty::paint);
        // Not shown: no presenting mark waits for it either (stage B).
        segment_.drop_presentation(detail::ControlTreeAccess::link_slot(*current));
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 240 bytes per level
bool SurfaceRoot::find_paint_cover(const Control::Ptr& control, const ScaleFrame& parent_frame, const Rect damage,
                              const PaintPlane plane, std::vector<Control::Ptr>& path) const {
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) || !(*control).visible.read() ||
        detail::ControlTreeAccess::granted_layout_collapsed(*control)) {
        return false;
    }
    // A content effect needs its whole subtree drawn inside its group: no
    // cover path passes through it.
    if ((*control).shown_content_effect()) {
        return false;
    }
    const Rect bounds = placed_bounds(*control, parent_frame);
    const ScaleFrame local_frame = local_frame_at(*control, parent_frame);
    const Rect local_viewport = detail::ControlTreeAccess::child_viewport_rectangle(*control);
    const Rect child_viewport = frame_to_outer(local_frame, local_viewport);
    // A child paints all of `damage` only inside the child viewport. Later
    // children paint later, and a control's subtree after the control.
    if (child_viewport.contains(damage)) {
        const ScaleFrame origin = children_frame_at(*control, local_frame);
        const std::vector<Control::Ptr>& children = detail::ControlTreeAccess::children_(*control);
        for (std::size_t index = children.size(); index > 0U; --index) {
            const Control::Ptr& child = children[index - 1U];
            if (!child || !(*child).is_alive() || detail::ControlTreeAccess::parent_link_(*child) != control.get() ||
                !detail::ControlTreeAccess::indexed_by(*child, segment())) {
                continue;
            }
            const std::size_t depth = path.size();
            if (find_paint_cover(child, origin, damage, plane, path)) {
                path.insert(path.begin() + static_cast<std::ptrdiff_t>(depth), control);
                return true;
            }
        }
    }
    // Only a current chunk, recorded at this frame's scale: one
    // paint_recursive replays without rebuilding.
    const Rect arranged = (*control).committed_arranged_bounds();
    const Rect logical_bounds{0.0, 0.0, arranged.width, arranged.height};
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(*control);
    if (detail::ControlTreeAccess::placed_plane(*control) != plane || has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::paint) || !chunk ||
        (*chunk).plane() != plane || (*chunk).logical_bounds() != logical_bounds ||
        detail::ControlTreeAccess::root_recorded_frame_scale(*control) != local_frame.scale) {
        return false;
    }
    const std::optional<Rect> cover = (*chunk).opaque_cover();
    if (!cover) {
        return false;
    }
    const Rect window_cover = frame_to_outer(local_frame, *cover);
    // Fills that tile the cover meet on whole device pixels of the chunk's
    // own coordinates: opaque on screen only where those lie on whole
    // device pixels of the window.
    if ((*chunk).opaque_cover_seamed() && !device_aligned_rect(window_cover, scale_)) {
        return false;
    }
    // It paints nothing outside its visual bounds, which hold its bounds.
    const Rect covered = Rect::intersection(window_cover, bounds);
    if (covered.empty() || !cover_spans(covered, damage, scale_, client_extent_.size())) {
        return false;
    }
    path.push_back(control);
    return true;
}

void SurfaceRoot::paint_from_cover(const std::span<const Control::Ptr> path,
                              const Rect damage,
                              const PaintPlane plane,
                              std::uint64_t& visited_nodes,
                              std::uint64_t& painted_controls,
                              std::uint64_t& consumed_invalidations,
                              std::uint64_t& chunks_rebuilt,
                              std::uint64_t& chunks_reused) {
    // Each level as paint_recursive(path.front()) reaches it, before any
    // callback runs: the damage it passes down, each ancestor's children
    // and parent.
    std::vector<Rect> level_damage{damage};
    std::vector<std::vector<Control::Ptr>> siblings;
    level_damage.reserve(path.size());
    siblings.reserve(path.size());
    for (std::size_t level = 0; level + 1U < path.size(); ++level) {
        const Control& ancestor = *path[level];
        level_damage.push_back(Rect::intersection(absolute_child_viewport_of(ancestor), level_damage.back()));
        siblings.push_back(detail::lent_storage(detail::ControlTreeAccess::children_(ancestor)));
    }
    paint_recursive(path.back(), parent_frame_of(*path.back()), level_damage.back(), plane,
                    visited_nodes, painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused);
    // Then what follows on each level up, as each ancestor's loop goes on.
    for (std::size_t level = path.size() - 1U; level > 0U; --level) {
        const Control::Ptr& ancestor = path[level - 1U];
        const std::vector<Control::Ptr>& children = siblings[level - 1U];
        std::vector<Control::Ptr>::const_iterator child = std::find(children.begin(), children.end(), path[level]);
        if (child != children.end()) {
            ++child;
        }
        const ScaleFrame ancestor_origin = children_frame_at(*ancestor, local_frame_of(*ancestor));
        for (; child != children.end(); ++child) {
            if (!*child || !(**child).is_alive() || detail::ControlTreeAccess::parent_link_(**child) != ancestor.get() ||
                !detail::ControlTreeAccess::indexed_by(**child, segment())) {
                continue;
            }
            paint_recursive(*child, ancestor_origin, level_damage[level], plane, visited_nodes,
                            painted_controls, consumed_invalidations, chunks_rebuilt, chunks_reused);
        }
        // Then the ancestor's overlay, above its descendants, as
        // paint_recursive draws it.
        if ((*ancestor).is_alive() && detail::ControlTreeAccess::indexed_by(*ancestor, segment()) &&
            detail::ControlTreeAccess::paints_overlay(*ancestor) &&
            detail::ControlTreeAccess::overlay_plane(*ancestor) == plane) {
            const Rect visual =
                visual_bounds_of(*ancestor, detail::ControlTreeAccess::effective_visual_outsets(*ancestor));
            const Rect intersection = Rect::intersection(visual, level_damage[level - 1U]);
            if (!intersection.empty()) {
                paint_overlay_of(ancestor, detail::ControlTreeAccess::parent_(*ancestor).lock().get(),
                                 local_frame_of(*ancestor), (*ancestor).committed_arranged_bounds(), intersection,
                                 std::shared_ptr<const detail::DisplayChunk>{}, consumed_invalidations,
                                 chunks_rebuilt);
            }
        }
    }
}

bool SurfaceRoot::shown_whole(const Control& control) const {
    if (!detail::ControlTreeAccess::indexed_by(control, segment()) || !control.effectively_visible()) {
        return false;
    }
    const Rect bounds = absolute_bounds_of(control);
    if (bounds.empty()) {
        return false;
    }
    // A hundredth of a logical unit: the rounding of a scroll offset to
    // whole device pixels is not a part hidden.
    constexpr double tolerance = 0.01;
    Rect shown{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    for (Control::Ptr ancestor = control.parent(); ancestor; ancestor = (*ancestor).parent()) {
        if (!(*ancestor).is_alive() || !detail::ControlTreeAccess::indexed_by(*ancestor, segment())) {
            return false;
        }
        shown = Rect::intersection(shown, absolute_child_viewport_of(*ancestor));
    }
    const bool whole = bounds.x >= shown.x - tolerance && bounds.y >= shown.y - tolerance &&
                       bounds.right() <= shown.right() + tolerance && bounds.bottom() <= shown.bottom() + tolerance;
    return whole;
}

Rect SurfaceRoot::absolute_child_viewport_of(const Control& control) const {
    const ScaleFrame frame = local_frame_of(control);
    const Rect local = detail::ControlTreeAccess::child_viewport_rectangle(control);
    const Rect viewport = frame_to_outer(frame, local);
    return viewport;
}

// Records `control`'s display chunk for `plane` afresh (its on_paint_background,
// owner decorations, on_paint and on_paint_overlay into a RecordingPainter
// at the frame's scale): into the control's retained chunk, clearing its
// paint dirt and counting it, or, when `transient`, into `transient_chunk`
// alone. False when a callback detached or moved the control, which the
// caller then stops painting.
bool SurfaceRoot::record_display_chunk(const Control::Ptr& control, Control* const retained_parent,
                                       const ScaleFrame& local_frame, const PaintPlane plane,
                                       const Rect logical_bounds, const bool transient, const bool invalidated,
                                       std::shared_ptr<const detail::DisplayChunk>& transient_chunk,
                                       std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
    detail::ControlTreeAccess::guard_presenting(*control, " on_paint while presenting");
    if (!transient) {
        if (checkpointing_paint()) {
            frame_.paint_checkpoints.push_back({control, detail::ControlTreeAccess::root_display_chunk(*control)});
        }
        detail::ControlTreeAccess::clear_dirty(*control, Dirty::paint);
        segment_.description_made(detail::ControlTreeAccess::link_slot(*control));
    }
    const double surface_scale = transient ? frame_.transient_recording_scale : scale();
    const double recording_scale = surface_scale * local_frame.scale;
    // A recording begins (the light-plane composites' ordinals).
    ++recording_serial_;
    detail::RecordingPainter recorder(text_metrics_provider_, DeviceScale{recording_scale});
    // Written through the window's keeper (drawing sub-plan 11); a
    // transient recording (a capture at another scale) keeps nothing.
    if (!transient) {
        recorder.set_paint_keeper(&paint_keeper());
        recorder.set_material_references(&engine_recorders().material_references);
    }
    if (!transient) {
        recorder.inherit_caches(detail::ControlTreeAccess::root_display_chunk(*control));
    }
    // Opaque fills over the whole control cover what lies beneath,
    // unless its theme declares it clear (automatic covers).
    recorder.set_automatic_cover(automatic_covers_ && !(*control).declares_clarity());
    recorder.refuse_stale_images(image_resources());
    // Declared after the recorder it names, so it is destroyed
    // first and the mark never outlives it.
    const RecordingMark mark{recording_control_, recording_painter_, recording_control_,
                             recording_painter_};
    recording_control_ = control.get();
    recording_painter_ = &recorder;
    // The text this control's parts lend (lend_paint_text) is valid
    // until the recording below ends; a part record kept longer
    // fails at its next read in the checked build.
    const detail::PaintScope paint_scope;
    PaintEventArgs background{recorder, logical_bounds};
    if (!detail::call_out_to(call_out_caller().with(*control), &detail::ControlTreeAccess::on_paint_background,
                             *control, background) ||
        !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
        return false;
    }
    detail::ControlTreeAccess::paint_owned_decorations(*control, recorder, logical_bounds,
        OwnerDecorationLayer::before_content);
    if (!detail::call_out_to(call_out_caller().with(*control),
                             &Control::on_paint, *control, recorder, logical_bounds) ||
        !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
        return false;
    }
    // An overlay drawn above the descendants (Control::paints_overlay) is
    // recorded on its own, into the chunk's overlay; any other is recorded
    // here, after on_paint.
    const bool overlaid = detail::ControlTreeAccess::paints_overlay(*control);
    std::shared_ptr<const detail::DisplayChunk> overlay{};
    if (overlaid) {
        detail::RecordingPainter overlay_recorder(text_metrics_provider_, DeviceScale{recording_scale});
        if (!transient) {
            overlay_recorder.set_paint_keeper(&paint_keeper());
            overlay_recorder.set_material_references(&engine_recorders().material_references);
            const std::shared_ptr<const detail::DisplayChunk>& previous = detail::ControlTreeAccess::root_display_chunk(*control);
            if (previous != nullptr && (*previous).overlay() != nullptr) {
                overlay_recorder.inherit_caches((*previous).overlay());
            }
        }
        overlay_recorder.refuse_stale_images(image_resources());
        recording_painter_ = &overlay_recorder;
        const bool painted = detail::call_out_to(call_out_caller().with(*control),
                                                 &detail::ControlTreeAccess::on_paint_overlay, *control,
                                                 overlay_recorder, logical_bounds);
        recording_painter_ = &recorder;
        if (!painted || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
            detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
            return false;
        }
        const std::uint64_t overlay_generation =
            transient ? frame_.cycle.display_generation() : frame_.cycle.next_display_generation();
        overlay = overlay_recorder.finish(overlay_generation, detail::ControlTreeAccess::overlay_plane(*control),
                                          logical_bounds);
        if ((*overlay).records_nothing()) {
            overlay.reset();
        }
        if (overlay_recorder.group_refusals() > 0U) {
            metrics_.record_paint_group_refusals(overlay_recorder.group_refusals());
        }
        if (overlay_recorder.stale_image_draws() > 0U) {
            metrics_.record_stale_image_refusals("draw", overlay_recorder.first_stale_image().value,
                                                 overlay_recorder.stale_image_draws());
        }
    } else if (!detail::call_out_to(call_out_caller().with(*control), &detail::ControlTreeAccess::on_paint_overlay,
                                    *control, recorder, logical_bounds) ||
               !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
               detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
        return false;
    }
    detail::ControlTreeAccess::paint_owned_decorations(*control, recorder, logical_bounds,
        OwnerDecorationLayer::after_content);
    detail::ControlTreeAccess::paint_borders(*control, recorder);
    // The routines may have changed the geometry reports (stage C, 2.2).
    if (!transient) {
        resample_reports_after_routine(*control);
    }
    if (transient) {
        // Shown by this capture alone; the generation is not
        // advanced, as the capture's own recording does not.
        transient_chunk = recorder.finish(frame_.cycle.display_generation(), plane, logical_bounds, std::move(overlay));
    } else {
        const bool had_chunk = detail::ControlTreeAccess::root_display_chunk(*control) != nullptr;
        detail::ControlTreeAccess::root_display_chunk(*control) =
            recorder.finish(frame_.cycle.next_display_generation(), plane, logical_bounds, std::move(overlay));
        detail::ControlTreeAccess::root_recorded_frame_scale(*control) = local_frame.scale;
        note_display_chunk_change(*control, had_chunk);
        ++chunks_rebuilt;
        consumed_invalidations += invalidated ? 1U : 0U;
        // Its subtree flags and its ancestors' follow its cleared paint bit.
        refresh_ancestor_summaries(*control);
    }
    if (recorder.group_refusals() > 0U) {
        metrics_.record_paint_group_refusals(recorder.group_refusals());
    }
    if (recorder.stale_image_draws() > 0U) {
        metrics_.record_stale_image_refusals("draw", recorder.first_stale_image().value,
                                             recorder.stale_image_draws());
    }
    return true;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 512 bytes per level
void SurfaceRoot::record_ahead_recursive(const Control::Ptr& control, const ScaleFrame& parent_frame,
                                         Rect window_damage, const PaintPlane plane,
                                         std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
    // The controls paint_recursive(control, ..., window_damage, plane) would
    // reach and record, culled the same way.
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        !(*control).visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(*control)) {
        return;
    }
    Control* const retained_parent = detail::ControlTreeAccess::parent_(*control).lock().get();
    const Rect bounds = placed_bounds(*control, parent_frame);
    const ScaleFrame local_frame = local_frame_at(*control, parent_frame);
    const Rect arranged = (*control).committed_arranged_bounds();
    const Insets current_outsets = detail::ControlTreeAccess::effective_visual_outsets(*control);
    const Rect visual_bounds = visual_bounds_at(bounds, outsets_at_scale(current_outsets, local_frame.scale));
    const std::shared_ptr<const PaintGroupEffect> content_effect =
        detail::ControlTreeAccess::placed_plane(*control) == plane ? painted_content_effect(*control) : nullptr;
    const double effect_reach = content_effect ? paint_group_effect_reach(*content_effect) : 0.0;
    if (effect_reach > 0.0) {
        window_damage = Rect{window_damage.x - effect_reach, window_damage.y - effect_reach,
                             window_damage.width + 2.0 * effect_reach, window_damage.height + 2.0 * effect_reach};
    }
    const Rect paint_intersection = Rect::intersection(visual_bounds, window_damage);
    const Rect child_viewport = frame_to_outer(local_frame, detail::ControlTreeAccess::child_viewport_rectangle(*control));
    const Rect child_intersection = Rect::intersection(child_viewport, window_damage);
    if (paint_intersection.empty() && child_intersection.empty()) {
        return;
    }
    if (detail::ControlTreeAccess::placed_plane(*control) == plane && !paint_intersection.empty() &&
        !recorded_ahead(*control)) {
        const Rect logical_bounds{0.0, 0.0, arranged.width, arranged.height};
        const bool invalidated = has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::paint);
        const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(*control);
        const bool stale = !chunk || (*chunk).plane() != plane || (*chunk).logical_bounds() != logical_bounds ||
                           detail::ControlTreeAccess::root_recorded_frame_scale(*control) != local_frame.scale;
        if (invalidated || stale) {
            std::shared_ptr<const detail::DisplayChunk> unused{};
            if (!record_display_chunk(control, retained_parent, local_frame, plane, logical_bounds, false,
                                      invalidated, unused, consumed_invalidations, chunks_rebuilt)) {
                return;
            }
            const std::vector<const Control*>::iterator at =
                std::lower_bound(frame_.recorded_ahead.begin(), frame_.recorded_ahead.end(), control.get(), std::less<const Control*>{});
            frame_.recorded_ahead.insert(at, control.get());
        }
    }
    if (child_intersection.empty()) {
        return;
    }
    const ScaleFrame origin = children_frame_at(*control, local_frame);
    std::uint64_t revision = detail::ControlTreeAccess::children_revision_(*control);
    const std::uint64_t walk_start = revision;
    for (std::size_t position = 0U; position < detail::ControlTreeAccess::children_(*control).size();) {
        const Control::Ptr child = detail::ControlTreeAccess::children_(*control)[position];
        if (child && (*child).is_alive() && detail::ControlTreeAccess::parent_link_(*child) == control.get() &&
            detail::ControlTreeAccess::indexed_by(*child, segment()) &&
            detail::ControlTreeAccess::added_at_revision_(*child) <= walk_start) {
            record_ahead_recursive(child, origin, child_intersection, plane, consumed_invalidations, chunks_rebuilt);
        }
        position = next_child_position(*control, child.get(), position, revision);
    }
}

void SurfaceRoot::record_ahead(const std::span<const Rect> painted, const bool explicit_request,
                               std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
    frame_.recorded_ahead.clear();
    for (std::size_t index = 0; index < paint_plane_count; ++index) {
        for (const Rect rectangle : painted) {
            const Rect plane_bounds = plane_paint_bounds(index, rectangle, explicit_request);
            if (plane_bounds.empty() || !root_ || !(*root_).is_alive()) {
                continue;
            }
            record_ahead_recursive(root_, parent_frame_of(*root_), plane_bounds, static_cast<PaintPlane>(index),
                                   consumed_invalidations, chunks_rebuilt);
        }
        // The window's backplane image is made of the backplane plane's
        // chunks, recorded above, and is read by the other planes' parts,
        // recorded below (make_window_backplane): made between them, once.
        if (index == paint_plane_index(PaintPlane::backplane)) {
            make_window_backplane(DeviceScale{scale()});
        }
    }
}

bool SurfaceRoot::recorded_ahead(const Control& control) const noexcept {
    const bool found = std::binary_search(frame_.recorded_ahead.begin(), frame_.recorded_ahead.end(), &control,
                                          std::less<const Control*>{});
    return found;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 944 bytes per level
void SurfaceRoot::paint_recursive(const Control::Ptr& control,
                             const ScaleFrame& parent_frame,
                             Rect window_damage,
                             PaintPlane plane,
                             std::uint64_t& visited_nodes,
                             std::uint64_t& painted_controls,
                             std::uint64_t& consumed_invalidations,
                             std::uint64_t& chunks_rebuilt,
                             std::uint64_t& chunks_reused) {
    ++visited_nodes;
    // The reference path (retained presenting off) and a capture at another
    // scale record chunks as the walk reaches them; in retained presenting
    // the walk only replays what the engines described (E-4).
    const bool records = frame_.transient_recording_scale > 0.0 || !detail::retained_presenting();
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        !(*control).visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(*control)) {
        if (records) {
            clear_paint_dirty_subtree(control);
        }
        return;
    }
    Control* const retained_parent = detail::ControlTreeAccess::parent_(*control).lock().get();
    const Rect bounds = placed_bounds(*control, parent_frame);
    // The control's window frame: under a contain or cover above it, its
    // chunk is recorded at the window's scale times the frame's and
    // replayed through the frame (stage VA, decision 6).
    const ScaleFrame local_frame = local_frame_at(*control, parent_frame);
    const Rect arranged = (*control).committed_arranged_bounds();
    const Insets current_outsets = detail::ControlTreeAccess::effective_visual_outsets(*control);
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
        return;
    }
    const Rect visual_bounds = visual_bounds_at(bounds, outsets_at_scale(current_outsets, local_frame.scale));
    // A content effect in this plane (Control::set_content_effect): the
    // control and its descendants draw inside one group carrying it, and
    // what they draw within the damage grown by the effect's reach is
    // drawn, since the blur reads that far; the group composites within
    // the painter's clip, the damage itself.
    const std::shared_ptr<const PaintGroupEffect> content_effect =
        detail::ControlTreeAccess::placed_plane(*control) == plane ? painted_content_effect(*control) : nullptr;
    const double effect_reach = content_effect ? paint_group_effect_reach(*content_effect) : 0.0;
    const Rect shown_damage = window_damage;
    if (effect_reach > 0.0) {
        window_damage = Rect{window_damage.x - effect_reach, window_damage.y - effect_reach,
                             window_damage.width + 2.0 * effect_reach, window_damage.height + 2.0 * effect_reach};
    }
    const Rect paint_intersection = Rect::intersection(visual_bounds, window_damage);
    const Rect local_child_viewport = detail::ControlTreeAccess::child_viewport_rectangle(*control);
    if (!(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment()) ||
        detail::ControlTreeAccess::parent_(*control).lock().get() != retained_parent) {
        return;
    }
    const Rect child_viewport = frame_to_outer(local_frame, local_child_viewport);
    const Rect child_intersection = Rect::intersection(
        child_viewport, window_damage);
    if (paint_intersection.empty() && child_intersection.empty()) {
        return;
    }
    // Every return below, until the group ends, ends it first.
    const bool grouped = content_effect != nullptr;
    if (grouped) {
        // The composite stays within the damage as it came: the margin the
        // reach adds is drawn into the group, never shown past the damage.
        PaintGroup group{};
        group.bounds = Rect::united(visual_bounds, child_viewport);
        group.effect = content_effect;
        batch_group_begin(shown_damage, group, true);
    }

    // The chunk whose overlay is drawn after the descendants
    // (Control::paints_overlay): the one shown below, when this walk shows
    // the control.
    std::shared_ptr<const detail::DisplayChunk> overlay_source{};
    if (detail::ControlTreeAccess::placed_plane(*control) == plane && !paint_intersection.empty()) {
        const Rect logical_bounds{0.0, 0.0, arranged.width, arranged.height};
        // A capture at another scale records afresh at its scale, into
        // transient_chunk, and leaves the control's retained chunk and dirt
        // alone (frame_.transient_recording_scale).
        const bool transient = frame_.transient_recording_scale > 0.0;
        std::shared_ptr<const detail::DisplayChunk> transient_chunk{};
        const std::shared_ptr<const detail::DisplayChunk>& retained_chunk =
            detail::ControlTreeAccess::root_display_chunk(*control);
        const bool replayable = retained_chunk != nullptr && (*retained_chunk).plane() == plane;
        if (records) {
            const bool invalidated = !transient && has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::paint);
            // Recorded ahead in this pass (record_ahead): its routines ran
            // once this frame and are not run again; a mark they made is the
            // next frame's.
            const bool ahead = !transient && recorded_ahead(*control);
            const bool outdated = transient || invalidated || !replayable ||
                                 (*retained_chunk).logical_bounds() != logical_bounds ||
                                 detail::ControlTreeAccess::root_recorded_frame_scale(*control) != local_frame.scale;
            const bool rebuild = ahead ? !replayable : outdated;
            if (rebuild) {
                if (!record_display_chunk(control, retained_parent, local_frame, plane, logical_bounds, transient,
                                          invalidated, transient_chunk, consumed_invalidations, chunks_rebuilt)) {
                    if (grouped) {
                        batch_group_end();
                    }
                    return;
                }
            } else {
                ++chunks_reused;
            }
        } else {
            if (replayable) {
                ++chunks_reused;
            }
            // Retained presenting at the surface's own scale: a control the
            // engines should have described and did not is a hole.
            check_frame_hole(*control, local_frame.scale, logical_bounds, plane);
        }
        const std::shared_ptr<const detail::DisplayChunk>& held =
            transient ? transient_chunk : detail::ControlTreeAccess::root_display_chunk(*control);
        const detail::DisplayChunk* const shown_chunk = held && (transient || (*held).plane() == plane) ? held.get()
                                                                                                         : nullptr;
        // A chunk is culled and clipped by where it draws (E-4): its extent,
        // within its visual bounds, on both paths, so that the reference
        // path replays with the same clips.
        Rect drawn_intersection = paint_intersection;
        if (shown_chunk != nullptr && (*shown_chunk).extent().has_value()) {
            drawn_intersection =
                Rect::intersection(paint_intersection, frame_to_outer(local_frame, *(*shown_chunk).extent()));
        }
        const Rect local_damage = frame_to_inner(local_frame, drawn_intersection);
        // Nothing described, or nothing drawn here: nothing to show. Else
        // its chunk, in the frame batch, under its frame and the damage.
        if (shown_chunk != nullptr && !drawn_intersection.empty()) {
            batch_chunk(held, local_frame, drawn_intersection, local_damage);
        }
        if (!transient && shown_chunk != nullptr) {
            detail::ControlTreeAccess::root_last_painted_visual_outsets(*control) = current_outsets;
        }
        if (shown_chunk != nullptr) {
            ++painted_controls;
        }
        if (shown_chunk != nullptr && detail::ControlTreeAccess::paints_overlay(*control)) {
            overlay_source = held;
        }
    }
    if (detail::ControlTreeAccess::placed_plane(*control) == plane && frame_.transient_recording_scale <= 0.0) {
        detail::ControlTreeAccess::root_last_painted_effect_reach(*control) = effect_reach;
    }

    if (!child_intersection.empty()) {
        const ScaleFrame origin = children_frame_at(*control, local_frame);
        std::uint64_t revision = detail::ControlTreeAccess::children_revision_(*control);
        const std::uint64_t walk_start = revision;
        for (std::size_t position = 0U; position < detail::ControlTreeAccess::children_(*control).size();) {
            const Control::Ptr child = detail::ControlTreeAccess::children_(*control)[position];
            if (child && (*child).is_alive() && detail::ControlTreeAccess::parent_link_(*child) == control.get() &&
                detail::ControlTreeAccess::indexed_by(*child, segment()) && detail::ControlTreeAccess::added_at_revision_(*child) <= walk_start) {
                paint_recursive(child, origin, child_intersection, plane, visited_nodes,
                                painted_controls, consumed_invalidations, chunks_rebuilt,
                                chunks_reused);
            }
            position = next_child_position(*control, child.get(), position, revision);
        }
    }
    // The overlay, above the descendants and within the control's clip.
    if (detail::ControlTreeAccess::paints_overlay(*control) && detail::ControlTreeAccess::overlay_plane(*control) == plane &&
        !paint_intersection.empty() && (*control).is_alive() && detail::ControlTreeAccess::indexed_by(*control, segment()) &&
        detail::ControlTreeAccess::parent_(*control).lock().get() == retained_parent) {
        paint_overlay_of(control, retained_parent, local_frame, arranged, paint_intersection, overlay_source,
                         consumed_invalidations, chunks_rebuilt);
    }
    if (grouped) {
        batch_group_end();
    }
}

void SurfaceRoot::paint_overlay_of(const Control::Ptr& control, Control* const retained_parent,
                                   const ScaleFrame& local_frame, const Rect arranged, const Rect paint_intersection,
                                   std::shared_ptr<const detail::DisplayChunk> source,
                                   std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt) {
    const bool transient = frame_.transient_recording_scale > 0.0;
    // A control in the backplane was shown by the backplane's walk: its
    // chunk is the retained one, or, for a capture at another scale, one
    // recorded afresh.
    if (source == nullptr && transient) {
        const Rect logical_bounds{0.0, 0.0, arranged.width, arranged.height};
        if (!record_display_chunk(control, retained_parent, local_frame, detail::ControlTreeAccess::placed_plane(*control),
                                  logical_bounds, true, false, source, consumed_invalidations, chunks_rebuilt)) {
            return;
        }
    } else if (source == nullptr) {
        source = detail::ControlTreeAccess::root_display_chunk(*control);
    }
    if (source == nullptr || (*source).overlay() == nullptr) {
        return;
    }
    const std::shared_ptr<const detail::DisplayChunk>& overlay = (*source).overlay();
    Rect drawn = paint_intersection;
    if ((*overlay).extent().has_value()) {
        drawn = Rect::intersection(drawn, frame_to_outer(local_frame, *(*overlay).extent()));
    }
    if (drawn.empty()) {
        return;
    }
    batch_chunk(overlay, local_frame, drawn, frame_to_inner(local_frame, drawn));
}

std::uint64_t SurfaceRoot::display_cache_entries(const Control::Ptr& control) const noexcept {
    // Counted in fixed storage (the depth rule).
    std::uint64_t entries = 0U;
    detail::SubtreeWalk walk(*control);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        if (detail::ControlTreeAccess::root_display_chunk(*current)) {
            ++entries;
        }
    }
    return entries;
}

void SurfaceRoot::update_display_cache_metrics() noexcept {
    metrics_.set_display_cache(display_cache_entries_, frame_.cycle.display_generation());
}

void SurfaceRoot::recount_display_cache() noexcept {
    std::uint64_t entries = (root_ && detail::ControlTreeAccess::indexed_by(*root_, segment())) ? display_cache_entries(root_) : 0U;
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = (*overlay).overlay();
        if (overlay_root && detail::ControlTreeAccess::indexed_by(*overlay_root, segment())) {
            entries += display_cache_entries(overlay_root);
        }
    }
    display_cache_entries_ = entries;
    update_display_cache_metrics();
}

void SurfaceRoot::note_display_chunk_change(Control& control, bool had_chunk) noexcept {
    if (!detail::ControlTreeAccess::indexed_by(control, segment())) {
        return;
    }
    const bool has_chunk = detail::ControlTreeAccess::root_display_chunk(control) != nullptr;
    if (has_chunk && !had_chunk) {
        ++display_cache_entries_;
    }
    if (!has_chunk && had_chunk && display_cache_entries_ > 0U) {
        --display_cache_entries_;
    }
    // What the window's backplane image is made of (make_window_backplane).
    if (detail::ControlTreeAccess::placed_plane(control) == PaintPlane::backplane) {
        backplane_content_changed_ = true;
    }
    note_frame_plan_picture(control);
}

bool SurfaceRoot::backplane_entries_differ(const std::span<const detail::DrawEntry> before,
                                           const std::span<const detail::DrawEntry> after) noexcept {
    if (before.size() != after.size()) {
        return true;
    }
    for (std::size_t index = 0U; index < before.size(); ++index) {
        const detail::DrawEntry& was = before[index];
        const detail::DrawEntry& now = after[index];
        const bool same = was.kind == now.kind && was.slot_index == now.slot_index &&
                          was.generation == now.generation && was.frame.origin == now.frame.origin &&
                          was.frame.scale == now.frame.scale && was.visual == now.visual && was.clip == now.clip &&
                          was.reach == now.reach && was.group_bounds == now.group_bounds;
        if (!same) {
            return true;
        }
    }
    return false;
}

void SurfaceRoot::note_gesture_input_change(const Control& control) noexcept {
    if (!detail::ControlTreeAccess::indexed_by(control, segment())) {
        return;
    }
    if (detail::ControlTreeAccess::gesture_input_(control)) {
        ++gesture_input_controls_;
    } else if (gesture_input_controls_ > 0U) {
        --gesture_input_controls_;
    }
}

void SurfaceRoot::set_gesture_input(bool requested) noexcept { gesture_input_ = requested; }

bool SurfaceRoot::gesture_input_requested() const noexcept {
    const bool requested = gesture_input_ || gesture_input_controls_ > 0U;
    return requested;
}

void SurfaceRoot::compact_frame_requests() noexcept {
    for (const std::shared_ptr<gui_forms::detail::ScheduledFrameRequest>& request : frame_requests_) {
        if ((*request).kind == detail::FrameRequestKind::ui_timer ||
            (*request).kind == detail::FrameRequestKind::motion_clock ||
            (*request).kind == detail::FrameRequestKind::engine_idle) {
            continue;
        }
        const std::shared_ptr<gui_forms::Control> target = (*request).target.lock();
        if (!target || !(*target).is_alive() || !detail::ControlTreeAccess::indexed_by(*target, segment())) {
            (*request).disconnect();
        }
    }
    frame_requests_.forget_disconnected();
}

Rect SurfaceRoot::absolute_bounds_of(const Control& control) const {
    const ScaleFrame parent_frame = parent_frame_of(control);
    const Rect result = frame_to_outer(parent_frame, detail::ControlTreeAccess::arranged_bounds_(control));
    return result;
}

bool SurfaceRoot::arranged_in_window(const Control& control) const {
    if (detail::ControlTreeAccess::arranged_bounds_(control).empty()) {
        return false;
    }
    for (const Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        if (detail::ControlTreeAccess::arranged_bounds_(*ancestor).empty()) {
            return false;
        }
    }
    return true;
}

Rect SurfaceRoot::visual_bounds_of(const Control& control, Insets outsets) const {
    const ScaleFrame parent_frame = parent_frame_of(control);
    const Rect bounds = frame_to_outer(parent_frame, detail::ControlTreeAccess::arranged_bounds_(control));
    const Rect result = visual_bounds_at(bounds, outsets_at_scale(outsets, parent_frame.scale));
    return result;
}

void SurfaceRoot::resample_reports_after_routine(Control& control) {
    const detail::tracker::Own& own = detail::tracker::own_facts(detail::ControlTreeAccess::record(control));
    const bool held = own.reports_sampled;
    const Insets before = own.visual_outsets;
    sample_reports_and_view(control);
    const Insets after = own.visual_outsets;
    if (!held || before == after) {
        return;
    }
    if (detail::ControlTreeAccess::arranged_bounds_(control).empty()) {
        return;
    }
    const ScaleFrame parent_frame = parent_frame_of(control);
    const Rect placed = frame_to_outer(parent_frame, detail::ControlTreeAccess::arranged_bounds_(control));
    const Rect old_visual = visual_bounds_at(placed, outsets_at_scale(before, parent_frame.scale));
    const Rect new_visual = visual_bounds_at(placed, outsets_at_scale(after, parent_frame.scale));
    const Rect united = Rect::united(old_visual, new_visual);
    if (united.empty()) {
        return;
    }
    const DamageCauseScope cause(*this, InvalidationCause::control, &control, "resample_reports_after_routine");
    add_damage(united, detail::ControlTreeAccess::placed_plane(control));
    metrics_.record_requested_damage(united.area());
    touch_paint();
}

void SurfaceRoot::refresh_window_following_outsets(const bool mark_all) {
    if (!window_following_outsets_) {
        return;
    }
    const std::size_t count = segment_.slot_count();
    for (std::size_t index = 0U; index < count; ++index) {
        detail::tracker::Record* const record = segment_.record_at_index(static_cast<std::uint32_t>(index));
        if (record == nullptr) {
            continue;
        }
        Control& control = detail::ControlTreeAccess::control_of(*record);
        if (!detail::ControlTreeAccess::type_constants(control).outsets_follow_window) {
            continue;
        }
        if (mark_all) {
            mark_dirty(control, Dirty::paint);
            continue;
        }
        const Insets before = detail::tracker::own_facts(*record).visual_outsets;
        sample_reports_and_view(control);
        const Insets after = detail::tracker::own_facts(*record).visual_outsets;
        if (!(before == after)) {
            mark_dirty(control, Dirty::paint);
        }
    }
}

void SurfaceRoot::note_describe_owed(const Control& control) noexcept {
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
        return;
    }
    // Asked for while the engines describe: owed to the next frame.
    segment_.owe_description(detail::ControlTreeAccess::link_slot(control), describe_timing());
}

void SurfaceRoot::advance_frame_bits() {
    // A routine's touch in the last frame's describe is this frame's work.
    frame_.cycle.advance_frame();
    // The rectangles a routine asked to be painted while the engines
    // described (paint_rectangles) are this frame's damage now.
    // Drained (audit H1's class): a rectangle stays listed until placed.
    while (const Rect* const owed = frame_.next_frame_damage.front()) {
        add_damage_all_planes(*owed);
        frame_.next_frame_damage.pop_front(owed);
    }
    if (!segment_.descriptions_pending(detail::tracker::DescribeState::next)) {
        return;
    }
    frame_.engine_indices.clear();
    static_cast<void>(segment_.take_descriptions(detail::tracker::DescribeState::next, frame_.engine_indices));
    for (const std::uint32_t index : frame_.engine_indices) {
        detail::tracker::Record* const record = segment_.record_at_index(index);
        if (record == nullptr) {
            continue;
        }
        segment_.owe_description(detail::ControlTreeAccess::link_slot(detail::ControlTreeAccess::control_of(*record)),
                                 detail::tracker::DescribeTiming::this_frame);
    }
    frame_.engine_indices.clear();
}

void SurfaceRoot::note_resolve_owed(const Control& control) noexcept {
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
        return;
    }
    segment_.owe_resolve(detail::ControlTreeAccess::link_slot(control));
}

bool SurfaceRoot::hidden_now(const Control& control) const noexcept {
    const bool hidden = !control.visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(control);
    return hidden;
}

void SurfaceRoot::refresh_hidden(Control& control) {
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
        return;
    }
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    const bool now = hidden_now(control);
    if (segment_.shown_bit(slot, detail::tracker::ShownBit::hidden) == now) {
        return;
    }
    segment_.set_shown_bit(slot, detail::tracker::ShownBit::hidden, now);
    mark_draw_order_stale();
    // What the subtree drew leaves the screen, or what it draws comes back:
    // its descriptions may come out unchanged (collect then adds nothing),
    // or not be made at all while hidden (deferred), so the subtree's place
    // is the explicit region, where it was painted and where it is.
    add_subtree_damage(control.shared_from_this());
    touch_paint();
    if (!now) {
        restore_deferred(control);
    }
}

void SurfaceRoot::write_drawn_facts(Control& control, const double frame_scale, const bool out_of_view) noexcept {
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    // Described at the scale it is drawn at.
    if (!(detail::ControlTreeAccess::root_frame_scale(control) == frame_scale)) {
        detail::ControlTreeAccess::root_frame_scale(control) = frame_scale;
        note_describe_owed(control);
    }
    if (segment_.shown_bit(slot, detail::tracker::ShownBit::out_of_view) == out_of_view) {
        return;
    }
    segment_.set_shown_bit(slot, detail::tracker::ShownBit::out_of_view, out_of_view);
    if (out_of_view || !segment_.reveal_description(slot, describe_timing())) {
        return;
    }
    touch_paint();
}

void SurfaceRoot::restore_deferred(Control& top) noexcept {
    bool moved = false;
    detail::SubtreeWalk walk(top);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        if (!detail::ControlTreeAccess::indexed_by(*current, segment_)) {
            walk.skip_children();
            continue;
        }
        const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(*current);
        // A descendant that hides itself keeps its subtree deferred; one out
        // of view keeps its own (its children have clips of their own).
        if (current != &top && segment_.shown_bit(slot, detail::tracker::ShownBit::hidden)) {
            walk.skip_children();
            continue;
        }
        if (segment_.shown_bit(slot, detail::tracker::ShownBit::out_of_view)) {
            continue;
        }
        if (!segment_.reveal_description(slot, describe_timing())) {
            continue;
        }
        moved = true;
    }
    if (moved) {
        touch_paint();
    }
}

bool SurfaceRoot::shown_for_describe(const Control& control) const noexcept {
    // Out of view is the control's own: its clip in the draw order holds
    // every ancestor's child viewport (write_drawn_facts).
    if (segment_.shown_bit(detail::ControlTreeAccess::link_slot(control), detail::tracker::ShownBit::out_of_view)) {
        return false;
    }
    // Hidden is read from its inputs along the chain, not from the kept
    // hidden bits (which only detect a change, refresh_hidden): a bit left
    // stale by a missed write cannot defer a shown control, which the draw
    // would then show with its old description.
    for (const Control* current = &control; current != nullptr;
         current = detail::ControlTreeAccess::parent_link_(*current)) {
        if (hidden_now(*current)) {
            return false;
        }
    }
    return true;
}

double SurfaceRoot::frame_scale_from_parent(const Control& control) const noexcept {
    const Control* const parent = detail::ControlTreeAccess::parent_link_(control);
    if (parent == nullptr) {
        return &control == root_.get() ? root_frame_.scale : 1.0;
    }
    const double scale =
        detail::ControlTreeAccess::root_frame_scale(*parent) * detail::ControlTreeAccess::root_content_frame(*parent).scale;
    return scale;
}

void SurfaceRoot::sample_reports_and_view(Control& control) {
    const detail::tracker::Own& own = detail::tracker::own_facts(detail::ControlTreeAccess::record(control));
    const bool sampled_before = own.reports_sampled;
    const Rect viewport_before = own.child_viewport;
    const Insets outsets_before = own.visual_outsets;
    detail::ControlTreeAccess::sample_geometry_reports(control);
    // Either moves the draw entries of the control's subtree, and with them
    // the out_of_view bits the build writes (write_drawn_facts).
    if (!sampled_before || !(own.child_viewport == viewport_before) || !(own.visual_outsets == outsets_before)) {
        mark_draw_geometry_stale(control);
    }
}

void SurfaceRoot::refresh_frame_scale(Control& top) noexcept {
    detail::SubtreeWalk walk(top);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        if (!detail::ControlTreeAccess::indexed_by(*current, segment_)) {
            walk.skip_children();
            continue;
        }
        const double scale = frame_scale_from_parent(*current);
        if (detail::ControlTreeAccess::root_frame_scale(*current) == scale) {
            continue;
        }
        detail::ControlTreeAccess::root_frame_scale(*current) = scale;
        note_describe_owed(*current);
        mark_draw_geometry_stale(*current);
    }
}

void SurfaceRoot::check_frame_hole(const Control& control, const double frame_scale, const Rect logical_bounds,
                                   const PaintPlane plane) const {
    if (!detail::published_checking()) {
        return;
    }
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(control);
    const detail::tracker::DescribeState described = segment_.describe_state(detail::ControlTreeAccess::link_slot(control));
    const bool owed = described == detail::tracker::DescribeState::owed;
    const bool deferred = described == detail::tracker::DescribeState::deferred;
    const bool missing = chunk == nullptr || (*chunk).plane() != plane;
    const bool resized = !missing && !((*chunk).logical_bounds() == logical_bounds);
    const bool rescaled = !missing && !(detail::ControlTreeAccess::root_recorded_frame_scale(control) == frame_scale);
    if (!(owed || deferred || missing || resized || rescaled)) {
        return;
    }
    // A control that paints no content shows nothing either way; one being
    // initialized keeps its last description by design.
    if (!detail::ControlTreeAccess::type_constants(control).paints_content ||
        detail::ControlTreeAccess::initializing(control)) {
        return;
    }
    std::string message = "published checking: control '";
    message += control.stable_id().value();
    message += "' is drawn with no current description:";
    if (missing) {
        message += " no chunk for its plane;";
    }
    if (resized) {
        message += " a chunk at another size;";
    }
    if (rescaled) {
        message += " a chunk at another frame scale;";
    }
    if (owed) {
        message += " its description owed;";
    }
    if (deferred) {
        message += " its description deferred;";
    }
    detail::fail_fast("surface_root.frame_hole", message);
}

// The kept draw order (the draw engine, D-2, D-2b). ------------------------

namespace {

// The clip a root's entries start under: no ancestor's viewport cuts them.
constexpr Rect unbounded_draw_clip{-1.0e9, -1.0e9, 2.0e9, 2.0e9};

// A hot row's box (DrawHot): window coordinates as float, grown outward by
// one logical unit so that the float rounding of an edge never moves it
// inward; an empty rectangle is the empty box.
void set_draw_box(detail::DrawHot& hot, const Rect rectangle) noexcept {
    if (rectangle.empty()) {
        hot.left = std::numeric_limits<float>::infinity();
        hot.top = std::numeric_limits<float>::infinity();
        hot.right = -std::numeric_limits<float>::infinity();
        hot.bottom = -std::numeric_limits<float>::infinity();
        return;
    }
    hot.left = static_cast<float>(rectangle.x) - 1.0F;
    hot.top = static_cast<float>(rectangle.y) - 1.0F;
    hot.right = static_cast<float>(rectangle.right()) + 1.0F;
    hot.bottom = static_cast<float>(rectangle.bottom()) + 1.0F;
}

// `into`'s box widened to hold `other`'s (an empty box widens nothing).
void unite_draw_box(detail::DrawHot& into, const detail::DrawHot& other) noexcept {
    into.left = std::min(into.left, other.left);
    into.top = std::min(into.top, other.top);
    into.right = std::max(into.right, other.right);
    into.bottom = std::max(into.bottom, other.bottom);
}

// `hot`'s box grown by `reach` on every side (an empty box stays empty).
void grow_draw_box(detail::DrawHot& hot, const double reach) noexcept {
    const float grown = static_cast<float>(reach);
    hot.left = hot.left - grown;
    hot.top = hot.top - grown;
    hot.right = hot.right + grown;
    hot.bottom = hot.bottom + grown;
}

// The hot row stays 24 bytes: four floats, the skip, the kind and the
// reserved bytes, no padding.
static_assert(sizeof(detail::DrawHot) == 24U, "a hot row is 24 bytes");

// Whether `region` meets the box: the scan's one test per entry.
bool draw_box_meets(const detail::DrawHot& hot, const Rect region) noexcept {
    const bool meets = region.x < static_cast<double>(hot.right) && static_cast<double>(hot.left) < region.right() &&
                       region.y < static_cast<double>(hot.bottom) && static_cast<double>(hot.top) < region.bottom();
    return meets;
}

// Whether the box holds all of `rectangle`: the cover search's test.
bool draw_box_contains(const detail::DrawHot& hot, const Rect rectangle) noexcept {
    const bool contains = static_cast<double>(hot.left) <= rectangle.x &&
                          rectangle.right() <= static_cast<double>(hot.right) &&
                          static_cast<double>(hot.top) <= rectangle.y &&
                          rectangle.bottom() <= static_cast<double>(hot.bottom);
    return contains;
}

// The rectangle holding every one of `rectangles` (none: empty).
Rect united_rectangles(const std::span<const Rect> rectangles) noexcept {
    Rect united{};
    for (const Rect rectangle : rectangles) {
        united = united.empty() ? rectangle : Rect::united(united, rectangle);
    }
    return united;
}

} // namespace

void SurfaceRoot::refresh_content_effect(Control& control) {
    const std::shared_ptr<const PaintGroupEffect> before = control.shown_content_effect();
    detail::ControlTreeAccess::refresh_theme_content_effect(control);
    const std::shared_ptr<const PaintGroupEffect>& after = control.shown_content_effect();
    // A group gained or lost is a change of the draw order's structure.
    if ((after != nullptr) != (before != nullptr)) {
        mark_draw_order_stale();
    }
    if (after != before) {
        damage_content_effect(control);
    }
}

void SurfaceRoot::damage_content_effect(const Control& control) {
    // The reference path places a paint mark's damage at the settle already.
    if (!detail::retained_presenting()) {
        return;
    }
    const Rect bounds = paint_damage_bounds_of(control);
    if (bounds.empty()) {
        return;
    }
    const DamageCauseScope cause(*this, InvalidationCause::control, &control, "damage_content_effect");
    add_damage(bounds, detail::ControlTreeAccess::placed_plane(control));
    metrics_.record_requested_damage(bounds.area());
}

void SurfaceRoot::mark_draw_geometry_stale(const Control& control) noexcept {
    // A structural change pending builds whole anyway.
    if (frame_.draw_validity.whole_stale()) {
        return;
    }
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
        frame_.draw_validity.mark_whole();
        return;
    }
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    if (frame_.draw_validity.current()) {
        frame_.draw_validity.mark_subtree(slot);
        return;
    }
    if (frame_.draw_validity.subtree_slot() == slot) {
        return;
    }
    detail::tracker::Record* const record = segment_.record_at(frame_.draw_validity.subtree_slot());
    if (record == nullptr) {
        frame_.draw_validity.mark_whole();
        return;
    }
    // The nearest common ancestor of the two: count each one's depth, lift
    // the deeper to the other's, then lift both until they meet.
    const Control* first = &detail::ControlTreeAccess::control_of(*record);
    const Control* second = &control;
    std::size_t first_depth = 0U;
    std::size_t second_depth = 0U;
    for (const Control* level = first; level != nullptr; level = detail::ControlTreeAccess::parent_link_(*level)) {
        ++first_depth;
    }
    for (const Control* level = second; level != nullptr; level = detail::ControlTreeAccess::parent_link_(*level)) {
        ++second_depth;
    }
    while (first_depth > second_depth) {
        first = detail::ControlTreeAccess::parent_link_(*first);
        --first_depth;
    }
    while (second_depth > first_depth) {
        second = detail::ControlTreeAccess::parent_link_(*second);
        --second_depth;
    }
    while (first != second && first != nullptr && second != nullptr) {
        first = detail::ControlTreeAccess::parent_link_(*first);
        second = detail::ControlTreeAccess::parent_link_(*second);
    }
    if (first == nullptr || first != second || !detail::ControlTreeAccess::indexed_by(*first, segment_)) {
        frame_.draw_validity.mark_whole();
        return;
    }
    frame_.draw_validity.widen_subtree(detail::ControlTreeAccess::link_slot(*first));
}

void SurfaceRoot::refresh_draw_order() {
    if (frame_.draw_validity.subtree_stale()) {
        const bool rewritten = rewrite_draw_subtree();
        frame_.draw_validity.subtree_rewritten(rewritten);
        if (rewritten) {
            return;
        }
    }
    if (!frame_.draw_validity.whole_stale()) {
        return;
    }
    frame_.draw_validity.rebuilt();
    // The backplane plane's entries as they were, to tell whether the
    // rebuild changed what its image is made of (make_window_backplane).
    const std::vector<detail::DrawEntry>& backplane_entries = frame_.draw_order[paint_plane_index(PaintPlane::backplane)];
    backplane_entries_before_.assign(backplane_entries.begin(), backplane_entries.end());
    // The plan is placed whole from the new lists (refresh_frame_plan).
    if (frame_.frame_plan) {
        (*frame_.frame_plan).whole = true;
        (*frame_.frame_plan).ranges.clear();
    }
    for (std::vector<detail::DrawEntry>& entries : frame_.draw_order) {
        entries.clear();
    }
    for (std::vector<detail::DrawHot>& hot : frame_.draw_hot) {
        hot.clear();
    }
    frame_.overlay_draw_order.clear();
    frame_.overlay_draw_hot.clear();
    detail::DrawListTargets lists{};
    for (std::size_t plane = 0U; plane < paint_plane_count; ++plane) {
        lists.cold[plane] = &frame_.draw_order[plane];
        lists.hot[plane] = &frame_.draw_hot[plane];
    }
    if (root_ && (*root_).is_alive() && detail::ControlTreeAccess::indexed_by(*root_, segment_)) {
        append_draw_entries(*root_, parent_frame_of(*root_), unbounded_draw_clip, 0x7U, lists);
    }
    // The overlays in opening order, each whole in one plane before the
    // next (the order the frame composites them in).
    detail::DrawListTargets overlay_lists{};
    for (std::size_t plane = 0U; plane < paint_plane_count; ++plane) {
        overlay_lists.cold[plane] = &frame_.overlay_draw_order;
        overlay_lists.hot[plane] = &frame_.overlay_draw_hot;
    }
    frame_.overlay_draw_segments.clear();
    for (const std::shared_ptr<detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = overlay ? (*overlay).overlay() : Control::Ptr{};
        if (!overlay_root || !(*overlay_root).is_alive() ||
            !detail::ControlTreeAccess::indexed_by(*overlay_root, segment_)) {
            continue;
        }
        for (std::size_t plane = 0U; plane < paint_plane_count; ++plane) {
            const std::size_t segment_begin = frame_.overlay_draw_order.size();
            append_draw_entries(*overlay_root, parent_frame_of(*overlay_root), unbounded_draw_clip,
                                static_cast<std::uint8_t>(1U << plane), overlay_lists);
            if (frame_.overlay_draw_order.size() > segment_begin) {
                frame_.overlay_draw_segments.push_back(
                    detail::DrawSegment{static_cast<PaintPlane>(plane), static_cast<std::uint32_t>(segment_begin),
                                        static_cast<std::uint32_t>(frame_.overlay_draw_order.size())});
            }
        }
    }
    for (std::size_t plane = 0U; plane < paint_plane_count; ++plane) {
        compute_draw_boxes(frame_.draw_order[plane], frame_.draw_hot[plane], 0U, frame_.draw_order[plane].size());
    }
    compute_draw_boxes(frame_.overlay_draw_order, frame_.overlay_draw_hot, 0U, frame_.overlay_draw_order.size());
    if (backplane_entries_differ(backplane_entries_before_, frame_.draw_order[paint_plane_index(PaintPlane::backplane)])) {
        backplane_content_changed_ = true;
    }
    // Each slot's entry, for collect and the rewrites.
    frame_.draw_entry_list.assign(segment_.slot_count(), static_cast<std::uint8_t>(paint_plane_count));
    frame_.draw_entry_index.assign(segment_.slot_count(), detail::no_draw_entry);
    for (std::size_t list = 0U; list <= paint_plane_count; ++list) {
        const std::vector<detail::DrawEntry>& entries = list < paint_plane_count ? frame_.draw_order[list] : frame_.overlay_draw_order;
        for (std::size_t index = 0U; index < entries.size(); ++index) {
            const detail::DrawEntry& entry = entries[index];
            if (entry.kind != detail::DrawEntryKind::control || entry.slot_index >= frame_.draw_entry_index.size()) {
                continue;
            }
            frame_.draw_entry_list[entry.slot_index] = static_cast<std::uint8_t>(list);
            frame_.draw_entry_index[entry.slot_index] = static_cast<std::uint32_t>(index);
        }
    }
}

std::uint32_t SurfaceRoot::draw_entry_index_of(const Control& control, std::size_t& list) const noexcept {
    list = paint_plane_count;
    if (!detail::ControlTreeAccess::indexed_by(control, segment_)) {
        return detail::no_draw_entry;
    }
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    if (slot.index >= frame_.draw_entry_index.size() || frame_.draw_entry_index[slot.index] == detail::no_draw_entry) {
        return detail::no_draw_entry;
    }
    list = frame_.draw_entry_list[slot.index];
    const std::vector<detail::DrawEntry>& entries = list < paint_plane_count ? frame_.draw_order[list] : frame_.overlay_draw_order;
    const std::uint32_t index = frame_.draw_entry_index[slot.index];
    if (index >= entries.size() || entries[index].generation != slot.generation ||
        entries[index].slot_index != slot.index) {
        return detail::no_draw_entry;
    }
    return index;
}

const detail::DrawEntry* SurfaceRoot::draw_entry_of(const Control& control) const noexcept {
    if (!frame_.draw_validity.current()) {
        return nullptr;
    }
    std::size_t list = paint_plane_count;
    const std::uint32_t index = draw_entry_index_of(control, list);
    if (index == detail::no_draw_entry) {
        return nullptr;
    }
    const std::vector<detail::DrawEntry>& entries = list < paint_plane_count ? frame_.draw_order[list] : frame_.overlay_draw_order;
    return &entries[index];
}

bool SurfaceRoot::rewrite_draw_subtree() {
    detail::tracker::Record* const record = segment_.record_at(frame_.draw_validity.subtree_slot());
    if (record == nullptr) {
        return false;
    }
    Control& subtree = detail::ControlTreeAccess::control_of(*record);
    std::size_t list = paint_plane_count;
    const std::uint32_t entry_index = draw_entry_index_of(subtree, list);
    // The overlays' list interleaves planes per overlay: built whole.
    if (entry_index == detail::no_draw_entry || list >= paint_plane_count) {
        return false;
    }
    std::vector<detail::DrawEntry>& cold = frame_.draw_order[list];
    std::vector<detail::DrawHot>& hot = frame_.draw_hot[list];
    // The range: the subtree's group, when it has one, or its entry, to its
    // skip.
    std::size_t begin = entry_index;
    if (begin > 0U) {
        // The entry just before the subtree's: its group's begin, if any.
        const detail::DrawEntry& before = std::span<const detail::DrawEntry>(cold).first(begin).back();
        if (before.kind == detail::DrawEntryKind::group_begin && before.slot_index == cold[entry_index].slot_index) {
            --begin;
        }
    }
    const std::size_t end = hot[begin].skip;
    // Where the subtree is placed: its parent's children frame, from the
    // parent's own entry (as the whole build composes it), else the walk.
    ScaleFrame parent_frame{};
    Control* const parent = detail::ControlTreeAccess::parent_link_(subtree);
    std::size_t parent_list = paint_plane_count;
    const std::uint32_t parent_index = parent != nullptr ? draw_entry_index_of(*parent, parent_list)
                                                         : detail::no_draw_entry;
    if (parent != nullptr && parent_index != detail::no_draw_entry) {
        const std::vector<detail::DrawEntry>& parent_entries =
            parent_list < paint_plane_count ? frame_.draw_order[parent_list] : frame_.overlay_draw_order;
        parent_frame = children_frame_at(*parent, parent_entries[parent_index].frame);
    } else if (parent == nullptr) {
        parent_frame = parent_frame_of(subtree);
    } else {
        return false;
    }
    detail::DrawListTargets scratch{};
    for (std::size_t plane = 0U; plane < paint_plane_count; ++plane) {
        frame_.draw_scratch_cold[plane].clear();
        frame_.draw_scratch_hot[plane].clear();
        scratch.cold[plane] = &frame_.draw_scratch_cold[plane];
        scratch.hot[plane] = &frame_.draw_scratch_hot[plane];
    }
    append_draw_entries(subtree, parent_frame, cold[entry_index].clip, 0x7U, scratch);
    // The same entries, in this list alone: else the structure changed.
    for (std::size_t plane = 0U; plane < paint_plane_count; ++plane) {
        if (plane != list && !frame_.draw_scratch_cold[plane].empty()) {
            return false;
        }
    }
    const std::vector<detail::DrawEntry>& written = frame_.draw_scratch_cold[list];
    const std::vector<detail::DrawHot>& written_hot = frame_.draw_scratch_hot[list];
    if (written.size() != end - begin) {
        return false;
    }
    // The range in place, entry for entry beside what was written.
    const std::span<detail::DrawEntry> range = std::span<detail::DrawEntry>(cold).subspan(begin, written.size());
    const std::span<detail::DrawHot> range_hot = std::span<detail::DrawHot>(hot).subspan(begin, written.size());
    for (std::size_t offset = 0U; offset < written.size(); ++offset) {
        const detail::DrawEntry& was = range[offset];
        const detail::DrawEntry& now = written[offset];
        if (was.kind != now.kind || was.slot_index != now.slot_index || was.generation != now.generation) {
            return false;
        }
    }
    // Copied over the range, its indices moved to the range's start.
    const std::uint32_t base = static_cast<std::uint32_t>(begin);
    for (std::size_t offset = 0U; offset < written.size(); ++offset) {
        detail::DrawEntry entry = written[offset];
        if (entry.other_end != detail::no_draw_entry) {
            entry.other_end = entry.other_end + base;
        }
        detail::DrawHot row = written_hot[offset];
        row.skip = row.skip + base;
        range[offset] = entry;
        range_hot[offset] = row;
    }
    compute_draw_boxes(cold, hot, begin, end);
    frame_.pass.entries_written(written.size());
    // A backplane subtree moved: what the window's backplane image is made
    // of changed (make_window_backplane).
    if (list == paint_plane_index(PaintPlane::backplane)) {
        backplane_content_changed_ = true;
    }
    // The plan places the same range again.
    note_frame_plan_range(list, begin, end);
    // Its ancestors' boxes widened to hold its own (never narrowed: a box
    // may stay larger than it needs, never smaller).
    detail::DrawHot carried = hot[begin];
    for (Control* level = parent; level != nullptr; level = detail::ControlTreeAccess::parent_link_(*level)) {
        std::size_t level_list = paint_plane_count;
        const std::uint32_t level_index = draw_entry_index_of(*level, level_list);
        if (level_index == detail::no_draw_entry || level_list != list) {
            continue;
        }
        unite_draw_box(hot[level_index], carried);
        carried = hot[level_index];
        if (level_index == 0U) {
            continue;
        }
        // The entry just before the level's: its group's begin, if any.
        const detail::DrawEntry& group = std::span<const detail::DrawEntry>(cold).first(level_index).back();
        if (group.kind == detail::DrawEntryKind::group_begin && group.slot_index == cold[level_index].slot_index) {
            detail::DrawHot& group_hot = std::span<detail::DrawHot>(hot).first(level_index).back();
            detail::DrawHot grown = carried;
            grow_draw_box(grown, group.reach);
            unite_draw_box(group_hot, grown);
            carried = group_hot;
            // The group's box, which the plan holds, may have grown.
            note_frame_plan_range(list, level_index - 1U, level_index);
        }
    }
    return true;
}

void SurfaceRoot::compute_draw_boxes(const std::vector<detail::DrawEntry>& cold, std::vector<detail::DrawHot>& hot,
                                     const std::size_t begin, const std::size_t end) noexcept {
    for (std::size_t index = end; index > begin; --index) {
        const std::size_t at = index - 1U;
        const detail::DrawEntry& entry = cold[at];
        detail::DrawHot& row = hot[at];
        if (entry.kind == detail::DrawEntryKind::group_end) {
            set_draw_box(row, Rect{});
        } else if (entry.kind == detail::DrawEntryKind::group_begin) {
            // Its owner's control entry follows it.
            const detail::DrawHot owner = hot[at + 1U];
            row.left = owner.left;
            row.top = owner.top;
            row.right = owner.right;
            row.bottom = owner.bottom;
            grow_draw_box(row, entry.reach);
        } else {
            set_draw_box(row, Rect::intersection(entry.clip, entry.visual));
            // Its subtree's top entries, each holding its own subtree.
            std::size_t child = at + 1U;
            while (child < row.skip) {
                unite_draw_box(row, hot[child]);
                child = hot[child].skip;
            }
        }
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 320 bytes per level
void SurfaceRoot::append_draw_entries(Control& control, const ScaleFrame& parent_frame, const Rect clip,
                                      const std::uint8_t planes, const detail::DrawListTargets& lists) {
    if (!control.is_alive() || !detail::ControlTreeAccess::indexed_by(control, segment_) || hidden_now(control)) {
        return;
    }
    const Rect bounds = placed_bounds(control, parent_frame);
    const ScaleFrame local = local_frame_at(control, parent_frame);
    const Insets outsets = detail::ControlTreeAccess::effective_visual_outsets(control);
    const Rect visual = visual_bounds_at(bounds, outsets_at_scale(outsets, local.scale));
    const Rect child_viewport = frame_to_outer(local, detail::ControlTreeAccess::child_viewport_rectangle(control));
    // What describing reads of it, from this entry's own facts: the draw
    // below tests a rectangle against clip and visual, so a control whose
    // visual misses its clip is never drawn, and is not described.
    write_drawn_facts(control, local.scale, Rect::intersection(clip, visual).empty());
    const PaintPlane plane = detail::ControlTreeAccess::placed_plane(control);
    const std::size_t plane_index = paint_plane_index(plane);
    const bool included = (planes & (1U << plane_index)) != 0U;
    const std::shared_ptr<const PaintGroupEffect> effect = painted_content_effect(control);
    const double reach = effect ? paint_group_effect_reach(*effect) : 0.0;
    const detail::tracker::Slot slot = detail::ControlTreeAccess::link_slot(control);
    std::vector<detail::DrawEntry>& entries = *lists.cold[plane_index];
    std::vector<detail::DrawHot>& hot = *lists.hot[plane_index];
    std::size_t group_begin = 0U;
    std::size_t own = 0U;
    const bool grouped = included && effect != nullptr;
    if (grouped) {
        detail::DrawEntry begin{};
        begin.kind = detail::DrawEntryKind::group_begin;
        begin.plane = plane;
        begin.slot_index = slot.index;
        begin.generation = slot.generation;
        begin.frame = local;
        begin.visual = visual;
        begin.clip = clip;
        begin.reach = reach;
        begin.group_bounds = Rect::united(visual, child_viewport);
        group_begin = entries.size();
        entries.push_back(begin);
        detail::DrawHot begin_hot{};
        begin_hot.kind = detail::DrawEntryKind::group_begin;
        hot.push_back(begin_hot);
    }
    if (included) {
        detail::DrawEntry entry{};
        entry.kind = detail::DrawEntryKind::control;
        entry.plane = plane;
        entry.slot_index = slot.index;
        entry.generation = slot.generation;
        entry.frame = local;
        entry.visual = visual;
        entry.clip = clip;
        entry.outsets = outsets;
        entry.reach = reach;
        own = entries.size();
        entries.push_back(entry);
        detail::DrawHot entry_hot{};
        entry_hot.kind = detail::DrawEntryKind::control;
        hot.push_back(entry_hot);
    }
    const ScaleFrame origin = children_frame_at(control, local);
    const Rect child_clip = Rect::intersection(clip, child_viewport);
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (!child || detail::ControlTreeAccess::parent_link_(*child) != &control) {
            continue;
        }
        append_draw_entries(*child, origin, child_clip, planes, lists);
    }
    // Its overlay (Control::paints_overlay), after its descendants, in the
    // overlay's plane: inside its subtree and its group when that plane is
    // its own.
    if (detail::ControlTreeAccess::paints_overlay(control)) {
        const PaintPlane overlay_plane = detail::ControlTreeAccess::overlay_plane(control);
        const std::size_t overlay_index = paint_plane_index(overlay_plane);
        if ((planes & (1U << overlay_index)) != 0U) {
            std::vector<detail::DrawEntry>& overlay_entries = *lists.cold[overlay_index];
            std::vector<detail::DrawHot>& overlay_hot = *lists.hot[overlay_index];
            detail::DrawEntry entry{};
            entry.kind = detail::DrawEntryKind::overlay;
            entry.plane = overlay_plane;
            entry.slot_index = slot.index;
            entry.generation = slot.generation;
            entry.frame = local;
            entry.visual = visual;
            entry.clip = clip;
            entry.outsets = outsets;
            const std::uint32_t placed = static_cast<std::uint32_t>(overlay_entries.size());
            if (included) {
                entries[own].other_end = placed;
            }
            overlay_entries.push_back(entry);
            detail::DrawHot entry_hot{};
            entry_hot.kind = detail::DrawEntryKind::overlay;
            entry_hot.skip = placed + 1U;
            overlay_hot.push_back(entry_hot);
        }
    }
    // Its subtree in this list ends here (before its group's end).
    if (included) {
        hot[own].skip = static_cast<std::uint32_t>(entries.size());
    }
    if (grouped) {
        detail::DrawEntry end{};
        end.kind = detail::DrawEntryKind::group_end;
        end.plane = plane;
        end.slot_index = slot.index;
        end.generation = slot.generation;
        end.other_end = static_cast<std::uint32_t>(group_begin);
        entries[group_begin].other_end = static_cast<std::uint32_t>(entries.size());
        detail::DrawHot end_hot{};
        end_hot.kind = detail::DrawEntryKind::group_end;
        end_hot.skip = static_cast<std::uint32_t>(entries.size() + 1U);
        entries.push_back(end);
        hot.push_back(end_hot);
        hot[group_begin].skip = static_cast<std::uint32_t>(entries.size());
    }
}

Control* SurfaceRoot::draw_entry_control(const detail::DrawEntry& entry) const noexcept {
    detail::tracker::Record* const record = segment_.record_at(detail::tracker::Slot{entry.slot_index, entry.generation});
    if (record == nullptr) {
        return nullptr;
    }
    Control* const control = &detail::ControlTreeAccess::control_of(*record);
    return control;
}

std::uint32_t SurfaceRoot::draw_cover_start(const std::vector<detail::DrawEntry>& entries,
                                            const std::vector<detail::DrawHot>& hot, const PaintPlane plane,
                                            const Rect rectangle) const {
    std::uint32_t start = detail::no_draw_entry;
    std::size_t index = 0U;
    while (index < entries.size()) {
        const detail::DrawHot& row = hot[index];
        // No cover lies inside a group, nor is a control with an effect one
        // (find_paint_cover's rules): a group is passed whole. A subtree
        // whose box does not hold the rectangle holds no candidate.
        if (row.kind != detail::DrawEntryKind::control || !draw_box_contains(row, rectangle)) {
            index = row.skip;
            continue;
        }
        const detail::DrawEntry& entry = entries[index];
        const Control* const control = entry.clip.contains(rectangle) ? draw_entry_control(entry) : nullptr;
        if (control != nullptr) {
            // A current chunk only, as find_paint_cover takes it.
            const Rect arranged = (*control).committed_arranged_bounds();
            const Rect logical{0.0, 0.0, arranged.width, arranged.height};
            const std::shared_ptr<const detail::DisplayChunk>& chunk =
                detail::ControlTreeAccess::root_display_chunk(*control);
            const bool current = chunk && (*chunk).plane() == plane && (*chunk).logical_bounds() == logical &&
                                 detail::ControlTreeAccess::root_recorded_frame_scale(*control) == entry.frame.scale &&
                                 !has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::paint);
            if (current && (*chunk).opaque_cover()) {
                const Rect window_cover = frame_to_outer(entry.frame, *(*chunk).opaque_cover());
                const bool aligned = !(*chunk).opaque_cover_seamed() || device_aligned_rect(window_cover, scale_);
                const Rect placed{entry.frame.origin.x, entry.frame.origin.y, arranged.width * entry.frame.scale,
                                  arranged.height * entry.frame.scale};
                const Rect covered = Rect::intersection(window_cover, placed);
                if (aligned && !covered.empty() && cover_spans(covered, rectangle, scale_, client_extent_.size())) {
                    start = static_cast<std::uint32_t>(index);
                }
            }
            // A live surface whose newest frame covers the rectangle this
            // frame starts the plane's draw as any cover does: the backplane
            // and the entries beneath it are not drawn there. Glass samples
            // the backplane image (replay_backplane_subtree), which this
            // does not touch.
            if (chunk && (*chunk).live_surface_placement()) {
                const Rect live = live_surface_window_cover(entry, *control, *chunk);
                if (!live.empty() && cover_spans(live, rectangle, scale_, client_extent_.size())) {
                    start = static_cast<std::uint32_t>(index);
                }
            }
        }
        ++index;
    }
    return start;
}

Rect SurfaceRoot::live_surface_window_cover(const detail::DrawEntry& entry, const Control& control,
                                            const detail::DisplayChunk& chunk) const {
    const Rect nothing{};
    if (frame_.frame_host_painter == nullptr) {
        return nothing;
    }
    const std::optional<detail::LiveSurfacePlacement>& placement = chunk.live_surface_placement();
    if (!placement || (*placement).command >= chunk.commands().size()) {
        return nothing;
    }
    // A current chunk only, as draw_cover_start takes one: its commands are
    // what the batch draws for the entry.
    const Rect arranged = control.committed_arranged_bounds();
    const Rect logical{0.0, 0.0, arranged.width, arranged.height};
    const bool current = chunk.plane() == entry.plane && chunk.logical_bounds() == logical &&
                         detail::ControlTreeAccess::root_recorded_frame_scale(control) == entry.frame.scale &&
                         !has_dirty(detail::ControlTreeAccess::root_dirty(control), Dirty::paint);
    if (!current) {
        return nothing;
    }
    const detail::DisplayCommand& command = chunk.commands()[(*placement).command];
    const Rect destination{command.rect.x + (*placement).offset.x, command.rect.y + (*placement).offset.y,
                           command.rect.width, command.rect.height};
    // The host painter is in its base state during Gather: asked in window
    // coordinates, it answers for the newest frame now (promised opaque,
    // opacity one, a scale and translation) and holds no frame.
    Rect cover = (*frame_.frame_host_painter).live_surface_cover(command.live_surface, frame_to_outer(entry.frame, destination),
                                                           command.scalar);
    if (cover.empty()) {
        return nothing;
    }
    if ((*placement).clipped) {
        cover = Rect::intersection(cover, frame_to_outer(entry.frame, (*placement).clip));
    }
    const Rect placed{entry.frame.origin.x, entry.frame.origin.y, arranged.width * entry.frame.scale,
                      arranged.height * entry.frame.scale};
    cover = Rect::intersection(Rect::intersection(cover, placed), entry.clip);
    return cover;
}

namespace {

// The chunk an entry draws of `control`, held by the control: its chunk for
// its control entry, that chunk's overlay for its overlay entry; null for a
// group's ends and for an overlay entry of a control holding no chunk.
// Borrowed until the control's chunk is next replaced.
const std::shared_ptr<const detail::DisplayChunk>* entry_chunk(const detail::DrawEntry& entry,
                                                               const Control& control) noexcept {
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(control);
    if (entry.kind == detail::DrawEntryKind::control) {
        return &chunk;
    }
    if (entry.kind == detail::DrawEntryKind::overlay && chunk != nullptr) {
        return &(*chunk).overlay();
    }
    return nullptr;
}

} // namespace

void SurfaceRoot::draw_entry(const detail::DrawEntry& entry, Control& control, const Rect window_rectangle,
                             std::uint64_t& painted_controls) {
    const bool own = entry.kind == detail::DrawEntryKind::control;
    if (own) {
        const Rect arranged = control.committed_arranged_bounds();
        const Rect logical_bounds{0.0, 0.0, arranged.width, arranged.height};
        check_frame_hole(control, entry.frame.scale, logical_bounds, entry.plane);
    }
    const std::shared_ptr<const detail::DisplayChunk>* const held = entry_chunk(entry, control);
    if (held == nullptr || !*held || (*(*held)).plane() != entry.plane) {
        return;
    }
    const std::shared_ptr<const detail::DisplayChunk>& chunk = *held;
    const detail::DisplayChunk& shown = *chunk;
    Rect drawn = window_rectangle;
    if (shown.extent().has_value()) {
        drawn = Rect::intersection(drawn, frame_to_outer(entry.frame, *shown.extent()));
    }
    // The control's own entry counts it as painted; its overlay's does not
    // count it again.
    if (own) {
        detail::ControlTreeAccess::root_last_painted_visual_outsets(control) = entry.outsets;
        ++painted_controls;
    }
    // Reused: recorded before this frame began (frame_.cycle.generation_floor()).
    if (shown.info().generation <= frame_.cycle.generation_floor()) {
        frame_.pass.chunk_reused();
    }
    if (drawn.empty()) {
        return;
    }
    batch_chunk(chunk, entry.frame, drawn, frame_to_inner(entry.frame, drawn));
}

namespace {

// The draw's region stack inside nested groups: the region each open
// group's entries are tested against (the damage grown by every open
// group's reach). Bounded by the tree's depth.
class DrawRegions final {
public:
    DrawRegions() noexcept { static_cast<void>(open_.push(Rect{})); }

    // One region open: `base`.
    void reset(const Rect base) noexcept {
        open_.clear();
        static_cast<void>(open_.push(base));
    }
    // The innermost open region (at least the base is open).
    [[nodiscard]] Rect current() const noexcept { return *open_.last(); }
    // Whether another group can open; a full stack passes the group whole.
    [[nodiscard]] bool full() const noexcept { return open_.full(); }
    void open(const Rect grown) noexcept { static_cast<void>(open_.push(grown)); }
    // A group's end: back to the enclosing region; the base stays open.
    void close() noexcept {
        if (open_.count() > 1U) {
            open_.remove_last();
        }
    }

private:
    stxlib::InlineVector<Rect, maximum_control_tree_depth + 2U> open_{};
};

} // namespace

void SurfaceRoot::draw_entries(const std::vector<detail::DrawEntry>& entries, const std::vector<detail::DrawHot>& hot,
                               const std::size_t begin, const std::size_t end, const std::span<const Rect> rectangles,
                               const std::span<const std::uint32_t> starts, std::uint64_t& scanned,
                               std::uint64_t& painted_controls) {
    if (begin >= end || rectangles.empty()) {
        return;
    }
    bool groups = false;
    std::size_t first = end;
    for (std::size_t rectangle = 0U; rectangle < rectangles.size(); ++rectangle) {
        first = std::min(first, static_cast<std::size_t>(starts[rectangle]));
    }
    first = std::max(first, begin);
    for (std::size_t index = begin; index < end; ++index) {
        if (hot[index].kind == detail::DrawEntryKind::group_begin ||
            hot[index].kind == detail::DrawEntryKind::group_end) {
            groups = true;
            break;
        }
    }
    if (!groups) {
        // One scan whatever the number of rectangles, skipping every
        // subtree whose box misses all of them.
        const Rect united = united_rectangles(rectangles);
        std::size_t index = first;
        while (index < end) {
            const detail::DrawHot& row = hot[index];
            ++scanned;
            if (!draw_box_meets(row, united)) {
                index = row.skip;
                continue;
            }
            const detail::DrawEntry& entry = entries[index];
            Control* control = nullptr;
            for (std::size_t rectangle = 0U; rectangle < rectangles.size(); ++rectangle) {
                if (index < starts[rectangle]) {
                    continue;
                }
                const Rect drawn = Rect::intersection(Rect::intersection(rectangles[rectangle], entry.clip), entry.visual);
                if (drawn.empty()) {
                    continue;
                }
                if (control == nullptr) {
                    control = draw_entry_control(entry);
                }
                if (control == nullptr) {
                    break;
                }
                draw_entry(entry, *control, drawn, painted_controls);
            }
            if (control != nullptr && frame_.transient_recording_scale <= 0.0 &&
                entry.kind == detail::DrawEntryKind::control) {
                detail::ControlTreeAccess::root_last_painted_effect_reach(*control) = entry.reach;
            }
            ++index;
        }
        return;
    }
    // With groups: one scan per rectangle, each group compositing within
    // that rectangle.
    DrawRegions regions{};
    for (std::size_t rectangle = 0U; rectangle < rectangles.size(); ++rectangle) {
        regions.reset(rectangles[rectangle]);
        std::size_t index = std::max(static_cast<std::size_t>(starts[rectangle]), begin);
        while (index < end) {
            const detail::DrawHot& row = hot[index];
            ++scanned;
            const Rect region = regions.current();
            if (row.kind == detail::DrawEntryKind::group_end) {
                batch_group_end();
                regions.close();
                ++index;
                continue;
            }
            if (!draw_box_meets(row, region)) {
                index = row.skip;
                continue;
            }
            const detail::DrawEntry& entry = entries[index];
            if (row.kind == detail::DrawEntryKind::group_begin) {
                const Rect grown{region.x - entry.reach, region.y - entry.reach, region.width + 2.0 * entry.reach,
                                 region.height + 2.0 * entry.reach};
                Control* const owner = draw_entry_control(entry);
                const std::shared_ptr<const PaintGroupEffect> effect =
                    owner != nullptr ? painted_content_effect(*owner) : std::shared_ptr<const PaintGroupEffect>{};
                if (owner == nullptr || !effect ||
                    Rect::intersection(Rect::intersection(grown, entry.clip), entry.group_bounds).empty() ||
                    regions.full()) {
                    index = row.skip;
                    continue;
                }
                PaintGroup group{};
                group.bounds = entry.group_bounds;
                group.effect = effect;
                batch_group_begin(region, group, true);
                regions.open(grown);
                ++index;
                continue;
            }
            const Rect drawn = Rect::intersection(Rect::intersection(region, entry.clip), entry.visual);
            Control* const control = draw_entry_control(entry);
            if (control != nullptr) {
                if (!drawn.empty()) {
                    draw_entry(entry, *control, drawn, painted_controls);
                }
                if (frame_.transient_recording_scale <= 0.0 && entry.kind == detail::DrawEntryKind::control) {
                    detail::ControlTreeAccess::root_last_painted_effect_reach(*control) = entry.reach;
                }
            }
            ++index;
        }
    }
}

// The window's plan (drawing plan, sub-plans 2 and 5). ----------------------

namespace detail {

void destroy_frame_plan(FramePlan* const plan) noexcept {
    delete plan;
}

// Beside the root that makes the hold (request_picture_decode) and under
// the declaration surface_root.hpp gives, so the definition is that
// declaration's symbol on every ABI (MSVC's mangles a pointer parameter's
// top-level const, so a definition that sees no declaration may name
// another).
void destroy_picture_decode_hold(PictureDecodeHold* held) noexcept {
    delete held;
}

} // namespace detail

namespace {

// `rect` in device pixels at `scale`.
[[nodiscard]] Rect device_rect(const Rect rect, const double scale) noexcept {
    const Rect device{rect.x * scale, rect.y * scale, rect.width * scale, rect.height * scale};
    return device;
}

// A hot row's box as a rectangle (empty for an empty box).
[[nodiscard]] Rect hot_box(const detail::DrawHot& hot) noexcept {
    if (!(hot.right > hot.left) || !(hot.bottom > hot.top)) {
        return Rect{};
    }
    const Rect box{static_cast<double>(hot.left), static_cast<double>(hot.top),
                   static_cast<double>(hot.right) - static_cast<double>(hot.left),
                   static_cast<double>(hot.bottom) - static_cast<double>(hot.top)};
    return box;
}

} // namespace

void SurfaceRoot::note_frame_plan_range(const std::size_t list, const std::size_t begin,
                                        const std::size_t end) noexcept {
    // No plan yet: the first gathering frame places it whole.
    if (!frame_.frame_plan || (*frame_.frame_plan).whole || list >= paint_plane_count || begin >= end) {
        return;
    }
    detail::PlanRange range{};
    range.plane = static_cast<std::uint8_t>(list);
    range.begin = static_cast<std::uint32_t>(begin);
    range.end = static_cast<std::uint32_t>(end);
    try {
        (*frame_.frame_plan).ranges.push_back(range);
    } catch (const std::exception&) {
        // No room for the range (std::bad_alloc or std::length_error): the
        // plan is placed whole instead, a result the next gather reads.
        (*frame_.frame_plan).whole = true;
        (*frame_.frame_plan).ranges.clear();
    }
}

void SurfaceRoot::note_frame_plan_picture(const Control& control) noexcept {
    if (!frame_.frame_plan || (*frame_.frame_plan).whole) {
        return;
    }
    std::size_t list = paint_plane_count;
    const std::uint32_t index = draw_entry_index_of(control, list);
    if (index == detail::no_draw_entry) {
        return;
    }
    note_frame_plan_range(list, index, static_cast<std::size_t>(index) + 1U);
    // Its overlay's entry, placed from the same chunk.
    if (list >= paint_plane_count || !detail::ControlTreeAccess::paints_overlay(control)) {
        return;
    }
    const std::uint32_t overlay = frame_.draw_order[list][index].other_end;
    const std::size_t overlay_list = paint_plane_index(detail::ControlTreeAccess::overlay_plane(control));
    if (overlay != detail::no_draw_entry && overlay < frame_.draw_order[overlay_list].size()) {
        note_frame_plan_range(overlay_list, overlay, static_cast<std::size_t>(overlay) + 1U);
    }
}

void SurfaceRoot::plan_pictures_of(const std::size_t list, const std::size_t begin, const std::size_t end,
                                   std::vector<detail::PlanPicture>& into) const {
    into.clear();
    const std::vector<detail::DrawEntry>& entries = frame_.draw_order[list];
    const std::vector<detail::DrawHot>& hot = frame_.draw_hot[list];
    for (std::size_t index = begin; index < end && index < entries.size(); ++index) {
        const detail::DrawEntry& entry = entries[index];
        detail::PlanPicture picture{};
        if (entry.kind == detail::DrawEntryKind::group_begin) {
            picture.kind = detail::PlanPictureKind::group_begin;
            picture.box = device_rect(hot_box(hot[index]), scale_);
            picture.reach = entry.reach * scale_;
            into.push_back(picture);
            continue;
        }
        if (entry.kind == detail::DrawEntryKind::group_end) {
            picture.kind = detail::PlanPictureKind::group_end;
            into.push_back(picture);
            continue;
        }
        // A control: its list's items, within its clip and visual bounds.
        // A control with no chunk for the entry's plane is one hole item,
        // so that Gather reaches it and draw_planned's hole check repairs
        // it.
        picture.kind = detail::PlanPictureKind::picture;
        const Rect clip = Rect::intersection(entry.clip, entry.visual);
        Rect drawn = clip;
        picture.clip = device_rect(clip, scale_);
        picture.origin = Point{entry.frame.origin.x * scale_, entry.frame.origin.y * scale_};
        // An overlay entry with no overlay to draw is no hole: it places
        // nothing.
        const Control* const control = draw_entry_control(entry);
        const std::shared_ptr<const detail::DisplayChunk>* const held =
            control != nullptr ? entry_chunk(entry, *control) : nullptr;
        if (held != nullptr && *held && (*(*held)).plane() == entry.plane) {
            const detail::DisplayChunk& chunk = *(*held);
            if (chunk.extent().has_value()) {
                drawn = Rect::intersection(drawn, frame_to_outer(entry.frame, *chunk.extent()));
            }
            picture.generation = chunk.generation();
            picture.list = &chunk.paint_list();
        } else {
            picture.missing = control != nullptr && entry.kind == detail::DrawEntryKind::control;
        }
        picture.box = device_rect(drawn, scale_);
        into.push_back(picture);
    }
}


void SurfaceRoot::gather_plane(const std::size_t plane_index, const std::span<const Rect> rectangles,
                               const std::span<const std::uint32_t> starts, std::uint64_t& scanned,
                               std::uint64_t& painted_controls) {
    if (!frame_.frame_plan || rectangles.empty()) {
        return;
    }
    const detail::FramePlanList& plan = (*frame_.frame_plan).lists[plane_index];
    if (plan.items().empty()) {
        return;
    }
    if (!plan.has_window_groups()) {
        gather_pass(plane_index, rectangles, starts, scanned, painted_controls);
        return;
    }
    // With groups: one pass per rectangle, each group compositing within
    // that rectangle (as draw_entries scans).
    for (std::size_t rectangle = 0U; rectangle < rectangles.size(); ++rectangle) {
        if (rectangles[rectangle].empty()) {
            continue;
        }
        gather_pass(plane_index, rectangles.subspan(rectangle, 1U), starts.subspan(rectangle, 1U), scanned,
                    painted_controls);
    }
}

void SurfaceRoot::gather_pass(const std::size_t plane_index, const std::span<const Rect> rectangles,
                              const std::span<const std::uint32_t> starts, std::uint64_t& scanned,
                              std::uint64_t& painted_controls) {
    detail::FramePlan& frame_plan = *frame_.frame_plan;
    detail::FramePlanList& plan = frame_plan.lists[plane_index];
    const std::vector<detail::DrawEntry>& entries = frame_.draw_order[plane_index];
    const bool grouped = plan.has_window_groups();
    // Within a group the region grows by its reach: the items are selected
    // over the rectangles grown by the widest reach, then tested against
    // each group's region as draw_entries tests them.
    const double reach = grouped ? plan.maximum_reach() : 0.0;
    frame_plan.rectangles.clear();
    for (const Rect& rectangle : rectangles) {
        const Rect device = device_rect(rectangle, scale_);
        const Rect grown = device.empty() ? Rect{}
                                          : Rect{device.x - reach, device.y - reach, device.width + 2.0 * reach,
                                                 device.height + 2.0 * reach};
        frame_plan.rectangles.push_back(grown);
    }
    detail::PlanGatherCounts counts{};
    plan.gather(frame_plan.rectangles, frame_plan.selected, counts);
    hide_under_live_covers(plane_index, counts);
    scanned += counts.touched;
    frame_.pass.gather_walked(counts.touched, counts.hidden, counts.hidden_area);
    const std::vector<std::uint32_t>& selected = frame_plan.selected;
    DrawRegions regions{};
    regions.reset(rectangles[0]);
    std::size_t at = 0U;
    while (at < selected.size()) {
        const detail::PlanItem& item = plan.item(selected[at]);
        if (item.entry >= entries.size()) {
            ++at;
            continue;
        }
        const detail::DrawEntry& entry = entries[item.entry];
        // Before the rectangle's cover start (one rectangle when grouped; a
        // cover is never inside a group, so a group lies wholly before it
        // or not).
        if (grouped && item.entry < starts[0]) {
            ++at;
            continue;
        }
        if (item.window_group()) {
            if (item.kind == detail::PaintItemKind::end_group) {
                batch_group_end();
                regions.close();
                ++at;
                continue;
            }
            const Rect region = regions.current();
            const Rect grown{region.x - entry.reach, region.y - entry.reach, region.width + 2.0 * entry.reach,
                             region.height + 2.0 * entry.reach};
            Control* const owner = draw_entry_control(entry);
            const std::shared_ptr<const PaintGroupEffect> effect =
                owner != nullptr ? painted_content_effect(*owner) : std::shared_ptr<const PaintGroupEffect>{};
            const bool refused = owner == nullptr || !effect ||
                                 Rect::intersection(item.box, device_rect(region, scale_)).empty() ||
                                 Rect::intersection(Rect::intersection(grown, entry.clip), entry.group_bounds).empty() ||
                                 regions.full();
            if (refused) {
                // The group passed whole, to its end.
                const std::uint32_t end = item.partner;
                ++at;
                while (at < selected.size() && end != detail::no_plan_index && selected[at] <= end) {
                    ++at;
                }
                continue;
            }
            PaintGroup group{};
            group.bounds = entry.group_bounds;
            group.effect = effect;
            batch_group_begin(region, group, true);
            regions.open(grown);
            ++at;
            continue;
        }
        // The entry's run: its selected items, consecutive.
        std::size_t run_end = at + 1U;
        while (run_end < selected.size() && plan.item(selected[run_end]).entry == item.entry &&
               !plan.item(selected[run_end]).window_group()) {
            ++run_end;
        }
        const std::span<const std::uint32_t> run(selected.data() + at, run_end - at);
        Control* const control = draw_entry_control(entry);
        if (control != nullptr) {
            if (grouped) {
                const Rect drawn =
                    Rect::intersection(Rect::intersection(regions.current(), entry.clip), entry.visual);
                if (!drawn.empty()) {
                    draw_planned(entry, *control, drawn, plane_index, run, painted_controls);
                }
            } else {
                for (std::size_t rectangle = 0U; rectangle < rectangles.size(); ++rectangle) {
                    if (item.entry < starts[rectangle]) {
                        continue;
                    }
                    const Rect drawn =
                        Rect::intersection(Rect::intersection(rectangles[rectangle], entry.clip), entry.visual);
                    if (drawn.empty()) {
                        continue;
                    }
                    draw_planned(entry, *control, drawn, plane_index, run, painted_controls);
                }
            }
            if (frame_.transient_recording_scale <= 0.0 && entry.kind == detail::DrawEntryKind::control) {
                detail::ControlTreeAccess::root_last_painted_effect_reach(*control) = entry.reach;
            }
        }
        at = run_end;
    }
}

namespace {

// A live surface's cover this frame over a plane's selection
// (hide_under_live_covers): the entry's first plan item (everything before
// it lies beneath the whole entry, its surface included), the innermost
// group it lies in, and the cover in window device pixels.
struct LiveCoverInPlan final {
    std::uint32_t first{};
    std::uint32_t group{};
    Rect device{};
};

} // namespace

void SurfaceRoot::hide_under_live_covers(const std::size_t plane_index, detail::PlanGatherCounts& counts) {
    if (frame_.frame_host_painter == nullptr) {
        return;
    }
    detail::FramePlan& frame_plan = *frame_.frame_plan;
    const detail::FramePlanList& plan = frame_plan.lists[plane_index];
    const std::vector<detail::DrawEntry>& entries = frame_.draw_order[plane_index];
    std::vector<std::uint32_t>& selected = frame_plan.selected;
    std::vector<LiveCoverInPlan> covers;
    std::uint32_t last_entry = detail::no_plan_index;
    for (const std::uint32_t index : selected) {
        const detail::PlanItem& item = plan.item(index);
        if (item.window_group() || item.entry == last_entry || item.entry >= entries.size()) {
            continue;
        }
        last_entry = item.entry;
        const detail::DrawEntry& entry = entries[item.entry];
        const Control* const control = draw_entry_control(entry);
        if (control == nullptr) {
            continue;
        }
        const std::shared_ptr<const detail::DisplayChunk>* const held = entry_chunk(entry, *control);
        if (held == nullptr) {
            continue;
        }
        const std::shared_ptr<const detail::DisplayChunk>& chunk = *held;
        // Only the chunk the plan placed: its items are the ones selected.
        if (!chunk || !(*chunk).live_surface_placement() ||
            (*chunk).generation() != plan.entry_generation(item.entry)) {
            continue;
        }
        const Rect cover = live_surface_window_cover(entry, *control, *chunk);
        if (cover.empty()) {
            continue;
        }
        const Rect device = detail::pixel_aligned_inside(device_rect(cover, scale_));
        if (device.empty()) {
            continue;
        }
        const std::uint32_t first = plan.entry_first(item.entry);
        LiveCoverInPlan made{};
        made.first = first;
        made.group = plan.item(first).group;
        made.device = device;
        covers.push_back(made);
    }
    if (covers.empty()) {
        return;
    }
    // The cover sweep: an item before a live surface's entry, in the same
    // innermost group and wholly inside its cover, is not handed on.
    std::size_t kept = 0U;
    for (std::size_t at = 0U; at < selected.size(); ++at) {
        const std::uint32_t index = selected[at];
        const detail::PlanItem& item = plan.item(index);
        bool hidden = false;
        const bool scope = item.window_group() || detail::plan_scope_begin(item.kind) || detail::plan_scope_end(item.kind);
        for (std::size_t cover = 0U; cover < covers.size() && !scope && !hidden; ++cover) {
            hidden = index < covers[cover].first && item.group == covers[cover].group &&
                     covers[cover].device.contains(item.box);
        }
        if (hidden) {
            ++counts.hidden;
            counts.hidden_area += item.box.area();
            continue;
        }
        selected[kept] = index;
        ++kept;
    }
    selected.resize(kept);
}

void SurfaceRoot::draw_planned(const detail::DrawEntry& entry, Control& control, const Rect window_rectangle,
                               const std::size_t plane_index, const std::span<const std::uint32_t> run,
                               std::uint64_t& painted_controls) {
    const detail::FramePlanList& plan = (*frame_.frame_plan).lists[plane_index];
    const detail::PlanItem& first = plan.item(run[0]);
    const bool own = entry.kind == detail::DrawEntryKind::control;
    if (own) {
        const Rect arranged = control.committed_arranged_bounds();
        const Rect logical_bounds{0.0, 0.0, arranged.width, arranged.height};
        check_frame_hole(control, entry.frame.scale, logical_bounds, entry.plane);
    }
    const std::shared_ptr<const detail::DisplayChunk>* const held = entry_chunk(entry, control);
    // No chunk for the entry's plane: nothing to draw; the hole check has
    // owed its description and damaged its bounds for the next frame.
    if (held == nullptr || !*held || (*(*held)).plane() != entry.plane) {
        return;
    }
    const std::shared_ptr<const detail::DisplayChunk>& chunk = *held;
    const detail::DisplayChunk& shown = *chunk;
    Rect drawn = window_rectangle;
    if (shown.extent().has_value()) {
        drawn = Rect::intersection(drawn, frame_to_outer(entry.frame, *shown.extent()));
    }
    if (own) {
        detail::ControlTreeAccess::root_last_painted_visual_outsets(control) = entry.outsets;
        ++painted_controls;
    }
    if (shown.info().generation <= frame_.cycle.generation_floor()) {
        frame_.pass.chunk_reused();
    }
    if (drawn.empty()) {
        return;
    }
    // The settle placed the plan from the chunks the controls hold
    // (prepare_frame's refresh_frame_plan, after the engines): Gather only
    // selects. An entry placed from another chunk is a write the plan was
    // not told of: a defect under published checking; otherwise nothing is
    // drawn from a list the plan no longer describes, the entry is noted
    // and its bounds damaged, and the next settle places it.
    if (shown.generation() != plan.entry_generation(first.entry)) {
        if (detail::published_checking()) {
            std::string message = "published checking: control '";
            message += control.stable_id().value();
            message += "' is gathered from a plan placed from another chunk (generation ";
            message += std::to_string(plan.entry_generation(first.entry));
            message += ", held ";
            message += std::to_string(shown.generation());
            message += ")";
            detail::fail_fast("surface_root.frame_plan_stale", message);
        }
        note_frame_plan_picture(control);
        const Rect bounds = paint_damage_bounds_of(control);
        if (!bounds.empty()) {
            add_damage(bounds, entry.plane);
        }
        touch_paint();
        return;
    }
    // A hole item draws nothing: it was placed for a control holding no
    // chunk, and one that holds a chunk now was placed from another (above).
    if (first.hole()) {
        return;
    }
    // The run's items as paint items.
    const Rect device = device_rect(drawn, scale_);
    const Rect local = frame_to_inner(entry.frame, drawn);
    for (const std::uint32_t index : run) {
        const detail::PlanItem& item = plan.item(index);
        // A scope's begin and end always (Gather selected both); anything
        // else only where it meets the rectangle.
        const bool scope = detail::plan_scope_begin(item.kind) || detail::plan_scope_end(item.kind);
        if (!scope && Rect::intersection(item.box, device).empty()) {
            continue;
        }
        batch_paint_item(chunk, entry.frame, drawn, local, item.paint_index, item.level);
        frame_.pass.gathered_item(static_cast<std::size_t>(item.kind), static_cast<std::uint64_t>(item.level));
    }
}

static_assert(detail::paint_item_kind_count <= 16U, "FrameDrawCounts::items_by_kind holds every kind");


Rect SurfaceRoot::chunk_region(const detail::DisplayChunk& chunk, const Rect placed, const ScaleFrame& parent_frame,
                               const Insets outsets, const double reach) const {
    Rect region = visual_bounds_at(placed, outsets_at_scale(outsets, parent_frame.scale));
    const std::optional<Rect>& extent = chunk.extent();
    if (extent.has_value()) {
        // The chunk's coordinates are the control's own: its placed corner,
        // at its parent's frame scale.
        const ScaleFrame local{Point{placed.x, placed.y}, parent_frame.scale};
        region = Rect::intersection(region, frame_to_outer(local, *extent));
    }
    if (region.empty() || !(reach > 0.0)) {
        return region;
    }
    const Rect grown{region.x - reach, region.y - reach, region.width + 2.0 * reach, region.height + 2.0 * reach};
    return grown;
}

void SurfaceRoot::collect_region(const Control& control, const detail::DisplayChunk* const previous,
                                 const detail::DisplayChunk* const current, const bool always) {
    if (!always && previous != nullptr && current != nullptr && (*previous).draws_same_as(*current)) {
        return;
    }
    if (!detail::ControlTreeAccess::type_constants(control).paints_content) {
        return;
    }
    // A control not arranged, or under an ancestor that is not, has drawn
    // nowhere (as paint_damage_bounds_of).
    if (detail::ControlTreeAccess::arranged_bounds_(control).empty()) {
        return;
    }
    // Where it can be seen: a descendant's replay is clipped to each
    // ancestor's child viewport (Control::child_viewport_rectangle), so a
    // control a scroll brings into its viewport damages only the part the
    // viewport shows, never the pixels beyond its edge.
    Rect shown{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    for (const Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr;
         ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        if (detail::ControlTreeAccess::arranged_bounds_(*ancestor).empty()) {
            return;
        }
        shown = Rect::intersection(shown, absolute_child_viewport_of(*ancestor));
    }
    // Where it is drawn: from its entry in the kept draw order when that is
    // current (D-2), else by the ancestor walk.
    const detail::DrawEntry* const entry = draw_entry_of(control);
    const Rect arranged = detail::ControlTreeAccess::arranged_bounds_(control);
    ScaleFrame parent_frame{};
    Rect placed{};
    if (entry != nullptr) {
        parent_frame.scale = (*entry).frame.scale;
        placed = Rect{(*entry).frame.origin.x, (*entry).frame.origin.y, arranged.width * (*entry).frame.scale,
                      arranged.height * (*entry).frame.scale};
    } else {
        parent_frame = parent_frame_of(control);
        placed = frame_to_outer(parent_frame, arranged);
    }
    const double reach = effect_reach_above(control) * std::max(parent_frame.scale, 1.0);
    const DamageCauseScope cause(*this, InvalidationCause::control, &control, "collect_region");
    // An ancestor's content effect spreads the region past the viewports
    // between it and the control, so the clip holds only without one.
    const bool clipped = !(reach > 0.0);
    Rect before{};
    Rect after{};
    if (previous != nullptr) {
        before = chunk_region(*previous, placed, parent_frame,
                              detail::ControlTreeAccess::root_last_painted_visual_outsets(control), reach);
        if (clipped) {
            before = Rect::intersection(before, shown);
        }
        if (!before.empty()) {
            add_damage(before, (*previous).plane());
        }
    }
    if (current != nullptr) {
        after = chunk_region(*current, placed, parent_frame, detail::ControlTreeAccess::effective_visual_outsets(control),
                             reach);
        if (clipped) {
            after = Rect::intersection(after, shown);
        }
        if (!after.empty()) {
            add_damage(after, (*current).plane());
        }
    }
    // The overlays (Control::paints_overlay), drawn in their own plane
    // over the descendants: where each draws (within the visual bounds, so
    // not counted again below).
    const detail::DisplayChunk* const overlays[] = {previous != nullptr ? (*previous).overlay().get() : nullptr,
                                                    current != nullptr ? (*current).overlay().get() : nullptr};
    for (const detail::DisplayChunk* const overlay : overlays) {
        if (overlay == nullptr) {
            continue;
        }
        Rect region = chunk_region(*overlay, placed, parent_frame,
                                   detail::ControlTreeAccess::effective_visual_outsets(control), reach);
        if (clipped) {
            region = Rect::intersection(region, shown);
        }
        if (!region.empty()) {
            add_damage(region, (*overlay).plane());
        }
    }
    // The area requested is the two regions' union, counted once where
    // they overlap (one control's damage, however many marks owed it).
    const double overlap = Rect::intersection(before, after).area();
    const double requested = before.area() + after.area() - overlap;
    if (requested > 0.0) {
        metrics_.record_requested_damage(requested);
    }
}

Rect SurfaceRoot::paint_damage_bounds_of(const Control& control) const {
    if (!detail::ControlTreeAccess::type_constants(control).paints_content) {
        return Rect{};
    }
    // A control not arranged yet (it or an ancestor has empty bounds) has
    // painted nothing: its outsets (a shadow) round an empty rectangle at
    // its parent's origin would damage pixels it never touches. One walk
    // up both checks that and places the control (audit B9: it was three).
    if (detail::ControlTreeAccess::arranged_bounds_(control).empty()) {
        return Rect{};
    }
    for (const Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        if (detail::ControlTreeAccess::arranged_bounds_(*ancestor).empty()) {
            return Rect{};
        }
    }
    const ScaleFrame parent_frame = parent_frame_of(control);
    const Rect placed = frame_to_outer(parent_frame, detail::ControlTreeAccess::arranged_bounds_(control));
    const Insets shown_outsets = outsets_at_scale(detail::ControlTreeAccess::effective_visual_outsets(control), parent_frame.scale);
    const Insets painted_outsets = outsets_at_scale(detail::ControlTreeAccess::root_last_painted_visual_outsets(control), parent_frame.scale);
    const Rect united =
        Rect::united(visual_bounds_at(placed, shown_outsets), visual_bounds_at(placed, painted_outsets));
    // An ancestor's content effect spreads the damage by its blur's reach,
    // never less than it is under a frame that enlarges.
    const double reach = effect_reach_above(control) * std::max(parent_frame.scale, 1.0);
    if (!(reach > 0.0) || united.empty()) {
        return united;
    }
    const Rect result{united.x - reach, united.y - reach, united.width + 2.0 * reach, united.height + 2.0 * reach};
    return result;
}

Rect SurfaceRoot::last_painted_bounds_of(const Control& control) const {
    if (!detail::ControlTreeAccess::type_constants(control).paints_content) {
        return Rect{};
    }
    if (detail::ControlTreeAccess::arranged_bounds_(control).empty()) {
        return Rect{};
    }
    for (const Control* ancestor = detail::ControlTreeAccess::parent_link_(control); ancestor != nullptr; ancestor = detail::ControlTreeAccess::parent_link_(*ancestor)) {
        if (detail::ControlTreeAccess::arranged_bounds_(*ancestor).empty()) {
            return Rect{};
        }
    }
    const ScaleFrame parent_frame = parent_frame_of(control);
    const Rect placed = frame_to_outer(parent_frame, detail::ControlTreeAccess::arranged_bounds_(control));
    const Insets painted_outsets = outsets_at_scale(detail::ControlTreeAccess::root_last_painted_visual_outsets(control), parent_frame.scale);
    const Rect painted = visual_bounds_at(placed, painted_outsets);
    const double reach = effect_reach_above(control) * std::max(parent_frame.scale, 1.0);
    if (!(reach > 0.0) || painted.empty()) {
        return painted;
    }
    const Rect result{painted.x - reach, painted.y - reach, painted.width + 2.0 * reach, painted.height + 2.0 * reach};
    return result;
}

double SurfaceRoot::effect_reach_above(const Control& control) noexcept {
    double reach = 0.0;
    for (const Control* level = &control; level != nullptr; level = detail::ControlTreeAccess::parent_link_(*level)) {
        reach = reach + own_effect_reach(*level);
    }
    return reach;
}

double SurfaceRoot::own_effect_reach(const Control& control) noexcept {
    const std::shared_ptr<const PaintGroupEffect>& effect = control.shown_content_effect();
    const double shown = effect ? paint_group_effect_reach(*effect) : 0.0;
    const double reach = std::max(shown, detail::ControlTreeAccess::root_last_painted_effect_reach(control));
    return reach;
}

std::shared_ptr<const PaintGroupEffect> SurfaceRoot::painted_content_effect(Control& control) {
    std::shared_ptr<const PaintGroupEffect> painted = control.shown_content_effect();
    if (painted && presentation_settings().high_contrast &&
        ((*painted).colour_filter || (*painted).drop_shadow.present())) {
        if (detail::ControlTreeAccess::root_contrast_effect_source(control) != painted) {
            // Suppress tint and cast shadows in forced colours. The
            // content blur and masks keep their reach and shape.
            std::shared_ptr<const PaintGroupEffect> suppressed{};
            if ((*painted).blur > 0.0 || !(*painted).masks.empty() || (*painted).vector_mask) {
                PaintGroupEffect copy{};
                copy.blur = (*painted).blur;
                copy.masks = (*painted).masks;
                copy.vector_mask = (*painted).vector_mask;
                suppressed = gui_forms::detail::make_library_shared<const PaintGroupEffect>(std::move(copy));
            }
            detail::ControlTreeAccess::root_contrast_content_effect(control) = std::move(suppressed);
            detail::ControlTreeAccess::root_contrast_effect_source(control) = painted;
        }
        painted = detail::ControlTreeAccess::root_contrast_content_effect(control);
    }
    return painted;
}

bool SurfaceRoot::begin_content_wash(Painter& candidate, const Rect bounds) {
    PaintGroup group{};
    if (!content_wash_group(bounds, group)) {
        return false;
    }
    candidate.begin_group(group);
    return true;
}

bool SurfaceRoot::content_wash_group(const Rect bounds, PaintGroup& group) {
    if (content_wash_ >= 1.0 || presentation_settings().high_contrast || bounds.empty()) {
        return false;
    }
    if (backdrop_grant_.granted != WindowBackdrop::opaque) {
        return false;
    }
    detail::ModelSignState& sign = model_sign_state();
    if (!sign.wash_effect) {
        PaintGroupEffect wash{};
        wash.colour_filter = MaterialColourFilter(MaterialColourMatrix::saturate(content_wash_));
        sign.wash_effect = gui_forms::detail::make_library_shared<const PaintGroupEffect>(std::move(wash));
    }
    group.bounds = bounds;
    group.isolated = true;
    group.effect = sign.wash_effect;
    return true;
}

detail::ModelSignState& SurfaceRoot::model_sign_state() {
    if (!model_sign_) {
        stxlib::OperationResult<stxlib::Unique<detail::ModelSignState>> made =
            stxlib::Unique<detail::ModelSignState>::make();
        if (made.failed()) {
            throw std::bad_alloc();
        }
        model_sign_ = std::move(made).take_value();
    }
    return *model_sign_;
}

bool SurfaceRoot::eligible(const Control::Ptr& control) const noexcept {
    return control && detail::ControlTreeAccess::indexed_by(*control, segment()) && (*control).eligible_for_input();
}

} // namespace gui_forms
