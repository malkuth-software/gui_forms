#include "../../../core/collections/array.hpp"
#include "demo_parts.hpp"
#include "gui_forms/controls/card.hpp"
#include "gui_forms/controls/choice_group.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/events/mouse_events/mouse_events.hpp"
#include "gui_forms/xml/types/xml_types.hpp"
#include "gui_forms/xml/xml_reader/xml_reader.hpp"
#include "stxlib/math.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/rounding.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The dashboard-pieces page: five DevExpress dashboard takes the survey
// rates "demo only", composed from stock parts with no new API.
// - Widget view: Cards in three layouts (table, rows, columns) picked by a
//   ChoiceGroup; activating a card maximizes it and again restores.
// - Treemap: a squarified treemap of a disk-usage fixture on a
//   DrawingSurface; the pointer names the block under it.
// - Bar gauge: concentric arcs drawn as polygons, one per TrackBar.
// - Card view: records shown as Cards, sorted and paged by the page.
// - HTML-template cards: the card view's layout comes from a small markup
//   template, read with read_xml and edited live; {field} names a record's
//   field. Only the elements title, line, note and badge are known, so a
//   template cannot reach past Labels.
namespace gui_forms::gallery::pages {
namespace {

constexpr double pi = 3.141592653589793;

// -- treemap ----------------------------------------------------------------
struct UsageEntry final {
    std::string_view folder{};
    std::string_view name{};
    double gigabytes{};
};

constexpr stx::Array<UsageEntry, 16> usage{{
    {"Photos", "2026", 18.2}, {"Photos", "2025", 14.6}, {"Photos", "Scans", 4.1},
    {"Video", "Holiday", 22.4}, {"Video", "Talks", 9.8},
    {"Projects", "Gallery", 6.3}, {"Projects", "Plan Paint", 4.9}, {"Projects", "STXlib", 2.2},
    {"Projects", "Notes", 0.9}, {"Music", "Albums", 11.5}, {"Music", "Podcasts", 3.4},
    {"System", "Caches", 7.7}, {"System", "Logs", 1.6}, {"Mail", "Archive", 5.2},
    {"Mail", "Inbox", 1.1}, {"Mail", "Attachments", 3.0},
}};

struct Folder final {
    std::string_view name;
    Color colour;
};

constexpr stx::Array<Folder, 6> folders{{
    {"Photos", Color::rgba(39, 116, 184)}, {"Video", Color::rgba(116, 82, 153)},
    {"Projects", Color::rgba(49, 139, 94)}, {"Music", Color::rgba(211, 121, 42)},
    {"System", Color::rgba(91, 107, 121)}, {"Mail", Color::rgba(180, 70, 90)},
}};

struct Tile final {
    double area{};
    Rect* destination{};
};

// Each trial extends the accepted prefix by one. Only its sum and extrema
// enter the aspect ratio, so neither the prefix nor the output is copied.
struct TileRow final {
    std::size_t count{};
    double sum{};
    double largest{};
    double smallest{};

    void extend(double value) {
        ++count;
        sum += value;
        largest = std::max(largest, value);
        smallest = smallest > 0.0 ? std::min(smallest, value) : value;
    }

    [[nodiscard]] double worst_ratio(double side) const {
        if (sum <= 0.0 || smallest <= 0.0) {
            return 1e300;
        }
        const double side_squared = side * side;
        const double sum_squared = sum * sum;
        return std::max(side_squared * largest / sum_squared, sum_squared / (side_squared * smallest));
    }
};

// Squarified treemap (Bruls, Huizing and van Wijk). The caller supplies
// descending areas and one distinct live destination per tile. A rejected
// tile becomes the first tile of the next row. Every row consumes at least
// one tile, and its count cannot exceed the remaining view.
void squarify(stx::View<const Tile> remaining, Rect free) {
    while (!remaining.empty()) {
        const double side = std::min(free.width, free.height);
        TileRow row{};
        for (const Tile& tile : remaining) {
            TileRow trial = row;
            trial.extend(tile.area);
            if (row.count != 0 && trial.worst_ratio(side) > row.worst_ratio(side)) {
                break;
            }
            row = trial;
        }
        const bool along_width = free.width >= free.height;
        const double thickness = side > 0.0 ? row.sum / side : 0.0;
        double cursor = along_width ? free.y : free.x;
        const std::optional<stx::View<const Tile>> accepted = remaining.take(row.count);
        for (const Tile& tile : *accepted) {
            const double length = thickness > 0.0 ? tile.area / thickness : 0.0;
            *tile.destination = along_width ? Rect{free.x, cursor, thickness, length}
                                            : Rect{cursor, free.y, length, thickness};
            cursor += length;
        }
        if (along_width) {
            free = Rect{free.x + thickness, free.y, std::max(0.0, free.width - thickness), free.height};
        } else {
            free = Rect{free.x, free.y + thickness, free.width, std::max(0.0, free.height - thickness)};
        }
    }
}

struct UsageBlock final {
    const UsageEntry* source{};
    Color colour{};
    Rect bounds{};
};

struct TreemapLayout final {
    stx::Array<UsageBlock, usage.size()> blocks{};
    stx::Array<Rect, folders.size()> outlines{};
    std::int32_t hot{-1};
};

// Stable insertion in a bounded run of at most sixteen tiles. Equal areas
// stay in source order. All scratch storage is inline.
template <std::size_t Count>
void sort_tiles(stx::Array<Tile, Count>& tiles) {
    stx::View<Tile>::Iterator first = tiles.begin();
    for (stx::View<Tile>::Iterator next = first + 1; next != tiles.end(); ++next) {
        const Tile value = *next;
        stx::View<Tile>::Iterator place = next;
        while (place != first && (*(place - 1)).area < value.area) {
            *place = *(place - 1);
            --place;
        }
        *place = value;
    }
}

[[nodiscard]] TreemapLayout layout_treemap(double aspect) {
    TreemapLayout layout{};
    stx::View<UsageBlock>::Iterator block = layout.blocks.begin();
    for (const UsageEntry& entry : usage.view()) {
        (*block).source = &entry;
        ++block;
    }
    stx::Array<Tile, folders.size()> totals{};
    stx::View<Tile>::Iterator total = totals.begin();
    stx::View<Rect>::Iterator outline = layout.outlines.begin();
    double whole = 0.0;
    for (const Folder& folder : folders.view()) {
        (*total).destination = &*outline;
        for (UsageBlock& item : layout.blocks.mutable_view()) {
            if ((*item.source).folder == folder.name) {
                (*total).area += (*item.source).gigabytes;
                item.colour = folder.colour;
            }
        }
        whole += (*total).area;
        ++total;
        ++outline;
    }
    sort_tiles(totals);
    const double scale = aspect / whole;
    for (Tile& tile : totals.mutable_view()) {
        tile.area *= scale;
    }
    squarify(totals.view(), Rect{0.0, 0.0, aspect, 1.0});

    outline = layout.outlines.begin();
    for (const Folder& folder : folders.view()) {
        const Rect bounds = *outline;
        ++outline;
        // Each input contributes at most once. Only the populated prefix
        // is consumed. Empty slots sort after all positive source weights.
        stx::Array<Tile, usage.size()> members{};
        stx::View<Tile>::Iterator member = members.begin();
        double amount = 0.0;
        for (UsageBlock& item : layout.blocks.mutable_view()) {
            if ((*item.source).folder == folder.name) {
                amount += (*item.source).gigabytes;
                *member = Tile{(*item.source).gigabytes, &item.bounds};
                ++member;
            }
        }
        sort_tiles(members);
        const double factor = amount > 0.0 ? bounds.width * bounds.height / amount : 0.0;
        for (Tile& tile : members.mutable_view()) {
            tile.area *= factor;
        }
        stx::View<const Tile> all = members.view();
        const std::size_t count = static_cast<std::size_t>(member - members.begin());
        const std::optional<stx::View<const Tile>> populated = all.take(count);
        squarify(*populated, bounds);
    }
    return layout;
}

[[nodiscard]] Rect scaled(Rect unit, Rect bounds, double aspect) {
    const double x_scale = bounds.width / aspect;
    const Rect result{bounds.x + unit.x * x_scale, bounds.y + unit.y * bounds.height, unit.width * x_scale,
                      unit.height * bounds.height};
    return result;
}

constexpr double treemap_aspect = 296.0 / 186.0;

class TreemapPaint final {
public:
    explicit TreemapPaint(std::shared_ptr<const TreemapLayout> layout) : layout_(std::move(layout)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const FontSpec font{FontRole::content, 9.0, 400, false};
        std::size_t entry = 0;
        for (const UsageBlock& item : (*layout_).blocks.view()) {
            const Rect block = scaled(item.bounds, bounds, treemap_aspect);
            const bool hot = static_cast<std::int32_t>(entry) == (*layout_).hot;
            const Color base = item.colour;
            const Color fill = hot ? Color::rgba(250, 196, 80)
                                   : Color::rgba(static_cast<std::uint8_t>(base.red + (255 - base.red) * (entry % 3U) / 6U),
                                                 static_cast<std::uint8_t>(base.green + (255 - base.green) * (entry % 3U) / 6U),
                                                 static_cast<std::uint8_t>(base.blue + (255 - base.blue) * (entry % 3U) / 6U));
            painter.fill_rect(block, fill);
            painter.stroke_rect(block, Color::rgba(255, 255, 255), 1.0);
            if (block.width > 44.0 && block.height > 16.0) {
                painter.save();
                painter.clip_rect(block);
                painter.draw_text_utf8({block.x + 4.0, block.y + 12.0}, (*item.source).name, font,
                                       hot ? Color::rgba(28, 39, 50) : Color::rgba(255, 255, 255));
                painter.restore();
            }
            ++entry;
        }
        for (const Rect& folder : (*layout_).outlines.view()) {
            painter.stroke_rect(scaled(folder, bounds, treemap_aspect), Color::rgba(28, 39, 50), 1.5);
        }
    }

private:
    std::shared_ptr<const TreemapLayout> layout_;
};

// -- bar gauge ----------------------------------------------------------------
struct GaugeRing final {
    std::string_view name;
    Color colour;
    double value;
};

struct GaugeState final {
    stx::Array<GaugeRing, 3> rings{{
        {"CPU", Color::rgba(39, 116, 184), 62.0},
        {"Memory", Color::rgba(49, 139, 94), 41.0},
        {"Disk", Color::rgba(211, 121, 42), 78.0},
    }};
};

// An arc band from `start` sweeping `sweep` radians, between two radii.
void fill_arc(Painter& painter, Point centre, double inner, double outer, double start, double sweep, Color colour) {
    if (sweep <= 0.0) {
        return;
    }
    constexpr std::size_t steps = 32U;
    stx::Array<Point, (steps + 1U) * 2U> outline{};
    stx::View<Point>::Iterator outside = outline.begin();
    stx::View<Point>::Iterator inside = outside + (steps + 1U);
    for (std::size_t step = 0; step <= steps; ++step) {
        const double angle = start + sweep * static_cast<double>(step) / steps;
        *outside = Point{centre.x + outer * stxlib::math::cos(angle), centre.y + outer * stxlib::math::sin(angle)};
        const double back = start + sweep - sweep * static_cast<double>(step) / steps;
        *inside = Point{centre.x + inner * stxlib::math::cos(back), centre.y + inner * stxlib::math::sin(back)};
        ++outside;
        ++inside;
    }
    painter.fill_polygon(outline, colour, PolygonFillRule::nonzero);
}

class GaugePaint final {
public:
    explicit GaugePaint(std::shared_ptr<const GaugeState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(damage);
        const Point centre{bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
        const double outer = std::min(bounds.width, bounds.height) * 0.5 - 4.0;
        const double band = outer * 0.2;
        // A 270-degree sweep from lower left, clockwise.
        const double start = pi * 0.75;
        const double full = pi * 1.5;
        std::size_t ring = 0;
        for (const GaugeRing& sample : (*state_).rings.view()) {
            const double ring_outer = outer - static_cast<double>(ring) * (band + 4.0);
            const double ring_inner = ring_outer - band;
            fill_arc(painter, centre, ring_inner, ring_outer, start, full, Color::rgba(226, 231, 237));
            const double amount = std::clamp(sample.value / 100.0, 0.0, 1.0);
            fill_arc(painter, centre, ring_inner, ring_outer, start, full * amount, sample.colour);
            ++ring;
        }
    }

private:
    std::shared_ptr<const GaugeState> state_;
};

// -- records (the card view) --------------------------------------------------
struct Person final {
    std::string_view name{};
    std::string_view role{};
    std::string_view city{};
    std::string_view since{};
    std::string_view status{};
};

constexpr std::array<Person, 12> people{{
    {"Ada Brennan", "Engineer", "Leeds", "2019", "Available"},
    {"Bao Tran", "Designer", "Porto", "2021", "In a meeting"},
    {"Carla Mendes", "Engineer", "Porto", "2017", "Away"},
    {"Dmitri Vass", "Support", "Tallinn", "2022", "Available"},
    {"Elin Strand", "Manager", "Ghent", "2015", "Busy"},
    {"Farid Haddad", "Engineer", "Ghent", "2020", "Available"},
    {"Greta Holm", "Analyst", "Tallinn", "2018", "On leave"},
    {"Hugo Laurent", "Designer", "Leeds", "2023", "Available"},
    {"Ines Duarte", "Support", "Porto", "2016", "Busy"},
    {"Jonas Berg", "Engineer", "Tallinn", "2024", "Away"},
    {"Kofi Mensah", "Manager", "Leeds", "2014", "Available"},
    {"Lena Fischer", "Analyst", "Ghent", "2021", "In a meeting"},
}};

[[nodiscard]] std::string person_field(const Person& person, std::string_view field) {
    if (field == "name") {
        return std::string(person.name);
    }
    if (field == "role") {
        return std::string(person.role);
    }
    if (field == "city") {
        return std::string(person.city);
    }
    if (field == "since") {
        return std::string(person.since);
    }
    if (field == "status") {
        return std::string(person.status);
    }
    return "{" + std::string(field) + "}";
}

// `text` with each {field} replaced by the person's field; an unknown
// field stays as written, so a typo shows on the card.
[[nodiscard]] std::string fill_template(std::string_view text, const Person& person) {
    std::string result{};
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t open = text.find('{', at);
        if (open == std::string_view::npos) {
            break;
        }
        const std::size_t close = text.find('}', open + 1U);
        if (close == std::string_view::npos) {
            break;
        }
        result += text.substr(at, open - at);
        result += person_field(person, text.substr(open + 1U, close - open - 1U));
        at = close + 1U;
    }
    result += text.substr(at);
    return result;
}

struct PersonOrder final {
    bool by_city{};

    bool operator()(std::size_t left, std::size_t right) const {
        if (by_city && people[left].city != people[right].city) {
            return people[left].city < people[right].city;
        }
        return people[left].name < people[right].name;
    }
};

constexpr std::string_view default_template =
    "<card>\n"
    "  <title>{name}</title>\n"
    "  <line>{role}</line>\n"
    "  <note>{city} since {since}</note>\n"
    "  <badge>{status}</badge>\n"
    "</card>";

// One element of a parsed template: what it shows and how.
enum class TemplatePart : std::uint8_t { title, line, note, badge };

struct TemplateLine final {
    TemplatePart part{TemplatePart::line};
    std::string text{};
};

constexpr std::size_t cards_per_page = 6U;
constexpr double card_width = 184.0;
constexpr double card_height = 92.0;

class DashboardPiecesPage final : public gui_forms::Component {
public:
    explicit DashboardPiecesPage(const std::shared_ptr<Surface>& body) : body_(body) {}

    void build() {
        Surface& body = *body_;
        add_page_heading(body, "dashboard", "DASHBOARD PIECES",
                         "A widget view, a treemap, a bar gauge and a card view whose cards come from an editable "
                         "markup template, all composed from stock parts.");
        build_widgets(body);
        build_treemap(body);
        build_gauge(body);
        build_card_view(body);
        build_template(body);
        status_ = label("gallery.dashboard.status", "Point at the treemap or activate a widget.", 11.0, 400, "muted");
        body.add_at(status_, {24.0, 640.0, 940.0, 22.0});
        static_cast<void>(apply_template());
        show_cards();
    }

    void connect() {
        on((*widget_layout_).changed(), *this, &DashboardPiecesPage::on_widget_layout);
        std::size_t widget = 0;
        for (const std::shared_ptr<Card>& card : widgets_.view()) {
            on((*card).activated(), *this, &DashboardPiecesPage::on_widget_activated, widget);
            ++widget;
        }
        on((*treemap_).mouse_move(), *this, &DashboardPiecesPage::on_treemap_move);
        on((*treemap_).mouse_leave(), *this, &DashboardPiecesPage::on_treemap_leave);
        std::size_t ring = 0;
        for (const RingControls& controls : ring_controls_.view()) {
            on((*controls.track).value_changed(), *this, &DashboardPiecesPage::on_gauge_value, ring);
            ++ring;
        }
        on((*card_sort_).changed(), *this, &DashboardPiecesPage::on_card_sort);
        on((*card_previous_).clicked(), *this, &DashboardPiecesPage::on_card_previous);
        on((*card_next_).clicked(), *this, &DashboardPiecesPage::on_card_next);
        on((*template_apply_).clicked(), *this, &DashboardPiecesPage::on_template_apply);
        on((*template_reset_).clicked(), *this, &DashboardPiecesPage::on_template_reset);
    }

private:
    // -- widget view ----------------------------------------------------------
    void build_widgets(Surface& body) {
        widget_group_ = group("gallery.dashboard.widgets", "Widget view", {320.0, 260.0});
        body.add_at(widget_group_, {24.0, 92.0, 320.0, 260.0});
        widget_layout_ = make_control<ChoiceGroup>(StableId("gallery.dashboard.widgets.layout"));
        (*widget_layout_).accessible_name = "Widget layout";
        (*widget_layout_).set_items({ChoiceItem{0, "Table"}, ChoiceItem{1, "Rows"}, ChoiceItem{2, "Columns"}});
        (*widget_layout_).selected_index = 0;
        (*widget_group_).add_at(widget_layout_, {12.0, 28.0, 296.0, 26.0});
        struct WidgetText final {
            std::string_view title;
            std::string_view value;
        };
        constexpr stx::Array<WidgetText, 4> captions{{
            {"Revenue", "€48.2k"}, {"Orders", "1,284"}, {"Visitors", "19,450"}, {"Conversion", "3.4%"},
        }};
        static_assert(captions.size() == decltype(widgets_)::size());
        std::size_t widget = 0;
        stx::View<std::shared_ptr<Card>>::Iterator slot = widgets_.begin();
        for (const WidgetText& caption : captions.view()) {
            const std::string id = "gallery.dashboard.widgets.card." + std::to_string(widget);
            std::shared_ptr<Card> card = make_control<Card>(StableId(id));
            (*card).interactive = true;
            (*card).accessible_name = std::string(caption.title);
            std::shared_ptr<Label> title = label(id + ".title", std::string(caption.title), 10.0, 600, "muted");
            (*title).set_requested_bounds({8.0, 6.0, 120.0, 16.0});
            (*card).add_child(title);
            std::shared_ptr<Label> value = label(id + ".value", std::string(caption.value), 18.0, 700, "ink");
            (*value).set_requested_bounds({8.0, 24.0, 130.0, 28.0});
            (*card).add_child(value);
            (*widget_group_).add_at(card, {0.0, 0.0, 1.0, 1.0});
            *slot = card;
            ++slot;
            ++widget;
        }
        place_widgets();
    }

    // Lays the cards out for the chosen layout, or one card over the whole
    // area while it is maximized.
    void place_widgets() {
        const Rect area{12.0, 62.0, 296.0, 186.0};
        const std::int32_t layout = (*widget_layout_).selected_index.read();
        std::size_t next_widget = 0;
        for (const std::shared_ptr<Card>& item : widgets_.view()) {
            const std::size_t widget = next_widget;
            ++next_widget;
            Card& card = *item;
            if (maximized_ >= 0) {
                const bool shown = static_cast<std::int32_t>(widget) == maximized_;
                card.visible = shown;
                if (shown) {
                    (*widget_group_).set_design_bounds(card, area);
                }
                continue;
            }
            card.visible = true;
            const double index = static_cast<double>(widget);
            Rect slot{};
            if (layout == 1) {
                slot = Rect{area.x, area.y + index * (area.height / 4.0), area.width, area.height / 4.0 - 6.0};
            } else if (layout == 2) {
                slot = Rect{area.x + index * (area.width / 4.0), area.y, area.width / 4.0 - 6.0, area.height};
            } else {
                const double column = static_cast<double>(widget % 2U);
                const double row = static_cast<double>(widget / 2U);
                slot = Rect{area.x + column * (area.width / 2.0), area.y + row * (area.height / 2.0),
                            area.width / 2.0 - 6.0, area.height / 2.0 - 6.0};
            }
            (*widget_group_).set_design_bounds(card, slot);
        }
    }

    void on_widget_layout(std::int32_t index) {
        static_cast<void>(index);
        maximized_ = -1;
        place_widgets();
    }

    void on_widget_activated(std::size_t widget) {
        if (widget >= widgets_.size()) {
            return;
        }
        const std::shared_ptr<Card>& selected = *(widgets_.begin() + static_cast<std::ptrdiff_t>(widget));
        maximized_ = maximized_ == static_cast<std::int32_t>(widget) ? -1 : static_cast<std::int32_t>(widget);
        place_widgets();
        report(maximized_ >= 0 ? (*selected).accessible_name.read() + " maximized; activate again to restore"
                               : std::string("Widgets restored"));
    }

    // -- treemap --------------------------------------------------------------
    void build_treemap(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.dashboard.treemap", "Treemap", {320.0, 260.0});
        body.add_at(box, {356.0, 92.0, 320.0, 260.0});
        treemap_layout_ = gui_forms::detail::make_library_shared<TreemapLayout>(layout_treemap(treemap_aspect));
        treemap_ = make_control<DrawingSurface>(StableId("gallery.dashboard.treemap.view"));
        (*treemap_).accessible_name = "Disk usage treemap";
        (*treemap_).hit_test_visible = true;
        (*treemap_).set_paint_callback(TreemapPaint(treemap_layout_));
        (*box).add_at(treemap_, {12.0, 30.0, 296.0, 186.0});
        treemap_label_ = label("gallery.dashboard.treemap.value", "Point at a block", 11.0, 400, "ink");
        (*box).add_at(treemap_label_, {12.0, 224.0, 296.0, 22.0});
    }

    void on_treemap_move(const MouseEventArgs& arguments) {
        const Rect client = (*treemap_).client_rectangle();
        const Rect bounds{0.0, 0.0, client.width, client.height};
        std::int32_t hot = -1;
        std::int32_t index = 0;
        const UsageEntry* selected = nullptr;
        for (const UsageBlock& item : (*treemap_layout_).blocks.view()) {
            const Rect block = scaled(item.bounds, bounds, treemap_aspect);
            const bool inside = arguments.location.x >= block.x && arguments.location.x < block.x + block.width &&
                                arguments.location.y >= block.y && arguments.location.y < block.y + block.height;
            if (inside) {
                hot = index;
                selected = item.source;
            }
            ++index;
        }
        if (hot == (*treemap_layout_).hot) {
            return;
        }
        (*treemap_layout_).hot = hot;
        (*treemap_).invalidate(Dirty::paint);
        if (selected == nullptr) {
            return;
        }
        const UsageEntry& entry = *selected;
        const std::int64_t tenths = stxlib::round_to_i64_saturated(entry.gigabytes * 10.0);
        (*treemap_label_).text = std::string(entry.folder) + " / " + std::string(entry.name) + "   " +
                                 std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " GB";
    }

    void on_treemap_leave() {
        (*treemap_layout_).hot = -1;
        (*treemap_).invalidate(Dirty::paint);
    }

    // -- bar gauge ------------------------------------------------------------
    void build_gauge(Surface& body) {
        const std::shared_ptr<LayoutGroup> box = group("gallery.dashboard.gauge", "Bar gauge", {288.0, 260.0});
        body.add_at(box, {688.0, 92.0, 288.0, 260.0});
        gauge_state_ = gui_forms::detail::make_library_shared<GaugeState>();
        gauge_ = make_control<DrawingSurface>(StableId("gallery.dashboard.gauge.view"));
        // Three rings in one drawing: a figure whose name reads every
        // ring; each ring's value is its track bar's (a meter publishes one
        // value with its bounds, which the drawing has not).
        (*gauge_).semantic_role = SemanticRole::figure;
        (*gauge_).set_paint_callback(GaugePaint(gauge_state_));
        (*box).add_at(gauge_, {12.0, 30.0, 130.0, 130.0});
        stx::View<RingControls>::Iterator control = ring_controls_.begin();
        for (const GaugeRing& sample : (*gauge_state_).rings.view()) {
            const std::string id = "gallery.dashboard.gauge." + ascii_lower(sample.name);
            const double top = 30.0 + 72.0 * static_cast<double>(control - ring_controls_.begin());
            (*control).caption = label(id + ".label", "", 10.0, 600, "ink");
            (*box).add_at((*control).caption, {150.0, top, 126.0, 18.0});
            std::shared_ptr<TrackBar> track = make_control<TrackBar>(StableId(id));
            (*track).accessible_name = std::string(sample.name);
            (*track).set_range(0.0, 100.0);
            (*track).value = sample.value;
            (*track).show_ticks = false;
            (*box).add_at(track, {150.0, top + 20.0, 126.0, 26.0});
            (*control).track = track;
            ++control;
        }
        show_gauge();
    }

    void on_gauge_value(std::size_t ring, double value) {
        if (ring >= (*gauge_state_).rings.size()) {
            return;
        }
        GaugeRing& sample = *((*gauge_state_).rings.begin() + static_cast<std::ptrdiff_t>(ring));
        sample.value = value;
        show_gauge();
    }

    void show_gauge() {
        std::string name = "Bar gauge:";
        stx::View<RingControls>::Iterator control = ring_controls_.begin();
        for (const GaugeRing& sample : (*gauge_state_).rings.view()) {
            const std::int64_t whole_percent = stxlib::round_to_i64_saturated(sample.value);
            const std::string percent = std::to_string(whole_percent);
            (*(*control).caption).text = std::string(sample.name) + "  " + percent + "%";
            name += " " + std::string(sample.name) + " " + percent + "%";
            ++control;
        }
        (*gauge_).accessible_name = name;
        (*gauge_).invalidate(Dirty::paint);
    }

    // -- card view ------------------------------------------------------------
    void build_card_view(Surface& body) {
        cards_group_ = group("gallery.dashboard.cards", "Card view", {600.0, 260.0});
        body.add_at(cards_group_, {24.0, 368.0, 600.0, 260.0});
        card_sort_ = make_control<ChoiceGroup>(StableId("gallery.dashboard.cards.sort"));
        (*card_sort_).accessible_name = "Sort cards by";
        (*card_sort_).set_items({ChoiceItem{0, "By name"}, ChoiceItem{1, "By city"}});
        (*card_sort_).selected_index = 0;
        (*cards_group_).add_at(card_sort_, {12.0, 28.0, 200.0, 26.0});
        card_previous_ = make_control<Button>(StableId("gallery.dashboard.cards.previous"), "Previous");
        (*cards_group_).add_at(card_previous_, {372.0, 28.0, 100.0, 26.0});
        card_next_ = make_control<Button>(StableId("gallery.dashboard.cards.next"), "Next");
        (*cards_group_).add_at(card_next_, {480.0, 28.0, 100.0, 26.0});
        card_page_label_ = label("gallery.dashboard.cards.page", "", 10.0, 400, "muted");
        (*cards_group_).add_at(card_page_label_, {224.0, 30.0, 140.0, 22.0});
        for (std::size_t person = 0; person < people.size(); ++person) {
            card_order_.push_back(person);
        }
    }

    void on_card_sort(std::int32_t index) {
        const PersonOrder order{index == 1};
        std::stable_sort(card_order_.begin(), card_order_.end(), order);
        card_page_ = 0U;
        show_cards();
    }

    void on_card_previous() {
        if (card_page_ == 0U) {
            return;
        }
        --card_page_;
        show_cards();
    }

    void on_card_next() {
        if ((card_page_ + 1U) * cards_per_page >= people.size()) {
            return;
        }
        ++card_page_;
        show_cards();
    }

    // Rebuilds the shown page's cards from the template.
    void show_cards() {
        for (const std::shared_ptr<Card>& card : shown_cards_) {
            static_cast<void>((*cards_group_).remove_child((*card).runtime_id()));
        }
        shown_cards_.clear();
        const std::size_t first = card_page_ * cards_per_page;
        for (std::size_t slot = 0; slot < cards_per_page && first + slot < card_order_.size(); ++slot) {
            const Person& person = people[card_order_[first + slot]];
            std::shared_ptr<Card> card = make_card(person, first + slot);
            const double column = static_cast<double>(slot % 3U);
            const double row = static_cast<double>(slot / 3U);
            (*cards_group_).add_at(card, {12.0 + column * (card_width + 8.0), 62.0 + row * (card_height + 8.0),
                                          card_width, card_height});
            shown_cards_.push_back(card);
        }
        const std::size_t pages = (people.size() + cards_per_page - 1U) / cards_per_page;
        (*card_page_label_).text = "Page " + std::to_string(card_page_ + 1U) + " of " + std::to_string(pages);
        (*card_previous_).enabled = card_page_ > 0U;
        (*card_next_).enabled = card_page_ + 1U < pages;
    }

    [[nodiscard]] std::shared_ptr<Card> make_card(const Person& person, std::size_t index) const {
        const std::string id = "gallery.dashboard.cards.card." + std::to_string(index);
        std::shared_ptr<Card> card = make_control<Card>(StableId(id));
        (*card).accessible_name = std::string(person.name);
        double top = 6.0;
        std::size_t line = 0;
        for (const TemplateLine& part : template_lines_) {
            const std::string text = fill_template(part.text, person);
            const std::string line_id = id + "." + std::to_string(line);
            ++line;
            std::shared_ptr<Label> shown;
            double height = 16.0;
            if (part.part == TemplatePart::title) {
                shown = label(line_id, text, 12.0, 700, "heading");
                height = 18.0;
            } else if (part.part == TemplatePart::note) {
                shown = label(line_id, text, 9.0, 400, "muted");
            } else if (part.part == TemplatePart::badge) {
                shown = label(line_id, "● " + text, 9.0, 600, "ink");
            } else {
                shown = label(line_id, text, 10.0, 400, "ink");
            }
            (*shown).set_requested_bounds({8.0, top, card_width - 16.0, height});
            (*card).add_child(shown);
            top += height + 2.0;
        }
        return card;
    }

    // -- template -------------------------------------------------------------
    void build_template(Surface& body) {
        const std::shared_ptr<LayoutGroup> box =
            group("gallery.dashboard.template", "HTML-template cards", {336.0, 260.0});
        body.add_at(box, {640.0, 368.0, 336.0, 260.0});
        template_editor_ = make_control<TextBox>(StableId("gallery.dashboard.template.markup"));
        (*template_editor_).accessible_name = "Card template";
        (*template_editor_).multiline = true;
        (*template_editor_).accepts_enter = true;
        (*template_editor_).text = std::string(default_template);
        (*box).add_at(template_editor_, {12.0, 28.0, 312.0, 150.0});
        template_apply_ = make_control<Button>(StableId("gallery.dashboard.template.apply"), "Apply template");
        (*box).add_at(template_apply_, {12.0, 184.0, 150.0, 26.0});
        template_reset_ = make_control<Button>(StableId("gallery.dashboard.template.reset"), "Reset");
        (*box).add_at(template_reset_, {174.0, 184.0, 150.0, 26.0});
        template_status_ = wrapped_label("gallery.dashboard.template.status",
                                 "Elements: title, line, note, badge; {name} {role} {city} {since} {status}.", 9.0,
                                 400, "muted");
        (*box).add_at(template_status_, {12.0, 214.0, 312.0, 34.0});
    }

    void on_template_apply() {
        if (!apply_template()) {
            return;
        }
        show_cards();
        report("Template applied to the card view");
    }

    void on_template_reset() {
        (*template_editor_).text = std::string(default_template);
        on_template_apply();
    }

    // Reads the editor's template into template_lines_; false, keeping the
    // last good template, with the reason in the template status.
    bool apply_template() {
        const XmlReadResult read = read_xml((*template_editor_).text.read());
        if (!read) {
            (*template_status_).text = "Not applied: " + std::string(xml_error_name(read.error)) + " at line " +
                                       std::to_string(read.position.line) + ", column " +
                                       std::to_string(read.position.column);
            return false;
        }
        if (read.root.name != "card") {
            (*template_status_).text = "Not applied: the root must be <card>, not <" + read.root.name + ">";
            return false;
        }
        std::vector<TemplateLine> lines{};
        for (const XmlElement& child : read.root.children) {
            TemplateLine line{};
            if (child.name == "title") {
                line.part = TemplatePart::title;
            } else if (child.name == "line") {
                line.part = TemplatePart::line;
            } else if (child.name == "note") {
                line.part = TemplatePart::note;
            } else if (child.name == "badge") {
                line.part = TemplatePart::badge;
            } else {
                (*template_status_).text = "Not applied: unknown element <" + child.name + ">";
                return false;
            }
            line.text = child.text;
            lines.push_back(std::move(line));
        }
        if (lines.empty() || lines.size() > 5U) {
            (*template_status_).text = "Not applied: a card holds one to five elements";
            return false;
        }
        template_lines_ = std::move(lines);
        (*template_status_).text = "Applied: " + std::to_string(template_lines_.size()) + " elements per card.";
        return true;
    }

    void report(std::string text) { (*status_).text = std::move(text); }

    std::shared_ptr<Surface> body_;
    std::shared_ptr<Label> status_;

    std::shared_ptr<LayoutGroup> widget_group_;
    std::shared_ptr<ChoiceGroup> widget_layout_;
    stx::Array<std::shared_ptr<Card>, 4> widgets_{};
    std::int32_t maximized_{-1};

    std::shared_ptr<TreemapLayout> treemap_layout_;
    std::shared_ptr<DrawingSurface> treemap_;
    std::shared_ptr<Label> treemap_label_;

    std::shared_ptr<GaugeState> gauge_state_;
    std::shared_ptr<DrawingSurface> gauge_;

    struct RingControls final {
        std::shared_ptr<TrackBar> track;
        std::shared_ptr<Label> caption;
    };
    stx::Array<RingControls, decltype(GaugeState::rings)::size()> ring_controls_{};

    std::shared_ptr<LayoutGroup> cards_group_;
    std::shared_ptr<ChoiceGroup> card_sort_;
    std::shared_ptr<Button> card_previous_;
    std::shared_ptr<Button> card_next_;
    std::shared_ptr<Label> card_page_label_;
    std::vector<std::size_t> card_order_{};
    std::size_t card_page_{};
    std::vector<std::shared_ptr<Card>> shown_cards_{};

    std::shared_ptr<TextBox> template_editor_;
    std::shared_ptr<Button> template_apply_;
    std::shared_ptr<Button> template_reset_;
    std::shared_ptr<Label> template_status_;
    std::vector<TemplateLine> template_lines_{};
};

} // namespace

void add_dashboard_pieces(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const std::shared_ptr<DashboardPiecesPage> owner = gui_forms::detail::make_library_shared<DashboardPiecesPage>(page);
    (*owner).build();
    (*context).components.add(owner);
    (*owner).connect();
}

} // namespace gui_forms::gallery::pages
