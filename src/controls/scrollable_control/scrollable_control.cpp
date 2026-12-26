#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/collections/array.hpp"
#include "gui_forms/controls/scrollable_control.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/detail/property_binding_adapters.hpp"
#include "scrolling_utilities.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "scrollable_anatomy.hpp"
#include "row_scroll.hpp"
#include "scroll_snap_property.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/window.hpp"
#include "../../core/surface_root/access/surface_tree_access.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../range_control/scroll_bar/scroll_bar_painting.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace gui_forms {

using namespace scrolling_detail;

ScrollableControl::ScrollableControl(StableId stable_id)
    : Control(std::move(stable_id)),
      horizontal_scroll_(*this, ScrollOrientation::horizontal),
      vertical_scroll_(*this, ScrollOrientation::vertical),
      horizontal_glide_(*this, MotionCurve::follow()),
      vertical_glide_(*this, MotionCurve::follow()) {
    paint_declared_parts(typeid(ScrollableControl));
    // A scrollable control paints only its scroll bars and their corner, at
    // its right and bottom edges, and update_scrollbars repaints those when
    // its viewport or content changes; the rest is its children's. So a
    // resize in place keeps its pixels and damages only the strips it
    // exposed or vacated (resize R-8). A derived type whose own paint
    // depends on its size sets resize_redraw again.
    Control::set_style(ControlStyles::resize_redraw, false);
    // Each glide's step moves its axis; the step's scroll invalidates.
    horizontal_glide_.set_listener(MotionListener::bind<ScrollableControl, &ScrollableControl::glide_stepped>(*this));
    vertical_glide_.set_listener(MotionListener::bind<ScrollableControl, &ScrollableControl::glide_stepped>(*this));
}

void ScrollableControl::validate_size(Size size, const char* message) {
    if (!std::isfinite(size.width) || !std::isfinite(size.height) ||
        size.width < 0.0 || size.height < 0.0) {
        throw std::invalid_argument(message);
    }
}

void ScrollableControl::validate_axis_value(double value,
                                            const char* message) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(message);
    }
}

// The capabilities' hooks (study section 14; G9).

void ScrollableControl::prepare_write(const decltype(auto_scroll)&, bool&) {
    require_mutable();
}

// Turning auto scroll off returns the content to its origin; a moved
// position is reported before the derived class's reaction.
void ScrollableControl::written(const decltype(auto_scroll)&) {
    const Point previous_position = scroll_position_;
    if (auto_scroll.read()) {
        scroll_state_ |= scroll_state_auto_scrolling;
    } else {
        stop_glides();
        scroll_state_ &= ~scroll_state_auto_scrolling;
        scroll_position_ = {};
        horizontal_scroll_.value_ = horizontal_scroll_.minimum_;
        vertical_scroll_.value_ = vertical_scroll_.minimum_;
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
    if (previous_position != scroll_position_) {
        on_scroll_position_changed();
    }
    on_auto_scroll_changed(previous_position);
}

void ScrollableControl::on_auto_scroll_changed(Point) {}

void ScrollableControl::prepare_write(const decltype(has_scrollbars)&, bool&) {
    require_mutable();
}

// The bars take space again, or stop taking it: the viewport is laid out
// again. Autohide's bars start hidden.
void ScrollableControl::written(const decltype(has_scrollbars)&) {
    hide_autohide_bars();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
}

double ScrollableControl::reserved_bar_thickness() const noexcept {
    const double reserved = has_scrollbars.read() ? scrollbar_thickness_ : 0.0;
    return reserved;
}

void ScrollableControl::reveal_autohide_bars() {
    if (!scroll_bars_autohide()) {
        return;
    }
    const FrameTime now = FrameClock::now();
    autohide_deadline_ = now + scroll_autohide_delay_default;
    // Shown or hidden, the bars repaint their strips alone: they are the
    // overlay, drawn over the content, which keeps its pixels.
    if (!bars_revealed_) {
        bars_revealed_ = true;
        invalidate(Dirty::hit_test);
        invalidate_scroll_bar_strips(viewport_rectangle_);
    }
    if (autohide_frames_.connected() || window() == nullptr) {
        return;
    }
    const std::shared_ptr<ScrollableControl> self =
        std::static_pointer_cast<ScrollableControl>(shared_from_this());
    autohide_frames_ = (*window()).schedule_ui_timer(
        *this, scroll_autohide_check_interval, now + scroll_autohide_check_interval, AutohideTick{self});
}

void ScrollableControl::hide_autohide_bars() {
    autohide_frames_.disconnect();
    if (!bars_revealed_) {
        return;
    }
    bars_revealed_ = false;
    invalidate(Dirty::hit_test);
    invalidate_scroll_bar_strips(viewport_rectangle_);
}

void ScrollableControl::AutohideTick::operator()(FrameTime now) const {
    const std::shared_ptr<ScrollableControl> live = control.lock();
    if (live) {
        (*live).autohide_check(now);
    }
}

// A held thumb, arrow or track keeps the bars; otherwise they hide once the
// content has been still for the delay.
void ScrollableControl::autohide_check(FrameTime now) {
    const bool held = dragging_orientation_.present() || pressed_part_ != ScrollPart::none;
    if (held || scrolling_smoothly()) {
        autohide_deadline_ = now + scroll_autohide_delay_default;
        return;
    }
    if (now < autohide_deadline_ && scroll_bars_autohide()) {
        return;
    }
    hide_autohide_bars();
}

void ScrollableControl::prepare_write(const decltype(auto_scroll_margin)&, Size& incoming) {
    require_mutable();
    validate_size(incoming, "AutoScrollMargin must be finite and nonnegative");
}

void ScrollableControl::written(const decltype(auto_scroll_margin)&) {
    if (!auto_scroll.read()) {
        return;
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
}

void ScrollableControl::prepare_write(const decltype(auto_scroll_min_size)&, Size& incoming) {
    require_mutable();
    validate_size(incoming, "AutoScrollMinSize must be finite and nonnegative");
}

// As Windows Forms' setter writes AutoScroll, a minimum size turns auto
// scroll on through its own write (and its derived reaction).
void ScrollableControl::written(const decltype(auto_scroll_min_size)&) {
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
    if (!auto_scroll.read()) {
        auto_scroll = true;
    }
}

// auto_scroll_position is a view of the scroll position: the read negates
// it, as Windows Forms reports it; a write scrolls to the given position,
// clamped at zero.
void ScrollableControl::write_view(const decltype(auto_scroll_position)&, Point incoming) {
    require_mutable();
    if (!std::isfinite(incoming.x) || !std::isfinite(incoming.y)) {
        throw std::invalid_argument("AutoScrollPosition must be finite");
    }
    static_cast<void>(scroll_to({std::max(0.0, incoming.x), std::max(0.0, incoming.y)}));
}

Point ScrollableControl::read_view(const decltype(auto_scroll_position)&) const {
    const Point negated{-scroll_position_.x, -scroll_position_.y};
    return negated;
}

// wheel_scrolls is read by handle_wheel at each wheel turn, so a write has
// nothing to touch: a glide already under way finishes.
void ScrollableControl::prepare_write(const decltype(wheel_scrolls)&, bool&) {
    require_mutable();
}

void ScrollableControl::written(const decltype(wheel_scrolls)&) {}

// scroll_snap is read where a precise scroll comes to rest (the window's
// settle asks touch_declaration for snap_travel), so a write has nothing to
// touch: a glide already under way finishes.
void ScrollableControl::prepare_write(const decltype(scroll_snap)&, ScrollSnap& incoming) {
    require_mutable();
    if (incoming != ScrollSnap::none && incoming != ScrollSnap::proximity && incoming != ScrollSnap::mandatory) {
        throw std::invalid_argument("ScrollableControl scroll snap is unknown");
    }
}

void ScrollableControl::written(const decltype(scroll_snap)&) {}

bool ScrollableControl::content_scrolls() const noexcept {
    const bool scrolls = auto_scroll.read();
    return scrolls;
}

Rect ScrollableControl::display_rectangle() const noexcept {
    const Rect viewport = effective_viewport_rectangle();
    return {viewport.x - scroll_position_.x,
            viewport.y - scroll_position_.y,
            std::max(viewport.width, content_extent_.width),
            std::max(viewport.height, content_extent_.height)};
}

Rect ScrollableControl::effective_viewport_rectangle() const noexcept {
    // Composite controls commonly own their child arrangement while retaining
    // Panel/ContainerControl behavior. With no bar shown, their viewport is
    // always the live client rectangle even when they deliberately bypass
    // ScrollableControl's child-layout pass (auto_scroll is on by default,
    // so this cannot wait for auto_scroll to be off).
    if (!horizontal_scroll_.visible_ && !vertical_scroll_.visible_) {
        return client_rectangle();
    }
    return viewport_rectangle_;
}

void ScrollableControl::set_hscroll(bool visible) {
    require_mutable();
    if (auto_scroll.read()) {
        return;
    }
    horizontal_scroll_.set_visible(visible);
}

void ScrollableControl::set_vscroll(bool visible) {
    require_mutable();
    if (auto_scroll.read()) {
        return;
    }
    vertical_scroll_.set_visible(visible);
}

// The bits that name another member's state are read from it, so they
// never disagree with it (hscroll() changed at once by set_hscroll, while the
// stored bit followed only at the next arrange): auto scrolling is the
// auto_scroll cell, a bar's visibility its axis's. The others are kept here.
bool ScrollableControl::get_scroll_state(std::uint32_t bit) const noexcept {
    std::uint32_t state = scroll_state_ & ~(scroll_state_auto_scrolling | scroll_state_hscroll_visible |
                                            scroll_state_vscroll_visible);
    if (auto_scroll.read()) {
        state |= scroll_state_auto_scrolling;
    }
    if (hscroll()) {
        state |= scroll_state_hscroll_visible;
    }
    if (vscroll()) {
        state |= scroll_state_vscroll_visible;
    }
    const bool set = (state & bit) != 0U;
    return set;
}

void ScrollableControl::set_scroll_state(std::uint32_t bit, bool value) {
    require_mutable();
    constexpr std::uint32_t known = scroll_state_auto_scrolling |
        scroll_state_hscroll_visible | scroll_state_vscroll_visible |
        scroll_state_user_has_scrolled | scroll_state_full_drag;
    if (bit == 0U || (bit & ~known) != 0U) {
        throw std::invalid_argument("unknown ScrollableControl state bit");
    }
    if ((bit & scroll_state_auto_scrolling) != 0U) {
        auto_scroll = value;
    }
    if ((bit & scroll_state_hscroll_visible) != 0U) {
        set_hscroll(value);
    }
    if ((bit & scroll_state_vscroll_visible) != 0U) {
        set_vscroll(value);
    }
    const std::uint32_t passive = bit &
        (scroll_state_user_has_scrolled | scroll_state_full_drag);
    if (value) {
        scroll_state_ |= passive;
    } else {
        scroll_state_ &= ~passive;
    }
}

ScrollSnapshot ScrollableControl::scroll_snapshot() const noexcept {
    return {auto_scroll.read(), scroll_position_, auto_scroll_margin.read(),
            auto_scroll_min_size.read(), display_rectangle(),
            effective_viewport_rectangle(),
            horizontal_scroll_.snapshot(), vertical_scroll_.snapshot()};
}

namespace {

// An auto-size child's preferred size in `client` as the anchor layout asks
// it (Control::arrange: unbounded only on a degenerate side), through the
// child's measure cache (Control::measure_for_layout). The extent and the
// anchor layout put the same question in one arrange, and an arrange that
// changes nothing the child reads (a sibling's new size) is answered from
// the cache: only a measure-dirty child is measured again. A question the
// cache cannot key is measured uncached, as get_preferred_size does.
Size anchored_preferred_size(Control& child, Size client) {
    const Size offered{client.width == 0.0 ? practical_unbounded_extent : client.width,
                       client.height == 0.0 ? practical_unbounded_extent : client.height};
    const LayoutConstraint constraint = layout_constraint_at_most(offered);
    if (valid_layout_constraint(constraint)) {
        const Size cached = child.measure_for_layout(constraint);
        return cached;
    }
    const Size measured = child.get_preferred_size(client);
    return measured;
}

} // namespace

Size ScrollableControl::content_extent() {
    const Size painted = painted_content_extent();
    Size extent{
        std::max({0.0, auto_scroll_min_size.read().width, std::isfinite(painted.width) ? painted.width : 0.0}),
        std::max({0.0, auto_scroll_min_size.read().height, std::isfinite(painted.height) ? painted.height : 0.0})};
    const Insets own_padding = padding.read();
    // The anchor layout's client, before any bar takes its share. A bar
    // narrows it, and a child anchored to the far edge moves in with it: such
    // a child adds what it needs at any width (anchored_child_reach), not
    // where it lies at this one, so a child stretched over the client never
    // asks for the other bar once one bar is shown.
    const Rect client = client_rectangle();
    const Rect anchor_client{client.x + own_padding.left, client.y + own_padding.top,
                             std::max(0.0, client.width - own_padding.left - own_padding.right),
                             std::max(0.0, client.height - own_padding.top - own_padding.bottom)};
    const std::vector<Control::Ptr> retained = snapshot_layout_children();
    for (const Control::Ptr& child : retained) {
        if (!is_current_layout_child(child) || !(*child).visible.read() ||
            (*child).dock.read() != DockStyle::none) {
            continue;
        }
        // Where the layout puts it, not where it was written: a child
        // anchored right keeps its distance from the right edge as the
        // control narrows, where its requested bounds would overhang.
        Rect bounds = (*child).requested_bounds();
        Size reach{};
        if (!(*child).auto_size.read()) {
            reach = anchored_child_reach(*child, anchor_client);
        } else {
            // Measured as the anchor layout measures it (Control's layout of
            // an auto-size child: the padded client, unconstrained only on a
            // degenerate side), so the extent is the size the child is given.
            // A {0, 0} proposal became practical_unbounded_extent on both
            // sides, and a child that takes the width it is offered (a Ribbon,
            // a flow panel holding one) reported 1e9 as its width.
            const Size preferred = anchored_preferred_size(*child, {anchor_client.width, anchor_client.height});
            if (!is_alive()) {
                return extent;
            }
            if (!is_current_layout_child(child) || !(*child).visible.read() ||
                (*child).dock.read() != DockStyle::none) {
                continue;
            }
            bounds.width = (*child).auto_size_mode.read() == AutoSizeMode::grow_only
                ? std::max(bounds.width, preferred.width) : preferred.width;
            bounds.height = (*child).auto_size_mode.read() == AutoSizeMode::grow_only
                ? std::max(bounds.height, preferred.height) : preferred.height;
            reach = {std::max(0.0, bounds.x) + bounds.width, std::max(0.0, bounds.y) + bounds.height};
        }
        // The child's bounds, the auto-scroll margin and the control's own
        // padding; not the child's margin. The anchor layout does not place
        // by margins, and Windows Forms' ScrollableControl adds a child's
        // Margin only under a layout engine other than the default one
        // (ApplyScrollbarChanges), which here are the layout panels with
        // their own extents (arrange_scroll_viewport). With the margin, a
        // child filling the client exactly showed a bar under the default
        // auto_scroll.
        extent.width = std::max(
            extent.width,
            reach.width + auto_scroll_margin.read().width + own_padding.right);
        extent.height = std::max(
            extent.height,
            reach.height + auto_scroll_margin.read().height + own_padding.bottom);
    }
    return extent;
}

void ScrollableControl::recompute_scroll_layout(Size client_size) {
    const Size extent = content_extent();
    if (!is_alive()) {
        return;
    }
    arrange_scroll_viewport(client_size, extent);
}

void ScrollableControl::arrange_scroll_viewport(Size client_size, Size measured_content) {
    // An arrange that sets the viewport here places its children at
    // scrolled_slot_shift (this class's, or a derived arrange's, as its
    // contract states), so a scroll may move their pixels by a copy
    // (scroll_copies_children). A derived arrange that never calls this
    // keeps its scrolls repainting the viewport.
    copy_arranged_ = true;
    const Rect previous_viewport = viewport_rectangle_;
    const Size previous_content = content_extent_;
    const bool previous_h = horizontal_scroll_.visible_;
    const bool previous_v = vertical_scroll_.visible_;
    const Point previous_position = scroll_position_;

    content_extent_ = {std::max(auto_scroll_min_size.read().width, measured_content.width),
                       std::max(auto_scroll_min_size.read().height, measured_content.height)};
    if (!is_alive()) {
        return;
    }
    const double width = std::max(0.0, client_size.width);
    const double height = std::max(0.0, client_size.height);
    bool h = auto_scroll.read() ? false : horizontal_scroll_.visible_;
    bool v = auto_scroll.read() ? false : vertical_scroll_.visible_;
    // A shown bar takes its thickness beside the viewport; autohide's take
    // none (has_scrollbars).
    const double reserved = reserved_bar_thickness();
    if (auto_scroll.read()) {
        for (std::int32_t pass = 0; pass != 3; ++pass) {
            const double available_width = std::max(
                0.0, width - (v ? reserved : 0.0));
            const double available_height = std::max(
                0.0, height - (h ? reserved : 0.0));
            const bool next_h = approximately_greater(
                content_extent_.width, available_width);
            const bool next_v = approximately_greater(
                content_extent_.height, available_height);
            if (h == next_h && v == next_v) {
                break;
            }
            h = next_h;
            v = next_v;
        }
    }
    viewport_rectangle_ = {
        0.0, 0.0,
        std::max(0.0, width - (v ? reserved : 0.0)),
        std::max(0.0, height - (h ? reserved : 0.0))};
    content_extent_.width = std::max(content_extent_.width,
                                     viewport_rectangle_.width);
    content_extent_.height = std::max(content_extent_.height,
                                      viewport_rectangle_.height);

    if (auto_scroll.read()) {
        horizontal_scroll_.set_automatic(viewport_rectangle_.width,
                                         content_extent_.width,
                                         scroll_position_.x);
        vertical_scroll_.set_automatic(viewport_rectangle_.height,
                                       content_extent_.height,
                                       scroll_position_.y);
        h = horizontal_scroll_.visible_;
        v = vertical_scroll_.visible_;
    } else {
        horizontal_scroll_.value_ = std::clamp(
            horizontal_scroll_.value_, horizontal_scroll_.minimum_,
            horizontal_scroll_.maximum_position());
        vertical_scroll_.value_ = std::clamp(
            vertical_scroll_.value_, vertical_scroll_.minimum_,
            vertical_scroll_.maximum_position());
    }
    scroll_position_ = {horizontal_scroll_.visible_
                            ? horizontal_scroll_.value_ : 0.0,
                        vertical_scroll_.visible_
                            ? vertical_scroll_.value_ : 0.0};
    if (h) {
        scroll_state_ |= scroll_state_hscroll_visible;
    } else {
        scroll_state_ &= ~scroll_state_hscroll_visible;
    }
    if (v) {
        scroll_state_ |= scroll_state_vscroll_visible;
    } else {
        scroll_state_ &= ~scroll_state_vscroll_visible;
    }

    // A new scroll bar or position moves what is drawn. A viewport or
    // content extent that only changed size repaints the control only when
    // its paint depends on its size; otherwise the resize damage of its
    // exposed strips is enough (Window::keeps_pixels_on_resize).
    const bool scrolled = previous_h != h || previous_v != v || previous_position != scroll_position_;
    const bool resized = previous_viewport != viewport_rectangle_ || previous_content != content_extent_;
    if (scrolled || resized) {
        Dirty effects = Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        if (scrolled || paint_depends_on_size()) {
            effects |= Dirty::paint;
        }
        invalidate(effects);
    }
    // A resize that keeps the bars still moves and rescales them: repaint
    // the strips they occupy, before and after, when the rest keeps its
    // pixels.
    if (resized && !scrolled && !paint_depends_on_size() && (h || v)) {
        invalidate_scroll_bar_strips(previous_viewport);
    }
    if (previous_position != scroll_position_) {
        on_scroll_position_changed();
    }
}

// How far inside the viewport's right and bottom edges autohide's bars
// paint: they stand over the viewport's edge, one bar thickness, and their
// ink (a thumb's contact shadow; the theme states no bound on it) may reach
// one bar thickness further. Shown bars stand outside the viewport.
double ScrollableControl::scroll_bar_reach() const noexcept {
    const double reach = has_scrollbars.read() ? 0.0 : 2.0 * scrollbar_thickness_;
    return reach;
}

// The strips the scroll bars and their corner occupy: from scroll_bar_reach
// inside the narrower and shorter of `previous_viewport` and the current one
// to the control's right and bottom edges, in local coordinates
// (Control::invalidate clips them to the client area).
void ScrollableControl::invalidate_scroll_bar_strips(Rect previous_viewport) {
    const Rect bounds = committed_arranged_bounds();
    const double reach = scroll_bar_reach();
    const double right = std::max(0.0, std::min(previous_viewport.width, viewport_rectangle_.width) - reach);
    const double bottom = std::max(0.0, std::min(previous_viewport.height, viewport_rectangle_.height) - reach);
    if (vscroll() && bounds.width > right) {
        invalidate(Rect{right, 0.0, bounds.width - right, bounds.height});
    }
    if (hscroll() && bounds.height > bottom) {
        invalidate(Rect{0.0, bottom, bounds.width, bounds.height - bottom});
    }
}

void ScrollableControl::adjust_scrollbars(bool display_scrollbars) {
    if (!display_scrollbars) {
        stop_glides();
        const Point previous_position = scroll_position_;
        horizontal_scroll_.visible_ = false;
        vertical_scroll_.visible_ = false;
        scroll_position_ = {};
        scroll_state_ &= ~(scroll_state_hscroll_visible |
                           scroll_state_vscroll_visible);
        if (previous_position != scroll_position_) {
            on_scroll_position_changed();
        }
    }
}

void ScrollableControl::arrange(Rect final_bounds) {
    if (arranging_scroll_) {
        Control::arrange(final_bounds);
        return;
    }
    arranging_scroll_ = true;
    struct Reset final {
        bool& value;
        ~Reset() { value = false; }
    } reset{arranging_scroll_};
    const Rect previous_bounds = committed_arranged_bounds();
    const Rect previous_viewport = viewport_rectangle_;
    arrange_self(final_bounds);
    recompute_scroll_layout({final_bounds.width, final_bounds.height});
    if (!is_alive()) {
        return;
    }
    if (auto_scroll.read()) {
        adjust_scrollbars(true);
    }
    Control::arrange(final_bounds);
    copy_arranged_ = true;
    const Point previous_painted = painted_scroll_position_;
    const Point painted = device_scroll_position();
    painted_scroll_position_ = painted;
    // Right to left, the base arrange mirrored the slots, so scrolling the
    // logical content toward the left moves them to the right.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    if (painted != Point{}) {
        for (const Control::Ptr& child : children()) {
            if (!child || !(*child).is_alive() || !(*child).visible.read() ||
                (*child).dock.read() != DockStyle::none) {
                continue;
            }
            // The base arrange just assigned the unscrolled slot; offset that, not
            // the committed bounds, which still carry the previous scroll offset.
            Rect bounds = (*child).pending_layout_bounds();
            bounds.x += mirrored ? painted.x : -painted.x;
            bounds.y -= painted.y;
            set_child_layout(child, bounds);
        }
    }
    if (!scroll_copy_pending_) {
        return;
    }
    // A scroll left the viewport's repaint to this arrange: the children
    // moved by whole device pixels, so their pixels are copied and only the
    // band exposed and the bars are repainted, when this arrange changed
    // nothing else in the viewport and the surface accepts the copy.
    scroll_copy_pending_ = false;
    const Point moved{mirrored ? painted.x - previous_painted.x : previous_painted.x - painted.x,
                      previous_painted.y - painted.y};
    const Rect arranged = committed_arranged_bounds();
    const bool unchanged = previous_viewport == viewport_rectangle_ &&
        previous_bounds.width == arranged.width && previous_bounds.height == arranged.height;
    bool copied = unchanged && moved == Point{};
    if (unchanged && !copied && surface_root() != nullptr) {
        copied = (*surface_root()).request_scroll_copy(*this, moved);
    }
    // The bars were repainted by the scroll (apply_axis_value); what they
    // paint over the viewport was copied with it.
    if (copied && moved != Point{}) {
        invalidate_scroll_bar_ink(moved);
    }
    if (!copied) {
        invalidate(Dirty::paint);
    }
}

// The bars are this control's overlay paint, drawn above its children:
// what of them lies over the viewport moved with the copy: any bar's ink, a
// band of one bar thickness inside the edge, and autohide's bars themselves
// (scroll_bar_reach). That band is repainted where it is and where the copy
// moved it, in local coordinates (Control::invalidate clips them to the
// client area).
void ScrollableControl::invalidate_scroll_bar_ink(const Point moved) {
    const double margin = std::max(scrollbar_thickness_, scroll_bar_reach());
    const double right = viewport_rectangle_.width;
    const double bottom = viewport_rectangle_.height;
    if (vscroll()) {
        const Rect band{right - margin, 0.0, margin, bottom};
        invalidate(band);
        invalidate(Rect{band.x + moved.x, band.y + moved.y, band.width, band.height});
    }
    if (hscroll()) {
        const Rect band{0.0, bottom - margin, right, margin};
        invalidate(band);
        invalidate(Rect{band.x + moved.x, band.y + moved.y, band.width, band.height});
    }
}

Point ScrollableControl::scrolled_slot_shift(const Point position) const noexcept {
    const double scale = surface_scale();
    const Point rounded = scale > 0.0 ? Point{std::round(position.x * scale) / scale,
                                              std::round(position.y * scale) / scale}
                                      : position;
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    return Point{mirrored ? rounded.x : -rounded.x, -rounded.y};
}

Point ScrollableControl::translate_scrolled_children(const Point before) {
    const Point from = scrolled_slot_shift(before);
    const Point to = scrolled_slot_shift(scroll_position_);
    const Point moved{to.x - from.x, to.y - from.y};
    painted_scroll_position_ = device_scroll_position();
    if (moved == Point{}) {
        return moved;
    }
    for (const Control::Ptr& child : children()) {
        if (!child || !(*child).is_alive() || !(*child).visible.read() ||
            (*child).dock.read() != DockStyle::none) {
            continue;
        }
        const Rect placed = (*child).pending_layout_bounds();
        set_child_layout(child, {placed.x + moved.x, placed.y + moved.y, placed.width, placed.height});
    }
    return moved;
}

// The scroll position rounded to whole device pixels, where the children are
// placed (a scroll then moves their pixels exactly).
Point ScrollableControl::device_scroll_position() const noexcept {
    const double scale = surface_scale();
    if (!(scale > 0.0)) {
        return scroll_position_;
    }
    const Point rounded{std::round(scroll_position_.x * scale) / scale,
                        std::round(scroll_position_.y * scale) / scale};
    return rounded;
}

// Whether a scroll may leave its repaint to the next arrange's copy.
bool ScrollableControl::scroll_copies_children() const noexcept {
    if (!copy_arranged_ || paints_scrolled_content() || surface_root() == nullptr) {
        return false;
    }
    const bool supported = (*surface_root()).scroll_copies_supported();
    return supported;
}

double ScrollableControl::maximum_offset(
    ScrollOrientation orientation) const noexcept {
    const ScrollProperties& axis = orientation == ScrollOrientation::horizontal
        ? horizontal_scroll_ : vertical_scroll_;
    return axis.visible_ ? axis.maximum_position() : 0.0;
}

bool ScrollableControl::apply_axis_value(ScrollOrientation orientation,
                                         double value,
                                         ScrollEventType type,
                                         bool notify) {
    require_mutable();
    validate_axis_value(value, "scroll position must be finite");
    ScrollProperties& axis = orientation == ScrollOrientation::horizontal
        ? horizontal_scroll_ : vertical_scroll_;
    const double old_value = axis.value_;
    const double next = std::clamp(
        value, axis.minimum_, maximum_offset(orientation));
    if (std::abs(next - old_value) <= comparison_epsilon) {
        return false;
    }
    // A position moved from this control's own arrange asks for another
    // arrange: named once (layout liveness); the layout pass ends the loop
    // it makes.
    if (surface_root() != nullptr) {
        static_cast<void>(detail::SurfaceTreeAccess::report_if_arranging(
            *surface_root(), *this, LayoutDiagnosticCode::scroll_in_own_arrange));
    }
    const Point before = scroll_position_;
    axis.value_ = next;
    // Autohide shows the bars while the content moves.
    reveal_autohide_bars();
    if (orientation == ScrollOrientation::horizontal) {
        scroll_position_.x = next;
    } else {
        scroll_position_.y = next;
    }
    if (notify) {
        scroll_state_ |= scroll_state_user_has_scrolled;
    }
    // A scroll is a translation of placed content, not a layout input: the
    // children move to their new origins at their size, which the layout
    // pass places without arranging them or this control. Their pixels move
    // by a copy the settle records when the surface accepts one
    // (SurfaceRoot::owe_scroll_copy); otherwise the viewport repaints. The
    // bars repaint now either way, which also asks the host for a frame.
    Dirty effects = Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
    const bool copy = scroll_copies_children() && (vscroll() || hscroll());
    const Point moved = translate_scrolled_children(before);
    if (copy && moved != Point{} && surface_root() != nullptr) {
        detail::SurfaceTreeAccess::owe_scroll_copy(*surface_root(), *this, moved);
        // The bars' ink over the viewport, where it is and where the copy
        // moves it (repainted with the viewport when the copy is refused).
        invalidate_scroll_bar_ink(moved);
    } else if (!copy) {
        effects |= Dirty::paint;
    }
    invalidate(effects);
    if (copy) {
        invalidate_scroll_bar_strips(viewport_rectangle_);
    }
    on_scroll_position_changed();
    if (notify) {
        notify_scroll(orientation, type, old_value, next);
    }
    return true;
}

namespace {

// One axis of a scroll for assistive technology: shown, enabled and a range
// past one page (ScrollableControl::semantic_scroll).
SemanticScrollAxis semantic_axis_of(const ScrollAxisSnapshot& axis, double reachable) noexcept {
    SemanticScrollAxis published{};
    published.scrolls = axis.visible && axis.enabled && reachable > axis.minimum;
    if (!published.scrolls) {
        return published;
    }
    published.position = std::clamp((axis.value - axis.minimum) / (reachable - axis.minimum) * 100.0, 0.0, 100.0);
    const double whole = axis.maximum - axis.minimum + 1.0;
    published.view_size = whole > 0.0 ? std::clamp(axis.large_change / whole * 100.0, 0.0, 100.0) : 100.0;
    return published;
}

// The input type a semantic amount stands for, as the bars' arrows and
// track raise it.
ScrollEventType scroll_event_of(SemanticScrollAmount amount) noexcept {
    switch (amount) {
    case SemanticScrollAmount::large_decrement:
        return ScrollEventType::large_decrement;
    case SemanticScrollAmount::small_decrement:
        return ScrollEventType::small_decrement;
    case SemanticScrollAmount::small_increment:
        return ScrollEventType::small_increment;
    case SemanticScrollAmount::large_increment:
        return ScrollEventType::large_increment;
    case SemanticScrollAmount::none:
        break;
    default:
        // A value outside the enumeration: the fallback after the switch.
        break;
    }
    return ScrollEventType::thumb_position;
}

// The signed step of `amount` on an axis.
double scroll_step_of(SemanticScrollAmount amount, const ScrollAxisSnapshot& axis) noexcept {
    switch (amount) {
    case SemanticScrollAmount::large_decrement:
        return -axis.large_change;
    case SemanticScrollAmount::small_decrement:
        return -axis.small_change;
    case SemanticScrollAmount::small_increment:
        return axis.small_change;
    case SemanticScrollAmount::large_increment:
        return axis.large_change;
    case SemanticScrollAmount::none:
        break;
    default:
        // A value outside the enumeration: the fallback after the switch.
        break;
    }
    return 0.0;
}

} // namespace

stxlib::Optional<SemanticScroll> ScrollableControl::semantic_scroll() const {
    SemanticScroll scroll{};
    scroll.horizontal = semantic_axis_of(horizontal_scroll_.snapshot(), maximum_offset(ScrollOrientation::horizontal));
    scroll.vertical = semantic_axis_of(vertical_scroll_.snapshot(), maximum_offset(ScrollOrientation::vertical));
    if (!scroll.horizontal.scrolls && !scroll.vertical.scrolls) {
        return stxlib::Optional<SemanticScroll>::none();
    }
    return stxlib::Optional<SemanticScroll>::of(scroll);
}

bool ScrollableControl::on_semantic_scroll(const SemanticScrollRequest& request) {
    const stxlib::Optional<SemanticScroll> scroll = semantic_scroll();
    if (scroll.absent()) {
        return false;
    }
    bool moved = false;
    const std::array<ScrollOrientation, 2U> orientations{ScrollOrientation::horizontal, ScrollOrientation::vertical};
    for (const ScrollOrientation orientation : orientations) {
        const bool horizontal = orientation == ScrollOrientation::horizontal;
        const SemanticScrollAxis& published = horizontal ? (*scroll.value()).horizontal : (*scroll.value()).vertical;
        const stxlib::Optional<double>& percent = horizontal ? request.horizontal_percent : request.vertical_percent;
        const SemanticScrollAmount amount = horizontal ? request.horizontal : request.vertical;
        if (!published.scrolls || (percent.absent() && amount == SemanticScrollAmount::none)) {
            continue;
        }
        const ScrollAxisSnapshot axis = horizontal ? horizontal_scroll_.snapshot() : vertical_scroll_.snapshot();
        const double reachable = maximum_offset(orientation);
        const double target = percent.present() ? axis.minimum + (reachable - axis.minimum) * (*percent.value() / 100.0)
                                                : axis.value + scroll_step_of(amount, axis);
        const ScrollEventType type = percent.present() ? ScrollEventType::thumb_position : scroll_event_of(amount);
        moved = apply_axis_input(orientation, target, type, true) || moved;
    }
    return moved;
}

bool ScrollableControl::scroll_to(Point position, ScrollEventType type,
                                  bool notify) {
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        throw std::invalid_argument("scroll position must be finite");
    }
    const bool horizontal = apply_axis_input(
        ScrollOrientation::horizontal, position.x, type, notify);
    const bool vertical = apply_axis_input(
        ScrollOrientation::vertical, position.y, type, notify);
    return horizontal || vertical;
}

bool ScrollableControl::scroll_by(Point delta,
                                  ScrollEventType horizontal_type,
                                  ScrollEventType vertical_type,
                                  bool notify) {
    if (!std::isfinite(delta.x) || !std::isfinite(delta.y)) {
        throw std::invalid_argument("scroll delta must be finite");
    }
    const bool horizontal = apply_axis_input(
        ScrollOrientation::horizontal, scroll_position_.x + delta.x,
        horizontal_type, notify);
    const bool vertical = apply_axis_input(
        ScrollOrientation::vertical, scroll_position_.y + delta.y,
        vertical_type, notify);
    return horizontal || vertical;
}

bool ScrollableControl::apply_axis_input(ScrollOrientation orientation,
                                         double value,
                                         ScrollEventType type,
                                         bool notify) {
    validate_axis_value(value, "scroll position must be finite");
    const ScrollProperties& axis = orientation == ScrollOrientation::horizontal
        ? horizontal_scroll_ : vertical_scroll_;
    const double next = std::clamp(
        value, axis.minimum_, maximum_offset(orientation));
    // A write of the position the axis already stands at (a text box
    // restating its offset on paint) leaves a smooth scroll moving.
    if (std::abs(next - axis.value_) > comparison_epsilon) {
        stop_glide(orientation);
    }
    const bool changed = apply_axis_value(orientation, value, type, notify);
    return changed;
}

double ScrollableControl::glide_base(ScrollOrientation orientation) const noexcept {
    const bool horizontal = orientation == ScrollOrientation::horizontal;
    const MotionValue& glide = horizontal ? horizontal_glide_ : vertical_glide_;
    if (!glide.settled()) {
        return glide.target();
    }
    const double position = horizontal ? horizontal_scroll_.value_ : vertical_scroll_.value_;
    return position;
}

void ScrollableControl::stop_glide(ScrollOrientation orientation) noexcept {
    MotionValue& glide = orientation == ScrollOrientation::horizontal
        ? horizontal_glide_ : vertical_glide_;
    if (!glide.settled()) {
        glide.finish();
    }
}

void ScrollableControl::stop_glides() noexcept {
    stop_glide(ScrollOrientation::horizontal);
    stop_glide(ScrollOrientation::vertical);
}

bool ScrollableControl::glide_axis(ScrollOrientation orientation,
                                   double target,
                                   ScrollEventType type,
                                   bool notify) {
    require_mutable();
    validate_axis_value(target, "scroll position must be finite");
    const bool horizontal = orientation == ScrollOrientation::horizontal;
    const ScrollProperties& axis = horizontal ? horizontal_scroll_ : vertical_scroll_;
    MotionValue& glide = horizontal ? horizontal_glide_ : vertical_glide_;
    const double position = axis.value_;
    const double clamped = std::clamp(
        target, axis.minimum_, maximum_offset(orientation));
    if (std::abs(clamped - glide_base(orientation)) <= comparison_epsilon) {
        return false;
    }
    // A settled glide starts from where the position stands now (it may
    // have moved by other means since the last glide settled).
    if (glide.settled()) {
        glide.jump_to(position);
    }
    const MotionStart started = glide.animate_to(clamped);
    if (started == MotionStart::refused || started == MotionStart::unchanged) {
        return false;
    }
    if (started != MotionStart::started) {
        // Reduced motion, an occluded window or no window: the glide stands
        // at its target and the position moves there at once.
        const bool moved = apply_axis_value(orientation, clamped, type, notify);
        return moved;
    }
    if (notify) {
        scroll_state_ |= scroll_state_user_has_scrolled;
        notify_scroll(orientation, type, position, clamped);
    }
    return true;
}

void ScrollableControl::glide_stepped(const MotionStep& step) {
    if (!is_alive()) {
        return;
    }
    const ScrollOrientation orientation = step.value == &horizontal_glide_
        ? ScrollOrientation::horizontal : ScrollOrientation::vertical;
    static_cast<void>(apply_axis_value(orientation, step.current,
                                       ScrollEventType::thumb_track, false));
}

void ScrollableControl::glide_to(Point target) {
    if (!std::isfinite(target.x) || !std::isfinite(target.y)) {
        throw std::invalid_argument("scroll position must be finite");
    }
    static_cast<void>(glide_axis(ScrollOrientation::horizontal, target.x,
                                 ScrollEventType::thumb_position, false));
    static_cast<void>(glide_axis(ScrollOrientation::vertical, target.y,
                                 ScrollEventType::thumb_position, false));
}

bool ScrollableControl::place_scroll_in_arrange(Point position) {
    require_mutable();
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        throw std::invalid_argument("scroll position must be finite");
    }
    const double x = std::clamp(position.x, horizontal_scroll_.minimum_,
                                maximum_offset(ScrollOrientation::horizontal));
    const double y = std::clamp(position.y, vertical_scroll_.minimum_,
                                maximum_offset(ScrollOrientation::vertical));
    const bool horizontal = std::abs(x - horizontal_scroll_.value_) > comparison_epsilon;
    const bool vertical = std::abs(y - vertical_scroll_.value_) > comparison_epsilon;
    if (!horizontal && !vertical) {
        return false;
    }
    if (horizontal) {
        stop_glide(ScrollOrientation::horizontal);
        horizontal_scroll_.value_ = x;
        scroll_position_.x = x;
    }
    if (vertical) {
        stop_glide(ScrollOrientation::vertical);
        vertical_scroll_.value_ = y;
        scroll_position_.y = y;
    }
    // The content is painted by the control at the position it reads in
    // paint, and the arrange calling this places it: no arrange is owed.
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
    on_scroll_position_changed();
    return true;
}

Point ScrollableControl::scroll_target() const noexcept {
    const Point target{
        horizontal_glide_.settled() ? scroll_position_.x : horizontal_glide_.target(),
        vertical_glide_.settled() ? scroll_position_.y : vertical_glide_.target()};
    return target;
}

bool ScrollableControl::scrolling_smoothly() const noexcept {
    const bool moving = !horizontal_glide_.settled() || !vertical_glide_.settled();
    return moving;
}

void ScrollableControl::set_display_rect_location(Point location) {
    if (!std::isfinite(location.x) || !std::isfinite(location.y)) {
        throw std::invalid_argument("display rectangle location must be finite");
    }
    static_cast<void>(scroll_to({std::max(0.0, -location.x),
                                 std::max(0.0, -location.y)}));
}

Point ScrollableControl::scroll_to_control(const Control& control) const {
    Rect bounds;
    if (attached() && control.attached()) {
        const Rect local = rectangle_from_window(control.rectangle_to_window(
            {0.0, 0.0, control.committed_arranged_bounds().width,
             control.committed_arranged_bounds().height}));
        bounds = local;
        if (effective_layout_direction() == LayoutDirection::right_to_left) {
            // Right to left, the content was mirrored about the viewport:
            // its logical place, which the scroll offset moves, is the
            // mirror image.
            const Rect viewport = effective_viewport_rectangle();
            bounds.x = 2.0 * viewport.x + viewport.width - local.x - local.width;
        }
        bounds.x += scroll_position_.x;
        bounds.y += scroll_position_.y;
    } else {
        // Detached controls still have a complete authored retained tree even
        // though no Window has committed descendant layout slots. Walk that
        // logical tree so designer/tests and pre-show initialization can reveal
        // a control without inventing zero-sized arranged geometry.
        bounds = control.requested_bounds();
        for (Control::Ptr ancestor = control.parent(); ancestor;
             ancestor = (*ancestor).parent()) {
            if (ancestor.get() == this) {
                break;
            }
            const Rect parent_bounds = (*ancestor).requested_bounds();
            bounds.x += parent_bounds.x;
            bounds.y += parent_bounds.y;
        }
    }
    Point next = scroll_position_;
    if (bounds.x - auto_scroll_margin.read().width < next.x) {
        next.x = bounds.x - auto_scroll_margin.read().width;
    } else if (bounds.right() + auto_scroll_margin.read().width >
               next.x + viewport_rectangle_.width) {
        next.x = bounds.right() + auto_scroll_margin.read().width -
                 viewport_rectangle_.width;
    }
    if (bounds.y - auto_scroll_margin.read().height < next.y) {
        next.y = bounds.y - auto_scroll_margin.read().height;
    } else if (bounds.bottom() + auto_scroll_margin.read().height >
               next.y + viewport_rectangle_.height) {
        next.y = bounds.bottom() + auto_scroll_margin.read().height -
                 viewport_rectangle_.height;
    }
    const Point offset = control.auto_scroll_offset();
    next.x -= offset.x;
    next.y -= offset.y;
    return {std::max(0.0, next.x), std::max(0.0, next.y)};
}

void ScrollableControl::scroll_control_into_view(
    const Control::Ptr& control) {
    require_mutable();
    if (!control || !contains(*control) || !auto_scroll.read() ||
        (!hscroll() && !vscroll()) || viewport_rectangle_.empty()) {
        return;
    }
    static_cast<void>(scroll_to(scroll_to_control(*control)));
    scroll_state_ &= ~scroll_state_user_has_scrolled;
}

void ScrollableControl::notify_scroll(ScrollOrientation orientation,
                                      ScrollEventType type,
                                      double old_value,
                                      double new_value) {
    ScrollEvent event{type, old_value, new_value, orientation};
    last_scroll_event_.set(event);
    ++scroll_event_revision_;
    gui_forms::detail::call_out_last(scroll_event_, event);
}

ScrollableControl::AxisGeometry ScrollableControl::axis_geometry(
    ScrollOrientation orientation) const noexcept {
    const ScrollProperties& axis = orientation == ScrollOrientation::horizontal
        ? horizontal_scroll_ : vertical_scroll_;
    const AxisGeometry geometry = axis_geometry(orientation, axis.value_);
    return geometry;
}

ScrollableControl::AxisGeometry ScrollableControl::axis_geometry(
    ScrollOrientation orientation, double value) const noexcept {
    AxisGeometry geometry;
    // A theme without scroll arrows (ThemeGeometryTokens::scroll_arrows)
    // gives the track the whole bar. Below twice the button extent the two
    // buttons share the bar (scroll_bar_detail draws no mark in a button
    // smaller than the mark) and the track is gone.
    const double button_extent =
        product::scroll_arrows(*this) ? scrollbar_button_extent_ : 0.0;
    // Autohide's bars stand over the content's bottom and right edges, and
    // only while they show; they leave the corner where both meet empty.
    const bool overlay = !has_scrollbars.read();
    if (overlay && !bars_revealed_) {
        return geometry;
    }
    const double thickness = scrollbar_thickness_;
    if (orientation == ScrollOrientation::horizontal) {
        if (!horizontal_scroll_.visible_) {
            return geometry;
        }
        geometry.bar = overlay
            ? Rect{0.0, std::max(0.0, viewport_rectangle_.height - thickness),
                   std::max(0.0, viewport_rectangle_.width - (vertical_scroll_.visible_ ? thickness : 0.0)), thickness}
            : Rect{0.0, viewport_rectangle_.height, viewport_rectangle_.width, thickness};
        const double button = std::min(button_extent, geometry.bar.width * 0.5);
        geometry.first_button = {geometry.bar.x, geometry.bar.y, button,
                                 geometry.bar.height};
        geometry.last_button = {geometry.bar.right() - button, geometry.bar.y,
                                button, geometry.bar.height};
        geometry.track = {geometry.first_button.right(), geometry.bar.y,
                          std::max(0.0, geometry.bar.width - button * 2.0),
                          geometry.bar.height};
    } else {
        if (!vertical_scroll_.visible_) {
            return geometry;
        }
        geometry.bar = overlay
            ? Rect{std::max(0.0, viewport_rectangle_.width - thickness), 0.0, thickness,
                   std::max(0.0, viewport_rectangle_.height - (horizontal_scroll_.visible_ ? thickness : 0.0))}
            : Rect{viewport_rectangle_.width, 0.0, thickness, viewport_rectangle_.height};
        const double button = std::min(button_extent, geometry.bar.height * 0.5);
        geometry.first_button = {geometry.bar.x, geometry.bar.y,
                                 geometry.bar.width, button};
        geometry.last_button = {geometry.bar.x,
                                geometry.bar.bottom() - button,
                                geometry.bar.width, button};
        geometry.track = {geometry.bar.x, geometry.first_button.bottom(),
                          geometry.bar.width,
                          std::max(0.0, geometry.bar.height - button * 2.0)};
    }
    const bool horizontal = orientation == ScrollOrientation::horizontal;
    const double track_start = horizontal ? geometry.track.x : geometry.track.y;
    const double track_extent = horizontal ? geometry.track.width : geometry.track.height;
    const double viewport_extent = horizontal ? viewport_rectangle_.width : viewport_rectangle_.height;
    const double content = horizontal ? content_extent_.width : content_extent_.height;
    const double proportion = content <= 0.0 ? 1.0 : viewport_extent / content;
    const double maximum = maximum_offset(orientation);
    const double fraction = maximum <= 0.0 ? 0.0 : value / maximum;
    const scroll_bar_detail::ThumbPlacement placed = scroll_bar_detail::place_thumb(
        track_extent, proportion, fraction, minimum_thumb_extent_);
    // The thumb's ends on whole device pixels, within the track.
    const double scale = surface_scale();
    const double device = scale > 0.0 ? scale : 1.0;
    const double track_end = track_start + track_extent;
    const double start = std::clamp(std::round((track_start + placed.offset) * device) / device,
                                    track_start, track_end);
    const double end = std::clamp(std::round((track_start + placed.offset + placed.extent) * device) / device,
                                  start, track_end);
    geometry.thumb = horizontal
        ? Rect{start, geometry.track.y, end - start, geometry.track.height}
        : Rect{geometry.track.x, start, geometry.track.width, end - start};
    // Under RightToLeft the content is mirrored (offset 0 shows its right
    // end), so the horizontal bar runs right to left with it: the first
    // button at the right and the thumb measured from the right end. The
    // bar keeps its place below the viewport, and the vertical bar keeps
    // the right edge (see the right-to-left note in scrollable_control.hpp).
    if (horizontal && effective_layout_direction() == LayoutDirection::right_to_left) {
        geometry.first_button = horizontally_mirrored(geometry.first_button, geometry.bar);
        geometry.last_button = horizontally_mirrored(geometry.last_button, geometry.bar);
        geometry.track = horizontally_mirrored(geometry.track, geometry.bar);
        geometry.thumb = horizontally_mirrored(geometry.thumb, geometry.bar);
    }
    return geometry;
}

ScrollableControl::ScrollPart ScrollableControl::part_at(
    Point local) const noexcept {
    const AxisGeometry horizontal = axis_geometry(ScrollOrientation::horizontal);
    if (horizontal.bar.contains(local)) {
        if (horizontal.first_button.contains(local)) {
            return ScrollPart::horizontal_first;
        }
        if (horizontal.last_button.contains(local)) {
            return ScrollPart::horizontal_last;
        }
        if (horizontal.thumb.contains(local)) {
            return ScrollPart::horizontal_thumb;
        }
        // Before the thumb is toward offset 0: its right under RightToLeft.
        const bool left_of_thumb = local.x < horizontal.thumb.x;
        const bool before = left_of_thumb != (effective_layout_direction() == LayoutDirection::right_to_left);
        return before ? ScrollPart::horizontal_track_before : ScrollPart::horizontal_track_after;
    }
    const AxisGeometry vertical = axis_geometry(ScrollOrientation::vertical);
    if (vertical.bar.contains(local)) {
        if (vertical.first_button.contains(local)) {
            return ScrollPart::vertical_first;
        }
        if (vertical.last_button.contains(local)) {
            return ScrollPart::vertical_last;
        }
        if (vertical.thumb.contains(local)) {
            return ScrollPart::vertical_thumb;
        }
        return local.y < vertical.thumb.y
            ? ScrollPart::vertical_track_before
            : ScrollPart::vertical_track_after;
    }
    return ScrollPart::none;
}

bool ScrollableControl::handle_scroll_pointer(PointerEvent& event) {
    if (event.action == PointerAction::leave) {
        set_hot_part(ScrollPart::none);
        return false;
    }
    const Point local = point_from_window(event.position);
    // A thumb drag or held part whose capture was taken away (the sequence
    // broken, the control made unavailable) ends before a move is read, so
    // later moves neither scroll nor steer a repeat (A-gf-controls-13-F3). A
    // release is not tested: the window frees a primary press's capture as
    // the release arrives.
    if (event.action == PointerAction::move && !has_pointer_capture() &&
        (dragging_orientation_.present() || pressed_part_ != ScrollPart::none)) {
        end_broken_scroll_press();
    }
    if (dragging_orientation_.present()) {
        if (event.pointer_id != 0U && dragging_pointer_id_ != 0U &&
            event.pointer_id != dragging_pointer_id_) {
            return false;
        }
        const AxisGeometry geometry = axis_geometry((*dragging_orientation_.value()));
        const double track_extent = (*dragging_orientation_.value()) ==
                ScrollOrientation::horizontal
            ? geometry.track.width : geometry.track.height;
        const double thumb_extent = (*dragging_orientation_.value()) ==
                ScrollOrientation::horizontal
            ? geometry.thumb.width : geometry.thumb.height;
        const double travel = std::max(0.0, track_extent - thumb_extent);
        if (event.action == PointerAction::move && travel > 0.0) {
            // A right-to-left horizontal thumb runs from the right end.
            const double horizontal_movement = effective_layout_direction() == LayoutDirection::right_to_left
                ? dragging_origin_.x - local.x : local.x - dragging_origin_.x;
            const double movement = (*dragging_orientation_.value()) ==
                    ScrollOrientation::horizontal
                ? horizontal_movement
                : local.y - dragging_origin_.y;
            const double next = dragging_start_value_ + movement *
                maximum_offset((*dragging_orientation_.value())) / travel;
            static_cast<void>(apply_axis_input((*dragging_orientation_.value()), next,
                                               ScrollEventType::thumb_track,
                                               true));
            event.handled = true;
            return true;
        }
        if (event.action == PointerAction::up) {
            const ScrollOrientation orientation = (*dragging_orientation_.value());
            const double value = orientation == ScrollOrientation::horizontal
                ? scroll_position_.x : scroll_position_.y;
            dragging_orientation_.reset();
            dragging_pointer_id_ = 0U;
            set_pointer_capture(false);
            notify_scroll(orientation, ScrollEventType::thumb_position,
                          value, value);
            // The thumb shows pressed no longer; the hover is where the
            // pointer was released.
            invalidate_scroll_bar_strips(viewport_rectangle_);
            set_hot_part(part_at(local));
            event.handled = true;
            return true;
        }
        event.handled = true;
        return true;
    }
    if (pressed_part_ != ScrollPart::none) {
        if (event.pointer_id != 0U && pressed_pointer_id_ != 0U &&
            event.pointer_id != pressed_pointer_id_) {
            return false;
        }
        if (event.action == PointerAction::move) {
            repeat_pointer_ = local;
            set_hot_part(part_at(local));
        } else if (event.action == PointerAction::up) {
            stop_press();
            set_pointer_capture(false);
            invalidate_scroll_bar_strips(viewport_rectangle_);
            set_hot_part(part_at(local));
        } else {
            // Other buttons and wheels while the press holds are taken.
        }
        event.handled = true;
        return true;
    }
    if (event.action == PointerAction::move) {
        set_hot_part(part_at(local));
        return false;
    }
    if (event.action != PointerAction::down ||
        event.button != PointerButton::primary) {
        return false;
    }
    const ScrollPart part = part_at(local);
    if (part == ScrollPart::none) {
        return false;
    }
    const bool horizontal = part >= ScrollPart::horizontal_first &&
        part <= ScrollPart::horizontal_last;
    const ScrollOrientation orientation = horizontal
        ? ScrollOrientation::horizontal : ScrollOrientation::vertical;
    ScrollProperties& axis = horizontal ? horizontal_scroll_ : vertical_scroll_;
    if (!axis.enabled_) {
        event.handled = true;
        return true;
    }
    // A thumb drag or a held part starts with the capture and only if it
    // was taken: a refused capture, or capture handlers that drop the
    // control, leave no press standing for the next move to notice.
    event.handled = true;
    const Control::Ptr lifetime = shared_from_this();
    if (part == ScrollPart::horizontal_thumb ||
        part == ScrollPart::vertical_thumb) {
        // The thumb is direct manipulation: it takes the axis from a
        // smooth scroll where the position stands.
        stop_glide(orientation);
        set_pointer_capture(true);
        if (!is_alive() || !has_pointer_capture()) {
            return true;
        }
        dragging_orientation_.set(orientation);
        dragging_pointer_id_ = event.pointer_id == 0U ? 1U : event.pointer_id;
        dragging_origin_ = local;
        dragging_start_value_ = axis.value_;
    } else {
        set_pointer_capture(true);
        if (!is_alive() || !has_pointer_capture()) {
            return true;
        }
        pressed_part_ = part;
        pressed_pointer_id_ = event.pointer_id == 0U ? 1U : event.pointer_id;
        repeat_pointer_ = local;
        static_cast<void>(step_part(part));
        begin_repeat();
    }
    invalidate_scroll_bar_strips(viewport_rectangle_);
    event.handled = true;
    return true;
}

bool ScrollableControl::step_part(ScrollPart part) {
    const bool horizontal = part >= ScrollPart::horizontal_first &&
        part <= ScrollPart::horizontal_last;
    const ScrollOrientation orientation = horizontal
        ? ScrollOrientation::horizontal : ScrollOrientation::vertical;
    const ScrollProperties& axis = horizontal ? horizontal_scroll_ : vertical_scroll_;
    if (!axis.enabled_ || part == ScrollPart::none ||
        part == ScrollPart::horizontal_thumb || part == ScrollPart::vertical_thumb) {
        return false;
    }
    // A step while the axis glides goes on from its target, so that quick
    // presses and repeats add up.
    double next = glide_base(orientation);
    ScrollEventType type = ScrollEventType::small_increment;
    if (part == ScrollPart::horizontal_first || part == ScrollPart::vertical_first) {
        next -= axis.small_change();
        type = ScrollEventType::small_decrement;
    } else if (part == ScrollPart::horizontal_last || part == ScrollPart::vertical_last) {
        next += axis.small_change();
        type = ScrollEventType::small_increment;
    } else if (part == ScrollPart::horizontal_track_before ||
               part == ScrollPart::vertical_track_before) {
        next -= axis.large_change();
        type = ScrollEventType::large_decrement;
    } else {
        next += axis.large_change();
        type = ScrollEventType::large_increment;
    }
    const bool moved = glide_axis(orientation, next, type, true);
    return moved;
}

void ScrollableControl::begin_repeat() {
    repeat_frames_.disconnect();
    if (window() == nullptr || pressed_part_ == ScrollPart::none) {
        return;
    }
    const FrameTime now = FrameClock::now();
    const std::shared_ptr<ScrollableControl> self =
        std::static_pointer_cast<ScrollableControl>(shared_from_this());
    repeat_frames_ = (*window()).schedule_ui_timer(
        *this, scroll_repeat_interval_default, now + scroll_repeat_delay_default, RepeatTick{self});
}

void ScrollableControl::RepeatTick::operator()(FrameTime now) const {
    static_cast<void>(now);
    const std::shared_ptr<ScrollableControl> live = control.lock();
    if (live) {
        (*live).repeat_step();
    }
}

void ScrollableControl::repeat_step() {
    if (pressed_part_ == ScrollPart::none || !has_pointer_capture()) {
        stop_press();
        invalidate_scroll_bar_strips(viewport_rectangle_);
        return;
    }
    const bool track = pressed_part_ == ScrollPart::horizontal_track_before ||
        pressed_part_ == ScrollPart::horizontal_track_after ||
        pressed_part_ == ScrollPart::vertical_track_before ||
        pressed_part_ == ScrollPart::vertical_track_after;
    if (track && !track_press_continues()) {
        repeat_frames_.disconnect();
        return;
    }
    if (!step_part(pressed_part_)) {
        repeat_frames_.disconnect();
    }
}

bool ScrollableControl::track_press_continues() const noexcept {
    const bool horizontal = pressed_part_ == ScrollPart::horizontal_track_before ||
        pressed_part_ == ScrollPart::horizontal_track_after;
    const ScrollOrientation orientation = horizontal
        ? ScrollOrientation::horizontal : ScrollOrientation::vertical;
    const AxisGeometry geometry = axis_geometry(orientation, glide_base(orientation));
    const double pointer = horizontal ? repeat_pointer_.x : repeat_pointer_.y;
    const double thumb_start = horizontal ? geometry.thumb.x : geometry.thumb.y;
    const double thumb_end = horizontal ? geometry.thumb.right() : geometry.thumb.bottom();
    const bool before = pressed_part_ == ScrollPart::horizontal_track_before ||
        pressed_part_ == ScrollPart::vertical_track_before;
    const bool continues = before ? pointer < thumb_start : pointer >= thumb_end;
    return continues;
}

void ScrollableControl::stop_press() noexcept {
    repeat_frames_.disconnect();
    pressed_part_ = ScrollPart::none;
    pressed_pointer_id_ = 0U;
}

void ScrollableControl::set_hot_part(ScrollPart part) {
    if (hot_part_ == part) {
        return;
    }
    hot_part_ = part;
    if (hscroll() || vscroll()) {
        invalidate_scroll_bar_strips(viewport_rectangle_);
    }
}

void ScrollableControl::end_broken_scroll_press() {
    stop_press();
    dragging_orientation_.reset();
    dragging_pointer_id_ = 0U;
    invalidate_scroll_bar_strips(viewport_rectangle_);
}

void ScrollableControl::on_detached_from_window() noexcept {
    stop_press();
    autohide_frames_.disconnect();
    bars_revealed_ = false;
    // A thumb held as the control left its window is not held after it
    // returns (A-gf-controls-13-F3).
    dragging_orientation_.reset();
    dragging_pointer_id_ = 0U;
    hot_part_ = ScrollPart::none;
    Control::on_detached_from_window();
}

bool ScrollableControl::reveal_focused_descendant(const Control& descendant) {
    if (!auto_scroll.read()) {
        return false;
    }
    if ((hscroll() || vscroll()) && !viewport_rectangle_.empty()) {
        glide_to(scroll_to_control(descendant));
        scroll_state_ &= ~scroll_state_user_has_scrolled;
    }
    return true;
}

TouchDeclaration ScrollableControl::touch_declaration(Point window_position) const {
    TouchDeclaration declaration = Control::touch_declaration(window_position);
    if (!wheel_scrolls.read()) {
        return declaration;
    }
    if (part_at(point_from_window(window_position)) != ScrollPart::none) {
        return declaration;
    }
    TouchAction pans = TouchAction::automatic;
    if (horizontal_scroll_.visible_ && horizontal_scroll_.enabled_) {
        pans = pans | TouchAction::pan_x;
    }
    if (vertical_scroll_.visible_ && vertical_scroll_.enabled_) {
        pans = pans | TouchAction::pan_y;
    }
    declaration.pans = pans;
    declaration.pan_position = scroll_position_;
    return declaration;
}

bool ScrollableControl::handle_wheel(PointerEvent& event) {
    if (event.action != PointerAction::wheel || event.handled) {
        return false;
    }
    // With wheel_scrolls off the consumer owns wheel scrolling (a
    // compatibility layer raising OnMouseWheel up the parent chain), so the
    // turn passes through unhandled.
    if (!wheel_scrolls.read()) {
        return false;
    }
    const double vertical_delta = -normalize_wheel_delta(event.wheel_delta.y, event.wheel_unit);
    const double horizontal_delta = -normalize_wheel_delta(event.wheel_delta.x, event.wheel_unit);
    // A detented wheel's lines add to the axis's glide target. A precise
    // device's pixels (a trackpad, whose stream the system already smooths
    // and carries on with momentum) move the position at once, as do lines
    // a host reports in pixels (normalize_wheel_delta), stopping any glide.
    const bool precise = event.wheel_unit == WheelDeltaUnit::pixels ||
        std::abs(event.wheel_delta.y) > 8.0 || std::abs(event.wheel_delta.x) > 8.0;
    bool changed{};
    if (vertical_scroll_.visible_ && vertical_scroll_.enabled_ &&
        vertical_delta != 0.0) {
        const ScrollEventType type = vertical_delta < 0.0
            ? ScrollEventType::small_decrement : ScrollEventType::small_increment;
        changed = precise
            ? apply_axis_input(ScrollOrientation::vertical,
                               scroll_position_.y + vertical_delta, type, false)
            : glide_axis(ScrollOrientation::vertical,
                         glide_base(ScrollOrientation::vertical) + vertical_delta, type, false);
    }
    if (!changed && horizontal_scroll_.visible_ &&
        horizontal_scroll_.enabled_) {
        const double delta = horizontal_delta != 0.0
            ? horizontal_delta : vertical_delta;
        if (delta != 0.0) {
            const ScrollEventType type = delta < 0.0
                ? ScrollEventType::small_decrement : ScrollEventType::small_increment;
            changed = precise
                ? apply_axis_input(ScrollOrientation::horizontal,
                                   scroll_position_.x + delta, type, false)
                : glide_axis(ScrollOrientation::horizontal,
                             glide_base(ScrollOrientation::horizontal) + delta, type, false);
        }
    }
    // Scroll latching's other half (WheelPhase): once this control has
    // scrolled for a gesture, the gesture's later events stop here, so an
    // edge reached mid-gesture or in momentum does not pass the rest of the
    // gesture to a scrolling ancestor.
    const WheelPhase gesture = event.wheel_phase;
    const bool continuing = gesture == WheelPhase::changed || gesture == WheelPhase::ended ||
        gesture == WheelPhase::momentum || gesture == WheelPhase::momentum_ended;
    const bool absorbed = !changed && continuing && wheel_gesture_owner_;
    if (gesture == WheelPhase::began || gesture == WheelPhase::changed) {
        if (changed) {
            wheel_gesture_owner_ = true;
        }
        if (gesture == WheelPhase::began && !changed) {
            wheel_gesture_owner_ = false;
        }
    } else if (!continuing || gesture == WheelPhase::momentum_ended) {
        wheel_gesture_owner_ = false;
    }
    if (changed || absorbed) {
        event.handled = true;
    }
    return changed || absorbed;
}

// The wheel delta in logical pixels. A precise device's pixels are taken
// exactly, fractions included: multiplying a trackpad's few pixels by a
// line step made scrolling coarse and skip. Lines are 48 pixels each; a
// line count above 8 is a host reporting pixels without saying so, taken
// as pixels.
double ScrollableControl::normalize_wheel_delta(double delta, WheelDeltaUnit unit) noexcept {
    if (delta == 0.0) {
        return 0.0;
    }
    if (unit == WheelDeltaUnit::pixels) {
        return delta;
    }
    const double pixels = std::abs(delta) <= 8.0 ? delta * 48.0 : delta;
    return pixels;
}

void ScrollableControl::scroll_pointer(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    scroll_pointer(event);
    arguments.handled = event.handled;
}

void ScrollableControl::scroll_pointer(PointerEvent& event) {
    if (!handle_scroll_pointer(event)) {
        static_cast<void>(handle_wheel(event));
    }
}

void ScrollableControl::scroll_pointer_left() {
    set_hot_part(ScrollPart::none);
}

void ScrollableControl::on_mouse_down(MouseEventArgs& arguments) {
    scroll_pointer(arguments);
    Control::on_mouse_down(arguments);
}

void ScrollableControl::on_mouse_up(MouseEventArgs& arguments) {
    scroll_pointer(arguments);
    Control::on_mouse_up(arguments);
}

void ScrollableControl::on_mouse_move(MouseEventArgs& arguments) {
    scroll_pointer(arguments);
    Control::on_mouse_move(arguments);
}

void ScrollableControl::on_mouse_wheel(MouseEventArgs& arguments) {
    scroll_pointer(arguments);
    Control::on_mouse_wheel(arguments);
}

void ScrollableControl::on_mouse_leave() {
    scroll_pointer_left();
    Control::on_mouse_leave();
}

void ScrollableControl::on_pointer_bubble(PointerEvent& event) {
    // A move bubbling from a child is over the child, not over a bar.
    if (event.action == PointerAction::move && dragging_orientation_.absent() &&
        pressed_part_ == ScrollPart::none) {
        set_hot_part(ScrollPart::none);
    }
    static_cast<void>(handle_wheel(event));
}

void ScrollableControl::axis_properties_changed(
    ScrollOrientation orientation, bool position_changed) {
    require_mutable();
    const Point previous_position = scroll_position_;
    ScrollProperties& axis = orientation == ScrollOrientation::horizontal
        ? horizontal_scroll_ : vertical_scroll_;
    // An authored change of the axis ends its smooth scroll.
    stop_glide(orientation);
    if (position_changed) {
        axis.value_ = std::clamp(axis.value_, axis.minimum_,
                                 axis.maximum_position());
        if (orientation == ScrollOrientation::horizontal) {
            scroll_position_.x = axis.visible_ ? axis.value_ : 0.0;
        } else {
            scroll_position_.y = axis.visible_ ? axis.value_ : 0.0;
        }
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
    if (previous_position != scroll_position_) {
        on_scroll_position_changed();
    }
}

struct ScrollableControl::AxisPress final {
    ScrollBarPart pressed{ScrollBarPart::none};
    ScrollBarPart hot{ScrollBarPart::none};
    bool captured{};
};

ScrollableControl::AxisPress ScrollableControl::axis_press(ScrollOrientation orientation) const noexcept {
    const bool horizontal = orientation == ScrollOrientation::horizontal;
    const ScrollProperties& axis = horizontal ? horizontal_scroll_ : vertical_scroll_;
    // The bar part a ScrollPart of this axis is, for the shared drawing.
    struct PartMap final {
        ScrollPart first;
        ScrollPart track_before;
        ScrollPart thumb;
        ScrollPart track_after;
        ScrollPart last;
    };
    const PartMap map = horizontal
        ? PartMap{ScrollPart::horizontal_first, ScrollPart::horizontal_track_before,
                  ScrollPart::horizontal_thumb, ScrollPart::horizontal_track_after,
                  ScrollPart::horizontal_last}
        : PartMap{ScrollPart::vertical_first, ScrollPart::vertical_track_before,
                  ScrollPart::vertical_thumb, ScrollPart::vertical_track_after,
                  ScrollPart::vertical_last};
    AxisPress press;
    const bool dragging = dragging_orientation_ == stxlib::Optional<ScrollOrientation>::of(orientation);
    if (dragging) {
        press.pressed = ScrollBarPart::thumb;
    } else if (pressed_part_ == map.first) {
        press.pressed = ScrollBarPart::decrement_button;
    } else if (pressed_part_ == map.last) {
        press.pressed = ScrollBarPart::increment_button;
    } else if (pressed_part_ == map.track_before) {
        press.pressed = ScrollBarPart::decrement_track;
    } else if (pressed_part_ == map.track_after) {
        press.pressed = ScrollBarPart::increment_track;
    } else {
        press.pressed = ScrollBarPart::none;
    }
    press.captured = dragging;
    // A disabled axis shows no hover. (The pointer leaving this control,
    // onto a child or away, clears the hot part: handle_scroll_pointer.)
    if (!axis.enabled_) {
        press.hot = ScrollBarPart::none;
    } else if (hot_part_ == map.first) {
        press.hot = ScrollBarPart::decrement_button;
    } else if (hot_part_ == map.last) {
        press.hot = ScrollBarPart::increment_button;
    } else if (hot_part_ == map.track_before) {
        press.hot = ScrollBarPart::decrement_track;
    } else if (hot_part_ == map.track_after) {
        press.hot = ScrollBarPart::increment_track;
    } else if (hot_part_ == map.thumb || (dragging && hot_part_ != ScrollPart::none)) {
        press.hot = ScrollBarPart::thumb;
    } else {
        press.hot = ScrollBarPart::none;
    }
    return press;
}

// An axis is a scroll bar's parts, drawn by the theme's engine as ScrollBar
// draws them: the trough, two arrow buttons with arrow marks and the thumb,
// all disabled when the axis is. The track, buttons and thumb are drawn at
// the rectangles and in the states the part declaration gives them.
void ScrollableControl::paint_axis(Painter& painter,
                                   ScrollOrientation orientation,
                                   const AxisGeometry& geometry,
                                   const Parts& declared) const {
    if (geometry.bar.empty()) {
        return;
    }
    const bool horizontal = orientation == ScrollOrientation::horizontal;
    const ScrollProperties& axis = horizontal ? horizontal_scroll_ : vertical_scroll_;
    const PartGeometry& track = horizontal ? declared.horizontal_track : declared.vertical_track;
    const PartGeometry& decrement = horizontal ? declared.horizontal_decrement_arrow : declared.vertical_decrement_arrow;
    const PartGeometry& increment = horizontal ? declared.horizontal_increment_arrow : declared.vertical_increment_arrow;
    const PartGeometry& thumb = horizontal ? declared.horizontal_thumb : declared.vertical_thumb;
    scroll_bar_detail::ScrollBarPaintParts parts;
    parts.orientation = horizontal ? Orientation::horizontal : Orientation::vertical;
    parts.bar = geometry.bar;
    parts.track = track.bounds;
    parts.decrement = decrement.bounds;
    parts.increment = increment.bounds;
    parts.thumb = thumb.bounds;
    parts.mirrored = horizontal && effective_layout_direction() == LayoutDirection::right_to_left;
    // The bar takes only the disabled state from its control (a scrollable
    // control's own states describe its content); the press and hover are
    // its own parts', in their drawn states.
    AnatomyStateSet bar_states{};
    bar_states.insert(axis.enabled_ ? AnatomyState::normal : AnatomyState::disabled);
    parts.states = bar_states;
    parts.part_states_given = true;
    parts.track_states = track.drawn_state_set();
    parts.decrement_states = decrement.drawn_state_set();
    parts.increment_states = increment.drawn_state_set();
    parts.thumb_states = thumb.drawn_state_set();
    // Styled as the stock bar of the same orientation, so that a theme's
    // `v-scroll-bar::part(thumb)` rules draw both kinds of bar alike.
    parts.control_type = horizontal ? std::string_view{"h_scroll_bar"} : std::string_view{"v_scroll_bar"};
    parts.item = horizontal ? std::string_view{"horizontal"} : std::string_view{"vertical"};
    scroll_bar_detail::paint_scroll_bar_parts(painter, *this, parts);
}

// The bars are drawn above the children, on every host.
bool ScrollableControl::paints_overlay() const noexcept { return true; }

// Each bar shown takes the pointer before the children beneath it: autohide's
// stand over the viewport, and the others lie outside it.
std::size_t ScrollableControl::overlay_hit_rectangles(
    std::span<Rect, maximum_overlay_hit_rectangles> into) const noexcept {
    std::size_t count = 0U;
    const AxisGeometry horizontal = axis_geometry(ScrollOrientation::horizontal);
    if (!horizontal.bar.empty()) {
        into[count] = horizontal.bar;
        ++count;
    }
    const AxisGeometry vertical = axis_geometry(ScrollOrientation::vertical);
    if (!vertical.bar.empty()) {
        into[count] = vertical.bar;
        ++count;
    }
    return count;
}

void ScrollableControl::on_paint_overlay(Painter& painter, Rect) {
    const Parts declared = scrollable_parts();
    paint_axis(painter, ScrollOrientation::horizontal,
               axis_geometry(ScrollOrientation::horizontal), declared);
    paint_axis(painter, ScrollOrientation::vertical,
               axis_geometry(ScrollOrientation::vertical), declared);
    if (hscroll() && vscroll() && has_scrollbars.read()) {
        PartPaint corner;
        corner.family = ControlVisualRole::panel;
        corner.role = PartRole::face;
        corner.bounds = declared.scroll_corner.bounds;
        corner.states = declared.scroll_corner.drawn_state_set();
        corner.corner_radius.set(0.0);
        corner.key.set(PartKey{"scroll_corner", {}, {}});
        paint_part(painter, *this, corner);
    }
}

std::vector<SemanticNode>
ScrollableControl::semantic_virtual_children() const {
    std::vector<SemanticNode> result = Control::semantic_virtual_children();
    const Rect absolute = absolute_bounds();
    append_semantic_axis(result, absolute, ScrollOrientation::horizontal,
                         horizontal_scroll_);
    append_semantic_axis(result, absolute, ScrollOrientation::vertical,
                         vertical_scroll_);
    return result;
}

void ScrollableControl::append_semantic_axis(
    std::vector<SemanticNode>& nodes, Rect absolute,
    ScrollOrientation orientation, const ScrollProperties& axis) const {
    if (!axis.visible_) {
        return;
    }
    SemanticNode node;
    node.stable_id = std::string(stable_id().value()) +
        (orientation == ScrollOrientation::horizontal
             ? ".horizontal-scroll" : ".vertical-scroll");
    node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
    node.role = SemanticRole::scroll_bar;
    node.name = orientation == ScrollOrientation::horizontal
        ? "Horizontal scroll bar" : "Vertical scroll bar";
    node.numeric_value.set(axis.value_);
    node.minimum_value.set(axis.minimum_);
    node.maximum_value.set(axis.maximum_position());
    const Rect local = axis_geometry(orientation).bar;
    node.bounds = {absolute.x + local.x, absolute.y + local.y,
                   local.width, local.height};
    node.states = SemanticState::visible;
    if (axis.enabled_ && effectively_enabled()) {
        node.states |= SemanticState::enabled;
        node.actions = {SemanticAction::increment,
                        SemanticAction::decrement,
                        SemanticAction::set_value};
    }
    nodes.push_back(std::move(node));
}

bool ScrollableControl::on_semantic_child_action(
    std::string_view child_stable_id, SemanticAction action,
    std::string_view value) {
    const std::string prefix(stable_id().value());
    std::optional<ScrollOrientation> orientation;
    if (child_stable_id == prefix + ".horizontal-scroll") {
        orientation = ScrollOrientation::horizontal;
    } else if (child_stable_id == prefix + ".vertical-scroll") {
        orientation = ScrollOrientation::vertical;
    } else {
        return Control::on_semantic_child_action(
            child_stable_id, action, value);
    }
    ScrollProperties& axis = *orientation == ScrollOrientation::horizontal
        ? horizontal_scroll_ : vertical_scroll_;
    if (!axis.visible_ || !axis.enabled_ || !effectively_enabled()) {
        return false;
    }
    double next = axis.value_;
    ScrollEventType type = ScrollEventType::thumb_position;
    if (action == SemanticAction::increment) {
        next += axis.small_change();
        type = ScrollEventType::small_increment;
    } else if (action == SemanticAction::decrement) {
        next -= axis.small_change();
        type = ScrollEventType::small_decrement;
    } else if (action == SemanticAction::set_value) {
        if (!scrolling_detail::parse_finite_number(value, next)) {
            return false;
        }
    } else {
        return false;
    }
    static_cast<void>(apply_axis_input(*orientation, next, type, true));
    return true;
}

namespace {

constexpr ControlAnatomy scrollable_control_anatomy{
    .control_id = "scrollable_control",
    .parts = scrollable_detail::grounded_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& ScrollableControl::anatomy() const noexcept {
    return scrollable_control_anatomy;
}

ScrollableControl::Parts ScrollableControl::scrollable_parts() const {
    const Rect region = client_rectangle();
    const AxisGeometry horizontal = axis_geometry(ScrollOrientation::horizontal);
    const AxisGeometry vertical = axis_geometry(ScrollOrientation::vertical);
    Parts record;
    record.region = PartGeometry::from_bounds(region);
    record.viewport = PartGeometry::from_bounds(viewport_rectangle_);
    record.horizontal_decrement_arrow = PartGeometry::from_bounds(horizontal.first_button);
    record.horizontal_track = PartGeometry::from_bounds(horizontal.track);
    record.horizontal_thumb = PartGeometry::from_bounds(horizontal.thumb);
    record.horizontal_increment_arrow = PartGeometry::from_bounds(horizontal.last_button);
    record.vertical_decrement_arrow = PartGeometry::from_bounds(vertical.first_button);
    record.vertical_track = PartGeometry::from_bounds(vertical.track);
    record.vertical_thumb = PartGeometry::from_bounds(vertical.thumb);
    record.vertical_increment_arrow = PartGeometry::from_bounds(vertical.last_button);
    if (dragging_orientation_ == stxlib::Optional<ScrollOrientation>::of(ScrollOrientation::horizontal)) {
        record.horizontal_thumb.states.insert(AnatomyState::pressed);
        record.horizontal_thumb.states.insert(AnatomyState::captured);
    } else if (dragging_orientation_ == stxlib::Optional<ScrollOrientation>::of(ScrollOrientation::vertical)) {
        record.vertical_thumb.states.insert(AnatomyState::pressed);
        record.vertical_thumb.states.insert(AnatomyState::captured);
    } else {
        // No thumb is dragged.
    }
    // The held arrow or track side, and the part under the pointer.
    struct PartState final {
        ScrollPart part;
        PartGeometry* geometry;
    };
    const stx::Array<PartState, 10> mapped{{
        {ScrollPart::horizontal_first, &record.horizontal_decrement_arrow},
        {ScrollPart::horizontal_track_before, &record.horizontal_track},
        {ScrollPart::horizontal_thumb, &record.horizontal_thumb},
        {ScrollPart::horizontal_track_after, &record.horizontal_track},
        {ScrollPart::horizontal_last, &record.horizontal_increment_arrow},
        {ScrollPart::vertical_first, &record.vertical_decrement_arrow},
        {ScrollPart::vertical_track_before, &record.vertical_track},
        {ScrollPart::vertical_thumb, &record.vertical_thumb},
        {ScrollPart::vertical_track_after, &record.vertical_track},
        {ScrollPart::vertical_last, &record.vertical_increment_arrow},
    }};
    for (const PartState& entry : mapped.view()) {
        if (entry.part == pressed_part_) {
            (*entry.geometry).states.insert(AnatomyState::pressed);
        }
        if (entry.part == hot_part_) {
            (*entry.geometry).states.insert(AnatomyState::hot);
        }
    }
    // The states each axis's bar parts are drawn with (paint_axis): the
    // axis's enablement, with the press, capture and hover of the drawn
    // bar moved onto the part they name.
    set_axis_drawn_states(record.horizontal_track, record.horizontal_decrement_arrow,
                          record.horizontal_increment_arrow, record.horizontal_thumb,
                          horizontal_scroll_.enabled_, axis_press(ScrollOrientation::horizontal));
    set_axis_drawn_states(record.vertical_track, record.vertical_decrement_arrow,
                          record.vertical_increment_arrow, record.vertical_thumb,
                          vertical_scroll_.enabled_, axis_press(ScrollOrientation::vertical));
    if (hscroll() && vscroll() && has_scrollbars.read()) {
        const Rect corner{viewport_rectangle_.width, viewport_rectangle_.height,
                          scrollbar_thickness_, scrollbar_thickness_};
        record.scroll_corner = PartGeometry::from_bounds(corner);
    }
    record.focus = PartGeometry::from_bounds(region);
    return record;
}

void ScrollableControl::set_axis_drawn_states(PartGeometry& track, PartGeometry& decrement,
                                              PartGeometry& increment, PartGeometry& thumb,
                                              bool axis_enabled, const AxisPress& press) {
    AnatomyStateSet bar{};
    bar.insert(axis_enabled ? AnatomyState::normal : AnatomyState::disabled);
    const bool track_pressed = press.pressed == ScrollBarPart::decrement_track ||
        press.pressed == ScrollBarPart::increment_track;
    const bool track_hot = press.hot == ScrollBarPart::decrement_track ||
        press.hot == ScrollBarPart::increment_track;
    track.drawn_states.set(scroll_bar_detail::part_states(bar, track_pressed, false, track_hot));
    decrement.drawn_states.set(scroll_bar_detail::part_states(bar, press.pressed == ScrollBarPart::decrement_button,
                                                              false, press.hot == ScrollBarPart::decrement_button));
    increment.drawn_states.set(scroll_bar_detail::part_states(bar, press.pressed == ScrollBarPart::increment_button,
                                                              false, press.hot == ScrollBarPart::increment_button));
    thumb.drawn_states.set(scroll_bar_detail::part_states(bar, press.pressed == ScrollBarPart::thumb, press.captured,
                                                          press.hot == ScrollBarPart::thumb));
}

void ScrollableControl::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Parts record = scrollable_parts();
    write_parts(anatomy(), scrollable_detail::part_fields, record, geometry);
    // The ground, where the anatomy declares it (write_parts skips it
    // elsewhere): the whole box.
    scrollable_detail::GroundParts ground{};
    const Rect arranged = committed_arranged_bounds();
    ground.face = PartGeometry::from_bounds(Rect{0.0, 0.0, arranged.width, arranged.height});
    // Drawn with the control's states (on_paint, which computes the same
    // set itself); published with none.
    ground.face.drawn_states.set(anatomy_states());
    write_parts(anatomy(), scrollable_detail::ground_fields, ground, geometry);
}

namespace {

// Whether `anatomy` declares the ground (scrollable_detail::GroundParts).
bool declares_ground(const ControlAnatomy& anatomy) noexcept {
    for (const PartDeclaration& part : anatomy.parts) {
        if (part.name == "face") {
            return true;
        }
    }
    return false;
}

// Whether a theme rule names the ground (`user-control::part(face)`,
// `::part(face)`): the part keyed "face" resolves otherwise than the same
// part without a key, which only the rules naming no part match. A rule on
// the panel family or the face role alone matches both, so it paints no
// ground: containers kept no face before they declared one, and a theme
// must ask for it.
bool ground_named_by_rule(const Control& control, const PartPaint& keyed) {
    const ThemeEngine::PartPlan named = product::part_plan(control, keyed);
    if (named.drawing != ThemeEngine::PartDrawing::primitive) {
        return false;
    }
    PartPaint unkeyed = keyed;
    unkeyed.key.reset();
    const ThemeEngine::PartPlan broad = product::part_plan(control, unkeyed);
    if (broad.drawing != named.drawing || broad.resolution.primitive != named.resolution.primitive ||
        broad.resolution.level != named.resolution.level) {
        return true;
    }
    for (std::size_t field = 0; field < named.resolution.materials.size(); ++field) {
        if (broad.resolution.materials[field] != named.resolution.materials[field]) {
            return true;
        }
    }
    return false;
}

PartPaint ground_part(const ScrollableControl& control) {
    const Rect arranged = control.committed_arranged_bounds();
    PartPaint ground{};
    ground.family = ControlVisualRole::panel;
    ground.role = PartRole::face;
    ground.bounds = Rect{0.0, 0.0, arranged.width, arranged.height};
    ground.states = control.anatomy_states();
    ground.key.set(PartKey{"face", {}, {}});
    return ground;
}

} // namespace

bool ScrollableControl::paint_depends_on_size() const noexcept {
    if (Control::paint_depends_on_size()) {
        return true;
    }
    return ground_painted_;
}

Insets ScrollableControl::visual_outsets() const noexcept {
    if (!declares_ground(anatomy())) {
        return {};
    }
    try {
        const PartPaint ground = ground_part(*this);
        const ThemeEngine::PartPlan plan = product::part_plan(*this, ground);
        if (!plan.resolution.materials_authored || !ground_named_by_rule(*this, ground)) {
            return {};
        }
        const ControlVisualRecipe& floor = product::floor_recipe(*this, ground.family, visual_context());
        const Size size{ground.bounds.width, ground.bounds.height};
        SurfaceMaterial assembled{};
        assemble_material(floor.material, plan.resolution.materials, size, assembled);
        return surface_material_visual_outsets(assembled, size);
    } catch (const std::exception& error) {
        detail::fail_fast("scrollable_control.visual_outsets", error.what());
    }
}

void ScrollableControl::on_paint(Painter& painter, Rect) {
    ground_painted_ = false;
    if (!declares_ground(anatomy())) {
        return;
    }
    const PartPaint ground = ground_part(*this);
    if (!ground_named_by_rule(*this, ground)) {
        return;
    }
    ground_painted_ = true;
    paint_part(painter, *this, ground);
}

AnatomyStateSet ScrollableControl::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (dragging_orientation_.present()) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
        states.insert(AnatomyState::captured);
    }
    return states;
}

ScrollableControl::Parts ScrollableControl::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(), record);
    return record;
}

ScrollableControl::States ScrollableControl::states() const {
    States record;
    read_states(scrollable_detail::state_fields, anatomy_states(), record);
    return record;
}

namespace {

// The events ScrollableControl adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> scrollable_control_interactions{{
    {.name = "scroll", .payload = "ScrollEvent", .mutable_payload = true},
}};

} // namespace

void ScrollableControl::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), scrollable_control_interactions.begin(), scrollable_control_interactions.end());
}

ResizeAxes ScrollableControl::layout_resize_response() const noexcept {
    if (!auto_scroll.read()) {
        return Control::layout_resize_response();
    }
    if (children().empty()) {
        return ResizeAxes::none;
    }
    return ResizeAxes::both;
}

// property_codemod begin ScrollableControl (tools/property_families/scrollable_control.json; generated, do not edit)

namespace {

constexpr PropertySpec scrollable_control_auto_scroll_spec{
    .name = "auto_scroll",
    .kind = BindingValueKind::boolean,
    .category = "Layout",
    .description = "Whether the content scrolls when it overflows the space available.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec scrollable_control_has_scrollbars_spec{
    .name = "has_scrollbars",
    .kind = BindingValueKind::boolean,
    .category = "Layout",
    .description = "Whether scroll bars are shown; off with auto_scroll on is autohide.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::arrange | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec scrollable_control_auto_scroll_margin_spec{
    .name = "auto_scroll_margin",
    .kind = BindingValueKind::size,
    .category = "Layout",
    .description = "Logical space kept around the content when scrolling; nonnegative.",
    .default_value = PropertyDefault::size(Size{}),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec scrollable_control_auto_scroll_min_size_spec{
    .name = "auto_scroll_min_size",
    .kind = BindingValueKind::size,
    .category = "Layout",
    .description = "Smallest logical content size scrolling allows for; nonnegative.",
    .default_value = PropertyDefault::size(Size{}),
    .effects = Dirty::measure | Dirty::arrange | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec scrollable_control_auto_scroll_position_spec{
    .name = "auto_scroll_position",
    .kind = BindingValueKind::point,
    .category = "Layout",
    .description = "The scrolled content's offset, negated as Windows Forms reports it.",
    .default_value = PropertyDefault::point(Point{}),
    .effects = Dirty::arrange | Dirty::paint,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec scrollable_control_wheel_scrolls_spec{
    .name = "wheel_scrolls",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether an unhandled wheel turn scrolls the control natively.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::none,
    .bindable = false,
    .assignable_member = true,
};

constexpr stx::Array<PropertyEnumChoiceSpec, 3U> scroll_snap_enum_choices{{{"none", 0}, {"proximity", 1}, {"mandatory", 2}}};
constexpr PropertyEnumerationSpec scroll_snap_enum_spec{"scroll_snap", scroll_snap_enum_choices, false};

constexpr PropertySpec scrollable_control_scroll_snap_spec{
    .name = "scroll_snap",
    .kind = BindingValueKind::enumeration,
    .category = "Behavior",
    .description = "Where a precise scroll comes to rest: none, on a row boundary when close to one (proximity) or "
                   "always (mandatory), as CSS scroll-snap-type.",
    .default_value = PropertyDefault::enumerator("scroll_snap", "none", 0),
    .effects = Dirty::none,
    .enumeration = scroll_snap_detail::scroll_snap_enum,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> scroll_snap_detail::scroll_snap_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> enumeration = property_enumeration<scroll_snap_enum_spec>();
    return enumeration;
}

const std::array<PropertyEntry, ScrollableControl::scrollable_control_property_count>& ScrollableControl::scrollable_control_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 7U> own{{
        {"auto_scroll", &describe_property<scrollable_control_auto_scroll_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll), &ScrollableControl::auto_scroll>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll), &ScrollableControl::auto_scroll>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"has_scrollbars", &describe_property<scrollable_control_has_scrollbars_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::has_scrollbars), &ScrollableControl::has_scrollbars>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::has_scrollbars), &ScrollableControl::has_scrollbars>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"auto_scroll_margin", &describe_property<scrollable_control_auto_scroll_margin_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll_margin), &ScrollableControl::auto_scroll_margin>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll_margin), &ScrollableControl::auto_scroll_margin>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"auto_scroll_min_size", &describe_property<scrollable_control_auto_scroll_min_size_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll_min_size), &ScrollableControl::auto_scroll_min_size>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll_min_size), &ScrollableControl::auto_scroll_min_size>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"auto_scroll_position", &describe_property<scrollable_control_auto_scroll_position_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll_position), &ScrollableControl::auto_scroll_position>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::auto_scroll_position), &ScrollableControl::auto_scroll_position>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"wheel_scrolls", &describe_property<scrollable_control_wheel_scrolls_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::wheel_scrolls), &ScrollableControl::wheel_scrolls>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::wheel_scrolls), &ScrollableControl::wheel_scrolls>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"scroll_snap", &describe_property<scrollable_control_scroll_snap_spec>,
         &read_cell_entry<ScrollableControl, decltype(&ScrollableControl::scroll_snap), &ScrollableControl::scroll_snap>,
         &write_cell_entry<ScrollableControl, decltype(&ScrollableControl::scroll_snap), &ScrollableControl::scroll_snap>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "ScrollableControl's property table names a property twice");
    static const std::array<PropertyEntry, scrollable_control_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ScrollableControl::property_table() const noexcept {
    const std::array<PropertyEntry, scrollable_control_property_count>& entries = scrollable_control_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end ScrollableControl

} // namespace gui_forms
