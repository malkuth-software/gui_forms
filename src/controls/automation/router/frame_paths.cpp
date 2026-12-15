// The dotted paths of a frame program (frame_paths.hpp).
#include "gui_forms/automation/paths/frame_paths.hpp"

namespace gui_forms::automation {

namespace {

// Whether `name` is `path` or a prefix of it that ends at a '.'.
bool dot_prefix(std::string_view path, std::string_view name) noexcept {
    if (name.empty() || name.size() > path.size() || path.substr(0U, name.size()) != name) {
        return false;
    }
    const bool boundary = name.size() == path.size() || path[name.size()] == '.';
    return boundary;
}

// `path` below its first `length` bytes and their '.'.
std::string below(std::string_view path, std::size_t length) {
    const std::size_t skip = length < path.size() ? length + 1U : length;
    std::string rest(path.substr(skip));
    return rest;
}

// One reading of a path: what matched first among the documents and the
// windows, at which length.
struct Reading final {
    FrameRouteKind kind{FrameRouteKind::frame};
    std::size_t index{no_path_match};
    std::size_t length{};
};

Reading read_path(std::string_view path, std::span<const std::string> documents,
                  std::span<const std::string> windows) noexcept {
    const PathMatch document = longest_path_prefix(path, documents);
    const PathMatch window = longest_path_prefix(path, windows);
    Reading reading{};
    const bool has_document = document.index != no_path_match;
    const bool has_window = window.index != no_path_match;
    if (!has_document && !has_window) {
        return reading;
    }
    // Only the longest match counts: a tie there, between a document and a
    // window or two of either, is ambiguous; a shorter repeat is not.
    const bool tie = has_document && has_window && document.length == window.length;
    const bool document_longest = has_document && (!has_window || document.length > window.length);
    const bool ambiguous = tie || (document_longest ? document.ambiguous : window.ambiguous);
    if (ambiguous) {
        reading.kind = FrameRouteKind::ambiguous;
        return reading;
    }
    if (document_longest) {
        reading.kind = FrameRouteKind::document;
        reading.index = document.index;
        reading.length = document.length;
        return reading;
    }
    reading.kind = FrameRouteKind::frame_window;
    reading.index = window.index;
    reading.length = window.length;
    return reading;
}

} // namespace

PathMatch longest_path_prefix(std::string_view path, std::span<const std::string> names) noexcept {
    PathMatch match{};
    for (std::size_t index = 0U; index < names.size(); ++index) {
        const std::string& name = names[index];
        if (!dot_prefix(path, name)) {
            continue;
        }
        if (match.index == no_path_match || name.size() > match.length) {
            match.index = index;
            match.length = name.size();
            match.ambiguous = false;
        } else if (name.size() == match.length) {
            match.ambiguous = true;
        }
    }
    return match;
}

FrameRoute resolve_frame_route(std::string_view path, std::string_view frame, std::span<const std::string> documents,
                               std::span<const std::string> windows) {
    FrameRoute route{};
    route.local = std::string(path);
    const Reading whole = read_path(path, documents, windows);
    // The frame segment, when the path starts with it (F4: optional).
    const bool framed = !frame.empty() && path.size() > frame.size() && dot_prefix(path, frame);
    Reading inner{};
    std::string_view stripped{};
    if (framed) {
        stripped = path.substr(frame.size() + 1U);
        inner = read_path(stripped, documents, windows);
    }
    const bool whole_named = whole.kind != FrameRouteKind::frame;
    const bool inner_named = framed && inner.kind != FrameRouteKind::frame;
    if (whole.kind == FrameRouteKind::ambiguous || (inner_named && inner.kind == FrameRouteKind::ambiguous)) {
        route.kind = FrameRouteKind::ambiguous;
        return route;
    }
    // Both readings name something: the same thing is one meaning, two
    // things are ambiguous.
    if (whole_named && inner_named) {
        const bool same = whole.kind == inner.kind && whole.index == inner.index &&
                          below(path, whole.length) == below(stripped, inner.length);
        if (!same) {
            route.kind = FrameRouteKind::ambiguous;
            return route;
        }
    }
    const Reading chosen = whole_named ? whole : inner;
    const std::string_view read = whole_named ? path : stripped;
    if (!whole_named && !inner_named) {
        // The frame's own, with the frame segment taken off when given.
        if (framed) {
            route.local = std::string(stripped);
        }
        return route;
    }
    route.kind = chosen.kind;
    route.local = std::string(read);
    route.rest = below(read, chosen.length);
    if (chosen.kind == FrameRouteKind::document) {
        route.document = chosen.index;
    } else {
        route.window = chosen.index;
    }
    return route;
}

bool split_window_path(std::string_view path, std::span<const std::string> windows, std::string& window,
                       std::string& node) {
    window.clear();
    node.clear();
    const PathMatch match = longest_path_prefix(path, windows);
    if (match.index == no_path_match || match.ambiguous) {
        return false;
    }
    window = windows[match.index];
    node = below(path, match.length);
    return true;
}

} // namespace gui_forms::automation
