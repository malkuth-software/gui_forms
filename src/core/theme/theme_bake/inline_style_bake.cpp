#include "inline_style_bake.hpp"
#include "theme_bake.hpp"
#include "../../engine/primitive_registry/primitive_registry_choice.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::detail {

std::shared_ptr<const ControlInlineStyle> baked_inline_style(const CompiledInlineStyle& style, const Theme& theme,
                                                             std::vector<ThemeCompileDiagnostic>& diagnostics) {
    ThemeRuleSheet sheet{};
    const std::span<const std::byte> bytes = std::as_bytes(style.sheet);
    if (!read_rule_sheet_bake(bytes, sheet)) {
        ThemeCompileDiagnostic refused{};
        refused.code = "E991";
        refused.name = "inline_style_bake_unreadable";
        refused.file = "inline:compiled";
        refused.detail = "the compiled inline style was written for another engine version or is damaged; "
                         "rebuild it with gui_forms_add_inline_styles";
        diagnostics.push_back(std::move(refused));
        return nullptr;
    }
    const PrimitiveRegistry& registry = sheet_primitive_registry(theme.engine().registry());
    const CompiledThemeRules* const against = style.theme_bound ? &theme.engine().rules() : nullptr;
    std::shared_ptr<ControlInlineStyle> made = make_library_shared<ControlInlineStyle>();
    (*made).text = std::string(style.text);
    (*made).theme_bound = style.theme_bound;
    (*made).baked = &style;
    (*made).rules = CompiledThemeRules::compile_inline(sheet, registry, against);
    std::shared_ptr<const ControlInlineStyle> result(std::move(made));
    return result;
}

std::shared_ptr<const ControlInlineStyle> restyled_inline_style(const ControlInlineStyle& current,
                                                                const ControlAnatomy& anatomy,
                                                                const std::string_view stable_id,
                                                                const std::string_view file, const Theme& theme,
                                                                std::vector<ThemeCompileDiagnostic>& diagnostics) {
    if (current.baked != nullptr) {
        return baked_inline_style(*current.baked, theme, diagnostics);
    }
    return compile_inline_style(current.text, anatomy, stable_id, file, theme, diagnostics);
}

} // namespace gui_forms::detail
