#pragma once

// What a GUI.Forms program run as a frame program's document tells its
// frame about the document, and what the frame told it
// (docs/user/frame-programs.md). A program that is not hosted may call
// these too: the state is kept and nothing is sent.
//
// Thread: the UI thread of the program's windows, for every call.

#include "gui_forms/export/application_export.hpp"

#include <cstdint>
#include <string>

namespace gui_forms {

// Whether this process runs as a frame program's document (its windows
// are layers of the frame; hosted_program.hpp).
[[nodiscard]] GUI_FORMS_API bool running_as_hosted_document() noexcept;

// Whether the document has changes not yet saved: the frame marks its tab,
// lists it in `documents`, and asks before closing the frame. Sent at the
// end of the turn that changed it.
GUI_FORMS_API void set_hosted_document_unsaved(bool unsaved) noexcept;
[[nodiscard]] GUI_FORMS_API bool hosted_document_unsaved() noexcept;

// The document's name in the frame's paths (`doc2`), and where the
// program writes its recovery copy (empty for none), as the frame's
// environment last gave them. Empty when not hosted.
[[nodiscard]] GUI_FORMS_API std::string hosted_document_name();
[[nodiscard]] GUI_FORMS_API std::string hosted_document_recovery_path();

namespace detail {

// The hosted host's side: it marks the process hosted, records the
// environment's name and recovery path, and reads the unsaved mark with
// its generation (which counts every change, so a change and its undo in
// one turn are still sent).
GUI_FORMS_API void note_hosted_document(std::string name, std::string recovery_path);
[[nodiscard]] GUI_FORMS_API std::uint64_t hosted_document_state_generation() noexcept;

} // namespace detail

} // namespace gui_forms
