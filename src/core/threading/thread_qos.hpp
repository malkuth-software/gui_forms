#ifndef GUI_FORMS_CORE_THREADING_THREAD_QOS_HPP
#define GUI_FORMS_CORE_THREADING_THREAD_QOS_HPP

// The scheduling class of a library thread that renders user interface (a
// sub-surface's thread): the inventory pacing design note's QoS fix. STXlib
// starts threads at the host's default class (stxlib::Thread::start takes
// none), so the thread asks for its own class first thing in its entry.

namespace gui_forms::detail {

// Asks the host to schedule the calling thread as interactive work:
// - macOS: QOS_CLASS_USER_INTERACTIVE (pthread_set_qos_class_self_np), so
//   the scheduler keeps it on performance cores like the main thread;
// - Windows: THREAD_PRIORITY_ABOVE_NORMAL, and out of power throttling
//   (EcoQoS) where the SDK declares it, so it is not parked on efficiency
//   cores;
// - Linux and others: nothing. Linux has no per-thread QoS class, and a
//   higher priority (a negative nice value) needs a privilege a program
//   does not have.
// A refusal leaves the thread at its class; nothing is reported, since the
// thread renders correctly either way, only slower.
void raise_thread_to_user_interactive() noexcept;

} // namespace gui_forms::detail

#endif
