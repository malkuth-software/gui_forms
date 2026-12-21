#pragma once
// AudioClip's private makers, for clip.cpp's loaders and the mixer
// (mixer.cpp), which converts a clip to its own rate once and keeps the copy
// as another AudioClip, charged to the same live-clip budget.
#include "gui_forms/audio/audio.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gui_forms {

struct AudioClipAccess final {
    // The clip at `rate`: `clip` itself when the rates agree, else a converted
    // copy (stxlib::audio::convert_rate, clamped to [-1,1]). quota_exceeded
    // past the clip budget, allocation_failed, invalid_value for a rate
    // outside audio_minimum_rate to audio_maximum_rate.
    [[nodiscard]] static AudioClipResult at_rate(const std::shared_ptr<const AudioClip>& clip, std::uint32_t rate);
    // Frames of clip a rate allows: 600 seconds at every rate.
    [[nodiscard]] static std::uint64_t maximum_frames(std::uint32_t rate) noexcept;
    // A clip over `samples` (from detail::library_allocate) whose `charged`
    // bytes are already charged to the budget. On success the clip owns both;
    // on allocation_failed neither is taken.
    [[nodiscard]] static AudioClipResult publish(float* samples, std::size_t sample_count, std::uint32_t rate,
                                                 std::uint64_t charged) noexcept;
};

}
