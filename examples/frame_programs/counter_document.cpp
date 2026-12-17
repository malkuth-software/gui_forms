// A counter document for the frame programs example
// (docs/user/frame-programs.md): an ordinary GUI.Forms program with a
// button that counts and its own model tool, `counter_add`. Run by a frame
// it is a document of kind `counter`; the frame registers counter_add once
// for the kind, with a required `document`, and routes each call to the
// document it names.

#include <gui_forms/application.hpp>
#include <gui_forms/automation/tools/model_tools.hpp>
#include <gui_forms/basic_controls.hpp>
#include <gui_forms/control.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace gf = gui_forms;

namespace {

class Counter final : public gf::Component {
public:
    std::shared_ptr<gf::Button> button{};
    std::uint64_t count{};

    void add() {
        ++count;
        (*button).text = "Count " + std::to_string(count);
    }
};

Counter& counter() {
    static Counter document{};
    return document;
}

// counter_add: presses the counter once and answers its new count.
void counter_add(void* context, const gf::automation::ModelToolCall& call,
                 gf::automation::ModelToolReply& reply) {
    static_cast<void>(call);
    Counter& document = *static_cast<Counter*>(context);
    document.add();
    const std::string text = "count " + std::to_string(document.count);
    static_cast<void>(reply.text(text.data(), text.size()));
}

struct OnReady final {
    void operator()(gf::Window&, gf::ApplicationWindowHandle) const {
        Counter& document = counter();
        gf::on((*document.button).clicked(), document, &Counter::add);
        gf::automation::ModelToolSpec spec{};
        spec.name = "counter_add";
        spec.description = "Adds one to the counter and answers the new count.";
        spec.access = gf::automation::ModelToolAccess::acting;
        static_cast<void>(gf::automation::register_model_tool(spec, &counter_add, &document));
    }
};

} // namespace

int main() {
    gf::ApplicationCreateResult created = gf::Application::create(gf::ApplicationConfig{});
    if (!created) return 1;
    gf::Application& application = *created.application;
    const std::shared_ptr<gf::Panel> root = gf::make_control<gf::Panel>(gf::StableId("counter.root"));
    counter().button = gf::make_control<gf::Button>(gf::StableId("counter.add"), "Count 0");
    // placement: absolute. The root is a plain Panel, which places its children by their bounds.
    (*counter().button).set_requested_bounds(gf::Rect{20.0, 20.0, 140.0, 32.0});
    (*root).add_child(counter().button);
    gf::ApplicationWindowOptions options{};
    options.title = "Counter";
    options.initial_size = {240.0, 120.0};
    options.ready = OnReady{};
    const gf::ApplicationResult result =
        application.run(std::make_unique<gf::Window>(root, gf::Size{240.0, 120.0}), std::move(options));
    const int code = result.accepted() ? 0 : 1;
    return code;
}
