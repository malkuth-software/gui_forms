#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/list_control.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace gui_forms {

namespace {

// The events ListControl adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> list_control_interactions{{
    {.name = "selected_index_changed", .payload = "stxlib::Optional<std::size_t>", .mutable_payload = false},
}};

} // namespace

// Panel's record under "list_control": a type that published its base's
// record matched no `list-control` selector, as subject or ancestor.
const ControlAnatomy& ListControl::anatomy() const noexcept {
    static const ControlAnatomy own{
        .control_id = "list_control",
        .parts = Panel::anatomy().parts,
        .states = Panel::anatomy().states,
        .custom_states = Panel::anatomy().custom_states,
        .item_systems = Panel::anatomy().item_systems,
        .style_properties = Panel::anatomy().style_properties,
    };
    return own;
}

ListControl::ListControl(StableId stable_id) : Panel(std::move(stable_id)) {}

ListControl::~ListControl() = default;

bool ListControl::record_selected_index(stxlib::Optional<std::size_t> index) noexcept {
    if (selected_index_value_ == index) {
        return false;
    }
    selected_index_value_ = index;
    return true;
}

void ListControl::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), list_control_interactions.begin(), list_control_interactions.end());
}

} // namespace gui_forms
