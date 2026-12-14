// A notes document for the frame programs example
// (docs/user/frame-programs.md): an ordinary GUI.Forms program, one
// multiline text box. Run by a frame it is a document of kind `notes`:
// it marks itself unsaved as the text changes and gives the frame its
// text as the recovery copy, and takes a copy back when the frame offers
// one. Run alone it is a small window; the same calls keep their state and
// send nothing.

#include <gui_forms/application.hpp>
#include <gui_forms/basic_controls.hpp>
#include <gui_forms/content/hosted/hosted_document_state.hpp>
#include <gui_forms/control.hpp>
#include <gui_forms/controls/text_box.hpp>

#include <memory>
#include <string>
#include <utility>

namespace gf = gui_forms;

namespace {

// The document: its text box, followed while it lives.
class Notes final : public gf::Component {
public:
    std::shared_ptr<gf::TextBox> box{};

    void changed(const std::string& text) {
        static_cast<void>(text);
        gf::note_hosted_document_change();
    }
};

Notes& notes() {
    static Notes document{};
    return document;
}

void write_copy(void* context, std::string& contents) {
    const Notes& document = *static_cast<const Notes*>(context);
    contents = (*document.box).text.read();
}

struct OnReady final {
    void operator()(gf::Window&, gf::ApplicationWindowHandle) const {
        Notes& document = notes();
        std::string copy{};
        if (gf::read_hosted_recovery(copy)) {
            (*document.box).text = copy;
            // Back in the document, unsaved until saved.
            gf::note_hosted_document_change();
        }
        gf::set_hosted_recovery_writer(&write_copy, &document);
        gf::on((*document.box).text_changed(), document, &Notes::changed);
    }
};

} // namespace

int main() {
    gf::ApplicationCreateResult created = gf::Application::create(gf::ApplicationConfig{});
    if (!created) return 1;
    gf::Application& application = *created.application;
    const std::shared_ptr<gf::Panel> root = gf::make_control<gf::Panel>(gf::StableId("notes.root"));
    notes().box = gf::make_control<gf::TextBox>(gf::StableId("notes.text"));
    (*notes().box).multiline = true;
    (*notes().box).dock = gf::DockStyle::fill;
    (*root).add_child(notes().box);
    gf::ApplicationWindowOptions options{};
    options.title = "Notes";
    options.initial_size = {320.0, 240.0};
    options.ready = OnReady{};
    const gf::ApplicationResult result =
        application.run(std::make_unique<gf::Window>(root, gf::Size{320.0, 240.0}), std::move(options));
    const int code = result.accepted() ? 0 : 1;
    return code;
}
