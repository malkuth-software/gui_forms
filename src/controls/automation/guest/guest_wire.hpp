#pragma once

// GUI.Forms guest wire (guest automation, G3): the JSON text that crosses
// between a guest and its host through gf_guest_automation_callbacks, written by the
// guest and read by the host. The two may be different GUI.Forms copies at
// different versions, so the wire is plain JSON with named members, read
// leniently (a member a reader does not know is skipped) and bounded
// (maximum_guest_reply_bytes, the catalog's 256 tools).
//
// Thread: any; nothing here keeps state.

#include "../tools/automation_tools.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::automation::detail {

// The flags of gf_guest_operations, as the C header numbers them.
inline constexpr std::uint32_t guest_operation_read = 0x1U;
inline constexpr std::uint32_t guest_operation_act = 0x2U;
inline constexpr std::uint32_t guest_operation_destructive = 0x4U;
inline constexpr std::uint32_t guest_operation_images = 0x8U;
inline constexpr std::uint32_t guest_operation_host_wide = 0x10U;

// The most tools a host reads from one guest's catalog.
inline constexpr std::size_t maximum_guest_catalog_tools = 256U;
// The bound of a catalog's JSON.
inline constexpr std::size_t maximum_guest_catalog_bytes = 4U * 1024U * 1024U;

// Appends `bytes` as base64 (RFC 4648, with padding) to `text`.
void append_base64(const std::vector<std::byte>& bytes, std::string& text);
// Decodes base64 `text` into `bytes`; false, leaving `bytes` cleared, for
// text that is not base64.
[[nodiscard]] bool read_base64(std::string_view text, std::vector<std::byte>& bytes);

// Writes the reply of call `request` as the guest's JSON, replacing `json`.
// Images are written only when `images`; when they are left out the text
// says so. A reply past maximum_guest_reply_bytes is written as a failure
// that says so.
void write_guest_reply(const ToolReply& reply, std::uint64_t instance, std::uint64_t generation,
                       std::uint64_t request, bool images, std::string& json);
// Reads a guest's reply into `reply`; false, with `error` set, for text
// that is not a reply.
[[nodiscard]] bool read_guest_reply(std::string_view json, ToolReply& reply, std::string& error);

// Writes a guest's catalog, replacing `json`.
void write_guest_catalog(const std::vector<ToolSpec>& specs, std::uint64_t instance, std::uint64_t revision,
                         bool attached, std::string_view root, std::string& json);
// Reads a guest's catalog into `specs` (the guest's own names); a tool
// whose record is not one is skipped. False, with `error` set, for text
// that is not a catalog.
[[nodiscard]] bool read_guest_catalog(std::string_view json, std::vector<ToolSpec>& specs, std::string& error);

} // namespace gui_forms::automation::detail
