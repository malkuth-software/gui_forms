// A frame program with two kinds of document (docs/user/frame-programs.md),
// driven headless: a notes document and a counter document, each an
// ordinary GUI.Forms program in a process of its own, side by side in one
// frame window. The example shows both live, lists them as a model's
// `documents` tool would, and closes the frame the way a frame does: each
// document's own save question in turn (HostedCloseSequence).
//
// The documents' paths are the two arguments (notes, then counter). macOS,
// Linux and Windows; on a platform without hosted content the example says
// so and exits 0.

#include <gui_forms/component.hpp>
#include <gui_forms/content.hpp>
#include <gui_forms/control/stable_id/stable_id.hpp>
#include <gui_forms/controls/hosted_document.hpp>
#include <gui_forms/controls/panel.hpp>
#include <gui_forms/event.hpp>
#include <gui_forms/window/window.hpp>

#include <chrono>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <stxlib/clocks.hpp>
#include <stxlib/files.hpp>
#include <stxlib/path.hpp>
#include <stxlib/threads.hpp>

namespace gf = gui_forms;

namespace {

// The frame's close: the sequence's answer.
class FrameClose final : public gf::Component {
public:
    bool finished{};
    bool allowed{};
    void answered(bool agreed) {
        finished = true;
        allowed = agreed;
    }
};

// How long the frame waits for its documents to come up. A document's own
// start timeout is the same bound: on a busy machine a program may take
// longer than the default to say hello, and the frame's wait, not a
// shorter timeout of its own, is what gives up on it.
constexpr std::chrono::seconds start_bound{20};

gf::HostedDocumentOptions document_options(const std::string& program, const std::string& kind,
                                           const std::string& recovery) {
    gf::HostedDocumentOptions options{};
    options.executable = program;
    options.kind = kind;
    options.recovery_path = recovery;
    options.start_timeout = start_bound;
    return options;
}

// A document that will not become live without a restart: it stopped.
bool stopped(gf::ContentSurfaceStatus status) {
    return status == gf::ContentSurfaceStatus::failed || status == gf::ContentSurfaceStatus::ended ||
           status == gf::ContentSurfaceStatus::abandoned;
}

// A document came up once it published its first frame and was live at
// least once since. Each comes up on its own: under load one may turn
// stale and recover while the other starts, so both are never required
// live at the same instant (the watchdog's stale and recovered counts say
// what happened meanwhile).
void look_for_start(const gf::HostedDocument& document, bool& up) {
    const bool framed = (*document.surface()).statistics().frames_published != 0U;
    if (framed && document.status() == gf::ContentSurfaceStatus::live) {
        up = true;
    }
}

// The start is decided for a document once it came up or has stopped.
bool decided(const gf::HostedDocument& document, bool up) {
    return up || stopped(document.status());
}

void turn(gf::Window& window, const std::vector<std::shared_ptr<gf::HostedDocument>>& documents) {
    static_cast<void>(window.drain_posted_work());
    for (const std::shared_ptr<gf::HostedDocument>& document : documents) {
        (*(*document).surface()).check_watchdog(gf::FrameClock::now());
    }
    window.perform_layout();
    stxlib::sleep_for(stxlib::Duration::milliseconds(5));
}

// What a document that did not come up left behind, so a stall says which
// side it is on: no layer and no semantics means nothing reached the frame
// after the hello; layers or semantics without a published frame mean the
// document's flush arrived and its frame did not, or was refused.
void report_start(const gf::HostedDocument& document) {
    const gf::ContentSurface& surface = *document.surface();
    const gf::ContentRequest request = surface.request();
    const gf::ContentSurfaceStatistics counts = surface.statistics();
    std::cerr << document.name() << ": request " << request.size.width << 'x' << request.size.height
              << " generation " << request.generation << "; frames published " << counts.frames_published
              << ", refused " << counts.frames_refused << " (last "
              << gf::content_publish_result_name(counts.last_refusal) << "), dropped " << counts.frames_dropped
              << "; heartbeats " << counts.heartbeats << "; semantics " << counts.semantics_published
              << "; layers " << document.layers().size() << "; stale " << counts.stale_transitions
              << ", recovered " << counts.recoveries << '\n';
}

// `name` in the folder `folder` names (STXlib's join), or empty when it
// cannot be spelt.
std::string path_in(const stxlib::Path& folder, const char* const name) {
    std::string text{};
    const stxlib::OperationResult<stxlib::Path> relative = stxlib::Path::parse_bytes(name, std::strlen(name));
    if (relative.failed()) {
        return text;
    }
    const stxlib::OperationResult<stxlib::Path> joined = folder.join(*relative.value());
    if (joined.failed()) {
        return text;
    }
    const stxlib::PathText spelled = (*joined.value()).text();
    text.assign(spelled.data(), spelled.count());
    return text;
}

} // namespace

int main(int argc, char** argv) {
    if (gf::hosted_content_support() != gf::HostedContentSupport::available) {
        std::cout << "hosted content is not available on this platform\n";
        return 0;
    }
    if (argc < 3) {
        std::cerr << "usage: two_kinds_frame <notes_document> <counter_document>\n";
        return 2;
    }
    // A frame keeps its documents' recovery copies in the user's
    // application data; the example keeps them in the temporary folder.
    const stxlib::OperationResult<stxlib::Path> temporary = stxlib::temporary_directory();
    if (temporary.failed()) {
        std::cerr << "the host names no temporary folder\n";
        return 1;
    }
    const std::string folder = path_in(*temporary.value(), "gui_forms_two_kinds_frame");
    const stxlib::OperationResult<stxlib::Path> recovery = stxlib::Path::parse_bytes(folder.data(), folder.size());
    if (recovery.failed() || stxlib::create_directories(*recovery.value()).failed()) {
        std::cerr << "the recovery folder could not be made\n";
        return 1;
    }
    const std::shared_ptr<gf::Panel> root = gf::make_control<gf::Panel>(gf::StableId("frame.root"));
    const std::shared_ptr<gf::HostedDocument> notes =
        gf::make_control<gf::HostedDocument>(gf::StableId("frame.notes1"));
    const std::shared_ptr<gf::HostedDocument> counter =
        gf::make_control<gf::HostedDocument>(gf::StableId("frame.counter1"));
    // placement: absolute. The root is a plain Panel, which places its children by their bounds.
    (*notes).set_requested_bounds(gf::Rect{0.0, 0.0, 320.0, 240.0});
    (*counter).set_requested_bounds(gf::Rect{330.0, 0.0, 240.0, 240.0});
    (*root).add_child(notes);
    (*root).add_child(counter);
    gf::Window window(root, gf::Size{580.0, 250.0});
    window.perform_layout();
    const std::vector<std::shared_ptr<gf::HostedDocument>> documents{notes, counter};
    try {
        (*notes).start(document_options(argv[1], "notes", path_in(*recovery.value(), "notes1")));
        (*counter).start(document_options(argv[2], "counter", path_in(*recovery.value(), "counter1")));
    } catch (const std::exception& error) {
        std::cerr << "a document could not start: " << error.what() << '\n';
        return 1;
    }
    // Until each document's start is decided (live, or stopped with its
    // cause); the bound is only the upper limit of the wait.
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + start_bound;
    bool notes_up = false;
    bool counter_up = false;
    while (std::chrono::steady_clock::now() < deadline &&
           !(decided(*notes, notes_up) && decided(*counter, counter_up))) {
        turn(window, documents);
        look_for_start(*notes, notes_up);
        look_for_start(*counter, counter_up);
    }
    // What a model's `documents` tool lists.
    for (const std::shared_ptr<gf::HostedDocument>& document : gf::HostedDocument::running()) {
        std::cout << (*document).name() << " [" << (*document).options().kind << "] generation "
                  << (*document).generation() << ' ' << gf::content_surface_status_name((*document).status());
        if (!(*document).failure().empty()) {
            std::cout << ": " << (*document).failure();
        }
        std::cout << '\n';
    }
    for (const std::shared_ptr<gf::HostedDocument>& document : documents) {
        const gf::ContentSurfaceStatistics counts = (*(*document).surface()).statistics();
        std::cout << (*document).name() << ": stale " << counts.stale_transitions << ", recovered "
                  << counts.recoveries << '\n';
    }
    const bool up = notes_up && counter_up && !stopped((*notes).status()) && !stopped((*counter).status());
    if (!up) {
        report_start(*notes);
        report_start(*counter);
        std::cerr << "the documents did not come up\n";
        return 1;
    }
    // Closing the frame: each document's own question in turn.
    FrameClose close{};
    gf::HostedCloseSequence sequence(documents);
    gf::on(sequence.finished(), close, &FrameClose::answered);
    sequence.begin();
    const std::chrono::steady_clock::time_point closing =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!close.finished && std::chrono::steady_clock::now() < closing) {
        turn(window, documents);
    }
    std::cout << (close.allowed ? "every document agreed; the frame closes\n"
                                : "a document kept the frame open\n");
    return close.finished && close.allowed ? 0 : 1;
}
