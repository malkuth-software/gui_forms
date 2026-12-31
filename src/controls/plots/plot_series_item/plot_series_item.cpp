#include "../../../core/binding/property_table/local_entries.hpp"
#include "../../../core/collections/array.hpp"
#include "../../../core/collections/vector.hpp"
#include "gui_forms/controls/plot_series_item.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

// The PlotSeriesKind enumeration, numbered as declared. Static storage; any
// thread may read it.
constexpr stx::Array<PropertyEnumChoiceSpec, 6U> plot_series_kind_enum_choices{{
    {"line", 0}, {"stairs", 1}, {"scatter", 2}, {"shaded", 3}, {"bars", 4}, {"stems", 5},
}};
constexpr PropertyEnumerationSpec plot_series_kind_enum_spec{"plot_series_kind", plot_series_kind_enum_choices, false};
constexpr PropertyEnumerationSource plot_series_kind_enum = &property_enumeration<plot_series_kind_enum_spec>;

// Whether `xs` never decreases, gaps aside.
bool never_decreases(std::span<const double> xs) noexcept {
    double previous = -std::numeric_limits<double>::infinity();
    for (const double x : xs) {
        if (std::isnan(x)) {
            continue;
        }
        if (x < previous) {
            return false;
        }
        previous = x;
    }
    return true;
}

void require_equal_lengths(std::span<const double> xs, std::span<const double> ys) {
    if (xs.size() != ys.size()) {
        throw std::invalid_argument("PlotSeriesItem x and y counts differ");
    }
}

} // namespace

// The base control's record under "plot_series_item": a type that published its base's
// record matched no `plot-series-item` selector, as subject or ancestor.
const ControlAnatomy& PlotSeriesItem::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "plot_series_item",
        .parts = base_control_anatomy().parts,
        .states = base_control_anatomy().states,
        .custom_states = base_control_anatomy().custom_states,
        .item_systems = base_control_anatomy().item_systems,
        .style_properties = base_control_anatomy().style_properties,
    };
    return own;
}

PlotSeriesItem::PlotSeriesItem(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = false;
    tab_stop = false;
}

// -- data --------------------------------------------------------------------------

void PlotSeriesItem::set_points(std::span<const double> xs, std::span<const double> ys) {
    require_mutable();
    require_equal_lengths(xs, ys);
    const plots::XOrder order = never_decreases(xs) ? plots::XOrder::monotone : plots::XOrder::unordered;
    // Made aside, so a throw (an allocation) leaves the series as it was.
    plots::SeriesColumn<double> new_xs(plots::SeriesMode::growable, xs.size(), order);
    plots::SeriesColumn<double> new_ys(plots::SeriesMode::growable, ys.size(), plots::XOrder::unordered);
    static_cast<void>(new_xs.assign(xs));
    static_cast<void>(new_ys.assign(ys));
    xs_ = std::move(new_xs);
    ys_ = std::move(new_ys);
    order_ = order;
    data_source_ = DataSource::columns;
    borrowed_x_ = plots::BorrowedSeries<double>{};
    borrowed_y_ = plots::BorrowedSeries<double>{};
    update_pyramid(0U);
    notify_data_changed();
}

void PlotSeriesItem::append_points(std::span<const double> xs, std::span<const double> ys) {
    require_mutable();
    require_equal_lengths(xs, ys);
    if (data_source_ != DataSource::columns || xs_.mode() != plots::SeriesMode::growable) {
        throw std::logic_error("PlotSeriesItem append_points needs copied-in points");
    }
    const std::size_t previous = xs_.length();
    const std::size_t needed = previous + xs.size();
    if (needed > xs_.capacity()) {
        // Grows geometrically, as std::vector does.
        const std::size_t grown = std::max(needed, xs_.capacity() * 2U);
        static_cast<void>(xs_.reserve(grown));
        static_cast<void>(ys_.reserve(grown));
    }
    const plots::SeriesEditOutcome x_outcome = xs_.append(xs);
    if (x_outcome == plots::SeriesEditOutcome::refused_order) {
        throw std::invalid_argument("PlotSeriesItem append_points would put a monotone series out of order");
    }
    static_cast<void>(ys_.append(ys));
    update_pyramid(previous);
    notify_data_changed();
}

void PlotSeriesItem::set_values(std::span<const double> ys) {
    require_mutable();
    // The implied x, written out once: the columns are what the plot reads.
    stx::Vector<double> implied(ys.size());
    std::size_t index = 0;
    for (double& coordinate : implied.mutable_view()) {
        coordinate = static_cast<double>(index);
        ++index;
    }
    plots::SeriesColumn<double> new_xs(plots::SeriesMode::growable, ys.size(), plots::XOrder::monotone);
    plots::SeriesColumn<double> new_ys(plots::SeriesMode::growable, ys.size(), plots::XOrder::unordered);
    const stx::Vector<double>::Read implied_loan = implied.view();
    static_cast<void>(new_xs.assign(implied_loan.unchecked_span()));
    static_cast<void>(new_ys.assign(ys));
    xs_ = std::move(new_xs);
    ys_ = std::move(new_ys);
    order_ = plots::XOrder::monotone;
    data_source_ = DataSource::columns;
    borrowed_x_ = plots::BorrowedSeries<double>{};
    borrowed_y_ = plots::BorrowedSeries<double>{};
    update_pyramid(0U);
    notify_data_changed();
}

void PlotSeriesItem::make_ring(std::size_t capacity) {
    plots::SeriesColumn<double> new_xs(plots::SeriesMode::ring, capacity, plots::XOrder::monotone);
    plots::SeriesColumn<double> new_ys(plots::SeriesMode::ring, capacity, plots::XOrder::unordered);
    xs_ = std::move(new_xs);
    ys_ = std::move(new_ys);
    order_ = plots::XOrder::monotone;
    data_source_ = DataSource::columns;
    borrowed_x_ = plots::BorrowedSeries<double>{};
    borrowed_y_ = plots::BorrowedSeries<double>{};
    pyramid_valid_ = false;
    data_revision_ = data_revision_ + 1U;
}

void PlotSeriesItem::use_ring(std::size_t capacity) {
    require_mutable();
    if (capacity < 2U) {
        throw std::invalid_argument("PlotSeriesItem ring capacity must be at least 2");
    }
    make_ring(capacity);
    notify_data_changed();
}

void PlotSeriesItem::push_points(std::span<const double> xs, std::span<const double> ys) {
    require_mutable();
    require_equal_lengths(xs, ys);
    if (data_source_ != DataSource::columns || xs_.mode() != plots::SeriesMode::ring) {
        throw std::logic_error("PlotSeriesItem push_points needs a ring (use_ring)");
    }
    const plots::SeriesEditOutcome outcome = xs_.check_push_overwrite(xs);
    if (outcome == plots::SeriesEditOutcome::refused_order) {
        throw std::invalid_argument("PlotSeriesItem push_points would go back in x");
    }
    static_cast<void>(xs_.push_overwrite(xs));
    static_cast<void>(ys_.push_overwrite(ys));
    notify_data_changed();
}

void PlotSeriesItem::borrow_points(plots::BorrowedSeries<double> xs, plots::BorrowedSeries<double> ys,
                                   plots::XOrder order) {
    require_mutable();
    if (xs.check() != plots::SeriesViewCheck::valid || ys.check() != plots::SeriesViewCheck::valid) {
        throw std::invalid_argument("PlotSeriesItem borrowed views must be valid");
    }
    borrowed_x_ = std::move(xs);
    borrowed_y_ = std::move(ys);
    order_ = order;
    data_source_ = DataSource::borrowed;
    pyramid_valid_ = false;
    notify_data_changed();
}

std::shared_ptr<plots::SeriesRingChannel> PlotSeriesItem::live_channel(std::size_t capacity) {
    require_mutable();
    if (!channel_) {
        channel_ = gui_forms::detail::make_library_shared<plots::SeriesRingChannel>(capacity, 2U);
        make_ring((*channel_).capacity());
        notify_data_changed();
    }
    return channel_;
}

void PlotSeriesItem::clear_points() {
    require_mutable();
    xs_.clear();
    ys_.clear();
    borrowed_x_ = plots::BorrowedSeries<double>{};
    borrowed_y_ = plots::BorrowedSeries<double>{};
    data_source_ = DataSource::columns;
    pyramid_valid_ = false;
    notify_data_changed();
}

void PlotSeriesItem::set_custom(std::shared_ptr<PlotCustomSeries> custom) {
    require_mutable();
    custom_ = std::move(custom);
    notify_data_changed();
}

void PlotSeriesItem::custom_changed() {
    require_mutable();
    notify_data_changed();
}

plots::ColumnSamples<double, double> PlotSeriesItem::column_samples() const noexcept {
    plots::ColumnSamples<double, double> samples{};
    samples.xs = xs_.read();
    samples.ys = ys_.read();
    return samples;
}

const plots::EnvelopePyramid* PlotSeriesItem::pyramid() const noexcept {
    const bool matches = pyramid_valid_ && data_source_ == DataSource::columns && pyramid_.size() == ys_.length();
    return matches ? &pyramid_ : nullptr;
}

void PlotSeriesItem::update_pyramid(std::size_t previous) {
    const bool wanted = order_ == plots::XOrder::monotone && xs_.mode() == plots::SeriesMode::growable &&
                        ys_.length() >= pyramid_threshold && ys_.gap_count() == 0U && xs_.gap_count() == 0U;
    if (!wanted) {
        pyramid_valid_ = false;
        return;
    }
    if (pyramid_.capacity() < ys_.capacity()) {
        pyramid_.reserve(ys_.capacity());
        previous = 0U;
    }
    const plots::ColumnSamples<double, double> samples = column_samples();
    const plots::PyramidOutcome outcome =
        pyramid_valid_ && previous != 0U ? pyramid_.extend(samples, previous) : pyramid_.build(samples);
    pyramid_valid_ = outcome == plots::PyramidOutcome::built;
}

bool PlotSeriesItem::run_signal_frame(const plots::SignalFrame& frame, plots::SignalSink& sink) {
    if (signal_.absent()) {
        return false;
    }
    if (xs_.mode() != plots::SeriesMode::ring) {
        make_ring(signal_ring_capacity);
    }
    sink.clear();
    plots::run_signal((*signal_.value()), frame, sink);
    if (sink.count == 0U) {
        return false;
    }
    const std::span<const double> times(sink.times.data(), sink.count);
    const std::span<const double> values(sink.values.data(), sink.count);
    // Both columns take the block or neither does (A-gf-controls-10-F3): a
    // channel feeding the same item can leave x ahead of the signal's times.
    if (xs_.check_push_overwrite(times) != plots::SeriesEditOutcome::applied ||
        ys_.check_push_overwrite(values) != plots::SeriesEditOutcome::applied) {
        return false;
    }
    static_cast<void>(xs_.push_overwrite(times));
    static_cast<void>(ys_.push_overwrite(values));
    revision_ = revision_ + 1U;
    data_revision_ = data_revision_ + 1U;
    return true;
}

std::size_t PlotSeriesItem::consume_channel(std::span<double> scratch) {
    if (!channel_) {
        return 0U;
    }
    if (xs_.mode() != plots::SeriesMode::ring) {
        make_ring((*channel_).capacity());
    }
    std::array<plots::SeriesColumn<double>*, 2> columns{&xs_, &ys_};
    const std::size_t taken = (*channel_).consume(columns, scratch);
    if (taken != 0U) {
        revision_ = revision_ + 1U;
        data_revision_ = data_revision_ + 1U;
    }
    return taken;
}

// -- control -------------------------------------------------------------------------

Size PlotSeriesItem::measure(Size) {
    return Size{0.0, 0.0};
}

bool PlotSeriesItem::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor PlotSeriesItem::semantic_descriptor() const {
    // The plot publishes its series in its own description and table.
    SemanticDescriptor descriptor;
    descriptor.exposed = false;
    return descriptor;
}

void PlotSeriesItem::notify_plot() {
    revision_ = revision_ + 1U;
    const Control::Ptr owner = parent();
    if (owner) {
        (*owner).invalidate(Dirty::arrange | Dirty::paint | Dirty::semantics);
    }
}

void PlotSeriesItem::notify_data_changed() {
    data_revision_ = data_revision_ + 1U;
    notify_plot();
}

// -- property hooks --------------------------------------------------------------------

void PlotSeriesItem::prepare_write(const decltype(kind)&, PlotSeriesKind&) {
    require_mutable();
}

void PlotSeriesItem::written(const decltype(kind)&) {
    notify_plot();
}

void PlotSeriesItem::prepare_write(const decltype(label)&, std::string&) {
    require_mutable();
}

void PlotSeriesItem::written(const decltype(label)&) {
    notify_plot();
}

// A declaration is parsed before it is stored: one that does not parse is
// refused whole.
void PlotSeriesItem::prepare_write(const decltype(source)&, std::string& incoming) {
    require_mutable();
    if (incoming.empty()) {
        return;
    }
    plots::SignalProgram program{};
    const plots::SignalParseOutcome outcome = plots::parse_signal_source(incoming, program);
    if (outcome != plots::SignalParseOutcome::parsed) {
        throw std::invalid_argument("PlotSeriesItem source is not a signal program declaration");
    }
}

void PlotSeriesItem::written(const decltype(source)&) {
    const std::string& text = source.read();
    if (text.empty()) {
        signal_.reset();
    } else {
        plots::SignalProgram program{};
        static_cast<void>(plots::parse_signal_source(text, program));
        signal_.set(program);
        make_ring(signal_ring_capacity);
    }
    notify_plot();
}

void PlotSeriesItem::prepare_write(const decltype(hidden)&, bool&) {
    require_mutable();
}

void PlotSeriesItem::written(const decltype(hidden)&) {
    notify_plot();
}

void PlotSeriesItem::prepare_write(const decltype(x_axis)&, RequestedIndex&) {
    require_mutable();
}

void PlotSeriesItem::written(const decltype(x_axis)&) {
    notify_plot();
}

void PlotSeriesItem::prepare_write(const decltype(y_axis)&, RequestedIndex&) {
    require_mutable();
}

void PlotSeriesItem::written(const decltype(y_axis)&) {
    notify_plot();
}

// property_codemod begin PlotSeriesItem (tools/property_families/plot_series_item.json; generated, do not edit)

namespace {

constexpr PropertySpec plot_series_item_kind_spec{
    .name = "kind",
    .kind = BindingValueKind::enumeration,
    .category = "Appearance",
    .description = "What the series draws.",
    .default_value = PropertyDefault::enumerator("plot_series_kind", "line", 0),
    .effects = Dirty::paint | Dirty::semantics,
    .enumeration = plot_series_kind_enum,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_series_item_label_spec{
    .name = "label",
    .kind = BindingValueKind::text,
    .category = "Appearance",
    .description = "The series' name in the legend.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_series_item_source_spec{
    .name = "source",
    .kind = BindingValueKind::text,
    .category = "Data",
    .description = "A signal program declaration, or empty.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_series_item_hidden_spec{
    .name = "hidden",
    .kind = BindingValueKind::boolean,
    .category = "Appearance",
    .description = "Whether the series is hidden.",
    .default_value = PropertyDefault::boolean(false),
    .effects = Dirty::paint | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_series_item_x_axis_spec{
    .name = "x_axis",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Layout",
    .description = "The horizontal axis's position.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::requested_index("x_axes"),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec plot_series_item_y_axis_spec{
    .name = "y_axis",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Layout",
    .description = "The vertical axis's position.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::requested_index("y_axes"),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

PropertyType PropertyValueTraits<PlotSeriesKind>::type() {
    return PropertyType{BindingValueKind::enumeration, false, plot_series_kind_enum()};
}

BindingValue PropertyValueTraits<PlotSeriesKind>::to_binding(PlotSeriesKind value) {
    BindingValue general = enumeration_value_to_binding(value, plot_series_kind_enum());
    return general;
}

PlotSeriesKind PropertyValueTraits<PlotSeriesKind>::from_binding(const BindingValue& value) {
    const PlotSeriesKind typed = enumeration_value_from_binding<PlotSeriesKind>(value);
    return typed;
}

const std::array<PropertyEntry, PlotSeriesItem::plot_series_item_property_count>& PlotSeriesItem::plot_series_item_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 6U> own{{
        {"kind", &describe_property<plot_series_item_kind_spec>,
         &read_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::kind), &PlotSeriesItem::kind>,
         &write_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::kind), &PlotSeriesItem::kind>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"label", &describe_property<plot_series_item_label_spec>,
         &read_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::label), &PlotSeriesItem::label>,
         &write_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::label), &PlotSeriesItem::label>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"source", &describe_property<plot_series_item_source_spec>,
         &read_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::source), &PlotSeriesItem::source>,
         &write_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::source), &PlotSeriesItem::source>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"hidden", &describe_property<plot_series_item_hidden_spec>,
         &read_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::hidden), &PlotSeriesItem::hidden>,
         &write_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::hidden), &PlotSeriesItem::hidden>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"x_axis", &describe_property<plot_series_item_x_axis_spec>,
         &read_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::x_axis), &PlotSeriesItem::x_axis>,
         &write_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::x_axis), &PlotSeriesItem::x_axis>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"y_axis", &describe_property<plot_series_item_y_axis_spec>,
         &read_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::y_axis), &PlotSeriesItem::y_axis>,
         &write_cell_entry<PlotSeriesItem, decltype(&PlotSeriesItem::y_axis), &PlotSeriesItem::y_axis>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "PlotSeriesItem's property table names a property twice");
    static const std::array<PropertyEntry, plot_series_item_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> PlotSeriesItem::property_table() const noexcept {
    const std::array<PropertyEntry, plot_series_item_property_count>& entries = plot_series_item_property_entries();
    return std::span<const PropertyEntry>(entries);
}

// property_codemod end PlotSeriesItem

} // namespace gui_forms
