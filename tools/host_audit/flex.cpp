// Compile the reader here to compare its private lookup against the original
// linear search on exactly the same vocabulary and tokenizer.
#include "../../src/core/layout/style_reader/layout_style_reader.cpp"
#include "gui_forms/container_controls.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {
using namespace gui_forms;
using namespace gui_forms::layout_style;

void check(bool good, const char* message) {
    if (!good) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::abort();
    }
}

bool sequential(std::string_view written, PropertyId& property) noexcept {
    for (const gui_forms::layout_style::PropertyEntry& entry : admitted_properties) {
        if (!equals_ascii_folded(written, entry.name)) {
            continue;
        }
        property = entry.id;
        return true;
    }
    return false;
}

void compare(std::string_view name) {
    PropertyId expected{};
    PropertyId actual{};
    const bool linear = sequential(name, expected);
    check(find_property(name, actual) == linear && actual == expected, "name lookup");
}

void names() {
    compare("");
    compare("x");
    compare("JJ");
    for (const gui_forms::layout_style::PropertyEntry& entry : admitted_properties) {
        compare(entry.name);
        std::string upper(entry.name);
        for (char& c : upper) {
            if (c >= 'a' && c <= 'z') { c -= 32; }
        }
        compare(upper);
        for (std::size_t i = 0; i < upper.size(); ++i) {
            const char keep = upper[i];
            upper[i] = '?';
            compare(upper);
            upper[i] = keep;
        }
    }
    for (const std::string_view entry : left_out_properties) {
        compare(entry);
    }
}

template<bool indexed>
void measure() {
    using Clock = std::chrono::steady_clock;
    constexpr unsigned rounds = 20000U;
    std::size_t sum = 0U;
    const Clock::time_point begin = Clock::now();
    for (unsigned i = 0; i < rounds; ++i) {
        for (const gui_forms::layout_style::PropertyEntry& entry : admitted_properties) {
            PropertyId property{};
            const bool found = indexed ? find_property(entry.name, property) : sequential(entry.name, property);
            sum += found ? static_cast<std::size_t>(property) : 0U;
        }
    }
    const double ns = std::chrono::duration<double, std::nano>(Clock::now() - begin).count();
    std::printf("lookup indexed=%d ns/name=%.2f sum=%zu\n", indexed, ns / (rounds * admitted_property_count), sum);
}

void reader() {
    LayoutStyleReader parser{};
    const LayoutStyle base{};
    LayoutStyle style{};
    theme_language::ThemeDiagnosticList diagnostics{};
    const theme_language::ThemeSource source{"inline", "PLACE-CONTENT: space-around center; gap: 4px 5px"};
    check(parser.read_inline_style(source, style, diagnostics) == StyleReadOutcome::applied &&
          diagnostics.records().empty(), "read");
    check(style.alignment.align_content == LayoutAlignment::space_around &&
          style.alignment.justify_content == LayoutAlignment::center, "alignment values");
    const std::string text = describe_layout_style(style, base);
    LayoutStyle again{};
    check(parser.read_inline_style({"roundtrip", text}, again, diagnostics) == StyleReadOutcome::applied &&
          again == style, "round trip");
    LayoutStyle balanced{};
    check(parser.read_inline_style({"balance", "flex-direction:column;flex-wrap:balance wrap-reverse"},
          balanced, diagnostics) == StyleReadOutcome::applied &&
          balanced.flex.direction == FlexDirection::column && balanced.flex.wrap == FlexWrap::balance_reverse,
          "wrap longhand");
    const std::string saved = describe_layout_style(balanced, base);
    LayoutStyle reopened{};
    check(parser.read_inline_style({"balance", saved}, reopened, diagnostics) == StyleReadOutcome::applied &&
          reopened == balanced, "balanced round trip");
    for (const char* bad : {"flex-wrap: balance nowrap", "flex-wrap: balance balance", "place-content: space-between baseline",
                            "row-gap: var(--row-gap)", "column-gap: var(--foo)"}) {
        check(parser.read_inline_style({"rejected", bad}, again, diagnostics) == StyleReadOutcome::refused &&
              again == style, "atomic rejection");
    }
    // The retired rule spellings name the seam that replaces them (decision
    // 7); a form's style refuses on the diagnostic.
    for (const char* retired : {"row-rule: 2px solid", "COLUMN-RULE: 1px solid currentColor"}) {
        theme_language::ThemeDiagnosticList named{};
        LayoutStyle kept{};
        static_cast<void>(parser.read_inline_style({"retired", retired}, kept, named));
        check(named.records().size() == 1U &&
              named.records().front().code == theme_language::DiagnosticCode::property_not_admitted &&
              named.records().front().detail.find("<seam gaps=") != std::string::npos,
              "retired rule names its seam");
    }
    check(parser.read_inline_style({"reset", "place-content:center"}, again, diagnostics) ==
          StyleReadOutcome::applied &&
          again.alignment.align_content == LayoutAlignment::center &&
          again.alignment.justify_content == LayoutAlignment::center, "reset");
}

class Lines final : public Painter {
public:
    void save() override {}
    void restore() override {}
    void translate(Point) override {}
    void clip_rect(Rect) override {}
    void fill_rect(Rect rect, Color ink) override {
        if (ink == colour) {
            rules.push_back(rect);
        }
    }
    void stroke_rect(Rect, Color, double) override {}
    void draw_line(Point, Point, Color, double) override {}
    void draw_text_utf8(Point, std::string_view, FontSpec, Color) override {}
    void draw_image(ImageId, Rect, double) override {}
    const Color colour{Color::rgba(17, 19, 23)};
    std::vector<Rect> rules{};
};

struct Reports final {
    bool refused_property{};
    void observe(const ThemeCompileResult& result) {
        for (const ThemeCompileDiagnostic& diagnostic : result.diagnostics()) {
            if (diagnostic.code == "W107") { refused_property = true; }
        }
    }
};

// A theme sets no lengths: the gaps are the form's, and a rem gap follows
// the root font size.
void grid_bridge() {
    const std::shared_ptr<GridPanel> grid = make_control<GridPanel>(StableId("board"));
    const std::shared_ptr<Panel> first = make_control<Panel>(StableId("first"));
    const std::shared_ptr<Panel> second = make_control<Panel>(StableId("second"));
    (*first).margin = Insets{};
    (*second).margin = Insets{};
    (*grid).add_child(first);
    (*grid).add_child(second);
    (*grid).set_property_value("style", BindingValue{std::string{
        "grid-template-columns: 20px; grid-template-rows: 10px 10px; row-gap: 0.5rem; place-content: start"}});
    Window window(grid, Size{100, 48}, std::make_shared<ApplicationResources>());
    window.perform_layout();
    const double rem = (*grid).layout_font().size;
    check((*second).arranged_bounds().y == 10.0 + rem * 0.5, "rem grid rows");
    (*grid).row_gap = LengthPercentage{LogicalLength{2}, 0.0};
    window.perform_layout();
    check((*second).arranged_bounds().y == 12, "grid override");
}

void theme_bridge() {
    const std::shared_ptr<FlexPanel> panel = make_control<FlexPanel>(StableId("bound"));
    check((*panel).add_class("toolbar"), "class");
    for (unsigned i = 0; i < 2U; ++i) {
        const std::shared_ptr<Panel> child = make_control<Panel>(StableId("bound." + std::to_string(i)));
        (*child).set_bounds({0, 0, 20, 20});
        (*child).margin = Insets{};
        (*panel).add_child(child);
    }
    (*panel).set_property_value("style", BindingValue{std::string{"column-gap:7px;row-gap:4px"}});
    Window window(panel, Size{100, 48}, std::make_shared<ApplicationResources>());
    Reports report{};
    SubscriptionToken listener = (*panel).theme_sheet_compiled().subscribe(
        Delegate<const ThemeCompileResult&>::bind<Reports, &Reports::observe>(report));
    check((*panel).set_theme_sheet("flex-panel.toolbar { --column-gap: 21px }"), "gap sheet");
    window.perform_layout();
    check((*panel).layout_snapshot().items()[1].bounds.x == 27, "theme sets no gap");
    check(report.refused_property, "theme gap refused with W107");
    (*panel).set_property_value("style", BindingValue{std::string{"column-gap:8px"}});
    GeometryDeclaration seam{};
    seam.kind = GeometryKind::seam;
    seam.name = "columns";
    seam.placement = GeometryPlacement::gaps;
    seam.gaps = GeometryGaps::columns;
    seam.width = LengthPercentage{LogicalLength{2}};
    check((*panel).define_geometry(seam) == GeometryOutcome::applied, "column seam");
    const Control::Ptr second = (*panel).child_at(1U);
    (*panel).set_child_property_value(*second, "item_style", BindingValue{std::string{"margin-left:auto"}});
    check((*panel).set_theme_sheet(".toolbar { color: #111317 }"), "toolbar sheet");
    window.perform_layout();
    Control& painted = *panel;
    Lines lines{};
    painted.on_paint(lines, Rect{0, 0, 100, 48});
    check(lines.rules.size() == 1 && lines.rules.front().x == 23, "auto margin outside gutter");
    (*second).visible = false;
    window.perform_layout();
    lines.rules.clear();
    painted.on_paint(lines, Rect{0, 0, 100, 48});
    check(lines.rules.empty(), "hidden item retained no rule");
}

// Exhaust all contiguous partitions of a small line. Ranking is independent
// of the production solver: fewest lines, then least squared slack, then
// the longest earliest line. Oversized singletons are legal.
void balance_oracle() {
    FlexLayoutWorkspace workspace{};
    FlexContainerInput c{};
    c.wrap = FlexWrap::balance;
    std::array<FlexItemInput, 8> values{};
    std::uint32_t seed = 19;
    for (unsigned sample = 0; sample < 5000; ++sample) {
        const unsigned n = 1 + sample % 8;
        c.width = {static_cast<double>(1 + (sample / 8) % 24), true};
        c.column_gap = static_cast<double>((sample / 23) % 4);
        for (unsigned i = 0; i < n; ++i) {
            seed = seed * 1664525U + 1013904223U;
            values[i].flex_base_size = static_cast<double>((seed >> 16) % 16);
        }
        unsigned best = n + 1;
        double cost = 0;
        unsigned winner = 0;
        for (unsigned mask = 0; mask < (1U << (n - 1)); ++mask) {
            double width = 0, penalty = 0;
            unsigned count = 0, first = 0;
            bool valid = true;
            for (unsigned i = 0; i < n; ++i) {
                width += values[i].flex_base_size + (i == first ? 0.0 : c.column_gap);
                if (i != first && width > c.width.extent) { valid = false; break; }
                if (i + 1 < n && (mask & (1U << (n - 2 - i))) == 0) { continue; }
                if (i + 1 < n && values[i + 1].flex_base_size == 0 && width + c.column_gap <= c.width.extent) {
                    valid = false;
                    break;
                }
                ++count;
                const double slack = c.width.extent - width;
                penalty += slack * slack;
                first = i + 1;
                width = 0;
            }
            if (valid && (count < best || (count == best && penalty < cost))) {
                best = count;
                cost = penalty;
                winner = mask;
            }
        }
        check(resolve_flex_main_sizes(c, std::span<const FlexItemInput>(values.data(), n), workspace) ==
              FlexSolveOutcome::solved, "balance solve");
        unsigned actual = 0;
        for (const FlexLine& line : workspace.lines()) {
            if (line.first) { actual |= 1U << (n - 1 - line.first); }
        }
        if (actual != winner) {
            std::fprintf(stderr, "balance sample %u admitted %u expected %u\n", sample,actual,winner);
            std::abort();
        }
    }
    c.width = {3, true};
    c.column_gap = 0;
    std::vector<FlexItemInput> large(maximum_flex_items);
    for (FlexItemInput& item : large) { item.flex_base_size = 1; }
    for (const unsigned width : {1U, 3U, 32767U, 65535U}) {
        c.width.extent = width;
        check(resolve_flex_main_sizes(c, large, workspace) == FlexSolveOutcome::solved, "maximum solve");
        const std::size_t rows = (large.size() + width - 1) / width;
        check(workspace.lines().size() == rows, "minimum row count");
        for (const FlexLine& line : workspace.lines()) {
            check(line.count == large.size() / rows || line.count == (large.size() + rows - 1) / rows,
                  "large balanced widths");
        }
    }
    std::puts("5000 optimal line partitions and maximum workspace passed");
}

void exercise(bool column, bool reversed, bool wrapped_back, bool rtl, bool balanced) {
    const std::shared_ptr<FlexPanel> panel = make_control<FlexPanel>(StableId("check"));
    const std::string direction = column ? "column" : "row";
    const std::string flow = direction + (reversed ? "-reverse" : "") + (wrapped_back ? " wrap-reverse" : " wrap") +
                             (balanced ? " balance" : "");
    const std::string css = "flex-flow:" + flow + ";place-content:start;gap:8px";
    Lines painter{};
    check((*panel).add_class("divider"), "class");
    (*panel).layout_direction = rtl ? LayoutDirection::right_to_left : LayoutDirection::left_to_right;
    (*panel).set_property_value("style", BindingValue{css});
    for (unsigned i = 0; i < 3U; ++i) {
        const std::shared_ptr<Panel> child = make_control<Panel>(StableId("item." + std::to_string(i)));
        (*child).set_bounds({0, 0, 20, 20});
        (*child).margin = Insets{};
        (*panel).add_child(child);
    }
    const Rect viewport{0, 0, 48, 48};
    Window window(panel, Size{48, 48}, std::make_shared<ApplicationResources>());
    check((*panel).set_theme_sheet(".divider { color: #111317 }"), "theme sheet");
    window.perform_layout();
    check((*panel).layout_snapshot().lines().size() == 2, "wrapped");
    const Rect saved = (*panel).layout_snapshot().items()[0].bounds;
    Control& as_control = *panel;
    as_control.on_paint(painter, viewport);
    check(painter.rules.empty(), "default paint");
    // A seam between rows 2 wide and one between columns 4 wide, in the
    // order the gaps are found: between lines first, then between items.
    GeometryDeclaration rows{};
    rows.kind = GeometryKind::seam;
    rows.name = "rows";
    rows.placement = GeometryPlacement::gaps;
    rows.gaps = GeometryGaps::rows;
    rows.width = LengthPercentage{LogicalLength{2}};
    GeometryDeclaration columns = rows;
    columns.name = "columns";
    columns.gaps = GeometryGaps::columns;
    columns.width = LengthPercentage{LogicalLength{4}};
    check((*panel).define_geometry(column ? columns : rows) == GeometryOutcome::applied &&
          (*panel).define_geometry(column ? rows : columns) == GeometryOutcome::applied, "gap seams");
    window.perform_layout();
    check(saved == (*panel).layout_snapshot().items()[0].bounds, "rule moved a child");
    as_control.on_paint(painter, viewport);
    check(painter.rules.size() == 2, "one gap per axis");
    const Rect line = column ? Rect{22,0,4,48} : Rect{0,23,48,2};
    const Rect item = column ? Rect{wrapped_back != rtl ? 28.0 : 0.0,23,20,2} :
                               Rect{22,wrapped_back ? 28.0 : 0.0,4,20};
    check(painter.rules[0] == line && painter.rules[1] == item, "separator coordinates");
    check((*panel).remove_geometry("rows") == GeometryOutcome::applied &&
          (*panel).remove_geometry("columns") == GeometryOutcome::applied, "seams removed");
    window.perform_layout();
    painter.rules.clear();
    as_control.on_paint(painter, viewport);
    check(painter.rules.empty(), "old separators cleared");
}
}

int main() {
    balance_oracle();
    theme_bridge();
    grid_bridge();
    names();
    reader();
    for (unsigned mask = 0; mask < 32U; ++mask) {
        exercise(mask & 1U, mask & 2U, mask & 4U, mask & 8U, mask & 16U);
    }
    measure<false>();
    measure<true>();
    measure<true>();
    measure<false>();
    std::puts("all 32 direction, wrap and writing combinations passed");
}
