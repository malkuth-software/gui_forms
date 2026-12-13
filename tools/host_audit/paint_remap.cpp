// Include the executor through the benchmark compiler's -include option.
// Compare its BGRA bytes to the public bitmap operation for the same input.
#include "gui_forms/drawing/bitmap/bitmap.hpp"
#include <cstdio>
int main() {
    using namespace gui_drawing;
    std::vector<std::byte> input(256U * 128U * 4U);
    for (unsigned i = 0; i < input.size()/4U; ++i) {
        const unsigned index = i * 37U % 4096U;
        input[4*i] = static_cast<std::byte>(index & 255U);
        input[4*i+1] = static_cast<std::byte>(index >> 8U);
        input[4*i+2] = std::byte{96};
        input[4*i+3] = std::byte{255};
    }
    const std::unique_ptr<Bitmap> bitmap = Bitmap::borrow(256,128,1024,input.data());
    const ImageSnapshot original = (*bitmap).snapshot();
    std::vector<ImageAttributesSnapshot::ColorRemap> entries{};
    for (unsigned size : {1U, 16U, 128U, 4096U}) {
        while (entries.size() < size) {
            const unsigned i = static_cast<unsigned>(entries.size());
            entries.push_back({Color::from_argb(0xff600000U | i), Color::from_argb(0x8880a000U | i)});
        }
        ImageAttributes attributes{};
        attributes.set_remap_table(entries);
        const std::unique_ptr<Bitmap> expected = (*bitmap).adjusted(attributes);
        const ImageSnapshot pixels = (*expected).snapshot();
        const std::vector<std::byte> actual = gui_drawing::render::remapped_pixels(original, attributes.snapshot());
        const std::span<const std::byte> reference = pixels.pixels();
        if (actual.size() != reference.size() || !std::equal(actual.begin(),actual.end(),reference.begin())) {
            return 1;
        }
    }
    std::puts("Skia and bitmap remaps equal");
}
