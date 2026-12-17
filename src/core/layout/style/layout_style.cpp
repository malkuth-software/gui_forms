#include "gui_forms/layout/style/layout_style.hpp"

#include "../../collections/array.hpp"
#include "length_expression_table.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/types/same_representation/same_representation.hpp"

#include <stxlib/threads.hpp>
#include <stxlib/thread_safety.hpp>
#include <stxlib/unique.hpp>
#include <stxlib/vector.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace gui_forms {
namespace detail {
namespace {

constexpr std::size_t chunk_entries = 64U;
constexpr std::size_t chunk_count = length_expression_capacity / chunk_entries;
static_assert(chunk_count * chunk_entries == length_expression_capacity);

struct ExpressionChunk final {
    stx::Array<LengthExpression, chunk_entries> entries{};
};

[[nodiscard]] std::uint64_t mix(std::uint64_t hash, std::uint64_t word) noexcept {
    // FNV-1a over 64-bit words, then a final avalanche in slot_of.
    hash ^= word;
    hash *= 0x100000001b3ULL;
    return hash;
}

[[nodiscard]] std::uint64_t bits_of(double value) noexcept {
    return std::bit_cast<std::uint64_t>(value);
}

[[nodiscard]] std::uint64_t mix_linear(std::uint64_t hash, const LengthPercentage& value) noexcept {
    hash = mix(hash, bits_of(value.length.value()));
    hash = mix(hash, bits_of(value.percent));
    hash = mix(hash, bits_of(value.em));
    hash = mix(hash, bits_of(value.rem));
    hash = mix(hash, bits_of(value.ch));
    hash = mix(hash, bits_of(value.dpx));
    return hash;
}

[[nodiscard]] std::uint64_t hash_of(const LengthExpression& expression) noexcept {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    hash = mix(hash, expression.count);
    const std::size_t count = std::min<std::size_t>(expression.count, maximum_length_expression_nodes);
    for (std::size_t index = 0U; index < count; ++index) {
        const LengthExpressionNode& node = expression.nodes[index];
        hash = mix(hash, static_cast<std::uint64_t>(node.operation));
        hash = mix(hash, node.operands);
        hash = mix(hash, bits_of(node.factor));
        hash = mix_linear(hash, node.term);
    }
    return hash;
}

[[nodiscard]] bool same_linear_bits(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    return bits_of(left.length.value()) == bits_of(right.length.value()) &&
           bits_of(left.percent) == bits_of(right.percent) && bits_of(left.em) == bits_of(right.em) &&
           bits_of(left.rem) == bits_of(right.rem) && bits_of(left.ch) == bits_of(right.ch) &&
           bits_of(left.dpx) == bits_of(right.dpx);
}

// Bit-equal nodes: what may share one entry (0.0 and -0.0 do not).
[[nodiscard]] bool same_bits(const LengthExpression& left, const LengthExpression& right) noexcept {
    if (left.count != right.count) {
        return false;
    }
    const std::size_t count = std::min<std::size_t>(left.count, maximum_length_expression_nodes);
    for (std::size_t index = 0U; index < count; ++index) {
        const LengthExpressionNode& one = left.nodes[index];
        const LengthExpressionNode& other = right.nodes[index];
        const bool same = one.operation == other.operation && one.operands == other.operands &&
                          bits_of(one.factor) == bits_of(other.factor) && same_linear_bits(one.term, other.term);
        if (!same) {
            return false;
        }
    }
    return true;
}

// The process's table (length_expression_table.hpp). Readers go through
// published_ without the lock; everything else is the lock's.
class ExpressionTable final {
public:
    [[nodiscard]] LengthExpressionHandle intern(const LengthExpression& expression) noexcept {
        const stxlib::ScopedLock lock(mutex_);
        const std::uint64_t hash = hash_of(expression);
        if (slots_.count() != 0U) {
            const std::size_t mask = slots_.count() - 1U;
            std::size_t slot = static_cast<std::size_t>(avalanche(hash)) & mask;
            while (slots_[slot] != 0U) {
                const LengthExpressionHandle found{slots_[slot]};
                if (same_bits(entry(found), expression)) {
                    return found;
                }
                slot = (slot + 1U) & mask;
            }
        }
        if (count_ >= length_expression_capacity) {
            return LengthExpressionHandle{};
        }
        // Keep the index at most half full, so every probe ends at an empty
        // slot; grown before the entry is written, so a refusal changes
        // nothing.
        if ((static_cast<std::size_t>(count_) + 1U) * 2U > slots_.count() && !grow_slots()) {
            return LengthExpressionHandle{};
        }
        const std::size_t chunk = count_ / chunk_entries;
        if (owned_.elements[chunk].empty()) {
            stxlib::OperationResult<stxlib::Unique<ExpressionChunk>> made = stxlib::Unique<ExpressionChunk>::make();
            if (made.failed()) {
                return LengthExpressionHandle{};
            }
            owned_.elements[chunk] = std::move(made).take_value();
        }
        ExpressionChunk& home = *owned_.elements[chunk];
        home.entries.elements[count_ % chunk_entries] = expression;
        // The entry is written before its chunk is published (release), and
        // a reader loads the chunk with acquire before reading it.
        published_.elements[chunk].store(&home, std::memory_order_release);
        ++count_;
        const LengthExpressionHandle handle{count_};
        place(handle, hash);
        return handle;
    }

    [[nodiscard]] const LengthExpression* find(const LengthExpressionHandle handle) const noexcept {
        if (!handle.present() || handle.index > length_expression_capacity) {
            return nullptr;
        }
        const std::size_t position = static_cast<std::size_t>(handle.index) - 1U;
        const ExpressionChunk* const chunk =
            published_.elements[position / chunk_entries].load(std::memory_order_acquire);
        if (chunk == nullptr) {
            return nullptr;
        }
        return &(*chunk).entries.elements[position % chunk_entries];
    }

    [[nodiscard]] std::size_t size() noexcept {
        const stxlib::ScopedLock lock(mutex_);
        return count_;
    }

private:
    stxlib::Mutex mutex_{};
    stx::Array<std::atomic<const ExpressionChunk*>, chunk_count> published_{};
    stx::Array<stxlib::Unique<ExpressionChunk>, chunk_count> owned_ STXLIB_GUARDED_BY(mutex_){};
    // Open addressing over the hash: an entry's handle index, zero empty.
    // The size is zero or a power of two.
    stxlib::Vector<std::uint32_t> slots_ STXLIB_GUARDED_BY(mutex_){};
    std::uint32_t count_ STXLIB_GUARDED_BY(mutex_){};

    [[nodiscard]] static std::uint64_t avalanche(std::uint64_t hash) noexcept {
        hash ^= hash >> 33U;
        hash *= 0xff51afd7ed558ccdULL;
        hash ^= hash >> 33U;
        return hash;
    }

    [[nodiscard]] const LengthExpression& entry(const LengthExpressionHandle handle) const noexcept
        STXLIB_REQUIRES(mutex_) {
        const std::size_t position = static_cast<std::size_t>(handle.index) - 1U;
        return (*owned_.elements[position / chunk_entries]).entries.elements[position % chunk_entries];
    }

    void place(const LengthExpressionHandle handle, const std::uint64_t hash) noexcept STXLIB_REQUIRES(mutex_) {
        const std::size_t mask = slots_.count() - 1U;
        std::size_t slot = static_cast<std::size_t>(avalanche(hash)) & mask;
        while (slots_[slot] != 0U) {
            slot = (slot + 1U) & mask;
        }
        slots_[slot] = handle.index;
    }

    // Doubles the index (at least 64 slots) and places every entry again.
    [[nodiscard]] bool grow_slots() noexcept STXLIB_REQUIRES(mutex_) {
        const std::size_t wanted = slots_.count() == 0U ? 64U : slots_.count() * 2U;
        stxlib::Vector<std::uint32_t> grown{};
        // Value-initialised: every slot starts empty.
        if (grown.resize(wanted).failed()) {
            return false;
        }
        slots_ = std::move(grown);
        for (std::uint32_t index = 1U; index <= count_; ++index) {
            const LengthExpressionHandle handle{index};
            place(handle, hash_of(entry(handle)));
        }
        return true;
    }
};

[[nodiscard]] ExpressionTable& expression_table() noexcept {
    // Never destroyed: a handle stays valid until the process ends, through
    // the destruction of every static that holds a length.
    static detail::ProcessStatic<ExpressionTable> table{};
    return table.get();
}

} // namespace

LengthExpressionHandle intern_length_expression(const LengthExpression& expression) noexcept {
    return expression_table().intern(expression);
}

const LengthExpression* length_expression(const LengthExpressionHandle handle) noexcept {
    return expression_table().find(handle);
}

std::size_t interned_length_expressions() noexcept {
    return expression_table().size();
}

} // namespace detail

namespace {

// A length's linear part as a value: equal when every stored coefficient
// is equal (exact equality of the specified values, as written; -0 equals
// 0 and NaN equals nothing, as for double).
struct LinearPart final {
    double length{};
    double percent{};
    double em{};
    double rem{};
    double ch{};
    double dpx{};
};

[[nodiscard]] bool operator==(const LinearPart& left, const LinearPart& right) noexcept {
    return left.length == right.length && left.percent == right.percent && left.em == right.em &&
           left.rem == right.rem && left.ch == right.ch && left.dpx == right.dpx;
}

[[nodiscard]] LinearPart linear_part(const LengthPercentage& value) noexcept {
    const LinearPart part{value.length.value(), value.percent, value.em, value.rem, value.ch, value.dpx};
    return part;
}

[[nodiscard]] bool same_linear(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    const bool same = linear_part(left) == linear_part(right);
    return same;
}

[[nodiscard]] bool same_node(const LengthExpressionNode& left, const LengthExpressionNode& right) noexcept {
    // A term's own expression is always none (LengthExpressionNode).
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
    // An unfilled device pixel is the logical unit (scale 1), so a physical
    // length keeps its one device pixel at least.
    const double device_pixel = font.device_pixel > 0.0 ? font.device_pixel : 1.0;
    const double resolved = value.length.value() + percent_basis * value.percent / 100.0 + value.em * font.em +
                            value.rem * font.rem + value.ch * font.ch + value.dpx * device_pixel;
    return resolved;
}

void add_linear_units(FontUnitUse& use, const LengthPercentage& value) noexcept {
    use.em = use.em || value.em != 0.0;
    use.rem = use.rem || value.rem != 0.0;
    use.ch = use.ch || value.ch != 0.0;
    use.dpx = use.dpx || value.dpx != 0.0;
}

[[nodiscard]] bool finite_linear(const LengthPercentage& value) noexcept {
    return std::isfinite(value.length.value()) && std::isfinite(value.percent) && std::isfinite(value.em) &&
           std::isfinite(value.rem) && std::isfinite(value.ch) && std::isfinite(value.dpx);
}

} // namespace

bool operator==(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    if (!same_linear(left, right)) {
        return false;
    }
    if (left.expression == right.expression) {
        return true;
    }
    const LengthExpression* const left_expression = detail::length_expression(left.expression);
    const LengthExpression* const right_expression = detail::length_expression(right.expression);
    if (left_expression == nullptr || right_expression == nullptr) {
        return false;
    }
    return same_expression(*left_expression, *right_expression);
}

bool same_representation(const LengthPercentage& left, const LengthPercentage& right) noexcept {
    const bool linear = same_representation(left.length.value(), right.length.value()) &&
                        same_representation(left.percent, right.percent) && same_representation(left.em, right.em) &&
                        same_representation(left.rem, right.rem) && same_representation(left.ch, right.ch) &&
                        same_representation(left.dpx, right.dpx);
    // Expressions are compared by value: bit-equal coefficients in each
    // node and the same operations.
    return linear && left == right;
}

bool admitted_physical_length(const double count) noexcept {
    const bool whole = std::isfinite(count) && std::floor(count) == count;
    return whole && count >= 1.0 && count <= maximum_physical_length;
}

FontUnitUse font_units(const LengthPercentage& value) noexcept {
    FontUnitUse use{};
    add_font_units(use, value);
    return use;
}

void add_font_units(FontUnitUse& use, const LengthPercentage& value) noexcept {
    add_linear_units(use, value);
    const LengthExpression* const expression = detail::length_expression(value.expression);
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
    const LengthExpression* const expression = detail::length_expression(value.expression);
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
    const LengthExpression* const expression = detail::length_expression(value.expression);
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
           value.ch >= 0.0 && value.dpx >= 0.0;
}

double resolve_length(const LengthPercentage& value, double percent_basis, const FontRelativeBasis& font) noexcept {
    const double linear = resolve_linear(value, percent_basis, font);
    const LengthExpression* const expression = detail::length_expression(value.expression);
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
        default:
            // An operation outside the enumeration is skipped: the stack
            // stays as it was.
            break;
        }
    }
    const double bounded = depth == 0U ? 0.0 : stack[0];
    return linear + bounded;
}

} // namespace gui_forms
