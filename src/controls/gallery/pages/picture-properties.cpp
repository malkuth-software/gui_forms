#include "pages.hpp"
#include "composition_support.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/flex_panel.hpp"
#include "gui_forms/controls/numeric_up_down.hpp"
#include "gui_forms/controls/picture_box.hpp"
#include "gui_forms/controls/rating.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "picture-properties_form.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace gui_forms::gallery::pages {
namespace {

struct Proof final {
    std::string title{};
    std::size_t collection{};
    double rating{};
    bool favourite{};
    double width{1600.0};
    double height{1000.0};
    bool proportional{true};
};

std::string whole(double value) {
    const std::int32_t rounded = static_cast<std::int32_t>(std::round(value));
    return std::to_string(rounded);
}

class PictureProperties final : public Component {
public:
    PictureProperties(Surface& body, PageContext& context) {
        view_.initialize_component(*this);
        mount_form_children(*view_.gallery_proof_document, body);
        set_location_arrow(*view_.gallery_proof_prev, false);
        set_location_arrow(*view_.gallery_proof_next, true);
        const ShorePictures pictures = snapshot_artwork(context);
        images_ = {pictures.sunset, pictures.morning, pictures.evening};
        (*view_.gallery_proof_width).set_range(400.0, 1600.0);
        (*view_.gallery_proof_height).set_range(250.0, 1000.0);
        (*view_.gallery_proof_scale).set_range(25.0, 100.0);
        (*view_.gallery_proof_rating).set_range(0.0, 5.0);
        on((*view_.gallery_proof_pick).selected_index_changed(), *this, &PictureProperties::select);
        on((*view_.gallery_proof_prev).clicked(), *this, &PictureProperties::previous);
        on((*view_.gallery_proof_next).clicked(), *this, &PictureProperties::next);
        on((*view_.gallery_proof_title).text_changed(), *this, &PictureProperties::edit);
        on((*view_.gallery_proof_series).selected_index_changed(), *this, &PictureProperties::edit);
        on((*view_.gallery_proof_rating).value_changed(), *this, &PictureProperties::edit);
        on((*view_.gallery_proof_favourite).checked_changed(), *this, &PictureProperties::edit);
        on((*view_.gallery_proof_width).value_changed(), *this, &PictureProperties::width);
        on((*view_.gallery_proof_height).value_changed(), *this, &PictureProperties::height);
        on((*view_.gallery_proof_scale).value_changed(), *this, &PictureProperties::scale);
        on((*view_.gallery_proof_ratio).checked_changed(), *this, &PictureProperties::width);
        on((*view_.gallery_proof_reset).clicked(), *this, &PictureProperties::revert);
        on((*view_.gallery_proof_save).clicked(), *this, &PictureProperties::save);
        select();
    }

private:
    void previous() {
        if (index_ > 0U) (*view_.gallery_proof_pick).selected_index = stxlib::Optional<std::size_t>::of(index_ - 1U);
    }
    void next() {
        if (index_ + 1U < working_.size()) {
            (*view_.gallery_proof_pick).selected_index = stxlib::Optional<std::size_t>::of(index_ + 1U);
        }
    }
    void select() {
        const std::size_t chosen = (*view_.gallery_proof_pick).selected_index.read().value_or(0U);
        if (chosen >= working_.size()) return;
        index_ = chosen;
        const DisplayRecord guard(displaying_);
        const Proof& proof = working_[index_];
        (*view_.gallery_proof_prev).enabled = index_ > 0U;
        (*view_.gallery_proof_next).enabled = index_ + 1U < working_.size();
        const std::size_t position = index_ + 1U;
        const std::size_t total = working_.size();
        (*view_.gallery_proof_count).text = std::to_string(position) + " of " + std::to_string(total);
        (*view_.gallery_proof_image).image = images_[index_];
        (*view_.gallery_proof_title).text = proof.title;
        (*view_.gallery_proof_series).selected_index = stxlib::Optional<std::size_t>::of(proof.collection);
        (*view_.gallery_proof_rating).value = proof.rating;
        (*view_.gallery_proof_favourite).checked = proof.favourite;
        (*view_.gallery_proof_ratio).checked = proof.proportional;
        display_size();
        describe();
    }
    void edit() {
        if (displaying_) return;
        Proof& proof = working_[index_];
        proof.title = (*view_.gallery_proof_title).text.read();
        proof.collection = (*view_.gallery_proof_series).selected_index.read().value_or(0U);
        proof.rating = (*view_.gallery_proof_rating).value.read();
        proof.favourite = (*view_.gallery_proof_favourite).checked.read();
        describe();
    }
    void width() {
        if (displaying_) return;
        const double pixels = (*view_.gallery_proof_width).value.read();
        resize(pixels, working_[index_].height, false);
    }
    void height() {
        if (displaying_) return;
        const double pixels = (*view_.gallery_proof_height).value.read();
        resize(working_[index_].width, pixels, true);
    }
    void scale() {
        if (displaying_) return;
        const double percent = (*view_.gallery_proof_scale).value.read();
        resize(std::round(percent * 16.0), working_[index_].height, false);
    }
    void resize(double width_px, double height_px, bool from_height) {
        const DisplayRecord guard(displaying_);
        Proof& proof = working_[index_];
        proof.proportional = (*view_.gallery_proof_ratio).checked.read();
        proof.width = width_px;
        proof.height = height_px;
        // The source and the preview share an 8 by 5 aspect ratio.
        if (proof.proportional) {
            if (from_height) {
                proof.width = std::round(height_px * 1.6);
            } else {
                proof.height = std::round(width_px / 1.6);
            }
        }
        display_size();
        describe();
    }
    void display_size() {
        const Proof& proof = working_[index_];
        (*view_.gallery_proof_width).value = proof.width;
        (*view_.gallery_proof_height).value = proof.height;
        (*view_.gallery_proof_scale).value = proof.width / 16.0;
        (*view_.gallery_proof_percent).text = whole(proof.width / 16.0) + "%";
        FlexPanel& space = *view_.gallery_proof_space;
        PictureBox& picture = *view_.gallery_proof_image;
        FlexItemLayout layout = space.item_layout(picture);
        // Fit 1600 output pixels into 500 logical units without changing
        // the neighbours' positions as the proof is resized.
        constexpr double unit = 500.0 / 1600.0;
        layout.width = SizeValue{SizeKind::length_percentage, {.length = LogicalLength{proof.width * unit}}};
        layout.height = SizeValue{SizeKind::length_percentage, {.length = LogicalLength{proof.height * unit}}};
        space.set_item_layout(picture, layout);
    }
    void describe() {
        const Proof& proof = working_[index_];
        const Proof& original = saved_[index_];
        const bool changed = proof.title != original.title || proof.rating != original.rating ||
                             proof.favourite != original.favourite || proof.collection != original.collection ||
                             proof.width != original.width || proof.height != original.height ||
                             proof.proportional != original.proportional;
        const bool missing = proof.title.find_first_not_of(" \t") == std::string::npos;
        (*view_.gallery_proof_caption).text = missing ? "Untitled" : proof.title;
        const std::string series = (*view_.gallery_proof_series).items[proof.collection];
        (*view_.gallery_proof_description).text = series + "    ·    " + whole(proof.width) + " × " +
                                                  whole(proof.height) + " px    ·    " + whole(proof.rating) + " of 5";
        (*view_.gallery_proof_save).enabled = !missing;
        (*view_.gallery_proof_status).text = missing ? "Enter a title." : (changed ? "Unsaved changes" : "Preview");
    }
    void revert() {
        working_[index_] = saved_[index_];
        select();
        (*view_.gallery_proof_status).text = "Last saved settings restored.";
    }
    void save() {
        saved_[index_] = working_[index_];
        (*view_.gallery_proof_status).text = "Changes saved to this catalog entry.";
    }

    std::array<ImageId, 3> images_{};
    std::array<Proof, 3> saved_{{
        {"North Shore", 0U, 4.0, true},
        {"Early crossing", 1U, 3.0, false, 1280.0, 800.0},
        {"Blue hour", 0U, 5.0, true, 1440.0, 900.0}
    }};
    std::array<Proof, 3> working_{saved_};
    std::size_t index_{};
    bool displaying_{};
    PicturePropertiesDocument<PictureProperties> view_{};
};
} // namespace

void add_picture_properties(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<PictureProperties>(*page, *context));
}
} // namespace gui_forms::gallery::pages
