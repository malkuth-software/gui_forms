#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/controls/svg_item.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stxlib/casts.hpp>
#include <vector>

namespace {
using namespace gui_forms;
void check(bool condition, const char* reason) {
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", reason);
        std::abort();
    }
}
std::span<const std::byte> bytes(std::string_view text GUI_FORMS_LIFETIMEBOUND) {
    return std::as_bytes(std::span<const char>(text.data(), text.size()));
}
class Probe final : public Painter {
public:
    unsigned fills{}, strokes{};
    void save() override {}
    void restore() override {}
    void translate(Point) override {}
    void clip_rect(Rect) override {}
    void fill_rect(Rect, Color) override {}
    void stroke_rect(Rect, Color, double) override {}
    void draw_line(Point, Point, Color, double) override {}
    void draw_text_utf8(Point, std::string_view, FontSpec, Color) override {}
    void draw_image(ImageId, Rect, double) override {}
    void draw_part_raster(const std::shared_ptr<const PartRaster>&, Point, double) override {}
    void fill_path(PaintPathView path, Color, PolygonFillRule) override {
        check(!path.points.empty(), "empty outline");
        ++fills;
    }
    void stroke_path(PaintPathView, const StrokeStyle&) override { ++strokes; }
};
}
int main(int argc, char** argv) {
    check(argc == 4, "font, SVG and output paths");
    std::ifstream input(argv[2]);
    const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    for (const std::string_view id : {std::string_view{}, std::string_view{"seal"}}) {
        const VectorReadResult picture = VectorDrawing::read_item(bytes(source), id);
        check(picture.drawing != nullptr, picture.error.c_str());
        check(!(*picture.drawing).skipped_content(), (*picture.drawing).skipped_summary().c_str());
        std::vector<std::byte> image(800 * 300 * 4);
        check((*picture.drawing).rasterize(800, 300, {}, image), "sample");
        std::ofstream output(std::string(argv[3]) + (id.empty() ? "/whole.bgra" : "/seal.bgra"), std::ios::binary);
        output.write(stxlib::byte_view<const char>(image.data()), static_cast<std::streamsize>(image.size()));
        check(output.good(), "sample bytes");
    }
    std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
    for (const std::string_view name : {std::string_view{}, std::string_view{"seal"}, std::string_view{"details"}}) {
        const VectorReadResult opened = VectorDrawing::read_item(bytes(source), name);
        check(opened.drawing && !(*opened.drawing).skipped_content(), "replay drawing");
        Probe counter;
        constexpr unsigned runs = 2000;
        std::array<double,5> times{};
        for (double& ns : times) {
            const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            for (unsigned i = 0; i < runs; ++i) {
                static_cast<void>((*opened.drawing).paint(counter,{0,0,800,300},{}));
            }
            ns = std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count() / runs;
        }
        std::sort(times.begin(), times.end());
        std::printf("replay %s %.0f ns calls=%u/%u\n", name.empty() ? "whole" : name.data(),
                    times[2],counter.fills,counter.strokes);
    }
    check(file.good(), "open font");
    std::vector<char> font(static_cast<std::size_t>(file.tellg()));
    file.seekg(0);
    file.read(font.data(), static_cast<std::streamsize>(font.size()));
    check(file.good(), "font read");
    constexpr std::string_view svg = R"svg(<svg width="160" height="56">
      <rect width="160" height="56" fill="green"/>
      <g id="caption" transform="translate(10 5)" fill="red" font-size="22">
        <text id="line" x="6" y="32">A&amp;B<tspan dx="4" fill="blue">fi</tspan>!</text>
      </g></svg>)svg";
    const VectorReadResult read = VectorDrawing::read_item(bytes(svg), "caption", std::as_bytes(std::span(font)));
    check(read.drawing != nullptr, read.error.c_str());
    const VectorDrawing& drawing = *read.drawing;
    std::fprintf(stderr, "draws=%zu skipped=%s\n", drawing.draw_count(), drawing.skipped_summary().c_str());
    check(drawing.has_text() && !drawing.skipped_content() && drawing.draw_count() == 3, "mixed spans");
    check(!VectorDrawing::read_item(bytes(svg), "absent").drawing, "unknown id");
    constexpr std::string_view curved = R"svg(<svg width="160" height="56">
      <defs><path id="arc" d="M0 42 Q80 10 160 42"/></defs>
      <text font-size="16" text-anchor="middle"><textPath startOffset="50%" href="#arc">Road</textPath></text>
      </svg>)svg";
    const VectorReadResult road = VectorDrawing::read_item(bytes(curved), {}, std::as_bytes(std::span(font)));
    check(road.drawing && !(*road.drawing).skipped_content() && (*road.drawing).draw_count() == 1, "curve read");
    std::array<std::byte, 160 * 56 * 4> curved_pixels{};
    check((*road.drawing).rasterize(160,56,{},curved_pixels), "curve bake");
    unsigned curved_ink = 0;
    for (unsigned i = 0; i < 160 * 56; ++i) {
        if (curved_pixels[4*i+3] != std::byte{}) {
            ++curved_ink;
            check(i % 160 > 49 && i % 160 < 111 && i / 160 < 32, "curve center");
        }
    }
    check(curved_ink > 40, "curve ink");
    constexpr std::string_view stretched = R"svg(<svg width="160" height="56"><text x="10" y="40"
        font-size="20" textLength="100" lengthAdjust="spacingAndGlyphs" stroke="red" stroke-width="1"
        style="letter-spacing:1px;word-spacing:2px">A B</text></svg>)svg";
    const VectorReadResult extended = VectorDrawing::read_item(bytes(stretched), {}, std::as_bytes(std::span(font)));
    check(extended.drawing && !(*extended.drawing).skipped_content() && (*extended.drawing).draw_count() == 2,
          "stretch and stroke");
    Probe styled;
    static_cast<void>((*extended.drawing).paint(styled, {0,0,160,56}, {}));
    check(styled.strokes && styled.fills, "styled stroke");
    const VectorReadResult headless = VectorDrawing::read_item(bytes(svg), "caption");
    check(headless.drawing && !(*headless.drawing).skipped_content() &&
          (*headless.drawing).draw_count() == 3, "embedded fonts");
    const VectorReadResult positions = VectorDrawing::read_item(bytes(
        "<svg width='160' height='56'><text x='8, 60, 110' y='18 30 44' rotate='0 5 -5' font-size='16'>"
        "ABC</text></svg>"), {}, std::as_bytes(std::span(font)));
    check(positions.drawing && !(*positions.drawing).skipped_content(), "coordinate lists");
    check((*positions.drawing).rasterize(160,56,{},curved_pixels), "position raster");
    std::array<unsigned,3> ink{};
    for (unsigned i = 0; i < 160 * 56; ++i) {
        if (curved_pixels[4*i+3] != std::byte{}) {
            const unsigned column = i % 160 / 50;
            check(column < 3 && i / 160 <= 19 + column * 13, "glyph position");
            ++ink[column];
        }
    }
    check(ink[0] && ink[1] && ink[2], "three positions");
    font.clear();
    font.shrink_to_fit();
    std::array<std::byte, 160 * 56 * 4> pixels{};
    check(drawing.rasterize(160,56,{},pixels), "raster");
    unsigned red = 0, blue = 0;
    for (unsigned i = 0; i < 160 * 56; ++i) {
        red += pixels[4*i+2] != std::byte{};
        blue += pixels[4*i] != std::byte{};
        if (pixels[4*i+3] != std::byte{}) {
            check(i % 160 >= 16 && i / 160 <= 38 && pixels[4*i+1] == std::byte{}, "isolation and origin");
        }
    }
    check(red && blue, "two run colours");
    SvgItem item(StableId("svg.item"), read.drawing);
    check(item.measure({300,200}).width == 160 && item.semantic_descriptor().role == SemanticRole::image, "item");
    item.arrange({0,0,160,56});
    Probe probe;
    item.on_paint(probe,{});
    check(probe.fills == 3, "retained paths");
    std::printf("svg item passed red=%u blue=%u\n",red,blue);
}
