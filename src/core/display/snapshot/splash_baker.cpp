#include "splash_baker.hpp"

#include <system_error>
#include "../../threading/start_thread.hpp"
#include "../../failure/fail_fast.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms::detail {

namespace {

// The installed baker; UI thread only (SplashBakerInstallation).
SplashBakerSlot installed_baker{};
std::uint64_t installations{};

} // namespace

SplashBaker::SplashBaker(std::unique_ptr<SplashBakeRasterFactory> factory) : factory_(std::move(factory)) {
    if (!factory_) {
        throw std::invalid_argument("SplashBaker requires a raster factory");
    }
    // Started last, when every member it reads exists. Where the host has
    // no threads (the static web build: STXlib's Thread::start refuses),
    // the baker paints each bake on the UI thread as it is submitted, with
    // a raster it makes at the first; take() finds it finished.
    try {
        worker_ = start_library_thread(&SplashBaker::worker_main, this, "SplashBaker could not start its worker");
    } catch (const std::system_error&) {
        inline_bakes_ = true;
    }
}

SplashBaker::~SplashBaker() {
    {
        const stxlib::ScopedLock lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    join_library_thread(worker_);
}

void SplashBaker::worker_main(const stxlib::StopSignal& stop, void* const context) noexcept {
    // The baker's own stopping_ ends the loop; STXlib ends the thread's
    // records after this returns.
    static_cast<void>(stop);
    // A thread's entry is an exception edge (STXC-EXC): a failure the bake
    // loop lets out is reported and ends
    // the process instead of std::terminate without a report.
    call_failing_fast("splash_baker.worker", &SplashBaker::run, *static_cast<SplashBaker*>(context));
}

bool SplashBaker::work_or_stop(const void* const context) noexcept {
    const SplashBaker& baker = *static_cast<const SplashBaker*>(context);
    return baker.stopping_ || !baker.waiting_.empty();
}

SplashBakeTicket SplashBaker::submit(std::shared_ptr<const DisplaySnapshot> snapshot) {
    if (!snapshot) {
        throw std::invalid_argument("SplashBaker::submit requires a snapshot");
    }
    // Zero means idle. Never give an old ticket a second identity.
    if (next_ticket_ == UINT64_MAX) {
        throw std::overflow_error("SplashBaker ticket space exhausted");
    }
    std::optional<Job> evicted{};
    const SplashBakeTicket ticket{next_ticket_};
    ++next_ticket_;
    {
        const stxlib::ScopedLock lock(mutex_);
        if (waiting_.full()) {
            // Record refusal before removing anything. Allocation failure
            // preserves the queued jobs. Release the snapshot after unlock.
            const std::optional<SplashBakeTicket> oldest = waiting_.oldest();
            if (refused_.push_copy(*oldest).failed()) {
                throw std::bad_alloc();
            }
            evicted = waiting_.pop();
        }
        Job job{};
        job.ticket = ticket;
        job.snapshot = std::move(snapshot);
        if (!inline_bakes_ && !waiting_.push(std::move(job))) {
            fail_fast("splash.submit", "reserved lane unavailable");
        }
        if (inline_bakes_) {
            evicted = std::move(job);
        }
    }
    if (inline_bakes_) {
        // No worker: painted here, as the worker would, and published.
        if (!inline_raster_made_) {
            inline_raster_made_ = true;
            try {
                inline_raster_ = (*factory_).make();
            } catch (const std::exception&) {
                inline_raster_.reset();
            }
        }
        std::shared_ptr<const PartRaster> baked = paint(inline_raster_.get(), *evicted);
        std::optional<Done> retired{};
        {
            const stxlib::ScopedLock lock(mutex_);
            retired = publish_locked(Done{ticket, std::move(baked)});
        }
        return ticket;
    }
    wake_.notify_one();
    return ticket;
}

SplashBakeOutcome SplashBaker::take(const SplashBakeTicket ticket) {
    SplashBakeOutcome outcome{};
    const stxlib::ScopedLock lock(mutex_);
    std::optional<Done> done = finished_.take(ticket);
    if (done) {
        outcome.raster = std::move((*done).raster);
        outcome.state = outcome.raster ? SplashBakeState::finished : SplashBakeState::refused;
        return outcome;
    }
    const SplashBakeTicket* const found = std::find(refused_.begin(), refused_.end(), ticket);
    if (found != refused_.end()) {
        const std::size_t index = static_cast<std::size_t>(found - refused_.begin());
        refused_.erase(index);
        outcome.state = SplashBakeState::refused;
        return outcome;
    }
    if (painting_ == ticket.value) {
        outcome.state = SplashBakeState::pending;
        return outcome;
    }
    if (waiting_.contains(ticket)) {
        outcome.state = SplashBakeState::pending;
    }
    return outcome;
}

std::optional<SplashBaker::Done> SplashBaker::publish_locked(Done done) {
    std::optional<Done> retired{};
    if (finished_.full()) {
        retired = finished_.pop();
    }
    if (!finished_.push(std::move(done))) {
        fail_fast("splash.publish", "reserved lane unavailable");
    }
    return retired;
}

std::shared_ptr<const PartRaster> SplashBaker::paint(SplashBakeRaster* raster, const Job& job) const {
    if (raster == nullptr) {
        return nullptr;
    }
    const DisplaySnapshot& snapshot = *job.snapshot;
    std::shared_ptr<PartRaster> made = PartRaster::create(snapshot.device_extent(), snapshot.scale());
    if (!made) {
        return nullptr;
    }
    // The worker is a subsystem boundary: a renderer failure refuses this
    // bake and leaves the worker running.
    bool painted = false;
    try {
        painted = (*raster).bake(snapshot, (*made).view());
    } catch (const std::exception&) {
        painted = false;
    }
    if (!painted) {
        return nullptr;
    }
    std::shared_ptr<const PartRaster> published = std::move(made);
    return published;
}

void SplashBaker::run() {
    // The warm standby: the raster (its canvas and fonts) is made before any
    // job waits on it. Made, used and destroyed on this thread only.
    std::unique_ptr<SplashBakeRaster> raster;
    try {
        raster = (*factory_).make();
    } catch (const std::exception&) {
        raster.reset();
    }
    while (true) {
        Job job{};
        {
            stxlib::ScopedLock lock(mutex_);
            wake_.wait(lock, &SplashBaker::work_or_stop, this);
            if (stopping_) {
                break;
            }
            std::optional<Job> oldest = waiting_.pop();
            if (!oldest) {
                fail_fast("splash.worker", "wake predicate admitted an empty queue");
            }
            job = std::move(*oldest);
            painting_ = job.ticket.value;
        }
        std::shared_ptr<const PartRaster> baked = paint(raster.get(), job);
        // The snapshot is released here, off the lock.
        job.snapshot.reset();
        std::optional<Done> retired{};
        {
            const stxlib::ScopedLock lock(mutex_);
            painting_ = 0U;
            retired = publish_locked(Done{job.ticket, std::move(baked)});
        }
    }
    // Retire abandoned jobs on the worker. Release each snapshot without
    // holding the mutex, just as for a completed bake.
    while (true) {
        std::optional<Job> dropped{};
        {
            const stxlib::ScopedLock lock(mutex_);
            dropped = waiting_.pop();
        }
        if (!dropped) {
            break;
        }
    }
    raster.reset();
}

SplashBakerSlot current_splash_baker() noexcept {
    return installed_baker;
}

SplashBakerInstallation::SplashBakerInstallation(SplashBaker& baker) noexcept : previous_(installed_baker) {
    ++installations;
    installed_baker.baker = &baker;
    installed_baker.run = installations;
}

SplashBakerInstallation::~SplashBakerInstallation() {
    installed_baker = previous_;
}

} // namespace gui_forms::detail
