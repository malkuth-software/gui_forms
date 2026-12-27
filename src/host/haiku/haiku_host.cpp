// The Haiku host (haiku_host.hpp): one Application Kit window as the window
// manager's surface. Modelled on the framebuffer host
// (src/host/framebuffer/framebuffer_host.cpp): a SurfaceHost whose surface
// is pixels the manager composes into, an input path that turns the
// system's events into the manager's records, and a pacer thread that posts
// frame records while the manager wants frames.
//
// Application Kit facts (Haiku R1/beta6 headers, os/app and os/interface):
//   - BApplication::Run runs the application's loop on the calling thread,
//     which must be the thread that constructed it (the constructor locks
//     the looper). be_app is the one BApplication.
//   - A BWindow's loop starts at its first Show(); until then the window is
//     neither on screen nor running, and the thread that holds its lock may
//     call it. Quit() on a window ends its loop and deletes it.
//   - A BView draws only with its window locked; DrawBitmap copies a
//     BBitmap's rectangle to the view. BBitmap(…, B_RGB32) holds 32-bit
//     pixels as blue, green, red, alpha bytes: the manager's compose order.
//   - Input reaches the view as hook calls on the window's thread:
//     MouseDown, MouseUp, MouseMoved (with B_EXITED_VIEW on leaving),
//     KeyDown and KeyUp (with the current message carrying "key", the
//     keyboard's raw code, "modifiers", "bytes" and "when" in
//     microseconds), and B_MOUSE_WHEEL_CHANGED ("be:wheel_delta_x/y") as a
//     message; FrameResized gives the view's new size and
//     WindowActivated the window's focus.
//   - BWindow::QuitRequested is asked when the user closes the window; a
//     false answer keeps it open. BApplication::QuitRequested is asked
//     when the system ends the application (Deskbar's Quit, shutdown).
#include "haiku_host.hpp"

#include "../../core/collections/array.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "../../render/skia/executor/sealed_pages.hpp"
#include "../offscreen_font_lookup.hpp"
#include "../surface/manager/surface_host.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/threads.hpp>

#include <Application.h>
#include <Bitmap.h>
#include <Clipboard.h>
#include <Cursor.h>
#include <InterfaceDefs.h>
#include <Message.h>
#include <OS.h>
#include <View.h>
#include <Window.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::host::haiku_detail {

namespace {

// The host's bitmaps are its own, not the Be API's: their storage comes
// from STXlib's allocator (library_memory.hpp) and goes back there.
struct BitmapRelease final {
    void operator()(BBitmap* const bitmap) const noexcept {
        if (bitmap == nullptr) {
            return;
        }
        (*bitmap).~BBitmap();
        gui_forms::detail::library_release(bitmap);
    }
};
using OwnedBitmap = std::unique_ptr<BBitmap, BitmapRelease>;

// Library storage released at scope exit unless taken (storage null).
struct StorageGuard final {
    explicit StorageGuard(void* const held) noexcept : storage(held) {}
    StorageGuard(const StorageGuard&) = delete;
    StorageGuard& operator=(const StorageGuard&) = delete;
    ~StorageGuard() {
        if (storage != nullptr) {
            gui_forms::detail::library_release(storage);
        }
    }
    void* storage{};
};

// A 32-bit bitmap of `bounds`; null when the allocator refuses.
OwnedBitmap make_bitmap(const BRect bounds) {
    void* const storage = gui_forms::detail::library_allocate(sizeof(BBitmap), alignof(BBitmap));
    if (storage == nullptr) {
        return OwnedBitmap{};
    }
    // The storage goes back to the allocator unless the bitmap is made in
    // it; the constructor's exception, if any, leaves unchanged.
    StorageGuard guard(storage);
    BBitmap* const made = ::new (storage) BBitmap(bounds, B_RGB32);
    guard.storage = nullptr;
    OwnedBitmap owned(made);
    return owned;
}

// The pacer's frame interval while the manager wants frames: Haiku reports
// no display timing to a BView; the manager's estimator measures the
// period from the presents.
constexpr stxlib::i64 frame_interval_ms = 16;
// The window's client size at first: the primary window's size comes from
// the program, and the manager follows the window after.
constexpr float initial_width = 800.0F;
constexpr float initial_height = 600.0F;
constexpr float initial_left = 80.0F;
constexpr float initial_top = 60.0F;

surface_detail::SurfaceInputQueue* queue_of(void* cookie) noexcept {
    return static_cast<surface_detail::SurfaceInputQueue*>(cookie);
}

// Haiku's modifiers word (InterfaceDefs.h) as GUI.Forms' modifiers. The
// Command key (left Alt by default) is Alt, Option (the Windows key) Meta.
Modifier modifiers_of(const std::uint32_t modifiers) noexcept {
    Modifier result = Modifier::none;
    if ((modifiers & B_SHIFT_KEY) != 0U) result = result | Modifier::shift;
    if ((modifiers & B_CONTROL_KEY) != 0U) result = result | Modifier::control;
    if ((modifiers & B_COMMAND_KEY) != 0U) result = result | Modifier::alt;
    if ((modifiers & B_OPTION_KEY) != 0U) result = result | Modifier::meta;
    return result;
}

// Haiku's raw key code (the keyboard's place, as the BeOS keymap numbers
// it: 0x01 Escape, 0x02-0x0d F1-F12, then the rows left to right) as a USB
// HID usage on page 0x07 (input_events.hpp, PhysicalKey). 0 for a code
// with no usage.
constexpr std::uint8_t haiku_usage[0x6a] = {
    // 0x00-0x0f: none, Escape, F1-F12, Print Screen, Scroll Lock
    0x00, 0x29, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
    // 0x10-0x1f: Pause, `, 1-9, 0, -, =, Backspace, Insert
    0x48, 0x35, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2d, 0x2e, 0x2a, 0x49,
    // 0x20-0x2f: Home, Page Up, Num Lock, KP /, KP *, KP -, Tab, Q W E R T Y U I O
    0x4a, 0x4b, 0x53, 0x54, 0x55, 0x56, 0x2b, 0x14, 0x1a, 0x08, 0x15, 0x17, 0x1c, 0x18, 0x0c, 0x12,
    // 0x30-0x3f: P, [, ], \, Delete, End, Page Down, KP 7 8 9, KP +, Caps Lock, A S D F
    0x13, 0x2f, 0x30, 0x31, 0x4c, 0x4d, 0x4e, 0x5f, 0x60, 0x61, 0x57, 0x39, 0x04, 0x16, 0x07, 0x09,
    // 0x40-0x4f: G H J K L, ;, ', Enter, KP 4 5 6, Left Shift, Z X C V
    0x0a, 0x0b, 0x0d, 0x0e, 0x0f, 0x33, 0x34, 0x28, 0x5c, 0x5d, 0x5e, 0xe1, 0x1d, 0x1b, 0x06, 0x19,
    // 0x50-0x5f: B N M, ',', '.', /, Right Shift, Up, KP 1 2 3, KP Enter, Left Control, Left Alt,
    // Space, Right Alt
    0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xe5, 0x52, 0x59, 0x5a, 0x5b, 0x58, 0xe0, 0xe2, 0x2c, 0xe6,
    // 0x60-0x69: Right Control, Left, Down, Right, KP 0, KP ., Left Windows, Right Windows, Menu,
    // the ISO key beside Left Shift
    0xe4, 0x50, 0x51, 0x4f, 0x62, 0x63, 0xe3, 0xe7, 0x65, 0x64};

std::uint32_t usage_of(const std::int32_t key) noexcept {
    if (key < 0 || static_cast<std::size_t>(key) >= sizeof haiku_usage) {
        return 0U;
    }
    const std::uint32_t usage = haiku_usage[static_cast<std::size_t>(key)];
    return usage;
}

double milliseconds_of(const BMessage* const message) noexcept {
    bigtime_t when = 0;
    if (message == nullptr || (*message).FindInt64("when", &when) != B_OK) {
        when = ::system_time();
    }
    const double result = static_cast<double>(when) / 1000.0;
    return result;
}

PointerButton button_of(const std::int32_t changed) noexcept {
    if ((changed & B_PRIMARY_MOUSE_BUTTON) != 0) return PointerButton::primary;
    if ((changed & B_SECONDARY_MOUSE_BUTTON) != 0) return PointerButton::secondary;
    if ((changed & B_TERTIARY_MOUSE_BUTTON) != 0) return PointerButton::middle;
    return PointerButton::none;
}

void post(void* const cookie, surface_detail::SurfaceInputRecord record) {
    static_cast<void>((*queue_of(cookie)).post(std::move(record)));
}

// The view: draws the bitmap where the window shows it, and posts its input
// to the manager. Runs on the window's thread.
class SurfaceView final : public BView {
public:
    SurfaceView(BRect frame, void* const queue) noexcept
        : BView(frame, "gui_forms.surface", B_FOLLOW_ALL_SIDES, B_WILL_DRAW | B_FRAME_EVENTS), queue_(queue) {
        // The bitmap covers the view; the server never erases under it.
        SetViewColor(B_TRANSPARENT_COLOR);
    }

    // The bitmap to draw; the window's lock is held by the caller.
    void set_bitmap(BBitmap* const bitmap) noexcept { bitmap_ = bitmap; }

    void Draw(BRect update) override {
        if (bitmap_ == nullptr) {
            return;
        }
        const BRect shown = update & (*bitmap_).Bounds();
        if (shown.IsValid()) {
            DrawBitmap(bitmap_, shown, shown);
        }
    }

    void FrameResized(float width, float height) override {
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::resize;
        // A BRect's width is one less than its pixel count.
        record.extent = Size{static_cast<double>(width) + 1.0, static_cast<double>(height) + 1.0};
        record.scale = 1.0;
        post(queue_, std::move(record));
    }

    void MouseDown(BPoint where) override {
        std::int32_t buttons = 0;
        const BMessage* const message = (*Window()).CurrentMessage();
        if (message != nullptr) {
            static_cast<void>((*message).FindInt32("buttons", &buttons));
        }
        // Every pointer event comes here while a button is down, also
        // outside the view: the manager's drags follow the pointer.
        SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
        const std::int32_t changed = buttons & ~buttons_;
        buttons_ = buttons;
        pointer(surface_detail::SurfacePointerAction::down, button_of(changed), where, message);
    }

    void MouseUp(BPoint where) override {
        std::int32_t buttons = 0;
        const BMessage* const message = (*Window()).CurrentMessage();
        if (message != nullptr) {
            static_cast<void>((*message).FindInt32("buttons", &buttons));
        }
        const std::int32_t changed = buttons_ & ~buttons;
        buttons_ = buttons;
        pointer(surface_detail::SurfacePointerAction::up, button_of(changed), where, message);
    }

    void MouseMoved(BPoint where, uint32 transit, const BMessage* dragged) override {
        static_cast<void>(dragged);
        const BMessage* const message = (*Window()).CurrentMessage();
        const surface_detail::SurfacePointerAction action = transit == B_EXITED_VIEW && buttons_ == 0
                                                                ? surface_detail::SurfacePointerAction::leave
                                                                : surface_detail::SurfacePointerAction::move;
        pointer(action, PointerButton::none, where, message);
    }

    void KeyDown(const char* bytes, int32 count) override {
        const BMessage* const message = (*Window()).CurrentMessage();
        key(message, true);
        // The text a key types: printable UTF-8 only (control characters
        // are the key's own meaning, which the manager reads from the key).
        if (bytes == nullptr || count <= 0) {
            return;
        }
        const unsigned char first = static_cast<unsigned char>(bytes[0]);
        if (first < 0x20U || first == 0x7fU) {
            return;
        }
        const BMessage* const current = (*Window()).CurrentMessage();
        std::uint32_t modifiers = 0U;
        if (current != nullptr) {
            std::int32_t held = 0;
            if ((*current).FindInt32("modifiers", &held) == B_OK) modifiers = static_cast<std::uint32_t>(held);
        }
        if ((modifiers & (B_COMMAND_KEY | B_CONTROL_KEY)) != 0U) {
            return;
        }
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::text;
        record.time = milliseconds_of(current);
        record.text.assign(bytes, static_cast<std::size_t>(count));
        post(queue_, std::move(record));
    }

    void KeyUp(const char* bytes, int32 count) override {
        static_cast<void>(bytes);
        static_cast<void>(count);
        key((*Window()).CurrentMessage(), false);
    }

    void MessageReceived(BMessage* message) override {
        if ((*message).what == B_MOUSE_WHEEL_CHANGED) {
            float x = 0.0F;
            float y = 0.0F;
            static_cast<void>((*message).FindFloat("be:wheel_delta_x", &x));
            static_cast<void>((*message).FindFloat("be:wheel_delta_y", &y));
            surface_detail::SurfaceInputRecord record{};
            record.kind = surface_detail::SurfaceInputKind::wheel;
            record.time = milliseconds_of(message);
            record.position = last_;
            // Haiku's wheel is positive downwards, as the manager's lines are.
            record.wheel_delta = Point{static_cast<double>(x), static_cast<double>(y)};
            record.wheel_unit = surface_detail::SurfaceWheelUnit::lines;
            post(queue_, std::move(record));
            return;
        }
        BView::MessageReceived(message);
    }

private:
    void pointer(const surface_detail::SurfacePointerAction action, const PointerButton button, const BPoint where,
                 const BMessage* const message) {
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = action;
        record.button = button;
        record.position = Point{static_cast<double>(where.x), static_cast<double>(where.y)};
        record.time = milliseconds_of(message);
        record.modifiers = modifiers_of(::modifiers());
        last_ = record.position;
        post(queue_, std::move(record));
    }

    void key(const BMessage* const message, const bool down) {
        std::int32_t code = 0;
        std::int32_t held = 0;
        std::int32_t repeats = 0;
        if (message != nullptr) {
            static_cast<void>((*message).FindInt32("key", &code));
            static_cast<void>((*message).FindInt32("modifiers", &held));
            static_cast<void>((*message).FindInt32("be:key_repeat", &repeats));
        }
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::key;
        record.down = down;
        record.repeat = down && repeats > 1;
        record.physical_key = usage_of(code);
        record.scan_code = static_cast<std::uint32_t>(code);
        record.modifiers = modifiers_of(static_cast<std::uint32_t>(held));
        record.time = milliseconds_of(message);
        post(queue_, std::move(record));
    }

    void* queue_{};
    BBitmap* bitmap_{};
    std::int32_t buttons_{};
    Point last_{};
};

// The window: its close is the primary window's close query, which the
// manager answers (a save question may refuse); the window stays open and
// the run ends when the manager closes the primary window.
class SurfaceWindow final : public BWindow {
public:
    SurfaceWindow(BRect frame, void* const queue)
        : BWindow(frame, "GUI.Forms", B_TITLED_WINDOW, B_ASYNCHRONOUS_CONTROLS), queue_(queue) {}

    bool QuitRequested() override {
        if (quit_allowed_) {
            return true;
        }
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::close_query;
        record.sequence = ++asked_;
        post(queue_, std::move(record));
        return false;
    }

    void WindowActivated(bool active) override {
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::focus;
        record.down = active;
        post(queue_, std::move(record));
        BWindow::WindowActivated(active);
    }

    // The host's teardown: the next QuitRequested is answered yes.
    void allow_quit() noexcept { quit_allowed_ = true; }

private:
    void* queue_{};
    std::uint64_t asked_{};
    bool quit_allowed_{};
};

// The application: the system's quit (Deskbar, shutdown) asks the primary
// window as the window's close does, until the host's teardown allows it.
class SurfaceApplication final : public BApplication {
public:
    explicit SurfaceApplication(void* const queue)
        : BApplication("application/x-vnd.gui-forms-application"), queue_(queue) {}

    bool QuitRequested() override {
        if (__atomic_load_n(&quit_allowed_, __ATOMIC_ACQUIRE)) {
            return true;
        }
        surface_detail::SurfaceInputRecord record{};
        record.kind = surface_detail::SurfaceInputKind::close_query;
        post(queue_, std::move(record));
        return false;
    }

    void allow_quit() noexcept { __atomic_store_n(&quit_allowed_, true, __ATOMIC_RELEASE); }

private:
    void* queue_{};
    bool quit_allowed_{};
};

void application_main(const stxlib::StopSignal& stop, void* context) noexcept;
void pacer_main(const stxlib::StopSignal& stop, void* context) noexcept;

} // namespace

class HaikuSurfaceHost final : public surface_detail::SurfaceHost {
public:
    HaikuSurfaceHost() = default;
    HaikuSurfaceHost(const HaikuSurfaceHost&) = delete;
    HaikuSurfaceHost& operator=(const HaikuSurfaceHost&) = delete;
    HaikuSurfaceHost(HaikuSurfaceHost&&) = delete;
    HaikuSurfaceHost& operator=(HaikuSurfaceHost&&) = delete;
    ~HaikuSurfaceHost() override { stop(); }

    // Starts the Application Kit's thread and makes the window, hidden.
    void open();
    // Ends the window, the application's loop and the threads.
    void stop() noexcept;

    // ---- SurfaceHost -----------------------------------------------------
    [[nodiscard]] HostCapabilities capabilities() const override { return haiku_capabilities(); }
    // Haiku's app_server draws the cursor.
    [[nodiscard]] bool draws_cursor() const noexcept override { return true; }
    [[nodiscard]] std::string_view monitor_id() const noexcept override { return "haiku"; }
    [[nodiscard]] std::filesystem::path fonts_directory() const override {
        const gui_forms::detail::BundledFontLocation location = offscreen_bundled_font_location();
        return location.directory;
    }
    [[nodiscard]] gui_forms::detail::SealedPageFunctions sealed_pages() const noexcept override {
        const gui_forms::detail::SealedPageFunctions pages = posix_sealed_pages();
        return pages;
    }
    surface_detail::SurfaceHostStart start() override;
    [[nodiscard]] surface_detail::SurfaceInputQueue& input() noexcept override { return queue_; }
    surface_detail::SurfaceView acquire_surface(std::uint32_t width, std::uint32_t height) override;
    surface_detail::SurfacePresentResult present(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                 std::span<const surface_detail::SurfaceMove> moves) override;
    void want_frames(bool wanted) override;
    void set_title(std::string_view title) override;
    void set_cursor(CursorKind cursor) override;
    void pointer_capture(bool captured) override { static_cast<void>(captured); }
    void write_clipboard(std::string_view text) override;
    void place_text_input(Rect caret, bool editing) override {
        static_cast<void>(caret);
        static_cast<void>(editing);
    }
    void toggle_full_screen() override {}
    HostServiceStatus start_dialog(const HostDialogRequest& request, std::uint64_t ticket) override {
        static_cast<void>(request);
        static_cast<void>(ticket);
        return {HostServiceError::unsupported};
    }
    void close_answered(std::uint64_t query, bool allowed) override {
        // A refused close keeps the window; an allowed one has closed the
        // primary window, and the run ends with it.
        static_cast<void>(query);
        static_cast<void>(allowed);
    }

    // The application thread's body (application_main).
    void application_loop();
    // The pacer thread's body (pacer_main).
    void pacer_loop();
    static bool pacer_wake(const void* context) noexcept;
    static bool pacer_stopping(const void* context) noexcept;
    static bool application_ready(const void* context) noexcept;

private:
    surface_detail::SurfaceInputQueue queue_{};
    stxlib::Thread application_thread_{};
    bool application_started_{};
    stxlib::Thread pacer_{};
    bool pacer_started_{};

    // Guards application_, frames_wanted_ and stopping_.
    mutable stxlib::Mutex mutex_{};
    stxlib::ConditionVariable changed_{};
    SurfaceApplication* application_{};
    bool application_ended_{};
    bool frames_wanted_{};
    bool stopping_{};

    // The manager's thread only (the window's lock held where the window's
    // thread also reads them: the bitmap the view draws).
    SurfaceWindow* window_{};
    SurfaceView* view_{};
    // Ours, on STXlib's allocator (make_bitmap).
    OwnedBitmap bitmap_{};
    std::uint32_t view_width_{};
    std::uint32_t view_height_{};
    // Paint first, then display: the window is shown by the first present,
    // when the bitmap holds a whole frame.
    bool shown_{};
};

namespace {

void application_main(const stxlib::StopSignal& stop, void* context) noexcept {
    static_cast<void>(stop);
    HaikuSurfaceHost& host = *static_cast<HaikuSurfaceHost*>(context);
    // The thread's edge (STXC-EXC): a failure here ends the program, whose
    // window cannot go on without its application.
    try {
        host.application_loop();
    } catch (const std::exception& error) {
        gui_forms::detail::fail_fast("haiku.application", error.what());
    }
}

void pacer_main(const stxlib::StopSignal& stop, void* context) noexcept {
    static_cast<void>(stop);
    HaikuSurfaceHost& host = *static_cast<HaikuSurfaceHost*>(context);
    try {
        host.pacer_loop();
    } catch (const std::exception& error) {
        gui_forms::detail::fail_fast("haiku.pacer", error.what());
    }
}

} // namespace

bool HaikuSurfaceHost::application_ready(const void* const context) noexcept {
    const HaikuSurfaceHost& host = *static_cast<const HaikuSurfaceHost*>(context);
    return host.application_ != nullptr || host.application_ended_;
}

void HaikuSurfaceHost::application_loop() {
    // Constructed, run and destroyed on this thread (BApplication::Run's
    // rule); the manager's thread waits for it before it makes the window.
    SurfaceApplication application(&queue_);
    {
        const stxlib::ScopedLock lock(mutex_);
        application_ = &application;
    }
    changed_.notify_all();
    static_cast<void>(application.Run());
    {
        const stxlib::ScopedLock lock(mutex_);
        application_ = nullptr;
        application_ended_ = true;
    }
    changed_.notify_all();
}

void HaikuSurfaceHost::open() {
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&application_main, this);
    if (started.failed()) {
        throw std::runtime_error("the Haiku host could not start its application thread");
    }
    application_thread_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
    application_started_ = true;
    {
        stxlib::ScopedLock lock(mutex_);
        // stxc-wait: handshake application_ set or application_ended_, both under mutex_; application_loop notifies
        changed_.wait(lock, &HaikuSurfaceHost::application_ready, this);
        if (application_ == nullptr) {
            throw std::runtime_error("the Haiku host's application ended before its window opened");
        }
    }
    const BRect frame(initial_left, initial_top, initial_left + initial_width - 1.0F,
                      initial_top + initial_height - 1.0F);
    window_ = new SurfaceWindow(frame, &queue_);
    view_ = new SurfaceView((*window_).Bounds(), &queue_);
    // A window that has never been shown has no loop: its constructor's
    // thread may change it without the lock, as here.
    (*window_).AddChild(view_);
    (*view_).MakeFocus(true);
    stxlib::OperationResult<stxlib::Thread> pacer = stxlib::Thread::start(&pacer_main, this);
    if (pacer.failed()) {
        throw std::runtime_error("the Haiku host could not start its frame thread");
    }
    pacer_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(pacer).take_value();
    pacer_started_ = true;
}

void HaikuSurfaceHost::stop() noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        stopping_ = true;
    }
    changed_.notify_all();
    if (pacer_started_) {
        pacer_.request_stop();
        // stxc-wait: join stopped above: stopping_ under the mutex, changed_ notified, request_stop
        static_cast<void>(pacer_.join());
        pacer_started_ = false;
    }
    if (window_ != nullptr) {
        if ((*window_).Lock()) {
            (*window_).allow_quit();
            // Quit ends the window's loop (or, never shown, deletes it) and
            // the bitmap the view draws goes after it.
            (*window_).Quit();
        }
        window_ = nullptr;
        view_ = nullptr;
    }
    bitmap_.reset();
    if (application_started_) {
        {
            const stxlib::ScopedLock lock(mutex_);
            if (application_ != nullptr) {
                (*application_).allow_quit();
                static_cast<void>((*application_).PostMessage(B_QUIT_REQUESTED));
            }
        }
        // stxc-wait: join stopped above: B_QUIT_REQUESTED posted with the quit allowed, so Run returns
        static_cast<void>(application_thread_.join());
        application_started_ = false;
    }
}

surface_detail::SurfaceHostStart HaikuSurfaceHost::start() {
    surface_detail::SurfaceHostStart started{};
    started.scale = 1.0;
    const BRect bounds = (*view_).Bounds();
    started.extent = Size{static_cast<double>(bounds.Width()) + 1.0, static_cast<double>(bounds.Height()) + 1.0};
    // Haiku's decorator frames the window: the primary window fills it.
    started.primary_framed = false;
    return started;
}

surface_detail::SurfaceView HaikuSurfaceHost::acquire_surface(const std::uint32_t width, const std::uint32_t height) {
    surface_detail::SurfaceView view{};
    if (width == 0U || height == 0U) {
        return view;
    }
    OwnedBitmap next =
        make_bitmap(BRect(0.0F, 0.0F, static_cast<float>(width) - 1.0F, static_cast<float>(height) - 1.0F));
    if (!next || (*next).InitCheck() != B_OK || (*next).Bits() == nullptr) {
        return view;
    }
    // The view draws the new bitmap from here; the old one goes once the
    // window's thread can no longer be drawing it.
    OwnedBitmap previous = std::move(bitmap_);
    if ((*window_).Lock()) {
        (*view_).set_bitmap(next.get());
        (*window_).Unlock();
    }
    bitmap_ = std::move(next);
    previous.reset();
    view.pixels = static_cast<std::uint8_t*>((*bitmap_).Bits());
    view.row_bytes = static_cast<std::size_t>((*bitmap_).BytesPerRow());
    view.width = width;
    view.height = height;
    view_width_ = width;
    view_height_ = height;
    return view;
}

surface_detail::SurfacePresentResult HaikuSurfaceHost::present(
    const std::span<const surface_detail::SurfaceDeviceRect> damage,
    const std::span<const surface_detail::SurfaceMove> moves) {
    if (!bitmap_ || !(*window_).Lock()) {
        return surface_detail::SurfacePresentResult::failed;
    }
    if (!shown_) {
        // The first present: the bitmap holds the whole first frame, so the
        // window shows it at once (its first Draw is the bitmap).
        shown_ = true;
        (*window_).Show();
        (*window_).Unlock();
        return surface_detail::SurfacePresentResult::presented;
    }
    // The moves first, in order: app_server moves what the view shows
    // (CopyBits, as XCopyArea on X11), so only the exposed bands and the
    // damage are drawn from the bitmap.
    for (const surface_detail::SurfaceMove& move : moves) {
        const surface_detail::SurfaceDeviceRect& from = move.source;
        if (from.empty()) {
            continue;
        }
        const BRect source(static_cast<float>(from.left), static_cast<float>(from.top),
                           static_cast<float>(from.right - 1), static_cast<float>(from.bottom - 1));
        const BRect destination(static_cast<float>(from.left + move.dx), static_cast<float>(from.top + move.dy),
                                static_cast<float>(from.right - 1 + move.dx),
                                static_cast<float>(from.bottom - 1 + move.dy));
        (*view_).CopyBits(source, destination);
    }
    for (const surface_detail::SurfaceDeviceRect& rect : damage) {
        const std::int32_t left = std::max(rect.left, 0);
        const std::int32_t top = std::max(rect.top, 0);
        const std::int32_t right = std::min(rect.right, static_cast<std::int32_t>(view_width_));
        const std::int32_t bottom = std::min(rect.bottom, static_cast<std::int32_t>(view_height_));
        if (right <= left || bottom <= top) {
            continue;
        }
        const BRect area(static_cast<float>(left), static_cast<float>(top), static_cast<float>(right - 1),
                         static_cast<float>(bottom - 1));
        (*view_).DrawBitmapAsync(bitmap_.get(), area, area);
    }
    (*view_).Flush();
    (*window_).Unlock();
    return surface_detail::SurfacePresentResult::presented;
}

void HaikuSurfaceHost::want_frames(const bool wanted) {
    {
        const stxlib::ScopedLock lock(mutex_);
        frames_wanted_ = wanted;
    }
    changed_.notify_all();
}

void HaikuSurfaceHost::set_title(const std::string_view title) {
    const std::string text(title);
    if (window_ != nullptr && (*window_).Lock()) {
        (*window_).SetTitle(text.c_str());
        (*window_).Unlock();
    }
}

void HaikuSurfaceHost::set_cursor(const CursorKind cursor) {
    BCursorID id = B_CURSOR_ID_SYSTEM_DEFAULT;
    switch (cursor) {
    case CursorKind::text:
        id = B_CURSOR_ID_I_BEAM;
        break;
    case CursorKind::hand:
        id = B_CURSOR_ID_FOLLOW_LINK;
        break;
    case CursorKind::crosshair:
        id = B_CURSOR_ID_CROSS_HAIR;
        break;
    case CursorKind::resize_horizontal:
        id = B_CURSOR_ID_RESIZE_EAST_WEST;
        break;
    case CursorKind::resize_vertical:
        id = B_CURSOR_ID_RESIZE_NORTH_SOUTH;
        break;
    case CursorKind::resize_diagonal_down:
        id = B_CURSOR_ID_RESIZE_NORTH_WEST_SOUTH_EAST;
        break;
    case CursorKind::resize_diagonal_up:
        id = B_CURSOR_ID_RESIZE_NORTH_EAST_SOUTH_WEST;
        break;
    case CursorKind::wait:
        id = B_CURSOR_ID_PROGRESS;
        break;
    case CursorKind::forbidden:
        id = B_CURSOR_ID_NOT_ALLOWED;
        break;
    case CursorKind::help:
        id = B_CURSOR_ID_HELP;
        break;
    // arrow, and a value outside the set.
    default:
        break;
    }
    const BCursor shape(id);
    if (window_ != nullptr && (*window_).Lock()) {
        (*view_).SetViewCursor(&shape, true);
        (*window_).Unlock();
    }
}

void HaikuSurfaceHost::write_clipboard(const std::string_view text) {
    if (be_clipboard == nullptr || !(*be_clipboard).Lock()) {
        return;
    }
    (*be_clipboard).Clear();
    BMessage* const data = (*be_clipboard).Data();
    if (data != nullptr) {
        static_cast<void>((*data).AddData("text/plain", B_MIME_TYPE, text.data(), static_cast<ssize_t>(text.size())));
        static_cast<void>((*be_clipboard).Commit());
    }
    (*be_clipboard).Unlock();
}

bool HaikuSurfaceHost::pacer_wake(const void* const context) noexcept {
    const HaikuSurfaceHost& host = *static_cast<const HaikuSurfaceHost*>(context);
    return host.frames_wanted_ || host.stopping_;
}

bool HaikuSurfaceHost::pacer_stopping(const void* const context) noexcept {
    const HaikuSurfaceHost& host = *static_cast<const HaikuSurfaceHost*>(context);
    return host.stopping_;
}

void HaikuSurfaceHost::pacer_loop() {
    for (;;) {
        {
            stxlib::ScopedLock lock(mutex_);
            // stxc-wait: worker-idle frames wanted or stopping_, both under mutex_; stop sets stopping_ and notifies
            changed_.wait(lock, &HaikuSurfaceHost::pacer_wake, this);
            if (stopping_) {
                return;
            }
        }
        surface_detail::SurfaceInputRecord frame{};
        frame.kind = surface_detail::SurfaceInputKind::frame;
        static_cast<void>(queue_.post(std::move(frame)));
        {
            stxlib::ScopedLock lock(mutex_);
            // stxc-wait: worker-idle the frame interval, ended early by stopping_ under mutex_
            static_cast<void>(changed_.wait_for(lock, &HaikuSurfaceHost::pacer_stopping, this,
                                                stxlib::Duration::milliseconds(frame_interval_ms)));
            if (stopping_) {
                return;
            }
        }
    }
}

} // namespace gui_forms::host::haiku_detail

namespace gui_forms::host {

HostCapabilities haiku_capabilities() {
    const HostCapabilities capabilities{
        HostCapabilities::current_protocol_version, "haiku",
        HostCapability::lifecycle | HostCapability::scheduled_wake | HostCapability::pointer_input |
            HostCapability::keyboard_input | HostCapability::cursor | HostCapability::clipboard |
            HostCapability::runtime_windows | HostCapability::window_frames | HostCapability::transient_surfaces,
        pc_key_map()};
    return capabilities;
}

std::int32_t run_haiku_application(std::vector<SurfaceApplicationWindow> windows,
                                   SurfaceApplicationOptions application) {
    haiku_detail::HaikuSurfaceHost host;
    host.open();
    const std::int32_t code =
        surface_detail::run_surface_application(host, std::move(windows), std::move(application));
    host.stop();
    return code;
}

} // namespace gui_forms::host
