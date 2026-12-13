// The GUI.Forms headers first: linux_host_internal.hpp brings in Xlib.h,
// whose `#define Status int` broke STXlib's Status (result.hpp, through
// color_picker.hpp's stxlib::Unique) before it became OperationStatus;
// the order is kept.
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/components/file_dialog_types/file_dialog_types.hpp"
#include "gui_forms/controls/color_picker.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "../../../platform/library_files.hpp"
#include "../application/linux_host_internal.hpp"
#include <stxlib/ascii.hpp>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

namespace gui_forms::host::linux_detail {
namespace {
// The dialog's window, owned by `owner`'s X window (WM_TRANSIENT_FOR).
std::shared_ptr<NativeWindow> open_dialog_window(NativeWindow &owner, LinuxApplicationWindow entry) {
  std::shared_ptr<NativeWindow> window = owner.runtime.add(std::move(entry), owner.xid);
  return window;
}
} // namespace
#include "retained_dialogs.inc"
} // namespace gui_forms::host::linux_detail
