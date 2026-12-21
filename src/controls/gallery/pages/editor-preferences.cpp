#include "pages.hpp"
#include "composition_support.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/numeric_up_down.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "editor-preferences_form.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace gui_forms::gallery::pages {
namespace {

constexpr std::array<FontRole, 3> roles{{FontRole::content, FontRole::control, FontRole::monospace}};

struct Preferences final {
    std::size_t face{};
    double size{15.0};
    bool bold{};
    HorizontalAlignment alignment{HorizontalAlignment::start};
    bool wrap{true};
    bool crlf{};
    bool locked{};
};

// A preference record holds only settings. Applying, restoring and
// reverting never replace the document or its undo history.
class EditorPreferences final : public Component {
public:
    explicit EditorPreferences(Surface& body) {
        view_.initialize_component(*this);
        mount_form_children(*view_.gallery_editor_document, body);
        (*view_.gallery_editor_size).set_range(10.0, 32.0);
        (*view_.gallery_editor_sample).text =
            "The morning crossing\n\n"
            "At six the water was still. A narrow white line marked the gap between the two headlands, "
            "and there was just enough light to see the steps down to the landing.\n\n"
            "I made a quick drawing on the back of my ticket. By the time the boat reached the point, "
            "the sun had caught the upstairs windows of the ferry house.\n\n"
            "Notes for the second print\n\n"
            "Leave a little paper showing through the sky. Keep the far shore in one continuous line "
            "and bring the deep blue just a little further into the foreground.\n\n"
            "Try the smaller block for the return journey.";
        on((*view_.gallery_editor_face).selected_index_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_size).value_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_weight).selected_index_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_left).checked_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_centre).checked_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_right).checked_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_wrap).checked_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_crlf).checked_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_lock).checked_changed(), *this, &EditorPreferences::preview);
        on((*view_.gallery_editor_revert).clicked(), *this, &EditorPreferences::revert);
        on((*view_.gallery_editor_apply).clicked(), *this, &EditorPreferences::apply);
        on((*view_.gallery_editor_defaults).clicked(), *this, &EditorPreferences::defaults);
        display(saved_);
        (*view_.gallery_editor_status).text = "Preview";
    }

private:
    void display(const Preferences& settings) {
        {
            const DisplayRecord guard(displaying_);
            (*view_.gallery_editor_face).selected_index = stxlib::Optional<std::size_t>::of(settings.face);
            (*view_.gallery_editor_size).value = settings.size;
            const std::size_t weight = settings.bold ? 1U : 0U;
            (*view_.gallery_editor_weight).selected_index = stxlib::Optional<std::size_t>::of(weight);
            (*view_.gallery_editor_left).checked = settings.alignment == HorizontalAlignment::start;
            (*view_.gallery_editor_centre).checked = settings.alignment == HorizontalAlignment::center;
            (*view_.gallery_editor_right).checked = settings.alignment == HorizontalAlignment::end;
            (*view_.gallery_editor_wrap).checked = settings.wrap;
            (*view_.gallery_editor_crlf).checked = settings.crlf;
            (*view_.gallery_editor_lock).checked = settings.locked;
        }
        preview();
    }
    Preferences settings() const {
        Preferences result{};
        result.face = (*view_.gallery_editor_face).selected_index.read().value_or(0U);
        if (result.face >= roles.size()) result.face = 0U;
        result.size = (*view_.gallery_editor_size).value.read();
        result.bold = (*view_.gallery_editor_weight).selected_index.read().value_or(0U) == 1U;
        if ((*view_.gallery_editor_centre).checked.read()) {
            result.alignment = HorizontalAlignment::center;
        } else if ((*view_.gallery_editor_right).checked.read()) {
            result.alignment = HorizontalAlignment::end;
        }
        result.wrap = (*view_.gallery_editor_wrap).checked.read();
        result.crlf = (*view_.gallery_editor_crlf).checked.read();
        result.locked = (*view_.gallery_editor_lock).checked.read();
        return result;
    }
    void preview() {
        if (displaying_) return;
        const Preferences values = settings();
        TextBox& sample = *view_.gallery_editor_sample;
        const std::uint16_t weight = values.bold ? 700U : 400U;
        sample.font = FontSpec{roles[values.face], values.size, weight, false};
        (*view_.gallery_editor_title).alignment = values.alignment;
        sample.word_wrap = values.wrap;
        sample.newline_sequence = values.crlf ? "\r\n" : "\n";
        sample.read_only = values.locked;
        (*view_.gallery_editor_crlf).enabled = !values.locked;
        const std::string name = (*view_.gallery_editor_face).items[values.face];
        (*view_.gallery_editor_stats).text =
            name + "    ·    " + std::to_string(static_cast<std::int32_t>(values.size)) + " px";
        if (values.locked) {
            (*view_.gallery_editor_hint).text = "Read only. You can still select and copy the text.";
        } else if (values.crlf) {
            (*view_.gallery_editor_hint).text = "Enter inserts CRLF. Existing line breaks are preserved.";
        } else {
            (*view_.gallery_editor_hint).text = "Edit the text to try these settings. Revert keeps your words.";
        }
        (*view_.gallery_editor_status).text = "Preview";
    }
    void defaults() { display(Preferences{}); }
    void revert() {
        display(saved_);
        (*view_.gallery_editor_status).text = "Last applied settings restored.";
    }
    void apply() {
        saved_ = settings();
        (*view_.gallery_editor_status).text = "Settings applied for this session.";
    }

    Preferences saved_{};
    bool displaying_{};
    EditorPreferencesDocument<EditorPreferences> view_{};
};
} // namespace

void add_editor_preferences(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<EditorPreferences>(*page));
}
} // namespace gui_forms::gallery::pages
