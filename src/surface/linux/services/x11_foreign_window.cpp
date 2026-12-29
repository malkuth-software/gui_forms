// ForeignWindowScope (x11_foreign_window.hpp): its own file, so the host
// library and the accessibility fixtures, which compile
// linux_accessibility.cpp without the rest of the services, share one
// definition.
#include "x11_foreign_window.hpp"
#include <X11/Xproto.h>

namespace gui_forms::host::linux_detail {
thread_local ForeignWindowScope *ForeignWindowScope::active_ = nullptr;
std::atomic<XErrorHandler> ForeignWindowScope::outer_previous_{nullptr};
ForeignWindowScope::ForeignWindowScope(Display *display, ::Window window)
    : ForeignWindowScope(display, window, ForeignWindowErrors::bad_window) {}
ForeignWindowScope::ForeignWindowScope(Display *display, ::Window window, ForeignWindowErrors errors)
    : display_(display), window_(window), errors_(errors), previous_(nullptr), parent_(active_) {
  if (errors_ != ForeignWindowErrors::guest_connection) {
    XSync(display_, False);
  }
  install();
}
ForeignWindowScope::ForeignWindowScope(Display *display, ::Window window, std::span<const int> opcodes)
    : display_(display), window_(window), errors_(ForeignWindowErrors::extension_requests), previous_(nullptr),
      parent_(active_) {
  const std::size_t count = opcodes.size() < maximum_opcodes ? opcodes.size() : maximum_opcodes;
  for (std::size_t index = 0U; index < count; ++index) {
        opcodes_[index] = opcodes[index];
    }
    XSync(display_, False);
  install();
}
void ForeignWindowScope::install() noexcept {
  active_ = this;
  previous_ = XSetErrorHandler(handle);
  if (previous_ != handle) {
    outer_previous_.store(previous_, std::memory_order_release);
  }
}
bool ForeignWindowScope::synchronize() noexcept {
  XSync(display_, False);
  return absorbed_;
}
ForeignWindowScope::~ForeignWindowScope() {
  if (errors_ != ForeignWindowErrors::guest_connection) {
    XSync(display_, False);
  }
  // Xlib's handler is the process's: the previous one comes back only if
  // ours is still the installed one. One the embedder installed while the
  // scope was open stays; should it call ours on (the handler it was
  // given), handle passes the error to the handler before the scopes.
  const XErrorHandler installed = XSetErrorHandler(previous_);
  if (installed != handle) {
    static_cast<void>(XSetErrorHandler(installed));
  }
  active_ = parent_;
}
bool ForeignWindowScope::absorbs(const ForeignWindowScope &scope, const XErrorEvent &error) noexcept {
  const bool bad_window = error.error_code == BadWindow;
  const bool names_window = error.resourceid == scope.window_;
  bool absorbed = false;
  switch (scope.errors_) {
  case ForeignWindowErrors::bad_window:
    absorbed = bad_window && names_window;
    break;
  case ForeignWindowErrors::any_bad_window:
    absorbed = bad_window;
    break;
  case ForeignWindowErrors::input_focus:
    absorbed = (bad_window && names_window) || (error.error_code == BadMatch && error.request_code == X_SetInputFocus);
    break;
  case ForeignWindowErrors::selection_reply:
    absorbed = (bad_window && names_window) || error.error_code == BadAtom ||
               (error.error_code == BadMatch && error.request_code == X_ChangeProperty);
    break;
  case ForeignWindowErrors::extension_requests:
    for (const int opcode : scope.opcodes_) {
      if (opcode >= 0 && error.request_code == static_cast<unsigned char>(opcode)) {
        absorbed = true;
      }
    }
    break;
  case ForeignWindowErrors::guest_connection:
    absorbed = true;
    break;
  case ForeignWindowErrors::embedded_window:
    absorbed = ((bad_window || error.error_code == BadDrawable) && names_window) || error.error_code == BadGC ||
               error.error_code == BadPixmap;
    break;
  default:
    absorbed = false;
    break;
  }
  return absorbed;
}
// The innermost scope on the error's display that absorbs it takes it; an
// error none of them absorbs goes to the handler that was in place before
// the outermost scope, also when no scope is open (an embedder's handler,
// installed inside a scope, that calls on to ours afterwards).
int ForeignWindowScope::handle(Display *display, XErrorEvent *error) noexcept {
  for (ForeignWindowScope *scope = active_; scope != nullptr; scope = (*scope).parent_) {
    if ((*scope).display_ == display && absorbs(*scope, *error)) {
      (*scope).absorbed_ = true;
      return 0;
    }
  }
  ForeignWindowScope *scope = active_;
  while (scope != nullptr && (*scope).previous_ == handle) {
        scope = (*scope).parent_;
    }
  const XErrorHandler before =
      scope != nullptr ? (*scope).previous_ : outer_previous_.load(std::memory_order_acquire);
  return before != nullptr && before != handle ? before(display, error) : 0;
}
} // namespace gui_forms::host::linux_detail
