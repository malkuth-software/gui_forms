#include "../../collections/vector.hpp"
#include "gui_forms/window.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../../display/command/display_command.hpp"
#include "../../display/paint_list/paint_list.hpp"
#include "../overlay/overlay_attachment.hpp"
#include "../../text/prepared/prepared_storage.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

VisualPaintOperation public_operation(detail::DisplayOperation operation) {
    using Private = detail::DisplayOperation;
    switch (operation) {
    case Private::save: return VisualPaintOperation::save;
    case Private::restore: return VisualPaintOperation::restore;
    case Private::translate: return VisualPaintOperation::translate;
    case Private::clip_rect: return VisualPaintOperation::clip_rect;
    case Private::clip_rounded_rect:
    case Private::clip_rounded_rect_corners:
        return VisualPaintOperation::clip_rounded_rect;
    case Private::fill_rect: return VisualPaintOperation::fill_rect;
    case Private::fill_rounded_rect:
        return VisualPaintOperation::fill_rounded_rect;
    case Private::stroke_rect: return VisualPaintOperation::stroke_rect;
    case Private::stroke_rounded_rect:
        return VisualPaintOperation::stroke_rounded_rect;
    case Private::fill_linear_gradient:
        return VisualPaintOperation::fill_linear_gradient;
    case Private::fill_linear_gradient_spread:
        return VisualPaintOperation::fill_linear_gradient_spread;
    case Private::fill_radial_gradient:
        return VisualPaintOperation::fill_radial_gradient;
    case Private::draw_box_shadow: return VisualPaintOperation::draw_box_shadow;
    case Private::draw_inset_box_shadow:
        return VisualPaintOperation::draw_inset_box_shadow;
    case Private::draw_line: return VisualPaintOperation::draw_line;
    case Private::draw_text_utf8: return VisualPaintOperation::draw_text;
    case Private::draw_prepared_text:
        return VisualPaintOperation::draw_prepared_text;
    case Private::draw_image: return VisualPaintOperation::draw_image;
    case Private::draw_image_region:
        return VisualPaintOperation::draw_image_region;
    case Private::draw_image_region_sampled:
        return VisualPaintOperation::draw_image_region_sampled;
    case Private::fill_image_pattern:
        return VisualPaintOperation::fill_image_pattern;
    case Private::draw_live_surface:
        return VisualPaintOperation::draw_live_surface;
    case Private::draw_part_raster:
    case Private::draw_part_raster_scaled:
        return VisualPaintOperation::draw_part_raster;
    case Private::begin_group: return VisualPaintOperation::begin_group;
    case Private::end_group: return VisualPaintOperation::end_group;
    case Private::stroke_polyline: return VisualPaintOperation::stroke_polyline;
    case Private::fill_polygon: return VisualPaintOperation::fill_polygon;
    case Private::fill_band: return VisualPaintOperation::fill_band;
    case Private::fill_rects:
    case Private::fill_rects_each:
        return VisualPaintOperation::fill_rects;
    case Private::stroke_segments: return VisualPaintOperation::stroke_segments;
    case Private::draw_markers: return VisualPaintOperation::draw_markers;
    case Private::fill_conic_gradient: return VisualPaintOperation::fill_conic_gradient;
    case Private::fill_checker: return VisualPaintOperation::fill_checker;
    case Private::fill_grid_pattern: return VisualPaintOperation::fill_grid_pattern;
    case Private::fill_rounded_rect_corners: return VisualPaintOperation::fill_rounded_rect_corners;
    case Private::stroke_rounded_rect_corners: return VisualPaintOperation::stroke_rounded_rect_corners;
    case Private::fill_path: return VisualPaintOperation::fill_path;
    case Private::stroke_path: return VisualPaintOperation::stroke_path;
    case Private::clip_path: return VisualPaintOperation::clip_path;
    case Private::fill_radial_gradient_spread: return VisualPaintOperation::fill_radial_gradient_spread;
    case Private::fill_hatch: return VisualPaintOperation::fill_hatch;
    case Private::fill_focal_radial_gradient: return VisualPaintOperation::fill_focal_radial_gradient;
    case Private::begin_transform: return VisualPaintOperation::begin_transform;
    case Private::end_transform: return VisualPaintOperation::end_transform;
    case Private::draw_image_projected: return VisualPaintOperation::draw_image_projected;
    }
    throw std::logic_error("GUI.Forms display operation has no inspection spelling");
}

VisualPaintOperationSnapshot inspect_operation(
    const detail::DisplayCommand& command, std::size_t index,
    bool include_text, bool include_resolved_text,
    TextMetricsProvider* provider) {
    VisualPaintOperationSnapshot result;
    result.command_index = index;
    result.operation = public_operation(command.operation);
    result.first = command.first;
    result.second = command.second;
    result.rect = command.rect;
    result.color = command.color;
    result.font = command.font;
    result.image = command.image;
    result.scalar = command.scalar;
    result.secondary_scalar = command.secondary_scalar;
    result.tertiary_scalar = command.tertiary_scalar;
    result.group_effect = command.group_effect;
    result.gradient_stops = command.gradient_stops;
    result.gradient_spread = command.gradient_spread;
    result.image_pattern_wrap = command.image_pattern_wrap;
    result.image_sampling = command.image_sampling;
    result.text_byte_count = command.text.size();
    result.text_orientation = command.text_orientation;
    result.text_degrees = command.text_degrees;
    if (command.marks) {
        const detail::DisplayMarks& marks = *command.marks;
        const std::size_t listed = marks.points.size() + marks.rects.size() + marks.segments.size();
        result.element_count = listed;
    }
    if (include_text) {
        result.text = command.text;
    }
    if (command.operation == detail::DisplayOperation::draw_prepared_text &&
        command.prepared_text && (*command.prepared_text).input) {
        const detail::PreparedInputStorage& input = *(*command.prepared_text).input;
        result.font = input.key.font;
        result.text_byte_count = input.text_bytes;
        if (include_text && input.text_bytes != 0U) {
            result.text.assign(input.text.get(), input.text_bytes);
        }
        // Inspect the retained payload even if its paint authority is stale.
        // Do not reshape it through a potentially different ordinary provider.
    }
    if (include_resolved_text && provider != nullptr &&
        command.operation == detail::DisplayOperation::draw_text_utf8) {
        result.resolved_text = (*provider).resolve_text_layout_utf8(
            command.text, command.font);
    }
    return result;
}

struct PendingInspectionNode final {
    Control::Ptr control;
    stxlib::Optional<RuntimeId> parent_runtime_id;
    std::string parent_stable_id;
    std::size_t depth{};
    bool overlay_tree{};
    Rect ancestor_clip{};
    std::size_t ancestor_clip_count{};
};

// A side item an emitter wrote straight to the picture (drawing sub-plan
// 9: a part's raster, a cross-fade's groups) as the command its painter
// call records, so that the inspection lists it where it is drawn. False
// for a kind no painter call of the emitters makes.
[[nodiscard]] bool side_item_command(const detail::PaintList& list, const detail::PaintItem& item,
                                     detail::DisplayCommand& command) {
    switch (item.kind) {
    case detail::PaintItemKind::pixels: {
        const detail::PixelsPayload& pixels = list.pixels(item);
        if (!pixels.part_raster) {
            return false;
        }
        command.operation = pixels.in_place || pixels.material ? detail::DisplayOperation::draw_part_raster
                                                               : detail::DisplayOperation::draw_part_raster_scaled;
        command.part_raster = pixels.part_raster;
        command.first = Point{pixels.destination.x, pixels.destination.y};
        command.rect = pixels.destination;
        command.scalar = pixels.opacity;
        if (pixels.material) {
            command.surface_material = pixels.material;
            command.second = Point{pixels.material_box.width, pixels.material_box.height};
            command.secondary_scalar = pixels.material_outset;
        }
        return true;
    }
    case detail::PaintItemKind::begin_group: {
        const detail::GroupPayload& group = list.group(item);
        command.operation = detail::DisplayOperation::begin_group;
        command.rect = group.bounds;
        command.scalar = group.opacity;
        command.secondary_scalar = static_cast<double>(group.composite);
        command.tertiary_scalar = group.isolated ? 1.0 : 0.0;
        command.group_effect = group.effect;
        return true;
    }
    case detail::PaintItemKind::end_group:
        command.operation = detail::DisplayOperation::end_group;
        return true;
    // No painter call of the emitters writes any other kind straight to the picture.
    default:
        return false;
    }
}

// A side item as its command, and the picture's command it is drawn
// before (the command count: after the last).
struct SideCommand final {
    std::size_t before{};
    detail::DisplayCommand command{};
};

// The side items a picture's list placed among its commands
// (PaintList::splices), in drawing order, as the commands their calls
// record.
[[nodiscard]] std::vector<SideCommand> side_commands(const detail::DisplayChunk& chunk) {
    std::vector<SideCommand> sides;
    const detail::PaintList& list = chunk.paint_list();
    for (const detail::PaintSplice& placed : list.splices()) {
        for (std::uint32_t at = placed.first; at < placed.end && at < list.size(); ++at) {
            SideCommand side{};
            side.before = placed.command;
            if (side_item_command(list, list.item(at), side.command)) {
                sides.push_back(std::move(side));
            }
        }
    }
    return sides;
}

} // namespace

VisualInspectionSnapshot SurfaceRoot::visual_inspection_snapshot(
    VisualInspectionOptions options) {
    require_root_thread("visual inspection snapshot");
    settle_dirty();
    if (options.maximum_controls == 0U ||
        options.maximum_controls > VisualInspectionOptions::maximum_allowed_controls) {
        throw std::invalid_argument(
            "visual inspection maximum_controls is outside the bounded range");
    }
    if (options.include_display_operations &&
        (options.maximum_operations_per_control == 0U ||
         options.maximum_operations_per_control >
             VisualInspectionOptions::maximum_allowed_operations_per_control)) {
        throw std::invalid_argument(
            "visual inspection operation limit is outside the bounded range");
    }

    ensure_layout(true);

    VisualInspectionSnapshot snapshot;
    snapshot.content_revision = frame_.cycle.content_revision();
    snapshot.display_generation = frame_.cycle.display_generation();
    snapshot.client_size = client_extent_.size();
    snapshot.device_scale = scale_;
    snapshot.text_scale = presentation_settings().text_scale;
    snapshot.high_contrast = presentation_settings().high_contrast;
    snapshot.reduced_motion = presentation_settings().reduced_motion;
    snapshot.sound_enabled = presentation_settings().sound_enabled;
    snapshot.assistive_technology_active = presentation_settings().assistive_technology_active;
    snapshot.theme_id = std::string((*theme_).id());
    snapshot.window_active = active_;
    snapshot.window_occluded = occluded_;
    snapshot.paint_lease = paint_lease_snapshot();
    for (std::size_t index = 0U; index < paint_plane_count; ++index) {
        const std::span<const Rect> rectangles = plane_damage_[index].rectangles();
        snapshot.pending_damage[index].assign(rectangles.begin(), rectangles.end());
    }
    snapshot.controls.reserve(std::min(options.maximum_controls,
                                       stable_ids_.size() + overlays_.size()));

    const Rect window_clip{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    stx::Vector<PendingInspectionNode> pending;
    if (root_) {
        pending.append_or_throw({root_, stxlib::Optional<RuntimeId>::none(), {}, 0U, false, window_clip, 0U});
    }
    for (OverlayList::reverse_iterator iterator = overlays_.rbegin();
         iterator != overlays_.rend(); ++iterator) {
        if (!*iterator || !(*(*iterator)).connected()) {
            continue;
        }
        const Control::Ptr overlay = (*(*iterator)).overlay();
        if (overlay) {
            pending.append_or_throw({overlay, stxlib::Optional<RuntimeId>::none(), {}, 0U, true, window_clip, 0U});
        }
    }

    while (!pending.empty()) {
        PendingInspectionNode current = pending.take_last();
        const Control::Ptr& control = current.control;
        if (!control || !(*control).is_alive() || !detail::ControlTreeAccess::indexed_by(*control, segment())) {
            continue;
        }
        ++snapshot.total_controls;

        const Rect absolute = absolute_bounds_of(*control);
        const Insets outsets = detail::ControlTreeAccess::effective_visual_outsets(*control);
        const Rect visual = visual_bounds_of(*control, outsets);
        const Rect effective_clip = Rect::intersection(
            visual, current.ancestor_clip);
        const Rect window_visible = Rect::intersection(visual, window_clip);
        const Rect viewport = detail::ControlTreeAccess::child_viewport_rectangle(*control);
        const ScaleFrame frame = local_frame_of(*control);
        const Rect absolute_viewport = frame_to_outer(frame, viewport);
        const Rect child_clip = Rect::intersection(
            current.ancestor_clip, absolute_viewport);

        if (snapshot.controls.size() < options.maximum_controls) {
            VisualControlInspection inspected;
            inspected.runtime_id = detail::ControlTreeAccess::runtime_id_(*control);
            inspected.stable_id = detail::ControlTreeAccess::stable_id_(*control).value();
            inspected.parent_runtime_id = current.parent_runtime_id;
            inspected.parent_stable_id = current.parent_stable_id;
            inspected.depth = current.depth;
            inspected.overlay_tree = current.overlay_tree;
            inspected.layout.requested_bounds = detail::ControlTreeAccess::requested_bounds_(*control);
            inspected.layout.arranged_bounds = detail::ControlTreeAccess::arranged_bounds_(*control);
            inspected.layout.absolute_bounds = absolute;
            inspected.layout.client_rectangle = (*control).client_rectangle();
            inspected.layout.display_rectangle = (*control).display_rectangle();
            inspected.layout.child_viewport = viewport;
            inspected.layout.visual_bounds = visual;
            inspected.layout.effective_clip = effective_clip;
            inspected.layout.visual_outsets = outsets;
            inspected.layout.margin = (*control).margin.read();
            inspected.layout.padding = (*control).padding.read();
            inspected.layout.minimum_size = (*control).minimum_size.read();
            inspected.layout.maximum_size = (*control).maximum_size.read();
            inspected.layout.dock = (*control).dock.read();
            inspected.layout.anchor = (*control).anchor.read();
            inspected.layout.auto_size = (*control).auto_size.read();
            inspected.layout.clipped_by_ancestor =
                effective_clip != window_visible;
            inspected.layout.fully_clipped = effective_clip.empty();
            inspected.layout.ancestor_clip_count = current.ancestor_clip_count;
            inspected.layout.transaction = (*control).layout_transaction_state();
            inspected.layout.effective_scale = frame.scale;
            inspected.layout.content_frame = detail::ControlTreeAccess::root_content_frame(*control);
            for (stxlib::usize record = 0U; record < overflow_records_.count(); ++record) {
                if (overflow_records_[record].owner != detail::ControlTreeAccess::runtime_id_(*control)) {
                    continue;
                }
                // Diagnostic: a record the snapshot cannot hold is left out.
                const stxlib::OperationStatus kept = inspected.layout.overflows.push_copy(overflow_records_[record]);
                static_cast<void>(kept);
            }

            inspected.state.visible = (*control).visible.read();
            inspected.state.layout_collapsed =
                detail::ControlTreeAccess::granted_layout_collapsed(*control);
            inspected.state.effectively_visible =
                (*control).effectively_visible();
            inspected.state.enabled = (*control).enabled.read();
            inspected.state.effectively_enabled =
                (*control).effectively_enabled();
            inspected.state.focusable = (*control).focusable.read();
            inspected.state.focused = focused_.lock().get() == control.get();
            inspected.state.focus_cue_visible =
                inspected.state.focused && focus_cue_visible_;
            inspected.state.hovered = hovered_.lock().get() == control.get();
            inspected.state.pressed = pressed_.lock().get() == control.get();
            inspected.state.pointer_captured =
                captured_.lock().get() == control.get();
            inspected.state.hit_test_transparent =
                (*control).hit_test_transparent.read();
            inspected.state.window_active = active_;
            inspected.state.initializing = (*control).initializing();
            inspected.state.visual_status = detail::ControlTreeAccess::visual_status_(*control);
            inspected.dirty = detail::ControlTreeAccess::root_dirty(*control);
            inspected.subtree_dirty = detail::ControlTreeAccess::root_subtree_dirty(*control);
            inspected.paint_plane = detail::ControlTreeAccess::placed_plane(*control);
            inspected.theme_id = std::string((*control).effective_theme().id());
            inspected.theme_override = static_cast<bool>(detail::ControlTreeAccess::theme_override_(*control));
            inspected.authored_material = detail::ControlTreeAccess::authored_surface_material_(*control);

            const std::shared_ptr<const detail::DisplayChunk> chunk =
                detail::ControlTreeAccess::root_display_chunk(*control);
            if (chunk) {
                inspected.display_chunk.set((*chunk).info());
                // What the picture draws: its commands, and the side items
                // placed among them (drawing sub-plan 9).
                const std::vector<SideCommand> sides = side_commands(*chunk);
                const detail::DisplayCommandList& commands = (*chunk).commands();
                inspected.total_display_operations = commands.size() + sides.size();
                inspected.display_chunk_current =
                    !has_dirty(detail::ControlTreeAccess::root_dirty(*control), Dirty::paint) &&
                    (*chunk).plane() == detail::ControlTreeAccess::placed_plane(*control) &&
                    (*chunk).logical_bounds() == Rect{0.0, 0.0,
                        detail::ControlTreeAccess::arranged_bounds_(*control).width,
                        detail::ControlTreeAccess::arranged_bounds_(*control).height};
                if (options.include_display_operations) {
                    const std::size_t count = std::min(
                        options.maximum_operations_per_control,
                        inspected.total_display_operations);
                    inspected.display_operations.reserve(count);
                    std::size_t side = 0U;
                    for (std::size_t index = 0U; index <= commands.size(); ++index) {
                        while (side < sides.size() && sides[side].before <= index &&
                               inspected.display_operations.size() < count) {
                            inspected.display_operations.push_back(inspect_operation(
                                sides[side].command, index, options.include_text, options.include_resolved_text,
                                text_metrics_provider_));
                            ++side;
                        }
                        if (index == commands.size() || inspected.display_operations.size() >= count) {
                            break;
                        }
                        inspected.display_operations.push_back(inspect_operation(
                            commands[index], index, options.include_text, options.include_resolved_text,
                            text_metrics_provider_));
                    }
                    inspected.display_operations_truncated =
                        count != inspected.total_display_operations;
                }
            }
            snapshot.controls.push_back(std::move(inspected));
        } else {
            snapshot.controls_truncated = true;
        }

        const std::vector<Control::Ptr> children = detail::ControlTreeAccess::children_(*control);
        for (ControlList::const_reverse_iterator iterator = children.rbegin();
             iterator != children.rend(); ++iterator) {
            const Control::Ptr& child = *iterator;
            if (!child || !(*child).is_alive() || !detail::ControlTreeAccess::indexed_by(*child, segment()) ||
                detail::ControlTreeAccess::parent_(*child).lock().get() != control.get()) {
                continue;
            }
            pending.append_or_throw({child,
                               stxlib::Optional<RuntimeId>::of(detail::ControlTreeAccess::runtime_id_(*control)),
                               std::string(detail::ControlTreeAccess::stable_id_(*control).value()),
                               current.depth + 1U,
                               current.overlay_tree, child_clip,
                               current.ancestor_clip_count + 1U});
        }
    }

    return snapshot;
}

} // namespace gui_forms
