#pragma once
// The node graph's order of live links by input port (NodeGraph::
// link_input_order_): node slot, port, then generation. An input takes one
// link, so the live links' inputs are distinct keys and link_into is a
// binary search. node_graph.cpp keeps the order through every edit, and a
// document load builds it whole.

#include "gui_forms/controls/node_graph.hpp"

#include <cstdint>
#include <vector>

namespace gui_forms::node_graph_input_order {

[[nodiscard]] inline bool input_before(const PortRef first, const PortRef second) noexcept {
    if (first.node.index != second.node.index) {
        return first.node.index < second.node.index;
    }
    if (first.port.value != second.port.value) {
        return first.port.value < second.port.value;
    }
    return first.node.generation < second.node.generation;
}

// A link slot before an input port (lower_bound's comparison).
struct SlotInputBefore final {
    const std::vector<LinkRecord>* records{};
    bool operator()(std::uint32_t slot, PortRef input) const noexcept {
        const bool before = input_before((*records)[slot].to, input);
        return before;
    }
};

// One link slot before another (sort's comparison).
struct SlotsByInput final {
    const std::vector<LinkRecord>* records{};
    bool operator()(std::uint32_t first, std::uint32_t second) const noexcept {
        const bool before = input_before((*records)[first].to, (*records)[second].to);
        return before;
    }
};

} // namespace gui_forms::node_graph_input_order
