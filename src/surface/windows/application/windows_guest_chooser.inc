// A guest's file-open chooser (windows_host.cpp in a guest build only,
// GUI_FORMS_GUEST_BUILD; docs/user/guest-ui.md, "Dialogs").
//
// IFileDialog::Show runs its own modal loop on the calling thread. On the
// embedder's UI thread that would be a nested loop inside the embedder's,
// which a guest never runs. So the chooser runs on a thread of the module's
// own: a single-threaded apartment made for the one chooser and joined
// when it ends. The dialog is owned by the embedder's top-level window (an
// owner on another thread is allowed; the system attaches the two input
// queues while the dialog lives), which Show disables until the dialog
// closes, as a modal chooser does. The embedder's loop keeps running
// throughout. The result is posted to the guest's window
// (guest_chooser_message), whose procedure ends the begun dialog on the
// embedder's thread, the guest's UI thread.
//
// Closing (the guest's window or services going away while the chooser is
// up) posts WM_CLOSE to every window of the chooser's thread, the dialog
// and anything it opened over itself, until the thread finishes, then
// joins it, serving only sent messages meanwhile. The parent is left as
// Show leaves it, enabled again.

// Posted by the chooser's thread to the guest's window when its dialog
// ended; the window's services read the result (WindowsHostServices::
// guest_chooser_answered).
constexpr UINT guest_chooser_message = WM_APP + 0x48U;

// What the chooser's thread is given and gives back. Shared: the UI thread
// writes it before the thread starts and reads `result` after the join; the
// thread writes `thread_id` first and `finished` last.
struct GuestChooserRun final : public gui_forms::LibraryAllocated {
    HostOpenFileDialogRequest request{};
    std::uint64_t request_id{};
    // The embedder's top-level window, the dialog's owner.
    HWND owner{};
    // The guest's window, told when the dialog ended.
    HWND answer_to{};
    HostDialogResult result{};
    std::atomic<DWORD> thread_id{0U};
    std::atomic<bool> finished{false};
};

class GuestFileChooser final {
public:
    GuestFileChooser() noexcept {}
    GuestFileChooser(const GuestFileChooser&) = delete;
    GuestFileChooser& operator=(const GuestFileChooser&) = delete;
    GuestFileChooser(GuestFileChooser&&) = delete;
    GuestFileChooser& operator=(GuestFileChooser&&) = delete;
    ~GuestFileChooser() {
        close();
        static_cast<void>(take());
    }

    // Starts the chooser for `request` (an open-file request: HostServices::
    // begin_dialog passes no other in a guest) over `guest_window`'s
    // top-level window. unsupported without a window; backend_failure when
    // the thread cannot start; modal_limit while one runs.
    [[nodiscard]] HostServiceStatus begin(const HWND guest_window, const HostDialogRequest& request) {
        if (run_ != nullptr) {
            return HostServiceStatus{HostServiceError::modal_limit};
        }
        const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload);
        if (guest_window == nullptr || open == nullptr) {
            return HostServiceStatus{HostServiceError::unsupported};
        }
        const HWND root = GetAncestor(guest_window, GA_ROOT);
        std::unique_ptr<GuestChooserRun> run = std::make_unique<GuestChooserRun>();
        (*run).request = *open;
        (*run).request_id = request.request_id;
        (*run).owner = root != nullptr && root != guest_window ? root : nullptr;
        (*run).answer_to = guest_window;
        stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&GuestFileChooser::chooser_thread, run.get());
        if (started.failed()) {
            return HostServiceStatus{HostServiceError::backend_failure};
        }
        thread_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
        run_ = std::move(run);
        return HostServiceStatus{};
    }

    // On guest_chooser_message: the dialog's result once its thread has
    // finished (joined here), else none (a stale post).
    [[nodiscard]] std::optional<HostDialogResult> take() {
        if (run_ == nullptr || !(*run_).finished.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        // stxc-wait: join the thread stored finished as its last act; close() is the stop that ends its dialog
        static_cast<void>(thread_.join());
        thread_ = stxlib::Thread{};
        std::optional<HostDialogResult> result{std::move((*run_).result)};
        run_.reset();
        return result;
    }

    // Closes a running chooser (cancelled) and waits until its thread has
    // finished; take() then joins it and gives the result.
    void close() noexcept {
        if (run_ == nullptr) {
            return;
        }
        while (!(*run_).finished.load(std::memory_order_acquire)) {
            const DWORD thread_id = (*run_).thread_id.load(std::memory_order_acquire);
            if (thread_id != 0U) {
                static_cast<void>(EnumThreadWindows(thread_id, &GuestFileChooser::close_window, 0));
            }
            // The closing dialog re-enables its owner on this thread, a
            // message sent across threads: those are served while waiting
            // (posted messages stay queued for the embedder's loop), or
            // the two threads would wait on each other.
            static_cast<void>(MsgWaitForMultipleObjectsEx(0U, nullptr, 10U, QS_SENDMESSAGE, 0U));
            MSG sent{};
            static_cast<void>(PeekMessageW(&sent, nullptr, 0U, 0U, PM_NOREMOVE | PM_QS_SENDMESSAGE));
        }
    }

private:
    static BOOL CALLBACK close_window(const HWND window, const LPARAM) noexcept {
        static_cast<void>(PostMessageW(window, WM_CLOSE, 0, 0));
        return TRUE;
    }

    // The chooser's thread: its own apartment, the dialog, the post.
    static void chooser_thread(const stxlib::StopSignal&, void* const context) noexcept {
        GuestChooserRun& run = *static_cast<GuestChooserRun*>(context);
        run.thread_id.store(GetCurrentThreadId(), std::memory_order_release);
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(apartment)) {
            run.result = gui_forms::detail::call_failing_fast("windows.guest_file_chooser", &native_open_dialog,
                                                              run.owner, run.request_id, run.request);
            CoUninitialize();
        } else {
            run.result = path_dialog_failure(run.request_id, HostServiceError::backend_failure);
        }
        // `run` outlives this thread (take and close join before freeing
        // it). A window destroyed meanwhile refuses the post.
        run.finished.store(true, std::memory_order_release);
        static_cast<void>(PostMessageW(run.answer_to, guest_chooser_message, 0, 0));
    }

    std::unique_ptr<GuestChooserRun> run_{};
    stxlib::Thread thread_{};
};
