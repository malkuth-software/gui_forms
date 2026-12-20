#include "linux_printing.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace gui_forms::host::detail {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)

namespace {

// Device pixels a logical unit (96 a inch) for 150 dots an inch.
constexpr double print_scale = 150.0 / 96.0;
// What a printer listing may be.
constexpr std::size_t maximum_listing_bytes = 65536U;

// Removes the job's file when the job ends, however it ends.
class TemporaryPrintFile final {
public:
    TemporaryPrintFile() {
        const char* const directory = std::getenv("TMPDIR");
        path_ = directory != nullptr && directory[0] == '/' ? std::string(directory) : std::string("/tmp");
        path_.append("/gui-forms-print-XXXXXX");
        descriptor_ = mkstemp(path_.data());
        if (descriptor_ < 0) {
            path_.clear();
        }
    }
    ~TemporaryPrintFile() {
        // Nothing can act on a failed close in a destructor.
        static_cast<void>(close_file());
        if (!path_.empty()) {
            unlink(path_.c_str());
        }
    }
    TemporaryPrintFile(const TemporaryPrintFile&) = delete;
    TemporaryPrintFile& operator=(const TemporaryPrintFile&) = delete;

    [[nodiscard]] bool opened() const noexcept { return descriptor_ >= 0; }
    [[nodiscard]] const std::string& path() const& noexcept { return path_; }
    const std::string& path() const&& = delete;
    // Writes all of `text`; false on a write error.
    [[nodiscard]] bool write(std::string_view text) noexcept {
        std::string_view rest = text;
        while (!rest.empty()) {
            const ssize_t count = ::write(descriptor_, rest.data(), rest.size());
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                return false;
            }
            rest.remove_prefix(static_cast<std::size_t>(count));
        }
        return true;
    }
    [[nodiscard]] bool close_file() noexcept {
        if (descriptor_ < 0) {
            return true;
        }
        const int closed = ::close(descriptor_);
        descriptor_ = -1;
        return closed == 0;
    }

private:
    std::string path_{};
    int descriptor_{-1};
};

// Runs `arguments` (found on PATH) with standard input from /dev/null, its
// output into `output` (up to maximum_listing_bytes; with no output wanted,
// to /dev/null) and waits for it. True when it exited 0.
bool run_command(const std::vector<std::string>& arguments, std::string* output) {
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1U);
    for (const std::string& argument : arguments) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    int channel[2] = {-1, -1};
    if (output != nullptr && pipe(channel) != 0) {
        return false;
    }
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        if (output != nullptr) {
            close(channel[0]);
            close(channel[1]);
        }
        return false;
    }
    bool prepared = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0) == 0;
    if (output != nullptr) {
        prepared = prepared && posix_spawn_file_actions_adddup2(&actions, channel[1], STDOUT_FILENO) == 0 &&
                   posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) == 0 &&
                   posix_spawn_file_actions_addclose(&actions, channel[0]) == 0 &&
                   posix_spawn_file_actions_addclose(&actions, channel[1]) == 0;
    } else {
        prepared = prepared &&
                   posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0) == 0 &&
                   posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) == 0;
    }
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
    // No channel or socket of this process reaches the command.
    prepared = prepared && posix_spawn_file_actions_addclosefrom_np(&actions, 3) == 0;
#endif
    pid_t child = 0;
    const int spawned = prepared ? posix_spawnp(&child, argv[0], &actions, nullptr, argv.data(), environ) : -1;
    posix_spawn_file_actions_destroy(&actions);
    if (output != nullptr) {
        close(channel[1]);
    }
    if (spawned != 0) {
        if (output != nullptr) {
            close(channel[0]);
        }
        return false;
    }
    if (output != nullptr) {
        char buffer[4096];
        for (;;) {
            const ssize_t count = read(channel[0], buffer, sizeof(buffer));
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                break;
            }
            if ((*output).size() < maximum_listing_bytes) {
                (*output).append(buffer, static_cast<std::size_t>(count));
            }
        }
        close(channel[0]);
    }
    int status = 0;
    pid_t waited = -1;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    return waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

} // namespace

bool lp_on_path() {
    const char* const path = std::getenv("PATH");
    const std::string_view directories = path != nullptr ? std::string_view(path) : std::string_view("/usr/bin:/bin");
    std::size_t start = 0U;
    while (start <= directories.size()) {
        std::size_t end = directories.find(':', start);
        if (end == std::string_view::npos) {
            end = directories.size();
        }
        const std::string_view directory = directories.substr(start, end - start);
        if (!directory.empty() && directory.front() == '/') {
            std::string candidate(directory);
            candidate.append("/lp");
            struct stat facts{};
            if (stat(candidate.c_str(), &facts) == 0 && S_ISREG(facts.st_mode) && access(candidate.c_str(), X_OK) == 0) {
                return true;
            }
        }
        start = end + 1U;
    }
    return false;
}

HostPrintResult print_lp_sheets(const HostPrintRequest& request) {
    HostPrintResult result{};
    TemporaryPrintFile file;
    if (!file.opened()) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    const HostPrintPaper& paper = request.settings.paper;
    const std::size_t count = (*request.source).sheet_count();
    std::string text;
    print_postscript_prologue(request.title, paper, count, text);
    bool written = file.write(text);
    for (std::size_t sheet = 0U; written && sheet < count; ++sheet) {
        HostImage image{};
        written = (*request.source).render_sheet(sheet, print_scale, image);
        if (written) {
            print_postscript_sheet(sheet + 1U, image.view(), paper, text);
            written = !text.empty() && file.write(text);
        }
    }
    if (written) {
        print_postscript_trailer(text);
        written = file.write(text);
    }
    written = file.close_file() && written;
    if (!written) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    std::vector<std::string> arguments{"lp", "-t", request.title.empty() ? std::string("Document") : request.title,
                                       "-n", std::to_string(request.settings.copies)};
    if (!request.settings.printer.empty()) {
        arguments.push_back("-d");
        arguments.push_back(request.settings.printer);
    }
    arguments.push_back("--");
    arguments.push_back(file.path());
    if (!run_command(arguments, nullptr)) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    result.completed = true;
    return result;
}

HostPrintersResult list_lp_printers() {
    HostPrintersResult result{};
    std::string output;
    const std::vector<std::string> arguments{"lpstat", "-a"};
    if (!run_command(arguments, &output)) {
        // No scheduler running, or no printer: none to name.
        return result;
    }
    std::size_t start = 0U;
    while (start < output.size()) {
        std::size_t end = output.find('\n', start);
        if (end == std::string::npos) {
            end = output.size();
        }
        const std::size_t space = output.find(' ', start);
        if (space != std::string::npos && space < end && space > start) {
            result.printers.push_back(output.substr(start, space - start));
        }
        start = end + 1U;
    }
    return result;
}

#endif
} // namespace gui_forms::host::detail
