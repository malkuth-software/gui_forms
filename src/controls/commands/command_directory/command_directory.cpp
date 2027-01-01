#include "command_directory.hpp"
#include "../../../core/allocation/process_scope/process_lock.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <cstddef>
#include <cstdint>
#include <stxlib/threads.hpp>

namespace gui_forms::detail {
namespace {

// A live command, the serial it was noted with (never reused in the
// process, so a later command at the same address is not taken for it),
// and whether a guest's automation scope holds it (scoped commands are no
// module-wide tools).
struct CommandEntry final {
    Command* command{};
    std::uint64_t serial{};
    bool scoped{};
};

struct CommandDirectory final {
    stxlib::Mutex mutex{};
    LibraryVector<CommandEntry> commands{};
    std::uint64_t generation{1U};
    std::uint64_t next_serial{1U};
};

CommandDirectory& directory() noexcept {
    // Never destroyed (termination releases nothing): a late call at exit
    // never meets a destroyed lock.
    static ProcessStatic<CommandDirectory> instance{};
    return instance.get();
}

} // namespace

void note_command(Command& command) {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    table.commands.push_back(CommandEntry{&command, table.next_serial, false});
    ++table.next_serial;
    ++table.generation;
}

void forget_command(const Command& command) noexcept {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    for (std::size_t index = 0U; index < table.commands.size(); ++index) {
        if (table.commands[index].command != &command) {
            continue;
        }
        // Order is kept: the tool list follows the order commands were made.
        table.commands.erase(table.commands.begin() + static_cast<std::ptrdiff_t>(index));
        ++table.generation;
        return;
    }
}

void fill_live_commands(std::vector<Command*>& commands) {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    commands.clear();
    for (const CommandEntry& entry : table.commands) {
        if (!entry.scoped) {
            commands.push_back(entry.command);
        }
    }
}

std::uint64_t command_serial(const Command& command) noexcept {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    for (const CommandEntry& entry : table.commands) {
        if (entry.command == &command) {
            return entry.serial;
        }
    }
    return 0U;
}

bool set_command_scoped(const Command& command, const bool scoped) noexcept {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    for (CommandEntry& entry : table.commands) {
        if (entry.command != &command) {
            continue;
        }
        if (entry.scoped != scoped) {
            entry.scoped = scoped;
            ++table.generation;
        }
        return true;
    }
    return false;
}

bool command_live(const Command* const command, const std::uint64_t serial) noexcept {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    for (const CommandEntry& entry : table.commands) {
        if (entry.command == command && entry.serial == serial) {
            return true;
        }
    }
    return false;
}

void note_command_declared() noexcept {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    ++table.generation;
}

std::uint64_t command_directory_generation() noexcept {
    CommandDirectory& table = directory();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    const std::uint64_t generation = table.generation;
    return generation;
}

} // namespace gui_forms::detail
