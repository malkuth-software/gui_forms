#include "controls/automation/console/console_log.hpp"
#include <stxlib/detail/vocabulary_allocation.hpp>
#include <cassert>
#include <new>

int main() {
    using gui_forms::automation::ConsoleLine;
    using gui_forms::automation::ConsoleLog;
    ConsoleLog log{};
    stxlib::detail::arm_vocabulary_refusals(0);
    try {
        log.record_typed("refused");
        assert(false);
    } catch (const std::bad_alloc&) {
        stxlib::detail::disarm_vocabulary_refusals();
        if (log.serial() != 0 || !log.transcript_text().empty()) { return 1; }
    }
    assert(log.serial() == 0 && log.transcript_text().empty());
    log.set_session("first");
    for (std::size_t i = 1; i <= ConsoleLog::maximum_lines; ++i) {
        log.record_typed(std::to_string(i));
    }
    log.set_session("second");
    log.record_typed("last");
    std::vector<ConsoleLine> lines{};
    log.copy_since(0, lines);
    assert(lines.size() == 1801 && lines.front().serial == 201 && lines.back().serial == 2001);
    lines.clear();
    log.copy_since(1999, lines);
    assert(lines.size() == 2 && lines.front().serial == 2000 && lines.back().serial == 2001);
    std::string expected = "== session first\n";
    for (std::size_t i = 201; i <= ConsoleLog::maximum_lines; ++i) {
        expected += "[first] " + std::to_string(i) + "\n";
    }
    expected += "== session second\n[second] last\n";
    assert(log.transcript_text() == expected);
}
