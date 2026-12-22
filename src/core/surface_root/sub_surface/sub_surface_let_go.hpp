#ifndef GUI_FORMS_CORE_SURFACE_ROOT_SUB_SURFACE_SUB_SURFACE_LET_GO_HPP
#define GUI_FORMS_CORE_SURFACE_ROOT_SUB_SURFACE_SUB_SURFACE_LET_GO_HPP

// What a sub-surface content ends at once when STXlib lets its ManagedThread
// run go unreclaimed (abandoned outside a safe point, or crashed): the
// guarantees other threads rely on, which must not wait for a reclaim that
// may never come (C content: its registry domain goes stale, its posts are
// dropped). The content makes it on the owner's thread, on the process
// heap, and names it through its private let_go_hook (sub_surface.hpp);
// SubSurfaceThread keeps it on the channel and runs it, once, at the
// owner's first look at the let-go run (SubSurfaceThread::state).
//
// It runs while the run may still be running: what it touches is shared
// with the run's thread through atomics or the locks it takes, and it must
// agree with the content's own end (the destructor, or abandoned() on the
// run's root) so that exactly one of them ends each thing.

namespace gui_forms::detail {

class SubSurfaceLetGo {
public:
    SubSurfaceLetGo() = default;
    virtual ~SubSurfaceLetGo() = default;
    SubSurfaceLetGo(const SubSurfaceLetGo&) = delete;
    SubSurfaceLetGo& operator=(const SubSurfaceLetGo&) = delete;
    SubSurfaceLetGo(SubSurfaceLetGo&&) = delete;
    SubSurfaceLetGo& operator=(SubSurfaceLetGo&&) = delete;

    // On the owner's thread, at most once; it must not block on the run.
    virtual void let_go() noexcept = 0;
};

} // namespace gui_forms::detail

#endif
