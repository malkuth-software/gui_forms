// The Wayland host's retained dialogs: the Linux hosts' shared dialogs
// (../services/retained_dialogs.inc), each in an owned toplevel whose
// parent is the asking window's (xdg_toplevel.set_parent).
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/components/file_dialog_types/file_dialog_types.hpp"
#include "gui_forms/controls/color_picker.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "../../../platform/library_files.hpp"
#include "wayland_host_internal.hpp"
#include <stxlib/ascii.hpp>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

namespace gui_forms::host::wayland_detail {
namespace {
// The dialog's window, owned by `owner` (its toplevel's child).
std::shared_ptr<NativeWindow> open_dialog_window(NativeWindow &owner, LinuxApplicationWindow entry) {
  std::shared_ptr<NativeWindow> window = owner.runtime.add(std::move(entry), &owner);
  return window;
}
} // namespace
#include "../services/retained_dialogs.inc"
} // namespace gui_forms::host::wayland_detail
