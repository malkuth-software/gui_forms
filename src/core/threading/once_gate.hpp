#pragma once

// A once gate: work that one thread runs once, the first to ask, while any
// other asking meanwhile waits for that gate alone (a font face's read, a
// font pack group's decode, a light-plane bake's read). Lifted unchanged
// from bundled_font_set.cpp (security round 5) so every once-per-name read
// shares one gate and one proof (proofs/genmc/gui_forms_font_once.c,
// obligation gui_forms.bundledfontset.face_once_weak_memory).
//
// States: open (nothing done, or the last try threw), running (one thread
// runs the work), done. enter_gate's acquire on done makes what the running
// thread wrote before GateRun::finish's release visible to every later
// asker, so a result written under the gate is read with no lock.
//
// Waits: a thread finding the gate running waits on the word until the
// running thread finishes or reopens it (GateRun's destructor, also when
// the work unwinds). The wait is bounded by that one piece of work; nothing
// it waits on waits on the waiter.

#include <stxlib/atomic_word.hpp>

#include <cstdint>

namespace gui_forms::detail {

inline constexpr std::uint32_t gate_open = 0U;
inline constexpr std::uint32_t gate_running = 1U;
inline constexpr std::uint32_t gate_done = 2U;

// True when the caller is to run the gate's work (it then finishes the gate
// or opens it again, GateRun); false once the work is done.
inline bool enter_gate(stxlib::AtomicWord& state) noexcept {
    for (;;) {
        std::uint32_t seen = state.load(stxlib::MemoryOrder::acquire);
        if (seen == gate_done) return false;
        if (seen == gate_open) {
            if (state.compare_exchange(seen, gate_running, stxlib::MemoryOrder::acquire,
                                       stxlib::MemoryOrder::acquire)) {
                return true;
            }
            continue;
        }
        // stxc-wait: lock the running thread's work ends it (GateRun finishes or reopens the gate, also on unwinding)
        static_cast<void>(state.wait(gate_running, stxlib::MemoryOrder::acquire));
    }
}

// Whether the gate's work is done, read with acquire and no wait.
[[nodiscard]] inline bool gate_finished(const stxlib::AtomicWord& state) noexcept {
    const bool done = state.load(stxlib::MemoryOrder::acquire) == gate_done;
    return done;
}

// A gate the caller entered: opened again if the work unwinds (the next
// request tries again), finished by name once the work is kept.
class GateRun final {
public:
    explicit GateRun(stxlib::AtomicWord& state) noexcept : state_(&state) {}
    GateRun(const GateRun&) = delete;
    GateRun& operator=(const GateRun&) = delete;
    ~GateRun() {
        if (finished_) return;
        (*state_).store(gate_open, stxlib::MemoryOrder::release);
        (*state_).notify_all();
    }
    void finish() noexcept {
        finished_ = true;
        (*state_).store(gate_done, stxlib::MemoryOrder::release);
        (*state_).notify_all();
    }

private:
    stxlib::AtomicWord* state_;
    bool finished_{};
};

} // namespace gui_forms::detail
