#include "gui_forms/engine/part_generator/part_generator.hpp"

#include <cmath>
#include <cstddef>

namespace gui_forms {

PartGeneratorContent::~PartGeneratorContent() = default;

PartGeneratorMemo::~PartGeneratorMemo() = default;

double PartGeneratorInputs::number_or(std::size_t index, double fallback) const noexcept {
    if (index >= number_count || index >= numbers.size()) {
        return fallback;
    }
    const double value = numbers[index];
    const double read = std::isfinite(value) ? value : fallback;
    return read;
}

bool same_generator_inputs(const PartGeneratorInputs& left, const PartGeneratorInputs& right) noexcept {
    if (left.number_count != right.number_count) {
        return false;
    }
    for (std::size_t index = 0U; index < left.number_count && index < left.numbers.size(); ++index) {
        if (left.numbers[index] != right.numbers[index]) {
            return false;
        }
    }
    if (!(left.colour == right.colour)) {
        return false;
    }
    if (left.shareable != right.shareable) {
        return false;
    }
    const PartGeneratorContent* const mine = left.content.get();
    const PartGeneratorContent* const theirs = right.content.get();
    if (mine == theirs) {
        return true;
    }
    if (mine == nullptr || theirs == nullptr) {
        return false;
    }
    if ((*mine).kind() != (*theirs).kind()) {
        return false;
    }
    const bool same = (*mine).same_content(*theirs);
    return same;
}

} // namespace gui_forms
