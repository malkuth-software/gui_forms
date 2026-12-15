#include "stx_svg/reader.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
void sample(const char* name, const std::string& source, unsigned iterations) {
    const std::span<const char> text(source.data(), source.size());
    std::array<double,5> samples{};
    std::uint64_t sum = 0;
    for (double& elapsed : samples) {
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < iterations; ++i) {
            const stx_svg::OwnedDrawing owned = stx_svg::read_drawing(text);
            if (!owned.succeeded() || !owned.drawing().diagnostics().clean()) { std::abort(); }
            sum += owned.drawing().draws().size() + owned.drawing().points().size();
        }
        elapsed = std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now() - start).count() / iterations;
    }
    std::sort(samples.begin(),samples.end());
    std::printf("%s %.2f us %" PRIu64 " xml=%zu bytes\n", name, samples[2], static_cast<std::uint64_t>(sum),
                stx_svg::Reader::xml_block_bytes(text, stx_svg::Limits{}));
}
}
int main() {
    const std::string icon = "<svg viewBox='0 0 24 24'><path d='M0 0L10 3C8 4 5 7 10 12L5 0Z'/></svg>";
    sample("icon", icon, 120);
    std::string uses = "<svg><defs><circle id='a' r='5'/></defs>";
    std::string lines = "<svg><path d='M0 0";
    std::string boxes = "<svg>";
    for (int i = 0; i < 200; ++i) {
        uses += "<use href='#a' x='" + std::to_string(i) + "'/>";
        lines += "C1 2 3 4 5 6";
        boxes += "<rect width='4' height='7' x='1' fill='red'/>";
    }
    sample("uses", uses + "</svg>", 30);
    sample("cubics", lines + "'/></svg>", 60);
    sample("boxes", boxes + "</svg>", 30);
}
