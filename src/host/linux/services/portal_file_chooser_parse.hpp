#pragma once
// The XDG desktop portal's file chooser (org.freedesktop.portal.FileChooser,
// method OpenFile), as an X11 guest begins it (linux_portal_file_chooser.cpp
// in src/surface/linux/services): the call's body written from a request,
// and the Response signal's body (org.freedesktop.portal.Request) read
// back. Pure: no bus and no socket, so tests feed it bodies on every
// platform. The reader validates the whole body before it fills anything,
// and returns false (filling nothing) for a body of another shape.
#include "gui_forms/host/types/host_types.hpp"

#include <stxlib/dbus.hpp>
#include <stxlib/optional.hpp>
#include <stxlib/vector.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::host::linux_detail {

// OpenFile's body, (ssa{sv}): the parent window ("x11:" and the window in
// hexadecimal), the title, and the options: handle_token (`token`), modal,
// multiple (allow_multiple), directory false, filters (each extension as a
// glob that ignores ASCII case, "*" for any file), current_filter (the
// request's initial filter), and current_folder (the initial directory as
// NUL-terminated bytes; portals before version 3 ignore it). False when the
// writer refused (a body past the wire's bounds).
[[nodiscard]] bool write_portal_open_file(stxlib::Vector<stxlib::Byte>& body, std::uint64_t parent_window,
                                          std::string_view token, const HostOpenFileDialogRequest& request);

// The request object the portal answers on: /org/freedesktop/portal/desktop/
// request/, the caller's unique name without its ':' and with each '.' as
// '_', '/', and the token.
[[nodiscard]] std::string portal_request_path(std::string_view unique_name, std::string_view token);

// A local path from a file URI (file:///path or file://localhost/path),
// percent-decoded; none for another scheme, another host, a bad escape, an
// escaped NUL, or a path that is not well-formed UTF-8.
[[nodiscard]] std::optional<std::string> path_from_file_uri(std::string_view uri);

// What a Response says. response: 0 the user chose (paths holds the local
// paths among the chosen URIs, in the portal's order), 1 the user
// cancelled, 2 the chooser ended another way. chosen_filter is the
// request's filter whose label the portal's current_filter carries.
struct PortalFileChoice final {
    std::uint32_t response{2U};
    std::vector<std::string> paths{};
    stxlib::Optional<std::size_t> chosen_filter{};
};

// Response's body, (ua{sv}): the response code and the results, of which
// uris (as) and current_filter ((sa(us))) are read and the rest skipped.
[[nodiscard]] bool read_portal_open_file_response(stxlib::dbus::Reader body, const HostOpenFileDialogRequest& request,
                                                  PortalFileChoice& choice);

} // namespace gui_forms::host::linux_detail
