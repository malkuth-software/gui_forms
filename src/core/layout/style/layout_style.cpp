#include "gui_forms/layout/style/layout_style.hpp"

#include "gui_forms/types/same_representation/same_representation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace gui_forms {
namespace {

[[nodiscard]] bool same_linear(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    return left.length == right.length && left.percent == right.percent && left.em == right.em &&
           left.rem == right.rem && left.ch == right.ch;
}

[[nodiscard]] bool same_node(const LengthExpressionNode& left, const LengthExpressionNode& right) noexcept {
    // A term's own expression is always null (LengthExpressionNode).
    return left.operation == right.operation && left.operands == right.operands && left.factor == right.factor &&
           same_linear(left.term, right.term);
}

[[nodiscard]] bool same_expression(const LengthExpression& left, const LengthExpression& right) noexcept {
    if (left.count != right.count) {
        return false;
    }
    for (std::size_t index = 0U; index < left.count; ++index) {
        if (!same_node(left.nodes[index], right.nodes[index])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] double resolve_linear(const LengthPercentage& value, double percent_basis,
                                    const FontRelativeBasis& font) noexcept {
    const double resolved = value.length.value() + percent_basis * value.percent / 100.0 + value.em * font.em +
                            value.rem * font.rem + value.ch * font.ch;
    return resolved;
}

void add_linear_units(FontUnitUse& use, const LengthPercentage& value) noexcept {
    use.em = use.em || value.em != 0.0;
    use.rem = use.rem || value.rem != 0.0;
    use.ch = use.ch || value.ch != 0.0;
}

[[nodiscard]] bool finite_linear(const LengthPercentage& value) noexcept {
    return std::isfinite(value.length.value()) && std::isfinite(value.percent) && std::isfinite(value.em) &&
           std::isfinite(value.rem) && std::isfinite(value.ch);
}

} // namespace

bool operator==(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    if (!same_linear(left, right)) {
        return false;
    }
    const LengthExpression* const left_expression = left.expression.get();
    const LengthExpression* const right_expression = right.expression.get();
    if (left_expression == right_expression) {
        return true;
    }
    if (left_expression == nullptr || right_expression == nullptr) {
        return false;
    }
    return same_expression(*left_expression, *right_expression);
}

bool same_representation(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    const bool linear = same_representation(left.length.value(), right.length.value()) &&
                        same_representation(left.percent, right.percent) && same_representation(left.em, right.em) &&
                        same_representation(left.rem, right.rem) && same_representation(left.ch, right.ch);
    // Expressions are compared by value: bit-equal coefficients in each
    // node and the same operations.
    return linear && left == right;
}

FontUnitUse font_units(const LengthPercentage& value) noexcept {
    FontUnitUse use{};
    add_font_units(use, value);
    return use;
}

void add_font_units(FontUnitUse& use, const LengthPercentage& value) noexcept {
    add_linear_units(use, value);
    const LengthExpression* const expression = value.expression.get();
    if (expression == nullptr) {
        return;
    }
    for (std::size_t index = 0U; index < (*expression).count; ++index) {
        add_linear_units(use, (*expression).nodes[index].term);
    }
}

bool depends_on_percent(const LengthPercentage& value) noexcept {
    if (value.percent != 0.0) {
        return true;
    }
    const LengthExpression* const expression = value.expression.get();
    if (expression == nullptr) {
        return false;
    }
    for (std::size_t index = 0U; index < (*expression).count; ++index) {
        if ((*expression).nodes[index].term.percent != 0.0) {
            return true;
        }
    }
    return false;
}

bool finite_length(const LengthPercentage& value) noexcept {
    if (!finite_linear(value)) {
        return false;
    }
    const LengthExpression* const expression = value.expression.get();
    if (expression == nullptr) {
        return true;
    }
    for (std::size_t index = 0U; index < (*expression).count; ++index) {
        const LengthExpressionNode& node = (*expression).nodes[index];
        if (!finite_linear(node.term) || !std::isfinite(node.factor)) {
            return false;
        }
    }
    return true;
}

bool nonnegative_length(const LengthPercentage& value) noexcept {
    return value.length.value() >= 0.0 && value.percent >= 0.0 && value.em >= 0.0 && value.rem >= 0.0 &&
           value.ch >= 0.0;
}

double resolve_length(const LengthPercentage& value, double percent_basis, const FontRelativeBasis& font) noexcept {
    const double linear = resolve_linear(value, percent_basis, font);
    const LengthExpression* const expression = value.expression.get();
    if (expression == nullptr) {
        return linear;
    }
    // Postfix evaluation on a fixed stack: an expression of n nodes never
    // holds more than n values.
    std::array<double, maximum_length_expression_nodes> stack{};
    std::size_t depth = 0U;
    const std::size_t count = std::min<std::size_t>((*expression).count, maximum_length_expression_nodes);
    for (std::size_t index = 0U; index < count; ++index) {
        const LengthExpressionNode& node = (*expression).nodes[index];
        switch (node.operation) {
        case LengthExpressionOperation::term:
            if (depth < stack.size()) {
                stack[depth] = resolve_linear(node.term, percent_basis, font);
                ++depth;
            }
            break;
        case LengthExpressionOperation::sum:
            if (depth >= 2U) {
                stack[depth - 2U] += stack[depth - 1U];
                --depth;
            }
            break;
        case LengthExpressionOperation::scale:
            if (depth >= 1U) {
                stack[depth - 1U] *= node.factor;
            }
            break;
        case LengthExpressionOperation::minimum:
        case LengthExpressionOperation::maximum: {
            const std::size_t operands = node.operands;
            if (operands == 0U || operands > depth) {
                break;
            }
            const std::size_t first = depth - operands;
            double chosen = stack[first];
            for (std::size_t operand = first + 1U; operand < depth; ++operand) {
                chosen = node.operation == LengthExpressionOperation::minimum ? std::min(chosen, stack[operand])
                                                                                : std::max(chosen, stack[operand]);
            }
            stack[first] = chosen;
            depth = first + 1U;
            break;
        }
        case LengthExpressionOperation::clamp:
            if (depth >= 3U) {
                // CSS Values 4 10.2: max(MIN, min(VAL, MAX)); a lower bound
                // above the upper one wins.
                const double lower = stack[depth - 3U];
                const double preferred = stack[depth - 2U];
                const double upper = stack[depth - 1U];
                stack[depth - 3U] = std::max(lower, std::min(preferred, upper));
                depth -= 2U;
            }
            break;
        }
    }
    const double bounded = depth == 0U ? 0.0 : stack[0];
    return linear + bounded;
}

} // namespace gui_forms
