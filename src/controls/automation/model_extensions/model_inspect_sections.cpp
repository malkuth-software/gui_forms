#include "model_inspect_sections.hpp"

#include "../core/automation_internal.hpp"

#include "../../../core/diagnostics/function_trace/function_trace_summary.hpp"
#include "../../../core/model_inspection/model_inspection.hpp"

#include "gui_forms/allocation/statistics/allocation_statistics.hpp"
#include "gui_forms/window/window.hpp"

#include <cstddef>
#include <string>

namespace gui_forms::automation {

namespace {

void summary_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.window == nullptr) {
        text += "no window\n";
        return;
    }
    const SemanticSnapshot snapshot = detail::whole_window_snapshot(*request.window);
    text += model_inspection::window_state_summary(snapshot);
    text += '\n';
}

void layout_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.control == nullptr) {
        text += "name a target: layout reasons are a control's\n";
        return;
    }
    text += model_inspection::layout_reasons(*request.control);
}

void geometry_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.control == nullptr) {
        text += "name a target: geometry is a container's\n";
        return;
    }
    text += model_inspection::geometry_reading(*request.control);
}

void resources_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.window == nullptr) {
        text += "no window\n";
        return;
    }
    text += model_inspection::resource_summary((*request.window).image_resource_snapshot(), allocation_statistics());
}

// Functions listed: what a reader takes in at once.
constexpr std::size_t traced_functions_listed = 60U;

void trace_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    static_cast<void>(request);
    text += gui_forms::detail::function_trace_text(gui_forms::detail::summarize_function_trace(), traced_functions_listed);
}

} // namespace

std::size_t register_model_inspect_sections(ToolRegistry& tools) {
    std::size_t added = 0U;
    if (tools.add_inspect_section("summary",
                                  "the window in one paragraph: focus, selection, checked, expanded, busy, invalid, "
                                  "disabled and what waits on the user",
                                  &string_section<&summary_section>, nullptr) == ToolRegistration::added) {
        added = added + 1U;
    }
    // "layout" is the core's (bounds); this one says why.
    if (tools.add_inspect_section("layout_reasons",
                                  "why the target has its place and size: requested and arranged bounds, its layout "
                                  "properties, what its parent gives it, tight constraints and overflow records",
                                  &string_section<&layout_section>, nullptr) == ToolRegistration::added) {
        added = added + 1U;
    }
    if (tools.add_inspect_section("geometry",
                                  "the target's registered geometry (wells, seams, folds, shelves, reliefs): kind, "
                                  "name, classes and where its last layout placed each",
                                  &string_section<&geometry_section>, nullptr) == ToolRegistration::added) {
        added = added + 1U;
    }
    if (tools.add_inspect_section("resources", "the window's images and the counted allocations by subsystem",
                                  &string_section<&resources_section>, nullptr) == ToolRegistration::added) {
        added = added + 1U;
    }
    if (tools.add_inspect_section("trace",
                                  "the program's functions by the time each took itself, with calls, total and longest "
                                  "time, over the newest events of every thread; for a run launched with GUI_FORMS_DIAGNOSTICS=functions",
                                  &string_section<&trace_section>, nullptr) == ToolRegistration::added) {
        added = added + 1U;
    }
    return added;
}

} // namespace gui_forms::automation
