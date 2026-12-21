#include "pages.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/numeric_up_down.hpp"
#include "playback-desk_form.hpp"

namespace gui_forms::gallery::pages {
namespace {

// The two meters show the contribution of the selected channel. No device
// is opened. Changing inputs recalls each channel's own level and balance.
struct Channel final {
    double gain{72.0};
    double balance{50.0};
    bool muted{};
};

std::string percent(double value) {
    const std::int32_t integer = static_cast<std::int32_t>(std::round(value));
    return std::to_string(integer) + "%";
}

class PlaybackDesk final : public Component {
public:
    explicit PlaybackDesk(Surface& body) {
        view_.initialize_component(*this);
        mount_form_children(*view_.gallery_mix_document, body);
        // All twelve inputs fit the 292-unit well at ordinary text
        // scale, including the two-unit insets above and below them.
        (*view_.gallery_mix_list).item_height = 24.0;
        (*view_.gallery_mix_numeric).set_range(0.0, 100.0);
        (*view_.gallery_mix_list).select_index(0U);
        on((*view_.gallery_mix_list).selection_changed(), *this, &PlaybackDesk::select);
        on((*view_.gallery_mix_link).checked_changed(), *this, &PlaybackDesk::link);
        on((*view_.gallery_mix_gain).value_changed(), *this, &PlaybackDesk::gain);
        on((*view_.gallery_mix_numeric).value_changed(), *this, &PlaybackDesk::gain);
        on((*view_.gallery_mix_pan).value_changed(), *this, &PlaybackDesk::balance);
        on((*view_.gallery_mix_mute).checked_changed(), *this, &PlaybackDesk::mute);
        on((*view_.gallery_mix_center).clicked(), *this, &PlaybackDesk::centre);
        on((*view_.gallery_mix_stereo).checked_changed(), *this, &PlaybackDesk::update);
        on((*view_.gallery_mix_mono).checked_changed(), *this, &PlaybackDesk::update);
        on((*view_.gallery_mix_side).checked_changed(), *this, &PlaybackDesk::update);
        on((*view_.gallery_mix_output).selected_index_changed(), *this, &PlaybackDesk::output);
        on((*view_.gallery_mix_reset).clicked(), *this, &PlaybackDesk::reset);
        on((*view_.gallery_mix_apply).clicked(), *this, &PlaybackDesk::save);
        select();
    }

private:
    void select() {
        const std::size_t choice = (*view_.gallery_mix_list).selected_index().value_or(0U);
        if (choice >= channels_.size()) {
            return;
        }
        selected_ = choice;
        const Channel state = channels_[choice];
        const std::string name = (*view_.gallery_mix_list).items[choice];
        (*view_.gallery_mix_selected).text = name;
        (*view_.gallery_mix_gain).value = state.gain;
        (*view_.gallery_mix_numeric).value = state.gain;
        (*view_.gallery_mix_pan).value = state.balance;
        (*view_.gallery_mix_mute).checked = state.muted;
        update();
    }

    void link() {
        const double level = channels_[selected_].gain;
        if ((*view_.gallery_mix_link).checked.read()) {
            // Pairs are 1/2, 3/4, etc. Gain is shared, balance and
            // mute are properties of the individual microphones.
            const std::size_t other = selected_ ^ 1U;
            channels_[other].gain = level;
        }
        update();
    }

    void gain(double value) {
        const double level = std::round(value);
        if (channels_[selected_].gain == level) {
            return;
        }
        channels_[selected_].gain = level;
        link();
        (*view_.gallery_mix_gain).value = level;
        (*view_.gallery_mix_numeric).value = level;
    }

    void centre() { (*view_.gallery_mix_pan).value = 50.0; }

    void balance(double value) {
        channels_[selected_].balance = value;
        update();
    }

    void mute() {
        channels_[selected_].muted = (*view_.gallery_mix_mute).checked.read();
        update();
    }

    void output() {
        const std::string destination((*view_.gallery_mix_output).selected_text());
        (*view_.gallery_mix_title).text = "Playback   /   " + destination;
        update();
    }

    void update() {
        const Channel state = channels_[selected_];
        const double level = state.muted ? 0.0 : state.gain;
        const double pan = (state.balance - 50.0) / 50.0;
        double left = level * std::min(1.0, 1.0 - pan);
        double right = level * std::min(1.0, 1.0 + pan);
        if ((*view_.gallery_mix_mono).checked.read()) {
            left = (left + right) * 0.5;
            right = left;
        } else if ((*view_.gallery_mix_side).checked.read()) {
            left = std::abs(left - right) * 0.5;
            right = left;
        }
        (*view_.gallery_mix_readout).text = state.muted ? "Muted" : percent(level);
        (*view_.gallery_mix_left).value = left;
        (*view_.gallery_mix_right).value = right;
        (*view_.gallery_mix_left_text).text = percent(left);
        (*view_.gallery_mix_right_text).text = percent(right);
        (*view_.gallery_mix_summary).text = "Preview   ·   Left " + percent(left) + "   /   Right " + percent(right);
    }

    void save() {
        saved_ = channels_;
        (*view_.gallery_mix_summary).text = "Mix saved in memory. Reset recalls the saved channel.";
    }

    void reset() {
        channels_[selected_] = saved_[selected_];
        link();
        select();
    }

    static constexpr std::size_t channel_count = 12U;
    static_assert(channel_count % 2U == 0U);
    std::array<Channel, channel_count> channels_{};
    std::array<Channel, channel_count> saved_{};
    std::size_t selected_{};
    PlaybackDeskDocument<PlaybackDesk> view_{};
};
} // namespace

void add_playback_desk(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<PlaybackDesk>(*page));
}
} // namespace gui_forms::gallery::pages
