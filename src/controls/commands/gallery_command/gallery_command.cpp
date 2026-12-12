#include "../../../core/collections/array.hpp"
#include "gui_forms/commands/gallery_command/gallery_command.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/window.hpp"

#include "gui_forms/text.hpp"
#include "gui_forms/types/string/string.hpp"
#include "../../../platform/optional_text_bridge.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

bool valid_item_id(std::string_view item_id) {
    const bool result = !item_id.empty() && validate_utf8(item_id).valid();
    return result;
}

} // namespace

GalleryCommand::GalleryCommand(std::shared_ptr<Command> command) : command_(std::move(command)) {
    if (!command_) {
        throw std::invalid_argument("GalleryCommand requires a Command");
    }
}

void GalleryCommand::set_value(stxlib::Optional<gui_forms::String> item_id) {
    if (item_id.present() && !valid_item_id((*item_id.value()))) {
        throw std::invalid_argument("GalleryCommand values are non-empty, valid UTF-8 item IDs");
    }
    if (value_ == item_id) {
        return;
    }
    value_ = std::move(item_id);
    gui_forms::detail::call_out_last(value_changed_, platform::standard_optional_text(value_));
}

bool GalleryCommand::commit(std::string item_id, std::string_view source_id) {
    const bool executed = commit_into(std::move(item_id), nullptr, source_id);
    return executed;
}

bool GalleryCommand::commit_routed(std::string item_id, Window& window, std::string_view source_id) {
    const bool executed = commit_into(std::move(item_id), &window, source_id);
    return executed;
}

bool GalleryCommand::commit_into(std::string item_id, Window* window, std::string_view source_id) {
    if (!is_alive() || !(*command_).state().enabled || !valid_item_id(item_id)) {
        return false;
    }
    // The committed value replaces the preview: no cancellation is raised.
    previewing_.reset();
    if (!(value_.present() && (*value_.value()) == item_id)) {
        value_.set(std::move(item_id));
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         value_changed_, platform::standard_optional_text(value_))) {
            return false;
        }
    }
    // The Command is shared and may outlive a handler's changes; hold it.
    const std::shared_ptr<Command> command = command_;
    if (window != nullptr) {
        const bool routed = (*command).execute_routed(*window, source_id);
        return routed;
    }
    const bool executed = (*command).execute(source_id);
    return executed;
}

bool GalleryCommand::preview(std::string item_id, std::string_view source_id) {
    if (!is_alive() || !(*command_).state().enabled || !valid_item_id(item_id)) {
        return false;
    }
    if (previewing_.present() && (*previewing_.value()) == item_id) {
        return false;
    }
    previewing_.set(item_id);
    const GalleryPreview requested{std::move(item_id), std::string(source_id)};
    gui_forms::detail::call_out_last(preview_requested_, requested);
    return true;
}

void GalleryCommand::cancel_preview(std::string_view source_id) {
    if (previewing_.absent()) {
        return;
    }
    const GalleryPreview cancelled{std::move((*previewing_.value())), std::string(source_id)};
    previewing_.reset();
    gui_forms::detail::call_out_last(preview_cancelled_, cancelled);
}

void GalleryCommand::on_dispose() noexcept {
    previewing_.reset();
    value_changed_.disconnect_all();
    preview_requested_.disconnect_all();
    preview_cancelled_.disconnect_all();
}

namespace {

// The events GalleryCommand adds to those of Component, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> gallery_command_interactions{{
    {.name = "value_changed", .payload = "std::optional<std::string>", .mutable_payload = false},
    {.name = "preview_requested", .payload = "GalleryPreview", .mutable_payload = false},
    {.name = "preview_cancelled", .payload = "GalleryPreview", .mutable_payload = false},
}};

} // namespace

void GalleryCommand::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), gallery_command_interactions.begin(),
                        gallery_command_interactions.end());
}

} // namespace gui_forms
