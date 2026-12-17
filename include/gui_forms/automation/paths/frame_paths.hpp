#pragma once

// The dotted paths of a frame program (docs/user/frame-programs.md):
// `frame.child.window.node`, resolved by lookup rather than by splitting,
// since stable IDs hold dots (`window.1`, `resize.width`). Pure functions
// over the names known now; the frame's router and a hosted program's own
// run (the window step) call them.
//
// 1. frame: the frame's instance name, optional inside its own server.
// 2. child or frame window: the longest prefix at a dot boundary that names
//    a child document or one of the frame's windows.
// 3. window: within the child, the longest prefix that names one of its
//    windows.
// 4. node: the rest, matched as that window's stable ID.
//
// A path two names resolve at the same length is ambiguous, never guessed:
// with and without the frame segment, or a document and a frame window of
// one name. Thread: any (no state).

#include "gui_forms/export/application_export.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace gui_forms::automation {

inline constexpr std::size_t no_path_match = static_cast<std::size_t>(-1);

// The name of `names` that is the longest dot-boundary prefix of `path`
// (the whole path, or the path up to a '.'), or no_path_match;
// `ambiguous` when two entries of that length match (a repeated name).
struct GUI_FORMS_API PathMatch final {
    std::size_t index{no_path_match};
    std::size_t length{};
    bool ambiguous{};
};
[[nodiscard]] GUI_FORMS_API PathMatch longest_path_prefix(std::string_view path,
                                                         std::span<const std::string> names) noexcept;

// What a path names in the frame.
enum class FrameRouteKind : unsigned char {
    // Neither a document nor a frame window: the frame's own (its default
    // window's node, as without documents).
    frame,
    // One of the frame's windows (`window` its index), with `rest` below it.
    frame_window,
    // A child document (`document` its index): the call goes to it, with
    // `rest` (its window and node; empty for its default window).
    document,
    // Two names resolve the path at once.
    ambiguous,
};

struct GUI_FORMS_API FrameRoute final {
    FrameRouteKind kind{FrameRouteKind::frame};
    std::size_t document{no_path_match};
    std::size_t window{no_path_match};
    // The path below what resolved, without its leading '.'.
    std::string rest{};
    // The path without the frame segment when it was given, else the path:
    // what the frame's own tools read.
    std::string local{};
};

// Resolves `path` among the frame's `documents` and `windows`, with the
// frame named `frame` (empty: no frame segment is recognised).
[[nodiscard]] GUI_FORMS_API FrameRoute resolve_frame_route(std::string_view path, std::string_view frame,
                                             std::span<const std::string> documents,
                                             std::span<const std::string> windows);

// Splits a child's path into its window (the longest prefix naming one of
// `windows`) and the node below it; false when no window matches or two do,
// leaving `window` and `node` empty.
[[nodiscard]] GUI_FORMS_API bool split_window_path(std::string_view path, std::span<const std::string> windows,
                                     std::string& window, std::string& node);

} // namespace gui_forms::automation
