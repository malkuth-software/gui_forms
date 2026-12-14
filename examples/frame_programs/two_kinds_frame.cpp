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
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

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

gf::HostedDocumentOptions document_options(const std::string& program, const std::string& kind,
                                           const std::filesystem::path& recovery) {
    gf::HostedDocumentOptions options{};
    options.executable = program;
    options.kind = kind;
    options.recovery_path = recovery.string();
    return options;
}

void turn(gf::Window& window, const std::vector<std::shared_ptr<gf::HostedDocument>>& documents) {
    static_cast<void>(window.drain_posted_work());
    for (const std::shared_ptr<gf::HostedDocument>& document : documents) {
        (*(*document).surface()).check_watchdog(gf::FrameClock::now());
    }
    window.perform_layout();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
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
    const std::filesystem::path recovery = std::filesystem::temp_directory_path() / "gui_forms_two_kinds_frame";
    std::filesystem::create_directories(recovery);
    const std::shared_ptr<gf::Panel> root = gf::make_control<gf::Panel>(gf::StableId("frame.root"));
    const std::shared_ptr<gf::HostedDocument> notes =
        gf::make_control<gf::HostedDocument>(gf::StableId("frame.notes1"));
    const std::shared_ptr<gf::HostedDocument> counter =
        gf::make_control<gf::HostedDocument>(gf::StableId("frame.counter1"));
    (*notes).set_requested_bounds(gf::Rect{0.0, 0.0, 320.0, 240.0});
    (*counter).set_requested_bounds(gf::Rect{330.0, 0.0, 240.0, 240.0});
    (*root).add_child(notes);
    (*root).add_child(counter);
    gf::Window window(root, gf::Size{580.0, 250.0});
    window.perform_layout();
    const std::vector<std::shared_ptr<gf::HostedDocument>> documents{notes, counter};
    try {
        (*notes).start(document_options(argv[1], "notes", recovery / "notes1"));
        (*counter).start(document_options(argv[2], "counter", recovery / "counter1"));
    } catch (const std::exception& error) {
        std::cerr << "a document could not start: " << error.what() << '\n';
        return 1;
    }
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < deadline &&
           ((*notes).status() != gf::ContentSurfaceStatus::live ||
            (*counter).status() != gf::ContentSurfaceStatus::live)) {
        turn(window, documents);
    }
    // What a model's `documents` tool lists.
    for (const std::shared_ptr<gf::HostedDocument>& document : gf::HostedDocument::running()) {
        std::cout << (*document).name() << " [" << (*document).options().kind << "] generation "
                  << (*document).generation()
                  << ((*document).status() == gf::ContentSurfaceStatus::live ? " live" : " not live") << '\n';
    }
    const bool live = (*notes).status() == gf::ContentSurfaceStatus::live &&
                      (*counter).status() == gf::ContentSurfaceStatus::live;
    if (!live) {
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
