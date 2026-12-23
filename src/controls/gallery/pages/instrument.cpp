#include "pages.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "instrument_form.hpp"

#include <memory>

namespace gui_forms::gallery::pages {

// Owns the instrument page: the controls demo/pages/instrument.form
// describes. The instrument shows the model's level.
class InstrumentPage final : public gui_forms::Component {
public:
    InstrumentPage(const std::shared_ptr<Surface>& body, const PageContext& context) {
        document_.initialize_component(*this);
        (*document_.gallery_instrument).set_value((*context.compiled).model.state().instrument_value);
        mount_form_children(*document_.gallery_instrument_document, *body);
    }

private:
    InstrumentDocument<InstrumentPage> document_{};
};

void add_instrument(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<InstrumentPage>(page, *context));
}

} // namespace gui_forms::gallery::pages
