// The geometry kinds' anatomies (geometry_anatomy.hpp).

#include "geometry_anatomy.hpp"

#include "../../collections/array.hpp"

#include <string_view>

namespace gui_forms::detail {

namespace {

constexpr stx::Array<AnatomyState, 3> geometry_states{
    {AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled}};
constexpr stx::Array<PartDeclaration, 1> well_parts{
    {PartDeclaration{.name = "face", .role = PartRole::well, .composed_from = "", .states = {}}}};
constexpr stx::Array<PartDeclaration, 1> seam_parts{
    {PartDeclaration{.name = "face", .role = PartRole::seam, .composed_from = "", .states = {}}}};
constexpr stx::Array<PartDeclaration, 1> solid_parts{
    {PartDeclaration{.name = "face", .role = PartRole::face, .composed_from = "", .states = {}}}};

constexpr stx::Array<ControlAnatomy, 5> geometry_anatomies{{
    ControlAnatomy{.control_id = "well", .parts = well_parts, .states = geometry_states, .custom_states = {},
                   .item_systems = {}},
    ControlAnatomy{.control_id = "seam", .parts = seam_parts, .states = geometry_states, .custom_states = {},
                   .item_systems = {}},
    ControlAnatomy{.control_id = "fold", .parts = seam_parts, .states = geometry_states, .custom_states = {},
                   .item_systems = {}},
    ControlAnatomy{.control_id = "shelf", .parts = solid_parts, .states = geometry_states, .custom_states = {},
                   .item_systems = {}},
    ControlAnatomy{.control_id = "relief", .parts = solid_parts, .states = geometry_states, .custom_states = {},
                   .item_systems = {}},
}};

} // namespace

const ControlAnatomy* geometry_anatomy(std::string_view registered) noexcept {
    for (const ControlAnatomy& anatomy : geometry_anatomies.view()) {
        if (anatomy.control_id == registered) {
            return &anatomy;
        }
    }
    return nullptr;
}

} // namespace gui_forms::detail
