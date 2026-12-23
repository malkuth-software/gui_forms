#include "../../../core/collections/array.hpp"
#include "../../../core/collections/vector.hpp"
#include "pages.hpp"
#include "gui_forms/controls/h_scroll_bar.hpp"
#include "gui_forms/controls/progress_bar.hpp"
#include "gui_forms/controls/range_control_values.hpp"
#include "gui_forms/controls/timeline_strip.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/controls/v_scroll_bar.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "ranges-and-progress_form.hpp"
#include <cstddef>
#include <cstdint>

namespace gui_forms::gallery::pages {

// Owns the ranges page: the controls demo/pages/ranges-and-progress.form
// describes, and their behaviour. One application-owned level drives every range control on the page: the
// three TrackBars, both ScrollBars, all six ProgressBars and the SweepScope
// (the instruments package's level scope) bind the same
// Value<double>, so any user drag moves them all without a copy chain. The
// owner observes the state event (every change) and the input-only `scroll`
// events (user gestures) separately, as the state/input table requires.
class RangesPage final : public gui_forms::Component {
public:
    RangesPage(const std::shared_ptr<Surface>& body,
               const std::shared_ptr<PageContext>& context) {
        document_.initialize_component(*this);
        mount_document(body);
        connect_sliders();
        connect_progress(context);
        (*document_.gallery_ranges_scope).bind(level_);
        on(level_.changed(), *this, &RangesPage::on_level_changed);
        on_level_changed(level_.get());
    }

private:
    static constexpr std::array<std::string_view, 3> track_names{
        "Classic ticks", "Filled rail", "Compact rail"};
    static constexpr std::int32_t horizontal_source = 3;
    static constexpr std::int32_t vertical_source = 4;

    void mount_document(const std::shared_ptr<Surface>& body) {
        // The document's root is a declared boundary only: its children move
        // into the shell's page body, a design surface of the same 1000 x 660
        // size, where each is placed by its bounds in design coordinates. The
        // copy of the child list keeps the iteration valid while the root
        // shrinks.
        Control& root = *document_.gallery_ranges_document;
        mount_form_children(root, *body);
        shared_ = document_.gallery_ranges_shared;
    }

    void connect_sliders() {
        const stx::Array<std::shared_ptr<TrackBar>, 3> tracks{
            document_.gallery_ranges_slider_0, document_.gallery_ranges_slider_1,
            document_.gallery_ranges_slider_2};
        std::size_t next_tracks_position = 0;
        for (const std::shared_ptr<TrackBar>& tracks_item : tracks.view()) {
            const std::size_t index = next_tracks_position;
            ++next_tracks_position;
            (*tracks_item).bind(level_);
            on((*tracks_item).scroll(), *this, &RangesPage::on_scroll, static_cast<std::int32_t>(index));
        }
        HScrollBar& horizontal = *document_.gallery_ranges_scroll_horizontal;
        horizontal.bind(level_);
        on(horizontal.scroll(), *this, &RangesPage::on_scroll, horizontal_source);
        VScrollBar& vertical = *document_.gallery_ranges_scroll_vertical;
        vertical.bind(level_);
        on(vertical.scroll(), *this, &RangesPage::on_scroll, vertical_source);
        connect_timeline();
    }

    // The TimelineStrip beside the vertical bar: the page is the subject and
    // owns the sections (a year's months over the bar's 0 to 100); the strip
    // follows only the bar.
    void connect_timeline() {
        const stx::Array<TimelineLabel, 6> months{{{.position = 0.0, .text = "Jan"},
                                                   {.position = 100.0 / 6.0, .text = "Mar"},
                                                   {.position = 200.0 / 6.0, .text = "May"},
                                                   {.position = 50.0, .text = "Jul"},
                                                   {.position = 400.0 / 6.0, .text = "Sep"},
                                                   {.position = 500.0 / 6.0, .text = "Nov"}}};
        TimelineStrip& timeline = *document_.gallery_ranges_scroll_timeline;
        timeline.follow(document_.gallery_ranges_scroll_vertical);
        timeline.set_labels(months);
    }

    void connect_progress(const std::shared_ptr<PageContext>& context) {
        const stx::Array<std::shared_ptr<ProgressBar>, 6> bars{
            document_.gallery_ranges_progress_0, document_.gallery_ranges_progress_1,
            document_.gallery_ranges_progress_2, document_.gallery_ranges_progress_3,
            document_.gallery_ranges_progress_4, document_.gallery_ranges_progress_5};
        (*bars.at<3>()).animation_period = std::chrono::milliseconds(2400);
        (*bars.at<4>()).animation_period = std::chrono::milliseconds(850);
        (*bars.at<5>()).animation_period = std::chrono::milliseconds(1250);
        std::size_t next_bars_position = 0;
        for (const std::shared_ptr<ProgressBar>& bars_item : bars.view()) {
            const std::size_t index = next_bars_position;
            ++next_bars_position;
            (*bars_item).bind(level_);
            if (index >= 2U) {
                animated_.append_or_throw(bars_item);
            }
        }
        follow_motion_policy((*context).motion_policy());
        on((*context).motion_policy_changed, *this, &RangesPage::follow_motion_policy);
    }

    // The shell's motion policy (the status strip's live-motion switch)
    // reaches the animated styles.
    void follow_motion_policy(const MotionPolicy policy) {
        for (const std::shared_ptr<ProgressBar>& bar : animated_.view()) {
            (*bar).motion_policy = policy;
        }
    }

    // State: fires for every change of the shared level, user or programmatic.
    void on_level_changed(const double value) {
        level_text_ = "Value<double> level = " + std::to_string(static_cast<std::int32_t>(value)) +
                      " · bound to 3 TrackBars, 2 ScrollBars, 6 ProgressBars, 1 SweepScope";
        publish_status();
    }

    // Input: fires only for the user's gesture on the originating control.
    void on_scroll(const std::int32_t source, const RangeScrollEvent& event) {
        input_text_ = " · last input: " + source_name(source) + " (" +
                      std::string(range_action_name(event.action)) + ")";
        publish_status();
    }

    void publish_status() {
        if (shared_) {
            (*shared_).text = level_text_ + input_text_;
        }
    }

    [[nodiscard]] static std::string source_name(const std::int32_t source) {
        if (source == horizontal_source) {
            return "horizontal ScrollBar";
        }
        if (source == vertical_source) {
            return "vertical ScrollBar";
        }
        if (source >= 0 && static_cast<std::size_t>(source) < track_names.size()) {
            return std::string(track_names[static_cast<std::size_t>(source)]);
        }
        return "range control";
    }

    [[nodiscard]] static std::string_view range_action_name(const RangeAction action) {
        switch (action) {
        case RangeAction::small_decrement: return "small decrement";
        case RangeAction::small_increment: return "small increment";
        case RangeAction::large_decrement: return "large decrement";
        case RangeAction::large_increment: return "large increment";
        case RangeAction::first: return "first";
        case RangeAction::last: return "last";
        case RangeAction::thumb_track: return "thumb track";
        case RangeAction::thumb_position: return "thumb position";
        }
        return "input";
    }

    // Owns the document's controls; the shell's page body holds them too once
    // mount_document() has moved them there.
    RangesDocument<RangesPage> document_{};
    Value<double> level_{52.0};
    std::shared_ptr<Label> shared_;
    // The bars whose style moves on its own.
    stx::Vector<std::shared_ptr<ProgressBar>> animated_;
    std::string level_text_;
    std::string input_text_;
};

void add_ranges(const std::shared_ptr<Surface>& page,
                const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<RangesPage>(page, context));
}

} // namespace gui_forms::gallery::pages
