#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/plot_view.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "stxlib/math.hpp"

#include "plot_engine.hpp"
#include "plot_view_live.hpp"

#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/controls/plot_annotation_item.hpp"
#include "gui_forms/controls/plot_axis_item.hpp"
#include "gui_forms/controls/plot_series_item.hpp"
#include "gui_forms/surface_root/sub_surface/sub_surface_host.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../basic/number_text.hpp"
#include "../../../platform/stxlib_bridge.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <typeinfo>
#include <utility>

namespace gui_forms {

namespace {

// The rate a non-live plot runs its signal programs and channels at.
constexpr double plot_frame_rate = plots::signal_tick_rate;
// The size a plot asks for when its bounds request none.
constexpr double preferred_width = 360.0;
constexpr double preferred_height = 240.0;
// Mixes one value into a signature (FNV-1a's prime).
constexpr std::uint64_t signature_prime = 1099511628211ULL;

[[nodiscard]] std::uint64_t mix(std::uint64_t signature, std::uint64_t value) noexcept {
    const std::uint64_t result = (signature ^ value) * signature_prime;
    return result;
}

constexpr stx::Array<PartField<PlotView::Parts>, 8> plot_view_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::region},
    {.declaration = {.name = "title", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::title},
    {.declaration = {.name = "plot", .role = PartRole::plot, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::plot},
    {.declaration = {.name = "x_axis", .role = PartRole::axis, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::x_axis},
    {.declaration = {.name = "y_axis", .role = PartRole::axis, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::y_axis},
    {.declaration = {.name = "legend", .role = PartRole::legend, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::legend},
    {.declaration = {.name = "crosshair", .role = PartRole::crosshair, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::crosshair},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &PlotView::Parts::focus},
}};

constexpr stx::Array<StateField<PlotView::States>, 5> plot_view_state_fields{{
    {.state = AnatomyState::normal, .member = &PlotView::States::normal},
    {.state = AnatomyState::enabled, .member = &PlotView::States::enabled},
    {.state = AnatomyState::disabled, .member = &PlotView::States::disabled},
    {.state = AnatomyState::focused, .member = &PlotView::States::focused},
    {.state = AnatomyState::focus_visible, .member = &PlotView::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 8> plot_view_parts = part_declarations(plot_view_part_fields);
constexpr stx::Array<AnatomyState, 5> plot_view_states = state_declarations(plot_view_state_fields);

constexpr ControlAnatomy plot_view_anatomy{
    .control_id = "plot_view",
    .parts = plot_view_parts,
    .states = plot_view_states,
    .custom_states = {},
    .item_systems = {},
};

// The events PlotView adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 6> plot_view_interactions{{
    {.name = "view_changed", .payload = "PlotViewRanges", .mutable_payload = false},
    {.name = "selection_changed", .payload = "PlotQuery", .mutable_payload = false},
    {.name = "point_picked", .payload = "PlotPointPick", .mutable_payload = false},
    {.name = "legend_toggled", .payload = "std::size_t", .mutable_payload = false},
    {.name = "handle_moved", .payload = "PlotHandleMove", .mutable_payload = false},
    {.name = "handle_committed", .payload = "PlotHandleMove", .mutable_payload = false},
}};

[[nodiscard]] plots::AxisSide axis_side(bool horizontal, std::size_t position) noexcept {
    if (horizontal) {
        return position == 0U ? plots::AxisSide::bottom : plots::AxisSide::top;
    }
    return position == 0U ? plots::AxisSide::left : plots::AxisSide::right;
}

} // namespace

const ControlAnatomy& detail::plot_view_anatomy_reference() noexcept {
    return plot_view_anatomy;
}

PlotView::PlotView(StableId stable_id)
    : Control(std::move(stable_id)), engine_(std::make_unique<detail::PlotEngine>()),
      signal_sink_(std::make_unique<plots::SignalSink>()), handle_drag_(*this) {
    focusable = true;
    // Its routine (the engine's) draws the parts its declaration gives
    // (stage C, 2.10).
    paint_declared_parts(typeid(PlotView));
    handle_drag_.callbacks.plan = Delegate<DragPlan&>::bind<PlotView, &PlotView::plan_handle_drag>(*this);
    handle_drag_.callbacks.preview =
        Delegate<const DragTrackerFrame&>::bind<PlotView, &PlotView::preview_handle_drag>(*this);
    handle_drag_.callbacks.finished =
        Delegate<const DragTrackerFrame&>::bind<PlotView, &PlotView::finish_handle_drag>(*this);
    (*engine_).set_axes(std::span<const detail::PlotEngineAxis>{}, std::span<const detail::PlotEngineAxis>{});
}

PlotView::~PlotView() {
    // Notices the live frame posted after this point find no plot.
    if (live_inbox_) {
        (*live_inbox_).owner = nullptr;
    }
}

// -- items ---------------------------------------------------------------------------

std::vector<PlotSeriesItem*> PlotView::series_items() const {
    std::vector<PlotSeriesItem*> items;
    const Control::ChildView all = children();
    for (std::size_t index = 0U; index < all.size(); ++index) {
        PlotSeriesItem* const item = dynamic_cast<PlotSeriesItem*>(all[index].get());
        if (item != nullptr) {
            items.push_back(item);
        }
    }
    return items;
}

void PlotView::collect_series(std::vector<detail::PlotEngineSeries>& series,
                              std::vector<detail::PlotEngineAnnotation>* annotations,
                              std::vector<PlotSeriesItem*>* items) const {
    series.clear();
    if (annotations != nullptr) {
        (*annotations).clear();
    }
    if (items != nullptr) {
        (*items).clear();
    }
    const Control::ChildView all = children();
    for (std::size_t index = 0U; index < all.size(); ++index) {
        Control* const child = all[index].get();
        PlotSeriesItem* const item = dynamic_cast<PlotSeriesItem*>(child);
        if (item != nullptr) {
            detail::PlotEngineSeries one{};
            one.kind = (*item).kind.read();
            one.label = (*item).label.read();
            one.hidden = (*item).hidden.read();
            one.x_axis = (*item).x_axis.read();
            one.y_axis = (*item).y_axis.read();
            one.borrowed = (*item).data_source() == PlotSeriesItem::DataSource::borrowed;
            one.columns = (*item).column_samples();
            one.borrowed_x = &(*item).borrowed_x();
            one.borrowed_y = &(*item).borrowed_y();
            one.order = (*item).x_order();
            one.pyramid = (*item).pyramid();
            one.revision = (*item).revision();
            one.item_identity = (*item).runtime_id().value;
            // A custom kind draws instead of the points: the engine reads
            // no columns for it.
            one.custom = (*item).custom().get();
            if (one.custom != nullptr) {
                one.borrowed = false;
                one.columns = plots::ColumnSamples<double, double>{};
                one.pyramid = nullptr;
            }
            series.push_back(one);
            if (items != nullptr) {
                (*items).push_back(item);
            }
            continue;
        }
        const PlotAnnotationItem* const annotation = dynamic_cast<const PlotAnnotationItem*>(child);
        if (annotation != nullptr && annotations != nullptr) {
            detail::PlotEngineAnnotation entry{};
            entry.text = (*annotation).text.read();
            entry.x = (*annotation).x.read();
            entry.y = (*annotation).y.read();
            (*annotations).push_back(entry);
        }
    }
}

void PlotView::gather_series() {
    collect_series(gathered_, &annotations_, &series_items_);
}

void PlotView::take_axes(bool force) {
    std::array<detail::PlotEngineAxis, plots::maximum_axes_per_orientation> xs{};
    std::array<detail::PlotEngineAxis, plots::maximum_axes_per_orientation> ys{};
    std::size_t x_count = 0U;
    std::size_t y_count = 0U;
    std::uint64_t signature = 0U;
    const Control::ChildView all = children();
    for (std::size_t index = 0U; index < all.size(); ++index) {
        const PlotAxisItem* const item = dynamic_cast<const PlotAxisItem*>(all[index].get());
        if (item == nullptr) {
            continue;
        }
        // The runtime identity, not the address: a replacement allocated at
        // the same address starts at the same revision (A-gf-controls-10-F7).
        signature = mix(signature, (*item).runtime_id().value);
        signature = mix(signature, (*item).revision());
        const bool horizontal = (*item).direction.read() == PlotAxisDirection::horizontal;
        std::size_t& count = horizontal ? x_count : y_count;
        if (count == plots::maximum_axes_per_orientation) {
            continue;
        }
        detail::PlotEngineAxis& axis = horizontal ? xs[count] : ys[count];
        axis.axis = (*item).axis_description(axis_side(horizontal, count));
        axis.label = (*item).label.read();
        count = count + 1U;
    }
    if (!force && axes_taken_ && signature == axes_signature_) {
        return;
    }
    // After a gesture moved the view, a changed item keeps the moved range
    // of an axis of the same kind; reset_view forces the items' ranges.
    if (!force && view_moved_) {
        const std::span<const plots::Axis> current_x = (*engine_).model().x_axes();
        const std::span<const plots::Axis> current_y = (*engine_).model().y_axes();
        for (std::size_t index = 0U; index < x_count && index < current_x.size(); ++index) {
            if (current_x[index].kind == xs[index].axis.kind) {
                xs[index].axis.range = current_x[index].range;
            }
        }
        for (std::size_t index = 0U; index < y_count && index < current_y.size(); ++index) {
            if (current_y[index].kind == ys[index].axis.kind) {
                ys[index].axis.range = current_y[index].range;
            }
        }
    }
    (*engine_).set_axes(std::span<const detail::PlotEngineAxis>(xs.data(), x_count),
                        std::span<const detail::PlotEngineAxis>(ys.data(), y_count));
    axes_signature_ = signature;
    axes_taken_ = true;
    // The new axes fit again on the next data check.
    series_signature_ = 0U;
}

void PlotView::fit_and_follow() {
    std::uint64_t signature = mix(0U, gathered_.size());
    for (std::size_t index = 0U; index < gathered_.size(); ++index) {
        signature = mix(signature, gathered_[index].item_identity);
        signature = mix(signature, gathered_[index].revision);
        signature = mix(signature, gathered_[index].hidden ? 1U : 0U);
    }
    const bool data_changed = signature != series_signature_;
    series_signature_ = signature;
    bool auto_fit = false;
    bool follows = false;
    const std::span<const plots::Axis> xs = (*engine_).model().x_axes();
    const std::span<const plots::Axis> ys = (*engine_).model().y_axes();
    for (std::size_t index = 0U; index < xs.size(); ++index) {
        auto_fit = auto_fit || xs[index].fit != plots::AxisFit::none;
        follows = follows || xs[index].follow.tail;
    }
    for (std::size_t index = 0U; index < ys.size(); ++index) {
        auto_fit = auto_fit || ys[index].fit != plots::AxisFit::none;
    }
    if (data_changed && auto_fit && !view_moved_) {
        static_cast<void>((*engine_).fit(gathered_));
    }
    if (follows) {
        static_cast<void>((*engine_).follow(gathered_));
    }
}

// -- view ----------------------------------------------------------------------------

plots::PlotRange PlotView::x_range(std::size_t index) const {
    const std::span<const plots::Axis> axes = (*engine_).model().x_axes();
    return index < axes.size() ? axes[index].range : plots::PlotRange{};
}

plots::PlotRange PlotView::y_range(std::size_t index) const {
    const std::span<const plots::Axis> axes = (*engine_).model().y_axes();
    return index < axes.size() ? axes[index].range : plots::PlotRange{};
}

bool PlotView::set_x_range(std::size_t index, plots::PlotRange range) {
    require_mutable();
    if (!(*engine_).model().set_x_range(index, range)) {
        return false;
    }
    view_moved_ = true;
    invalidate(Dirty::paint | Dirty::semantics);
    if (index == 0U) {
        raise_outcome(true, false, stxlib::Optional<PlotPointPick>::none(),
                                   stxlib::Optional<std::size_t>::none());
    }
    if (live_host_) {
        send_live_update(false);
    }
    return true;
}

bool PlotView::set_y_range(std::size_t index, plots::PlotRange range) {
    require_mutable();
    if (!(*engine_).model().set_y_range(index, range)) {
        return false;
    }
    view_moved_ = true;
    invalidate(Dirty::paint | Dirty::semantics);
    if (index == 0U) {
        raise_outcome(true, false, stxlib::Optional<PlotPointPick>::none(),
                                   stxlib::Optional<std::size_t>::none());
    }
    if (live_host_) {
        send_live_update(false);
    }
    return true;
}

void PlotView::fit_view() {
    require_mutable();
    gather_series();
    take_axes(false);
    const bool moved = (*engine_).fit(gathered_);
    view_moved_ = false;
    if (!moved) {
        return;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    raise_outcome(true, false, stxlib::Optional<PlotPointPick>::none(), stxlib::Optional<std::size_t>::none());
    if (live_host_) {
        send_live_update(false);
    }
}

void PlotView::reset_view() {
    require_mutable();
    view_moved_ = false;
    gather_series();
    take_axes(true);
    invalidate(Dirty::arrange | Dirty::paint | Dirty::semantics);
    if (live_host_) {
        send_live_update(true);
    }
}

void PlotView::toggle_series(std::size_t position) {
    require_mutable();
    const std::vector<PlotSeriesItem*> items = series_items();
    if (position >= items.size()) {
        return;
    }
    PlotSeriesItem& item = *items[position];
    item.hidden = !item.hidden.read();
    gui_forms::detail::call_out_last(legend_toggled_, position);
}

PlotQuery PlotView::query() const {
    return (*engine_).query();
}

void PlotView::clear_query() {
    require_mutable();
    if ((*engine_).model().selection().absent()) {
        return;
    }
    (*engine_).model().clear_selection();
    invalidate(Dirty::paint);
    raise_outcome(false, true, stxlib::Optional<PlotPointPick>::none(), stxlib::Optional<std::size_t>::none());
}

stxlib::Optional<PlotPointPick> PlotView::cursor() const {
    if (live_host_) {
        return live_cursor_;
    }
    std::vector<detail::PlotEngineSeries> series;
    collect_series(series, nullptr, nullptr);
    const stxlib::Optional<PlotPointPick> at = platform::stxlib_optional((*engine_).cursor_point(series));
    return at;
}

bool PlotView::set_cursor(std::size_t series, std::size_t element) {
    require_mutable();
    gather_series();
    if (!(*engine_).set_cursor(detail::PlotCursor{series, element}, gathered_)) {
        return false;
    }
    invalidate(Dirty::paint | Dirty::semantics);
    raise_outcome(false, false, platform::stxlib_optional((*engine_).cursor_point(gathered_)),
                  stxlib::Optional<std::size_t>::none());
    return true;
}

std::string PlotView::summary() const {
    std::vector<detail::PlotEngineSeries> series;
    collect_series(series, nullptr, nullptr);
    return (*engine_).summary(series);
}

std::string PlotView::table_text() const {
    std::vector<detail::PlotEngineSeries> series;
    collect_series(series, nullptr, nullptr);
    return (*engine_).table_text(series);
}

std::size_t PlotView::table_row_count() const {
    std::vector<detail::PlotEngineSeries> series;
    collect_series(series, nullptr, nullptr);
    return (*engine_).table_row_count(series);
}

Rect PlotView::plot_bounds() const {
    return (*engine_).placed().plot;
}

const plots::PlotViewModel& PlotView::view_model() const {
    return (*engine_).model();
}

double PlotView::device_scale() const noexcept {
    return surface_scale();
}

void PlotView::raise_outcome(bool view, bool selection, const stxlib::Optional<PlotPointPick>& pick,
                             const stxlib::Optional<std::size_t>& legend_toggle) {
    // The legend toggle lands first, on the series the click named: the
    // view, selection and pick handlers run after it and may reorder the
    // series (audit 2026-12-20 Q33-006).
    const std::size_t* const toggled = legend_toggle.value();
    if (toggled != nullptr) {
        const detail::Survival<PlotView> self = detail::survival_of(*this);
        toggle_series(*toggled);
        if (!self.survived() || !is_alive()) {
            return;
        }
    }
    if (view) {
        const PlotViewRanges ranges = (*engine_).ranges();
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), view_changed_, ranges)) {
            return;
        }
    }
    if (selection) {
        const PlotQuery shown = (*engine_).query();
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         selection_changed_, shown)) {
            return;
        }
    }
    const PlotPointPick* const picked = pick.value();
    if (picked != nullptr && !gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                                          point_picked_, *picked)) {
        return;
    }
}

// -- layout and paint ----------------------------------------------------------------

Size PlotView::measure(Size available) {
    const Rect requested = requested_bounds();
    const Size preferred{requested.width > 0.0 ? requested.width : preferred_width,
                         requested.height > 0.0 ? requested.height : preferred_height};
    return {std::min(available.width, preferred.width), std::min(available.height, preferred.height)};
}

void PlotView::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    gather_series();
    take_axes(false);
    const Rect local{0.0, 0.0, final_bounds.width, final_bounds.height};
    (*engine_).layout(local, !title.read().empty());
    fit_and_follow();
    // Items take no space; the live host covers the plot.
    const Control::ChildView all = children();
    for (std::size_t index = 0U; index < all.size(); ++index) {
        const bool host = live_host_ && all[index] == live_host_;
        set_child_layout(all[index], host ? local : Rect{});
    }
}

void PlotView::on_paint(Painter& painter, Rect) {
    gather_series();
    take_axes(false);
    if (live_host_) {
        // The frame draws the plot; it is sent the plot's state with each
        // change that repaints this control.
        send_live_update(false);
        return;
    }
    fit_and_follow();
    detail::PlotEngineOptions options{};
    options.title = title.read();
    options.show_legend = show_legend.read();
    options.show_grid = show_grid.read();
    options.crosshair = crosshair.read();
    (*engine_).paint(painter, *this, anatomy_states(), options, gathered_, annotations_, device_scale());
    paint_handles(painter);
    paints_ = paints_ + 1U;
    update_ambient();
}

bool PlotView::hit_test_local(Point local_point) const {
    const Rect arranged = committed_arranged_bounds();
    const Rect local{0.0, 0.0, arranged.width, arranged.height};
    return local.contains(local_point);
}

// -- motion --------------------------------------------------------------------------

void PlotView::update_ambient() {
    SurfaceRoot* const root = surface_root();
    if (root == nullptr) {
        return;
    }
    MotionClock& clock = (*root).motion_clock();
    // Gathered here too: a caller (live = false) may come after a series
    // item was removed and released, before any paint or arrange gathered.
    gather_series();
    bool produced = false;
    for (std::size_t index = 0U; index < series_items_.size(); ++index) {
        const PlotSeriesItem& item = *series_items_[index];
        produced = produced || item.signal().present() || static_cast<bool>(item.channel());
    }
    if (!produced || live_host_) {
        clock.withdraw_control_ambient(*this);
        return;
    }
    const FrameInterval interval = std::chrono::ceil<FrameInterval>(std::chrono::duration<double>(1.0 / plot_frame_rate));
    const bool started = clock.enlist_control_ambient(*this, interval);
    // A start or a resume continues the signals without catching up.
    if (started) {
        signal_clock_.rebase();
    }
}

bool PlotView::on_ambient_frame(FrameTime now) {
    if (live_host_ || paints_ == paints_seen_) {
        return false;
    }
    paints_seen_ = paints_;
    // The items may have changed since the paint.
    gather_series();
    const plots::SignalFrame frame = signal_clock_.advance(now, 16U);
    for (std::size_t index = 0U; index < series_items_.size(); ++index) {
        PlotSeriesItem& item = *series_items_[index];
        if (item.signal().present() && frame.tick_count != 0U) {
            plots::SignalFrame own = frame;
            own.samples_per_tick = ((*item.signal().value())).samples_per_tick;
            static_cast<void>(item.run_signal_frame(own, *signal_sink_));
        }
        if (item.channel()) {
            const std::size_t needed = (*item.channel()).capacity() * 2U;
            if (channel_scratch_.size() < needed) {
                channel_scratch_.resize(needed);
            }
            static_cast<void>(item.consume_channel(channel_scratch_));
        }
    }
    frames_run_ = frames_run_ + 1U;
    invalidate(Dirty::paint | Dirty::semantics);
    return true;
}

void PlotView::on_attached_to_window() {
    Control::on_attached_to_window();
    update_live_host();
}

void PlotView::on_detaching_from_window(SurfaceRoot& former_window) noexcept {
    // A pointer drag has ended capture_lost already; a session left here
    // ends without calling back, and the handle keeps its last preview.
    handle_drag_.owner_detaching(former_window);
    handle_drag_state_.reset();
    Control::on_detaching_from_window(former_window);
}

void PlotView::on_detached_from_window() noexcept {
    SurfaceRoot* const root = surface_root();
    if (root != nullptr) {
        (*root).motion_clock().withdraw_control_ambient(*this);
    }
    Control::on_detached_from_window();
}

// -- input ---------------------------------------------------------------------------

void PlotView::handle_pointer(PointerEvent& event) {
    if (live_host_ || !eligible_for_input()) {
        return;
    }
    // A running handle drag takes the moves and the release.
    if (handle_drag_.running() && handle_drag_.pointer(event)) {
        event.handled = true;
        return;
    }
    gather_series();
    const ScaleFrame local_frame = window_frame();
    const Point local = frame_to_inner(local_frame, event.position);
    // A primary press on a handle arms its drag, ahead of panning.
    if (event.action == PointerAction::down && event.button == PointerButton::primary) {
        const stxlib::Optional<std::size_t> hit_found = handle_at(local);
        const std::size_t* const hit = hit_found.value();
        if (hit != nullptr) {
            const PlotHandle& handle = handles_[*hit];
            const stxlib::Optional<Point> centre_found = handle_point(handle.id);
            const Point* const centre = centre_found.value();
            if (centre != nullptr) {
                DragStart start{};
                start.key = handle.id;
                start.source.set(frame_to_outer(local_frame, Rect{(*centre).x - handle_pick_radius,
                                                                 (*centre).y - handle_pick_radius,
                                                                 handle_pick_radius * 2.0, handle_pick_radius * 2.0}));
                handle_drag_state_.set(HandleDrag{handle.id, handle.x, handle.y});
                const DragStartResult result = handle_drag_.press(event, start);
                if (result == DragStartResult::armed || result == DragStartResult::started) {
                    if (surface_root() != nullptr) {
                        static_cast<void>((*surface_root()).request_focus(shared_from_this()));
                    }
                    event.handled = true;
                    return;
                }
                handle_drag_state_.reset();
            }
        }
    }
    if (event.action == PointerAction::down && surface_root() != nullptr) {
        static_cast<void>((*surface_root()).request_focus(shared_from_this()));
    }
    detail::PlotEngineOptions options{};
    options.crosshair = crosshair.read();
    const detail::PlotEngineOutcome outcome = (*engine_).pointer(event, local, gathered_, device_scale(), options);
    if (outcome.capture) {
        set_pointer_capture(true);
    }
    if (outcome.release) {
        set_pointer_capture(false);
    }
    if (!outcome.handled) {
        return;
    }
    event.handled = true;
    if (outcome.view) {
        view_moved_ = true;
    }
    if (outcome.repaint) {
        invalidate(Dirty::paint | Dirty::semantics);
    }
    raise_outcome(outcome.view, outcome.selection, platform::stxlib_optional(outcome.pick),
                  platform::stxlib_optional(outcome.legend_toggle));
}

// -- handles -------------------------------------------------------------------------

void PlotView::set_handles(std::vector<PlotHandle> handles) {
    require_mutable();
    if (handles.size() > maximum_plot_handles) {
        throw std::invalid_argument("PlotView holds at most 256 handles");
    }
    for (std::size_t index = 0U; index < handles.size(); ++index) {
        const PlotHandle& handle = handles[index];
        if (!std::isfinite(handle.x) || !std::isfinite(handle.y)) {
            throw std::invalid_argument("PlotView handle positions must be finite");
        }
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (handles[earlier].id == handle.id) {
                throw std::invalid_argument("PlotView handle ids must be unique");
            }
        }
    }
    if (handle_drag_.running()) {
        handle_drag_.cancel(DragEnd::model_changed);
    }
    handles_ = std::move(handles);
    invalidate(Dirty::paint);
}

bool PlotView::set_handle_position(std::uint32_t id, double x, double y) {
    require_mutable();
    const stxlib::Optional<std::size_t> found = handle_index(id);
    const std::size_t* const index = found.value();
    if (index == nullptr || !std::isfinite(x) || !std::isfinite(y)) {
        return false;
    }
    handles_[*index].x = x;
    handles_[*index].y = y;
    invalidate(Dirty::paint);
    return true;
}

stxlib::Optional<std::uint32_t> PlotView::dragged_handle() const noexcept {
    const HandleDrag* const drag = handle_drag_state_.value();
    if (drag == nullptr) {
        return stxlib::Optional<std::uint32_t>::none();
    }
    const stxlib::Optional<std::uint32_t> id = stxlib::Optional<std::uint32_t>::of((*drag).id);
    return id;
}

stxlib::Optional<std::size_t> PlotView::handle_index(std::uint32_t id) const noexcept {
    for (std::size_t index = 0U; index < handles_.size(); ++index) {
        if (handles_[index].id == id) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

stxlib::Optional<Point> PlotView::handle_point(std::uint32_t id) const {
    const stxlib::Optional<std::size_t> found = handle_index(id);
    const std::size_t* const index = found.value();
    if (index == nullptr) {
        return stxlib::Optional<Point>::none();
    }
    const plots::PlotTransformResult made = (*engine_).first_axes_transform(device_scale());
    if (made.check != plots::PlotTransformCheck::valid) {
        return stxlib::Optional<Point>::none();
    }
    const PlotHandle& handle = handles_[*index];
    const Rect plot = made.transform.plot();
    Point centre = made.transform.to_device(handle.x, handle.y);
    // A line's grab point is its middle across the plot.
    if (handle.kind == PlotHandleKind::vertical_line) {
        centre.y = plot.y + plot.height * 0.5;
    }
    if (handle.kind == PlotHandleKind::horizontal_line) {
        centre.x = plot.x + plot.width * 0.5;
    }
    return stxlib::Optional<Point>::of(centre);
}

stxlib::Optional<std::size_t> PlotView::handle_at(Point local) const {
    const plots::PlotTransformResult made = (*engine_).first_axes_transform(device_scale());
    if (made.check != plots::PlotTransformCheck::valid) {
        return stxlib::Optional<std::size_t>::none();
    }
    const Rect plot = made.transform.plot();
    if (!plot.contains(local)) {
        return stxlib::Optional<std::size_t>::none();
    }
    // The last handle drawn is on top, so it is found first.
    for (std::size_t remaining = handles_.size(); remaining > 0U; --remaining) {
        const PlotHandle& handle = handles_[remaining - 1U];
        if (!handle.enabled) {
            continue;
        }
        const Point at = made.transform.to_device(handle.x, handle.y);
        double distance = 0.0;
        if (handle.kind == PlotHandleKind::vertical_line) {
            distance = std::abs(local.x - at.x);
        } else if (handle.kind == PlotHandleKind::horizontal_line) {
            distance = std::abs(local.y - at.y);
        } else {
            distance = stxlib::math::hypot(local.x - at.x, local.y - at.y);
        }
        if (distance <= handle_pick_radius) {
            return stxlib::Optional<std::size_t>::of(remaining - 1U);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

stxlib::Optional<Point> PlotView::handle_data_at(Point window_top_left) const {
    const plots::PlotTransformResult made = (*engine_).first_axes_transform(device_scale());
    if (made.check != plots::PlotTransformCheck::valid) {
        return stxlib::Optional<Point>::none();
    }
    const Point top_left = point_from_window(window_top_left);
    const double local_x = top_left.x + handle_pick_radius;
    const double local_y = top_left.y + handle_pick_radius;
    const Point data{made.transform.x_from_device(local_x), made.transform.y_from_device(local_y)};
    if (!std::isfinite(data.x) || !std::isfinite(data.y)) {
        return stxlib::Optional<Point>::none();
    }
    return stxlib::Optional<Point>::of(data);
}

void PlotView::plan_handle_drag(DragPlan& plan) {
    const HandleDrag* const drag = handle_drag_state_.value();
    const stxlib::Optional<std::size_t> found =
        drag != nullptr ? handle_index((*drag).id) : stxlib::Optional<std::size_t>::none();
    const std::size_t* const index = found.value();
    const plots::PlotTransformResult made = (*engine_).first_axes_transform(device_scale());
    if (index == nullptr || made.check != plots::PlotTransformCheck::valid) {
        plan.refused = true;
        return;
    }
    // The subject is a square of twice the pick radius centred on the grab
    // point; its top-left stays where its centre stays inside the plot.
    const ScaleFrame local_frame = window_frame();
    const Rect plot = made.transform.plot();
    plan.kind = DragKind::placement;
    const Rect picked{plot.x - handle_pick_radius, plot.y - handle_pick_radius, plot.width + handle_pick_radius * 2.0,
                      plot.height + handle_pick_radius * 2.0};
    plan.placement.bounds = frame_to_outer(local_frame, picked);
    plan.placement.grid = Size{};
    plan.placement.free_drop = true;
    const PlotHandleKind kind = handles_[*index].kind;
    plan.placement.axis_lock = DragAxisLock::none;
    if (kind == PlotHandleKind::vertical_line) {
        plan.placement.axis_lock = DragAxisLock::horizontal;
    }
    if (kind == PlotHandleKind::horizontal_line) {
        plan.placement.axis_lock = DragAxisLock::vertical;
    }
    plan.container = this;
}

void PlotView::preview_handle_drag(const DragTrackerFrame& frame) {
    const HandleDrag* const drag = handle_drag_state_.value();
    if (frame.hit != DragHit::point || drag == nullptr) {
        return;
    }
    const stxlib::Optional<std::size_t> found = handle_index((*drag).id);
    const std::size_t* const index = found.value();
    const stxlib::Optional<Point> data_found = handle_data_at(frame.point);
    const Point* const data = data_found.value();
    if (index == nullptr) {
        // The handle went away under the drag.
        handle_drag_.cancel(DragEnd::model_changed);
        return;
    }
    if (data == nullptr) {
        return;
    }
    PlotHandle& handle = handles_[*index];
    if (handle.kind != PlotHandleKind::horizontal_line) {
        handle.x = (*data).x;
    }
    if (handle.kind != PlotHandleKind::vertical_line) {
        handle.y = (*data).y;
    }
    invalidate(Dirty::paint);
    const PlotHandleMove move{handle.id, handle.x, handle.y, DragEnd::none};
    gui_forms::detail::call_out_last(handle_moved_, move);
}

void PlotView::finish_handle_drag(const DragTrackerFrame& frame) {
    const HandleDrag* const dragged = handle_drag_state_.value();
    if (dragged == nullptr) {
        return;
    }
    const HandleDrag drag = *dragged;
    handle_drag_state_.reset();
    invalidate(Dirty::paint);
    const stxlib::Optional<std::size_t> found = handle_index(drag.id);
    const std::size_t* const index = found.value();
    if (index == nullptr) {
        return;
    }
    PlotHandle& handle = handles_[*index];
    if (drag_end_commits(frame.end)) {
        const stxlib::Optional<Point> data_found =
            frame.hit == DragHit::point ? handle_data_at(frame.point) : stxlib::Optional<Point>::none();
        const Point* const data = data_found.value();
        if (data != nullptr) {
            if (handle.kind != PlotHandleKind::horizontal_line) {
                handle.x = (*data).x;
            }
            if (handle.kind != PlotHandleKind::vertical_line) {
                handle.y = (*data).y;
            }
        }
        const PlotHandleMove committed{handle.id, handle.x, handle.y, frame.end};
        gui_forms::detail::call_out_last(handle_committed_, committed);
        return;
    }
    handle.x = drag.start_x;
    handle.y = drag.start_y;
    const PlotHandleMove restored{handle.id, handle.x, handle.y, frame.end};
    gui_forms::detail::call_out_last(handle_moved_, restored);
}

void PlotView::paint_handles(Painter& painter) {
    const std::optional<std::uint32_t> dragged = platform::standard_optional(dragged_handle());
    (*engine_).paint_handles(painter, *this, std::span<const PlotHandle>(handles_.data(), handles_.size()), dragged,
                             device_scale());
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void PlotView::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void PlotView::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void PlotView::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void PlotView::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void PlotView::on_mouse_leave() {
    PointerEvent leave{};
    leave.action = PointerAction::leave;
    handle_pointer(leave);
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_leave();
}

void PlotView::handle_key(KeyEvent& event) {
    if (live_host_ || !eligible_for_input()) {
        return;
    }
    gather_series();
    const detail::PlotEngineOutcome outcome = (*engine_).key(event, gathered_);
    if (!outcome.handled) {
        return;
    }
    event.handled = true;
    if (outcome.view) {
        view_moved_ = true;
    }
    if (outcome.repaint) {
        invalidate(Dirty::paint | Dirty::semantics);
    }
    raise_outcome(outcome.view, outcome.selection, platform::stxlib_optional(outcome.pick),
                  platform::stxlib_optional(outcome.legend_toggle));
}

// The key raisers raise the event first; an unhandled key reaches
// handle_key, whose handling predates the raisers and reads the routed
// form.
void PlotView::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    KeyEvent event = key_event_of(arguments, KeyAction::down);
    handle_key(event);
    if (event.handled) {
        arguments.handled = true;
    }
}

void PlotView::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    if (arguments.handled || arguments.released_by_deactivation) {
        return;
    }
    KeyEvent event = key_event_of(arguments, KeyAction::up);
    handle_key(event);
    if (event.handled) {
        arguments.handled = true;
    }
}

void PlotView::on_focus_changed(bool focused) {
    Control::on_focus_changed(focused);
    invalidate(Dirty::paint);
}

// -- live ----------------------------------------------------------------------------

void PlotView::update_live_host() {
    const bool wanted = live.read();
    if (wanted && !live_host_) {
        const std::string prefix(stable_id().value());
        live_host_ = make_control<SubSurfaceHost>(StableId(prefix + ".live"));
        // The plot publishes its figure node; the frame's tree is not
        // published beside it.
        (*live_host_).set_publishes_semantics(false);
        if (!live_inbox_) {
            live_inbox_ = gui_forms::detail::make_library_shared<detail::PlotLiveInbox>();
            (*live_inbox_).owner = this;
        }
        add_child(live_host_);
        (*live_host_).set_content(std::make_unique<detail::PlotLiveContent>(stable_id()), true);
        focusable = false;
        if (surface_root() != nullptr) {
            (*surface_root()).motion_clock().withdraw_control_ambient(*this);
        }
        send_live_update(true);
    } else if (!wanted && live_host_) {
        const Control::Ptr removed = remove_child((*live_host_).runtime_id());
        static_cast<void>(removed);
        live_host_.reset();
        live_cursor_.reset();
        live_columns_.clear();
        focusable = true;
        // Channels are consumed on this thread again from the next frame.
        update_ambient();
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::semantics);
}

void PlotView::send_live_update(bool reset_view) {
    if (!live_host_) {
        return;
    }
    gather_series();
    detail::PlotLiveState state{};
    state.title = title.read();
    state.show_legend = show_legend.read();
    state.show_grid = show_grid.read();
    state.crosshair = crosshair.read();
    state.reset_view = reset_view || !view_moved_;
    const std::span<const plots::Axis> xs = (*engine_).model().x_axes();
    const std::span<const plots::Axis> ys = (*engine_).model().y_axes();
    std::size_t x_seen = 0U;
    std::size_t y_seen = 0U;
    const Control::ChildView all = children();
    std::vector<const PlotAxisItem*> axis_items;
    for (std::size_t index = 0U; index < all.size(); ++index) {
        const PlotAxisItem* const item = dynamic_cast<const PlotAxisItem*>(all[index].get());
        if (item != nullptr) {
            axis_items.push_back(item);
        }
    }
    for (std::size_t index = 0U; index < axis_items.size(); ++index) {
        const bool horizontal = (*axis_items[index]).direction.read() == PlotAxisDirection::horizontal;
        std::size_t& seen = horizontal ? x_seen : y_seen;
        const std::span<const plots::Axis> current = horizontal ? xs : ys;
        if (seen >= current.size()) {
            continue;
        }
        detail::PlotLiveAxis axis{};
        axis.axis = current[seen];
        axis.label = (*axis_items[index]).label.read();
        if (horizontal) {
            state.x_axes.push_back(std::move(axis));
        }
        if (!horizontal) {
            state.y_axes.push_back(std::move(axis));
        }
        seen = seen + 1U;
    }
    for (std::size_t index = 0U; index < series_items_.size(); ++index) {
        const PlotSeriesItem& item = *series_items_[index];
        detail::PlotLiveSeries series{};
        series.kind = item.kind.read();
        series.label = item.label.read();
        series.hidden = item.hidden.read();
        series.x_axis = item.x_axis.read();
        series.y_axis = item.y_axis.read();
        series.order = item.x_order();
        series.channel = item.channel();
        series.signal = item.signal();
        series.signal_source = item.source.read();
        series.borrowed = item.data_source() == PlotSeriesItem::DataSource::borrowed;
        if (series.borrowed) {
            series.borrowed_x = item.borrowed_x();
            series.borrowed_y = item.borrowed_y();
        } else if (!series.channel && series.signal.absent()) {
            series.columns = live_columns(index, item);
        }
        state.series.push_back(std::move(series));
    }
    for (std::size_t index = 0U; index < annotations_.size(); ++index) {
        detail::PlotLiveAnnotation annotation{};
        annotation.text = std::string(annotations_[index].text);
        annotation.x = annotations_[index].x;
        annotation.y = annotations_[index].y;
        state.annotations.push_back(std::move(annotation));
    }
    if (surface_root() != nullptr) {
        state.dispatcher = (*surface_root()).dispatcher();
    }
    state.inbox = live_inbox_;
    static_cast<void>((*live_host_).redraw_all(std::make_unique<detail::PlotLiveUpdate>(std::move(state))));
}

std::shared_ptr<const detail::PlotLiveColumns> PlotView::live_columns(std::size_t position,
                                                                     const PlotSeriesItem& item) {
    if (live_columns_.size() <= position) {
        live_columns_.resize(position + 1U);
    }
    LiveColumnsEntry& entry = live_columns_[position];
    const bool unchanged = entry.columns && entry.item == item.runtime_id() && entry.data_revision == item.data_revision();
    if (unchanged) {
        return entry.columns;
    }
    // The points changed (or another item took this position): one copy,
    // made aside so a throw leaves the entry as it was.
    const plots::ColumnSamples<double, double> samples = item.column_samples();
    const std::size_t count = samples.size();
    std::shared_ptr<detail::PlotLiveColumns> made = gui_forms::detail::make_library_shared<detail::PlotLiveColumns>();
    (*made).xs.resize(count);
    (*made).ys.resize(count);
    for (std::size_t element = 0U; element < count; ++element) {
        (*made).xs[element] = samples.x(element);
        (*made).ys[element] = samples.y(element);
    }
    live_generation_ = live_generation_ + 1U;
    (*made).generation = live_generation_;
    entry.item = item.runtime_id();
    entry.data_revision = item.data_revision();
    entry.columns = std::move(made);
    live_column_copies_ = live_column_copies_ + 1U;
    return entry.columns;
}

void PlotView::take_live_notice(const detail::PlotLiveNotice& notice) {
    switch (notice.kind) {
    case detail::PlotLiveNoticeKind::view:
        live_ranges_ = notice.ranges;
        view_moved_ = true;
        static_cast<void>((*engine_).model().set_x_range(
            0U, plots::PlotRange{notice.ranges.x_minimum, notice.ranges.x_maximum}));
        static_cast<void>((*engine_).model().set_y_range(
            0U, plots::PlotRange{notice.ranges.y_minimum, notice.ranges.y_maximum}));
        invalidate(Dirty::semantics);
        gui_forms::detail::call_out_last(view_changed_, notice.ranges);
        return;
    case detail::PlotLiveNoticeKind::selection:
        gui_forms::detail::call_out_last(selection_changed_, notice.query);
        return;
    case detail::PlotLiveNoticeKind::pick:
        live_cursor_.set(notice.pick);
        invalidate(Dirty::semantics);
        gui_forms::detail::call_out_last(point_picked_, notice.pick);
        return;
    case detail::PlotLiveNoticeKind::legend_toggle:
        toggle_series(notice.series);
        return;
    default:
        // An enumerator outside the declared set (a corrupt value) does nothing.
        break;
    }
}

// -- anatomy, semantics and rules -------------------------------------------------

const ControlAnatomy& PlotView::anatomy() const noexcept {
    return plot_view_anatomy;
}

AnatomyStateSet PlotView::anatomy_states() const {
    return base_anatomy_states();
}

void PlotView::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const detail::PlotEngineLayout& placed = (*engine_).placed();
    Parts record;
    record.region.bounds = placed.bounds;
    record.region.present = true;
    // A part that is not shown publishes no bounds (an absent part's
    // bounds are empty): the title without text, the crosshair while it is
    // off, whatever area the engine laid out for them.
    record.title.present = !title.read().empty();
    if (record.title.present) {
        record.title.bounds = placed.title;
    }
    record.plot.bounds = placed.plot;
    record.plot.present = true;
    record.x_axis.bounds = placed.x_axes[0];
    record.x_axis.present = true;
    record.y_axis.bounds = placed.y_axes[0];
    record.y_axis.present = true;
    const std::span<const plots::LegendEntryLayout> entries = (*engine_).legend_entries();
    if (!entries.empty() && show_legend.read()) {
        Rect frame = entries[0].bounds;
        for (std::size_t index = 1U; index < entries.size(); ++index) {
            frame = Rect::united(frame, entries[index].bounds);
        }
        record.legend.bounds = frame;
        record.legend.present = true;
    }
    record.crosshair.present = crosshair.read();
    if (record.crosshair.present) {
        record.crosshair.bounds = placed.plot;
    }
    record.focus.bounds = Rect{placed.plot.x - 2.0, placed.plot.y - 2.0, placed.plot.width + 4.0, placed.plot.height + 4.0};
    record.focus.present = true;
    // Drawn: the axes as the one-unit lines along the plot's edges, the
    // legend at the frame the engine laid out in its last paint, every
    // part in the view's states (the engine is handed anatomy_states()).
    record.x_axis.drawn.set(Rect{placed.plot.x, placed.plot.y + placed.plot.height - 1.0, placed.plot.width, 1.0});
    record.y_axis.drawn.set(Rect{placed.plot.x, placed.plot.y, 1.0, placed.plot.height});
    record.legend.drawn.set((*engine_).legend_frame());
    const AnatomyStateSet drawn_states = anatomy_states();
    record.title.drawn_states.set(drawn_states);
    record.plot.drawn_states.set(drawn_states);
    record.x_axis.drawn_states.set(drawn_states);
    record.y_axis.drawn_states.set(drawn_states);
    record.legend.drawn_states.set(drawn_states);
    record.crosshair.drawn_states.set(drawn_states);
    record.focus.drawn_states.set(drawn_states);
    write_parts(anatomy(), plot_view_part_fields, record, geometry);
}

PlotView::Parts PlotView::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), plot_view_part_fields, published.parts(), record);
    return record;
}

PlotView::States PlotView::states() const {
    States record;
    read_states(plot_view_state_fields, anatomy_states(), record);
    return record;
}

SemanticDescriptor PlotView::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::figure;
    descriptor.name = accessible_name.read().empty() ? title.read() : accessible_name.read();
    descriptor.description = accessible_description.read().empty() ? summary() : accessible_description.read();
    const stxlib::Optional<PlotPointPick> at_found = cursor();
    const PlotPointPick* const at = at_found.value();
    if (at != nullptr) {
        std::string text;
        number_text::append_number_text(text, (*at).x, std::chars_format::general, 6);
        text += ", ";
        number_text::append_number_text(text, (*at).y, std::chars_format::general, 6);
        descriptor.value = text;
    }
    descriptor.include_descendants = false;
    descriptor.exposed = true;
    return descriptor;
}

void PlotView::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), plot_view_interactions.begin(), plot_view_interactions.end());
}

// -- properties ----------------------------------------------------------------------

void PlotView::prepare_write(const decltype(title)&, std::string&) {
    require_mutable();
}

void PlotView::written(const decltype(title)&) {
    invalidate(Dirty::arrange | Dirty::paint | Dirty::semantics);
}

void PlotView::prepare_write(const decltype(live)&, bool&) {
    require_mutable();
}

void PlotView::written(const decltype(live)&) {
    update_live_host();
}

void PlotView::prepare_write(const decltype(show_legend)&, bool&) {
    require_mutable();
}

void PlotView::written(const decltype(show_legend)&) {
    invalidate(Dirty::paint);
}

void PlotView::prepare_write(const decltype(show_grid)&, bool&) {
    require_mutable();
}

void PlotView::written(const decltype(show_grid)&) {
    invalidate(Dirty::paint);
}

void PlotView::prepare_write(const decltype(crosshair)&, bool&) {
    require_mutable();
}

void PlotView::written(const decltype(crosshair)&) {
    invalidate(Dirty::paint);
}

// property_codemod begin PlotView (tools/property_families/plot_view.json; generated, do not edit)

namespace {

constexpr PropertySpec plot_view_title_spec{
    .name = "title",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The words drawn above the plot.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_view_live_spec{
    .name = "live",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the plot draws on its own sub-surface.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_view_show_legend_spec{
    .name = "show_legend",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the legend is drawn.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_view_show_grid_spec{
    .name = "show_grid",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the grid is drawn.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_view_crosshair_spec{
    .name = "crosshair",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether a crosshair follows the pointer.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, PlotView::plot_view_property_count>& PlotView::plot_view_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 5U> own{{
        {"title", &describe_property<plot_view_title_spec>,
         &read_cell_entry<PlotView, decltype(&PlotView::title), &PlotView::title>,
         &write_cell_entry<PlotView, decltype(&PlotView::title), &PlotView::title>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"live", &describe_property<plot_view_live_spec>,
         &read_cell_entry<PlotView, decltype(&PlotView::live), &PlotView::live>,
         &write_cell_entry<PlotView, decltype(&PlotView::live), &PlotView::live>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"show_legend", &describe_property<plot_view_show_legend_spec>,
         &read_cell_entry<PlotView, decltype(&PlotView::show_legend), &PlotView::show_legend>,
         &write_cell_entry<PlotView, decltype(&PlotView::show_legend), &PlotView::show_legend>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"show_grid", &describe_property<plot_view_show_grid_spec>,
         &read_cell_entry<PlotView, decltype(&PlotView::show_grid), &PlotView::show_grid>,
         &write_cell_entry<PlotView, decltype(&PlotView::show_grid), &PlotView::show_grid>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"crosshair", &describe_property<plot_view_crosshair_spec>,
         &read_cell_entry<PlotView, decltype(&PlotView::crosshair), &PlotView::crosshair>,
         &write_cell_entry<PlotView, decltype(&PlotView::crosshair), &PlotView::crosshair>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "PlotView's property table names a property twice");
    static const std::array<PropertyEntry, plot_view_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> PlotView::property_table() const noexcept {
    const std::array<PropertyEntry, plot_view_property_count>& entries = plot_view_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end PlotView

} // namespace gui_forms
