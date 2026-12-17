#include "../../src/core/json/json_reader/json_reader.hpp"
#include "stx_json/json.hpp"
#include "stxlib/json.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
volatile std::size_t consumed{};

std::uint64_t fingerprint(const gui_forms::detail::JsonValue& root) {
    std::vector<const gui_forms::detail::JsonValue*> pending{&root};
    std::uint64_t result = 1469598103934665603ULL;
    while (!pending.empty()) {
        const gui_forms::detail::JsonValue* const current = pending.back();
        pending.pop_back();
        result = (result ^ static_cast<unsigned>((*current).kind)) * 1099511628211ULL;
        result = (result ^ static_cast<unsigned>((*current).boolean)) * 1099511628211ULL;
        for (char byte : (*current).text) {
            result = (result ^ static_cast<unsigned char>(byte)) * 1099511628211ULL;
        }
        for (const std::string& name : (*current).names) {
            for (char byte : name) {
                result = (result ^ static_cast<unsigned char>(byte)) * 1099511628211ULL;
            }
        }
        result = (result ^ (*current).items.size()) * 1099511628211ULL;
        for (const gui_forms::detail::JsonValue& child : (*current).items) pending.push_back(&child);
    }
    return result;
}

void sample(const char* name, const std::string& source, unsigned rounds) {
    const gui_forms::detail::JsonLimits limits{};
    std::array<double, 5> samples{};
    for (double& elapsed : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i = 0; i < rounds; ++i) {
            gui_forms::detail::JsonReadResult read = gui_forms::detail::read_json(source, limits);
            if (read.error != gui_forms::detail::JsonError::none) std::abort();
            consumed = consumed + read.root.items.size();
        }
        elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count() / rounds;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("%s %.2f us\n", name, samples[2]);
    const gui_forms::detail::JsonReadResult witness = gui_forms::detail::read_json(source, limits);
    if (witness.error != gui_forms::detail::JsonError::none) std::abort();
    std::printf("fingerprint %" PRIu64 "\n", static_cast<std::uint64_t>(fingerprint(witness.root)));
    for (double& elapsed : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i = 0; i < rounds; ++i) {
            const stx_json::ReadResult read = stx_json::read(source);
            if (!read.succeeded()) std::abort();
            consumed = consumed + (*read.document()).node_count();
        }
        elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count() / rounds;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("%s flat %.2f us\n", name, samples[2]);
}

void lookup() {
    std::string source = "{";
    for (unsigned i = 0; i < 128; ++i) {
        if (i) source += ',';
        source += "\"data-" + std::to_string(1000 + i) + "\":" + std::to_string(i);
    }
    source += '}';
    const stx_json::ReadResult read = stx_json::read(source);
    if (!read.succeeded()) std::abort();
    constexpr unsigned rounds = 200000;
    std::array<double, 5> samples{};
    for (double& elapsed : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i = 0; i < rounds; ++i) {
            const std::optional<stx_json::ValueRef> found =
                (*read.document()).member((*read.document()).root(), "data-1127");
            if (!found) std::abort();
            consumed = consumed + (*found).index;
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / rounds;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("member-last %.2f ns\n", samples[2]);
    const stxlib::View<char> text(source.data(), source.size());
    const stxlib::JsonReadResult original = stxlib::JsonDocument::read(text);
    if (!original.succeeded()) std::abort();
    for (double& elapsed : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i = 0; i < rounds; ++i) {
            const stxlib::Optional<stxlib::JsonRef> found =
                (*original.document()).member((*original.document()).root(), "data-1127");
            if (found.absent()) std::abort();
            consumed = consumed + (*found.value()).index;
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / rounds;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("stxlib-member-last %.2f ns\n", samples[2]);
    const gui_forms::detail::JsonReadResult tree = gui_forms::detail::read_json(source);
    if (tree.error != gui_forms::detail::JsonError::none) std::abort();
    for (double& elapsed : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i = 0; i < rounds; ++i) {
            const gui_forms::detail::JsonValue* found = tree.root.find("data-1127");
            if (!found) std::abort();
            consumed = consumed + (*found).text.size();
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / rounds;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("forms-member-last %.2f ns\n", samples[2]);
    const stx_json::ReadResult empty_key = stx_json::read("{\"\":1,\"present\":2}");
    if (!empty_key.succeeded() || !(*empty_key.document()).member((*empty_key.document()).root(), "") ||
        (*empty_key.document()).member((*empty_key.document()).root(), "absent")) std::abort();
    const stxlib::JsonReadResult empty_key_core = stxlib::JsonDocument::read("{\"\":1,\"present\":2}");
    if (!empty_key_core.succeeded() ||
        (*empty_key_core.document()).member((*empty_key_core.document()).root(), "").absent() ||
        (*empty_key_core.document()).member((*empty_key_core.document()).root(), "absent").present()) std::abort();
}
}

int main(int argc, char** argv) {
    lookup();
    for (unsigned count : {8U, 128U, 1024U}) {
        std::string source = "[";
        for (unsigned i = 0; i < count; ++i) {
            if (i) source += ',';
            source += "{\"id\":" + std::to_string(i) + ",\"name\":\"item\",\"enabled\":true}";
        }
        source += ']';
        sample(("objects-" + std::to_string(count)).c_str(), source, count == 1024 ? 25 : 300);
    }
    std::string strings = "[";
    for (unsigned i = 0; i < 512; ++i) {
        if (i) strings += ',';
        strings += "\"station 東京 München\"";
    }
    strings += ']';
    sample("unicode-strings", strings, 80);
    for (int i = 1; i < argc; ++i) {
        std::ifstream input(argv[i]);
        const std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (source.empty()) std::abort();
        sample(argv[i], source, 100);
    }
}
