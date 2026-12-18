// The graphics presenter (graphics_presenter.hpp).

#include "gui_forms/graphics/graphics_presenter/graphics_presenter.hpp"

#include "gui_forms/live_surface/write_lease/live_surface_write_lease.hpp"

#include <stxlib/vector.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms::graphics {
namespace {

[[nodiscard]] std::uint64_t microseconds_since(std::chrono::steady_clock::time_point start) noexcept {
    const std::chrono::steady_clock::duration spent = std::chrono::steady_clock::now() - start;
    const std::int64_t count = std::chrono::duration_cast<std::chrono::microseconds>(spent).count();
    return count < 0 ? 0U : static_cast<std::uint64_t>(count);
}

[[nodiscard]] Rect bounds_of(std::span<const Rect> rectangles) noexcept {
    Rect united{};
    bool any = false;
    for (const Rect& rect : rectangles) {
        if (rect.empty()) {
            continue;
        }
        united = any ? Rect::united(united, rect) : rect;
        any = true;
    }
    return united;
}

[[nodiscard]] GraphicsTarget target_of(LiveSurfaceWriteLease& lease) noexcept {
    const std::span<std::byte> pixels = unchecked_view(lease.pixels());
    const GraphicsTarget target{pixels, lease.width(), lease.height(), static_cast<std::size_t>(lease.row_bytes())};
    return target;
}

} // namespace

bool GraphicsPresenter::resize(std::uint32_t width, std::uint32_t height) {
    LiveSurfaceDescription description{};
    description.width = std::max<std::uint32_t>(width, 1U);
    description.height = std::max<std::uint32_t>(height, 1U);
    description.pixel_format = native_live_surface_pixel_format();
    description.opaque = true;
    if (!surface_) {
        surface_ = LiveSurface::create(description);
    } else if (!(*surface_).reconfigure(description)) {
        return false;
    }
    if (description.width != width_ || description.height != height_) {
        // A new configuration: no buffer holds a frame of it.
        kept_ = std::array<KeptFrame, kept_frames>{};
        next_kept_ = 0U;
    }
    width_ = description.width;
    height_ = description.height;
    return true;
}

void GraphicsPresenter::keep(std::uint64_t generation, bool whole, std::span<const Rect> damage) noexcept {
    KeptFrame& frame = kept_[next_kept_];
    frame.generation = generation;
    frame.whole = whole || damage.size() > frame.rectangles.size();
    frame.count = frame.whole ? 0U : damage.size();
    for (std::size_t index = 0U; index < frame.count; ++index) {
        frame.rectangles[index] = damage[index];
    }
    next_kept_ = (next_kept_ + 1U) % kept_frames;
}

GraphicsPresented GraphicsPresenter::present(GraphicsScene& scene) {
    GraphicsPresented result{};
    if (!surface_) {
        result.outcome = GraphicsPresentOutcome::failed;
        result.check = GraphicsCheck::invalid_target;
        return result;
    }
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    scene.set_extent(width_, height_);
    const GraphicsCheck settled = scene.settle();
    if (settled != GraphicsCheck::ok) {
        result.outcome = GraphicsPresentOutcome::failed;
        result.check = settled;
        return result;
    }
    const std::span<const Rect> damage = scene.damage();
    if (damage.empty()) {
        result.outcome = GraphicsPresentOutcome::unchanged;
        return result;
    }
    LiveSurfaceWriteLease lease = (*surface_).try_acquire_write(false);
    if (!lease) {
        // The damage stays in the scene for the next try.
        result.outcome = GraphicsPresentOutcome::no_buffer;
        return result;
    }
    const Rect whole_rect{0.0, 0.0, static_cast<double>(width_), static_cast<double>(height_)};
    const bool whole_now = damage.size() == 1U && damage[0] == whole_rect;
    // What the buffer lacks: everything published after its own frame.
    const std::uint64_t held = lease.held_generation();
    const std::uint64_t latest = lease.latest_generation();
    bool repair_whole = held == 0U || whole_now;
    stxlib::Vector<Rect>& repair = repair_;
    repair.clear();
    if (!repair_whole) {
        std::uint64_t covered = 0U;
        for (const KeptFrame& frame : kept_) {
            if (frame.generation <= held || frame.generation > latest) {
                continue;
            }
            covered = covered + 1U;
            if (frame.whole) {
                repair_whole = true;
                break;
            }
            for (std::size_t index = 0U; index < frame.count; ++index) {
                if (repair.push_copy(frame.rectangles[index]).failed()) {
                    repair_whole = true;
                }
            }
        }
        // A frame between the buffer's and the newest that is no longer kept.
        repair_whole = repair_whole || covered != latest - held;
    }
    for (const Rect& rect : damage) {
        if (!repair_whole && repair.push_copy(rect).failed()) {
            repair_whole = true;
        }
    }
    // The same moving edge can recur in several missed generations.
    // Remove contained repairs and coalesce overlapping runs whose union
    // costs no more than drawing both. A dense repair draws only once.
    if (!repair_whole) {
        const double limit = whole_rect.width * whole_rect.height;
        double cost = 0.0;
        std::size_t used = 0U;
        for (std::size_t index = 0U; index < repair.count(); ++index) {
            Rect candidate = repair[index];
            std::size_t at = 0U;
            while (at < used) {
                const Rect old = repair[at];
                const Rect both = Rect::united(old, candidate);
                if (both.area() <= old.area() + candidate.area()) {
                    candidate = both;
                    cost -= old.area();
                    --used;
                    repair[at] = repair[used];
                    at = 0U;
                } else {
                    ++at;
                }
            }
            repair[used] = candidate;
            ++used;
            cost += candidate.area();
            if (cost >= limit) {
                repair_whole = true;
                break;
            }
        }
        while (repair.count() > used) {
            repair.remove_last();
        }
    }
    const GraphicsTarget target = target_of(lease);
    const std::span<const Rect> region =
        repair_whole ? std::span<const Rect>(&whole_rect, 1U) : std::span<const Rect>(repair.begin(), repair.count());
    const GraphicsCheck drawn = scene.render(target, region, result.statistics);
    if (drawn != GraphicsCheck::ok) {
        lease.abandon();
        result.outcome = GraphicsPresentOutcome::failed;
        result.check = drawn;
        return result;
    }
    result.draw_microseconds = microseconds_since(start);
    const Rect published = whole_now ? whole_rect : bounds_of(damage);
    result.generation = lease.publish(published);
    keep(result.generation, whole_now, damage);
    scene.take_damage();
    result.outcome = GraphicsPresentOutcome::published;
    result.check = settled;
    return result;
}

namespace {

// GraphicsScene3D as a whole-frame source.
class Scene3DSource final : public GraphicsFrameSource {
public:
    explicit Scene3DSource(GraphicsScene3D& scene) noexcept : scene_(scene) {}
    [[nodiscard]] bool changed() const override { return scene_.changed(); }
    [[nodiscard]] GraphicsCheck draw(const GraphicsTarget& target, GraphicsStatistics& statistics) override {
        return scene_.render(target, statistics);
    }

private:
    GraphicsScene3D& scene_;
};

} // namespace

GraphicsPresented GraphicsPresenter::present(GraphicsScene3D& scene) {
    Scene3DSource source(scene);
    return present(source);
}

GraphicsPresented GraphicsPresenter::present(GraphicsFrameSource& source) {
    GraphicsPresented result{};
    if (!surface_) {
        result.outcome = GraphicsPresentOutcome::failed;
        result.check = GraphicsCheck::invalid_target;
        return result;
    }
    if (!source.changed()) {
        return result;
    }
    LiveSurfaceWriteLease lease = (*surface_).try_acquire_write(false);
    if (!lease) {
        result.outcome = GraphicsPresentOutcome::no_buffer;
        return result;
    }
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const GraphicsTarget target = target_of(lease);
    const GraphicsCheck drawn = source.draw(target, result.statistics);
    if (drawn != GraphicsCheck::ok) {
        lease.abandon();
        result.outcome = GraphicsPresentOutcome::failed;
        result.check = drawn;
        return result;
    }
    result.draw_microseconds = microseconds_since(start);
    result.generation = lease.publish(Rect{});
    keep(result.generation, true, std::span<const Rect>());
    result.outcome = GraphicsPresentOutcome::published;
    return result;
}

} // namespace gui_forms::graphics
