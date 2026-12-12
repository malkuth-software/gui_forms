#pragma once

#include "../collections/array.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include <algorithm>

// The SDK accepts standard arrays. These private overloads give the fixed
// tables the same member mapping without copying across the SDK boundary.
// Projection and concatenation run during constant evaluation.
namespace gui_forms {

template <typename Record, std::size_t Count>
[[nodiscard]] constexpr stx::Array<PartDeclaration, Count> part_declarations(
    const stx::Array<PartField<Record>, Count>& fields) {
    stx::Array<PartDeclaration, Count> declarations{};
    stx::View<PartDeclaration>::Iterator output = declarations.begin();
    for (const PartField<Record>& field : fields.view()) {
        *output = field.declaration;
        ++output;
    }
    return declarations;
}

template <std::size_t First, std::size_t Second>
[[nodiscard]] constexpr stx::Array<PartDeclaration, First + Second> joined_declarations(
    const stx::Array<PartDeclaration, First>& first,
    const stx::Array<PartDeclaration, Second>& second) {
    stx::Array<PartDeclaration, First + Second> joined{};
    stx::View<PartDeclaration>::Iterator output = joined.begin();
    output = std::copy(first.begin(), first.end(), output);
    std::copy(second.begin(), second.end(), output);
    return joined;
}

template <typename Record, std::size_t Count>
[[nodiscard]] constexpr stx::Array<AnatomyState, Count> state_declarations(
    const stx::Array<StateField<Record>, Count>& fields) {
    stx::Array<AnatomyState, Count> states{};
    stx::View<AnatomyState>::Iterator output = states.begin();
    for (const StateField<Record>& field : fields.view()) {
        *output = field.state;
        ++output;
    }
    return states;
}

// Publishes every member of `record` into the part `anatomy` declares with
// that member's name. A part the anatomy does not declare is skipped, so a
// base type's record publishes into a subclass's longer declaration list.
// `geometry` holds one record per declared part.
template <typename Record, std::size_t Count>
void write_declared_parts(std::span<const PartDeclaration> declared,
                          const stx::Array<PartField<Record>, Count>& fields,
                          const Record& record, std::span<PartGeometry> geometry) noexcept {
    detail::write_declared_parts_from_fields(declared, fields, record, geometry);
}

// Reads the published geometry back into `record`; a member whose part the
// anatomy does not declare is left absent.
template <typename Record, std::size_t Count>
void read_declared_parts(std::span<const PartDeclaration> declared,
                         const stx::Array<PartField<Record>, Count>& fields,
                         std::span<const PartGeometry> geometry, Record& record) noexcept {
    detail::read_declared_parts_from_fields(declared, fields, geometry, record);
}

template <typename Record, std::size_t Count>
void write_parts(const ControlAnatomy& anatomy,
                 const stx::Array<PartField<Record>, Count>& fields,
                 const Record& record, std::span<PartGeometry> geometry) noexcept {
    write_declared_parts(anatomy.parts, fields, record, geometry);
}

template <typename Record, std::size_t Count>
void read_parts(const ControlAnatomy& anatomy,
                const stx::Array<PartField<Record>, Count>& fields,
                std::span<const PartGeometry> geometry, Record& record) noexcept {
    read_declared_parts(anatomy.parts, fields, geometry, record);
}

// The same mapping over one realized item's geometry and the parts of
// its item system.
template <typename Record, std::size_t Count>
void write_item_parts(const ItemSystemDeclaration& system,
                      const stx::Array<PartField<Record>, Count>& fields,
                      const Record& record, std::span<PartGeometry> geometry) noexcept {
    write_declared_parts(system.parts, fields, record, geometry);
}

template <typename Record, std::size_t Count>
void read_item_parts(const ItemSystemDeclaration& system,
                     const stx::Array<PartField<Record>, Count>& fields,
                     std::span<const PartGeometry> geometry, Record& record) noexcept {
    read_declared_parts(system.parts, fields, geometry, record);
}

template <typename Record, std::size_t Count>
void read_states(const stx::Array<StateField<Record>, Count>& fields,
                 const AnatomyStateSet& active, Record& record) noexcept {
    detail::read_states_from_fields(fields, active, record);
}

} // namespace gui_forms
