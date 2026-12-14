// The bridge panels' ARINC 661 halves (bridge_panels.hpp): a definition
// file imported by gui_forms.a661, mounted, and addressed by a display.

#include "bridge_panels.hpp"

#include "gui_forms/controls/label.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {

namespace {

// The translated document's name in the load's diagnostics.
constexpr std::string_view translated_file = "a661-display.form";

// Appends a label saying why the half was not imported.
void show_refusal(Control& host, std::string text) {
    const std::shared_ptr<Label> label = make_control<Label>(StableId("a661.refusal"), std::move(text));
    static_cast<void>((*label).add_class("a661-label"));
    static_cast<void>((*label).add_class("a661-style-6"));
    host.add_child(label);
}

[[nodiscard]] std::string refusal_text(const a661::Refusal& refusal) {
    std::string text = "ARINC 661 refusal at line ";
    text.append(std::to_string(refusal.position.line));
    text.append(": ");
    text.append(refusal.construct);
    text.append(", ");
    text.append(refusal.detail);
    return text;
}

} // namespace

ImportedA661 import_a661(const std::string_view definition, Control& host) {
    ImportedA661 imported{};
    const a661::DefinitionRead read = a661::read_definition_xml(definition);
    const a661::Definition* const model = read.definition();
    if (model == nullptr) {
        show_refusal(host, "The ARINC 661 definition does not read.");
        return imported;
    }
    a661::TranslationOptions options{};
    options.layout = a661::TranslationLayout::flow;
    options.root = a661::TranslationRoot::control;
    const a661::Translation translation = a661::translate_definition(*model, options);
    const a661::TranslatedForm* const form = translation.form();
    if (form == nullptr) {
        const std::vector<a661::Refusal>& refusals = *translation.refusals();
        show_refusal(host, refusal_text(refusals.front()));
        return imported;
    }
    const std::string& text = (*form).form_text;
    imported.loaded = load_form_document_controls(FormDocumentSchema::registry(), translated_file.data(),
                                                  translated_file.size(), text.data(), text.size());
    const std::shared_ptr<Control> root = imported.loaded.root();
    if (!root) {
        show_refusal(host, "The translated ARINC 661 form does not load.");
        return imported;
    }
    host.add_child(root);
    imported.display = std::make_unique<a661::Display>(*root, (*form).table);
    return imported;
}

a661::Address a661_address(const std::uint16_t application, const std::uint16_t layer, const std::uint16_t widget) {
    a661::Address address{};
    address.application = application;
    address.layer = layer;
    address.widget = widget;
    return address;
}

std::string a661_event_text(const a661::WidgetEvent& event) {
    std::string text(a661::event_id_name(event.event));
    text.push_back(' ');
    text.append(a661::stable_id_for(event.address));
    const std::string* const string = event.payload.string();
    if (string != nullptr) {
        text.append(" \"");
        text.append(*string);
        text.push_back('"');
    }
    const std::uint32_t* const entry = event.payload.entry();
    if (entry != nullptr) {
        text.append(" entry ");
        text.append(std::to_string(*entry));
    }
    const bool* const selected = event.payload.selected();
    if (selected != nullptr) {
        text.append(*selected ? " A661_SELECTED" : " A661_UNSELECTED");
    }
    const double* const number = event.payload.number();
    if (number != nullptr) {
        text.push_back(' ');
        text.append(fixed_text(*number, 0U, ""));
    }
    return text;
}

bool set_a661_parameter(a661::Display& display, const a661::Address& address, const std::string_view parameter,
                        const a661::ParameterValue& value) {
    const a661::ParameterOutcome outcome = display.set_parameter(address, parameter, value);
    const bool applied = outcome == a661::ParameterOutcome::applied;
    return applied;
}

} // namespace gui_forms::gallery::pages
