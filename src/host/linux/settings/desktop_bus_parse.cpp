#include "desktop_bus_parse.hpp"

#include <cstring>

namespace gui_forms::host::linux_detail {
namespace {

using stxlib::TextView;
using stxlib::dbus::Reader;

bool same(const TextView text, const char* const expected) noexcept {
    const std::size_t count = std::strlen(expected);
    const bool equal = text.count() == count && std::memcmp(text.data(), expected, count) == 0;
    return equal;
}

// A setting's number: u, or i at 0 or above, or either inside one more
// variant (xdg-desktop-portal's deprecated Read wraps its value once more,
// and some portals send ReadAll's values the same way). `depth` bounds the
// unwrapping.
bool setting_number(Reader& value, const int depth, std::uint32_t& number) noexcept {
    const char type = value.peek();
    if (type == stxlib::dbus::code::uint32) {
        stxlib::u32 read = 0;
        if (!value.uint32(read)) {
            return false;
        }
        number = read;
        return true;
    }
    if (type == stxlib::dbus::code::int32) {
        stxlib::i32 read = 0;
        if (!value.int32(read) || read < 0) {
            return false;
        }
        number = static_cast<std::uint32_t>(read);
        return true;
    }
    if (type == stxlib::dbus::code::variant && depth > 0) {
        Reader inner{};
        if (!value.enter_variant(inner)) {
            return false;
        }
        const bool read = setting_number(inner, depth - 1, number);
        return read;
    }
    return false;
}

// One appearance key with its value (inside `value`, a variant's reader).
// False only when the value is malformed for a key the host follows.
bool take_appearance_key(const TextView key, Reader& value, PortalAppearance& appearance) noexcept {
    std::uint32_t number = 0;
    if (same(key, "contrast")) {
        if (!setting_number(value, 1, number)) {
            return false;
        }
        appearance.high_contrast = number == 1U;
        return true;
    }
    if (same(key, "color-scheme")) {
        if (!setting_number(value, 1, number)) {
            return false;
        }
        appearance.dark_scheme = number == 1U;
        return true;
    }
    if (same(key, "reduced-motion")) {
        if (!setting_number(value, 1, number)) {
            return false;
        }
        appearance.reduced_motion = number == 1U;
        return true;
    }
    // accent-color and later keys: not followed.
    return true;
}

bool take_status_property(const TextView name, Reader& value, AccessibilityStatus& status) noexcept {
    if (!same(name, "IsEnabled") && !same(name, "ScreenReaderEnabled")) {
        return true;
    }
    bool flag = false;
    if (value.peek() != stxlib::dbus::code::boolean || !value.boolean(flag)) {
        return false;
    }
    if (same(name, "IsEnabled")) {
        status.enabled = flag;
    } else {
        status.screen_reader_enabled = flag;
    }
    return true;
}

// An a{sv} of status properties.
bool read_status_properties(Reader& properties, AccessibilityStatus& status) noexcept {
    Reader entries{};
    if (!properties.enter_array(entries)) {
        return false;
    }
    while (!entries.at_end()) {
        Reader entry{};
        TextView name{};
        Reader value{};
        if (!entries.enter_dict_entry(entry) || !entry.string(name) || !entry.enter_variant(value)) {
            return false;
        }
        if (!take_status_property(name, value, status)) {
            return false;
        }
    }
    return !entries.failed();
}

} // namespace

bool read_portal_settings(Reader body, PortalAppearance& appearance) noexcept {
    PortalAppearance read = appearance;
    Reader namespaces{};
    if (!body.enter_array(namespaces)) {
        return false;
    }
    while (!namespaces.at_end()) {
        Reader space{};
        TextView name{};
        Reader keys{};
        if (!namespaces.enter_dict_entry(space) || !space.string(name) || !space.enter_array(keys)) {
            return false;
        }
        const bool appearance_space = same(name, "org.freedesktop.appearance");
        while (!keys.at_end()) {
            Reader entry{};
            TextView key{};
            Reader value{};
            if (!keys.enter_dict_entry(entry) || !entry.string(key) || !entry.enter_variant(value)) {
                return false;
            }
            if (appearance_space && !take_appearance_key(key, value, read)) {
                return false;
            }
        }
        if (keys.failed()) {
            return false;
        }
    }
    if (namespaces.failed() || !body.at_end()) {
        return false;
    }
    appearance = read;
    return true;
}

bool read_portal_setting_changed(Reader body, PortalAppearance& appearance) noexcept {
    PortalAppearance read = appearance;
    TextView space{};
    TextView key{};
    Reader value{};
    if (!body.string(space) || !body.string(key) || !body.enter_variant(value) || !body.at_end()) {
        return false;
    }
    if (same(space, "org.freedesktop.appearance") && !take_appearance_key(key, value, read)) {
        return false;
    }
    appearance = read;
    return true;
}

bool read_accessibility_status(Reader body, AccessibilityStatus& status) noexcept {
    AccessibilityStatus read = status;
    if (!read_status_properties(body, read) || !body.at_end()) {
        return false;
    }
    status = read;
    return true;
}

bool read_accessibility_status_changed(Reader body, AccessibilityStatus& status) noexcept {
    AccessibilityStatus read = status;
    TextView interface{};
    if (!body.string(interface)) {
        return false;
    }
    const bool ours = same(interface, "org.a11y.Status");
    AccessibilityStatus ignored{};
    if (!read_status_properties(body, ours ? read : ignored)) {
        return false;
    }
    Reader invalidated{};
    if (!body.enter_array(invalidated)) {
        return false;
    }
    while (!invalidated.at_end()) {
        TextView name{};
        if (!invalidated.string(name)) {
            return false;
        }
        if (ours && same(name, "IsEnabled")) {
            read.enabled.reset();
        }
        if (ours && same(name, "ScreenReaderEnabled")) {
            read.screen_reader_enabled.reset();
        }
    }
    if (!body.at_end()) {
        return false;
    }
    status = read;
    return true;
}

} // namespace gui_forms::host::linux_detail
