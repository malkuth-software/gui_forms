// The program's own icon and class on its X11 windows (linux_identity_icon.hpp).

#include "linux_identity_icon.hpp"

#include "../../../core/image/png_pixels.hpp"
#include "gui_forms/application/application_identity/application_identity.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <X11/Xatom.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace gui_forms::host {
namespace {

// Appends one embedded size to `cardinals`: its PNG decoded straight to
// BGRA, then each pixel as one ARGB CARDINAL (Xlib passes format-32 data as
// longs, so each element is a long even where long is 64 bits). Nothing is
// appended for a size that does not decode.
void append_icon_size(const ApplicationIconImage& image, image::PngPixelDecoder& decoder,
                      std::vector<unsigned long>& cardinals) {
    const std::span<const std::byte> encoded = std::as_bytes(image.png);
    image::PngPixelRequest request{};
    request.limits = image::png_limits_for_image(image.side, image.side, encoded.size());
    request.target = {image::PixelOrder::bgra, image::PixelAlpha::straight};
    request.purpose = image::PngPixelPurpose::resource;
    const std::size_t row_bytes = static_cast<std::size_t>(image.side) * 4U;
    std::vector<std::byte> pixels(row_bytes * image.side);
    const image::PngPixelResult decoded = decoder.decode(encoded, request, pixels, row_bytes);
    if (decoded.error != image::PngPixelError::none || decoded.width != image.side || decoded.height != image.side) {
        return;
    }
    cardinals.reserve(cardinals.size() + 2U + static_cast<std::size_t>(image.side) * image.side);
    cardinals.push_back(image.side);
    cardinals.push_back(image.side);
    for (std::size_t at = 0U; at < pixels.size(); at += 4U) {
        const unsigned long blue = std::to_integer<unsigned long>(pixels[at]);
        // index: pixels holds side * side * 4 bytes, so at + 3 < pixels.size().
        const unsigned long green = std::to_integer<unsigned long>(pixels[at + 1U]);
        // index: as the line above.
        const unsigned long red = std::to_integer<unsigned long>(pixels[at + 2U]);
        // index: as the line above.
        const unsigned long alpha = std::to_integer<unsigned long>(pixels[at + 3U]);
        cardinals.push_back((alpha << 24U) | (red << 16U) | (green << 8U) | blue);
    }
}

std::vector<unsigned long> decode_identity_icon() {
    std::vector<unsigned long> cardinals{};
    image::PngPixelDecoder decoder{};
    for (const ApplicationIconImage& image : application_identity().icon) {
        append_icon_size(image, decoder, cardinals);
    }
    return cardinals;
}

std::string identity_class() {
    const ApplicationIdentity& identity = application_identity();
    std::string name = identity.declared() ? std::string(identity.identifier) : std::string("GUI.Forms");
    return name;
}

using HeldIcon = detail::ProcessStatic<std::vector<unsigned long>>;
static_assert(std::is_trivially_destructible_v<HeldIcon>);
using HeldClass = detail::ProcessStatic<std::string>;
static_assert(std::is_trivially_destructible_v<HeldClass>);

} // namespace

const std::vector<unsigned long>& identity_wm_icon() {
    static const HeldIcon held{decode_identity_icon};
    return held.get();
}

void write_identity_wm_icon(Display* display, ::Window window, Atom property) {
    const std::vector<unsigned long>& cardinals = identity_wm_icon();
    // XChangeProperty counts elements in an int; an icon past it is not
    // published.
    if (cardinals.empty() || cardinals.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        XDeleteProperty(display, window, property);
        return;
    }
    XChangeProperty(display, window, property, XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(cardinals.data()), static_cast<int>(cardinals.size()));
}

const char* identity_wm_class() {
    static const HeldClass held{identity_class};
    return held.get().c_str();
}

} // namespace gui_forms::host
