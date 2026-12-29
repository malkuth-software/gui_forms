#include "linux_printing.hpp"
#include "gui_forms/detail/environment.hpp"

#include "../../../platform/stxlib_bridge.hpp"

#include <stxlib/buffer.hpp>
#include <stxlib/children.hpp>
#include <stxlib/clocks.hpp>
#include <stxlib/numeric_text.hpp>
#include <stxlib/path.hpp>
#include <stxlib/result.hpp>
#include <stxlib/view.hpp>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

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
        const gui_forms::detail::LiveValue directory(gui_forms::detail::LiveVariable::temporary_directory);
        path_ = directory.view().starts_with('/') ? std::string(directory.view()) : std::string("/tmp");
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
    TemporaryPrintFile(TemporaryPrintFile&&) = delete;
    TemporaryPrintFile& operator=(TemporaryPrintFile&&) = delete;

    [[nodiscard]] bool opened() const noexcept { return descriptor_ >= 0; }
    [[nodiscard]] const std::string& path() const& noexcept { return path_; }
    const std::string& path() const&& = delete;
    // Writes all of `text`; false on a write error.
    [[nodiscard]] bool write(std::string_view text) noexcept {
        std::string_view rest = text;
        while (!rest.empty()) {
            // stxc-wait: disk a write of the job's PostScript to a local temporary file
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

// How long a command may run: lp hands the job to the scheduler and lpstat
// reads its list, so either ends at once unless the scheduler hangs.
constexpr stxlib::Duration command_deadline = stxlib::Duration::seconds(60);

// Runs `program` (found on PATH) with `arguments` through STXlib's child
// processes: standard input from the null device, its output and error
// captured into `output` (up to maximum_listing_bytes) or discarded when
// none is wanted, and waits for it, up to command_deadline (then it is
// killed). True when it exited 0.
bool run_command(std::string_view program, const std::vector<std::string>& arguments, std::string* output) {
    const stxlib::OperationResult<stxlib::TextView> name = platform::validated_text(program);
    if (!name.succeeded()) {
        return false;
    }
    std::vector<stxlib::PathText> words;
    words.reserve(arguments.size());
    for (const std::string& argument : arguments) {
        const stxlib::OperationResult<stxlib::TextView> word = platform::validated_text(argument);
        if (!word.succeeded()) {
            return false;
        }
        words.push_back(stxlib::PathText(*word.value()));
    }
    stxlib::ChildRequest request{};
    request.program = stxlib::PathText(*name.value());
    request.arguments = stxlib::View<stxlib::PathText>(words.data(), static_cast<stxlib::usize>(words.size()));
    request.streams = output != nullptr ? stxlib::ChildStreams::capture : stxlib::ChildStreams::discard;
    stxlib::OperationResult<stxlib::Child> started = stxlib::Child::start(request);
    if (!started.succeeded()) {
        return false;
    }
    stxlib::Child child = std::move(started).take_value();
    bool read = true;
    if (output != nullptr) {
        // Read before waiting: a child on a full pipe never ends.
        const stxlib::OperationResult<stxlib::Buffer<stxlib::Byte>> captured =
            child.read_output(maximum_listing_bytes);
        read = captured.succeeded();
        if (read) {
            const stxlib::View<stxlib::Byte> bytes = (*captured.value()).view();
            (*output).assign(reinterpret_cast<const char*>(bytes.data()), static_cast<std::size_t>(bytes.count()));
        }
    }
    stxlib::OperationResult<stxlib::ChildEnd> ended = child.wait(command_deadline);
    if (!ended.succeeded()) {
        static_cast<void>(child.kill());
        static_cast<void>(child.wait(stxlib::Duration::longest()));
        return false;
    }
    const std::uint32_t* const status = (*ended.value()).exit_status();
    return read && status != nullptr && *status == 0U;
}

} // namespace

bool lp_on_path() {
    const gui_forms::detail::LiveValue path(gui_forms::detail::LiveVariable::path);
    const std::string_view directories = path.set() ? path.view() : std::string_view("/usr/bin:/bin");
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
    const stxlib::text::NumberText copies = stxlib::text::to_text(static_cast<std::uint64_t>(request.settings.copies));
    const std::string copies_text = std::string(platform::standard_text(copies.view()));
    std::vector<std::string> arguments{"-t", request.title.empty() ? std::string("Document") : request.title, "-n",
                                       copies_text};
    if (!request.settings.printer.empty()) {
        arguments.push_back("-d");
        arguments.push_back(request.settings.printer);
    }
    arguments.push_back("--");
    arguments.push_back(file.path());
    if (!run_command("lp", arguments, nullptr)) {
        result.status.error = HostServiceError::backend_failure;
        return result;
    }
    result.completed = true;
    return result;
}

HostPrintersResult list_lp_printers() {
    HostPrintersResult result{};
    std::string output;
    const std::vector<std::string> arguments{"-a"};
    if (!run_command("lpstat", arguments, &output)) {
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
        // The capture holds lpstat's error lines too ("lpstat: ..."): a
        // printer's name never ends with a colon.
        if (space != std::string::npos && space < end && space > start &&
            !std::string_view(output).substr(start, space - start).ends_with(':')) {
            result.printers.push_back(output.substr(start, space - start));
        }
        start = end + 1U;
    }
    return result;
}

#endif
} // namespace gui_forms::host::detail
