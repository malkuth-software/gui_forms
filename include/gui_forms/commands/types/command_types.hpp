#pragma once

#include "gui_forms/export/application_export.hpp"
#include <cstdint>
#include <string>

namespace gui_forms {

struct GUI_FORMS_API CommandState final {
    std::string text;
    std::string description;
    std::string icon_id;
    std::string shortcut;
    std::string mnemonic;
    std::string availability_reason;
    bool enabled{true};
    bool visible{true};
    bool checked{};
    bool default_action{};
    bool destructive{};
    std::uint64_t generation{};
    bool checkable{};
};

// What a command is declared as, apart from its live state: the text it
// was made with and the description, shortcut and destructive mark set
// through Command's set_declared_ setters (the shortcut and destructive
// mark have no other setter; CommandState's copies follow these). A model's tool for the command
// and the MCP skill's commands.md are made from it, never from the live
// state, so a live retitle ("Undo Draw") changes neither (a host binds its
// approval of a skill to the skill's digests). The live label is what the
// snapshot reads.
struct GUI_FORMS_API CommandDeclaration final {
    std::string text;
    std::string description;
    std::string shortcut;
    bool destructive{};
};

struct GUI_FORMS_API CommandInvocation final {
    std::string command_id;
    std::string source_id;
    std::uint64_t sequence{};
};

struct GUI_FORMS_API CommandBindingOptions final {
    bool synchronize_text{true};
    bool synchronize_visibility{true};
    bool synchronize_accessible_description{true};
    // Appended to preserve the established three-boolean aggregate order.
    bool synchronize_enabled{true};
};

} // namespace gui_forms
