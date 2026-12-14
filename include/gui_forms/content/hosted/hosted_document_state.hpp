#pragma once

// What a GUI.Forms program run as a frame program's document tells its
// frame about the document, and what the frame told it
// (docs/user/frame-programs.md). A program that is not hosted may call
// these too: the state is kept and nothing is sent.
//
// Thread: the UI thread of the program's windows, for every call.

#include "gui_forms/export/application_export.hpp"

#include <chrono>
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

// Recovery (docs/user/frame-programs.md): while the document has unsaved
// changes, GUI.Forms asks the program for its recovery copy at the first
// settle after a change (note_hosted_document_change), at most once per
// hosted_recovery_interval, and once more when the frame is lost, and
// writes it to the recovery path (whole, replacing the last one). What the
// copy holds is the program's: the writer fills `contents`. When the
// document is saved (the unsaved mark cleared) the copy is deleted. The
// frame offers a copy found at the next start; the program reads it with
// read_hosted_recovery once its first window is up, and discards it when
// it has taken it in (or the user declined).
using HostedRecoveryWriter = void (*)(void* context, std::string& contents);
inline constexpr std::chrono::milliseconds hosted_recovery_interval{2000};
// Sets the writer (null for none: no copy is written). The context is the
// writer's; it must outlive the writer's setting.
GUI_FORMS_API void set_hosted_recovery_writer(HostedRecoveryWriter writer, void* context) noexcept;
// The document changed (and is unsaved): a copy is due at the next settle.
GUI_FORMS_API void note_hosted_document_change() noexcept;
// The copy the frame offered, read whole; false when there is none.
[[nodiscard]] GUI_FORMS_API bool read_hosted_recovery(std::string& contents);
// Deletes the copy.
GUI_FORMS_API void discard_hosted_recovery() noexcept;

namespace detail {

// The hosted host's side: it marks the process hosted, records the
// environment's name and recovery path, and reads the unsaved mark with
// its generation (which counts every change, so a change and its undo in
// one turn are still sent).
GUI_FORMS_API void note_hosted_document(std::string name, std::string recovery_path);
[[nodiscard]] GUI_FORMS_API std::uint64_t hosted_document_state_generation() noexcept;
// The hosted host's settle (and `final_copy` when the frame was lost):
// writes the copy when it is due, deletes it when the document was saved.
// The program's UI thread.
GUI_FORMS_API void settle_hosted_recovery(bool final_copy);

} // namespace detail

} // namespace gui_forms
