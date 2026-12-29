// Control declarations as text (control_declarations.hpp): the writer of a
// program's anatomies and primitive descriptors, and the reader that
// builds them again into storage of its own.

#include "../../collections/array.hpp"
#include "../../collections/vector.hpp"
#include "gui_forms/engine/control_declarations/control_declarations.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {

namespace detail {

// One part as read, owning its text; `states` are the part's own.
struct DeclaredPartText final {
    std::string name{};
    PartRole role{PartRole::region};
    std::string composed_from{};
    std::vector<AnatomyState> states{};
};

struct DeclaredSystemText final {
    std::string name{};
    std::vector<DeclaredPartText> parts{};
    std::vector<AnatomyState> states{};
    std::vector<std::string> custom_states{};
};

struct DeclaredStyleText final {
    std::string name{};
    std::string part{};
    StylePropertyKind kind{StylePropertyKind::number};
    double minimum{};
    double maximum{};
    double initial_number{};
    Color initial_colour{};
    std::vector<std::string> choices{};
    std::uint32_t initial_choice{};
    bool initial_boolean{};
    StylePropertyUse use{StylePropertyUse::paint};
    bool animatable{};
};

// One control type as read: its text first (filled while reading), then,
// once complete, the declarations whose views refer to that text (made by
// finish, after which the text is never changed). Held by pointer, so
// moving its owner moves no string the views refer to.
struct DeclaredControl final : public LibraryAllocated {
    std::size_t line{};
    std::string control_id{};
    std::vector<DeclaredPartText> parts{};
    std::vector<AnatomyState> states{};
    std::vector<std::string> custom_states{};
    std::vector<DeclaredSystemText> systems{};
    std::vector<DeclaredStyleText> styles{};

    std::vector<PartDeclaration> part_declarations{};
    std::vector<CustomStateDeclaration> custom_state_declarations{};
    std::vector<std::vector<PartDeclaration>> system_parts{};
    std::vector<std::vector<CustomStateDeclaration>> system_custom_states{};
    std::vector<ItemSystemDeclaration> system_declarations{};
    std::vector<std::vector<std::string_view>> style_choices{};
    std::vector<StylePropertyDeclaration> style_declarations{};

    [[nodiscard]] ControlAnatomy finish() {
        part_declarations.clear();
        for (const DeclaredPartText& part : parts) {
            part_declarations.push_back(PartDeclaration{part.name, part.role, part.composed_from, part.states});
        }
        custom_state_declarations.clear();
        for (const std::string& name : custom_states) {
            custom_state_declarations.push_back(CustomStateDeclaration{name});
        }
        system_parts.assign(systems.size(), {});
        system_custom_states.assign(systems.size(), {});
        for (std::size_t index = 0U; index < systems.size(); ++index) {
            for (const DeclaredPartText& part : systems[index].parts) {
                system_parts[index].push_back(PartDeclaration{part.name, part.role, part.composed_from, part.states});
            }
            for (const std::string& name : systems[index].custom_states) {
                system_custom_states[index].push_back(CustomStateDeclaration{name});
            }
        }
        system_declarations.clear();
        for (std::size_t index = 0U; index < systems.size(); ++index) {
            ItemSystemDeclaration system{};
            system.name = systems[index].name;
            system.parts = system_parts[index];
            system.states = systems[index].states;
            system.custom_states = system_custom_states[index];
            system_declarations.push_back(system);
        }
        style_choices.assign(styles.size(), {});
        for (std::size_t index = 0U; index < styles.size(); ++index) {
            for (const std::string& choice : styles[index].choices) {
                style_choices[index].push_back(choice);
            }
        }
        style_declarations.clear();
        for (std::size_t index = 0U; index < styles.size(); ++index) {
            const DeclaredStyleText& style = styles[index];
            StylePropertyDeclaration declaration{};
            declaration.name = style.name;
            declaration.part = style.part;
            declaration.kind = style.kind;
            declaration.minimum = style.minimum;
            declaration.maximum = style.maximum;
            declaration.initial_number = style.initial_number;
            declaration.initial_colour = style.initial_colour;
            declaration.choices = style_choices[index];
            declaration.initial_choice = style.initial_choice;
            declaration.initial_boolean = style.initial_boolean;
            declaration.use = style.use;
            declaration.animatable = style.animatable;
            style_declarations.push_back(declaration);
        }
        ControlAnatomy anatomy{};
        anatomy.control_id = control_id;
        anatomy.parts = part_declarations;
        anatomy.states = states;
        anatomy.custom_states = custom_state_declarations;
        anatomy.item_systems = system_declarations;
        anatomy.style_properties = style_declarations;
        return anatomy;
    }
};

struct DeclaredParameterText final {
    std::string name{};
    PrimitiveParameterKind kind{PrimitiveParameterKind::number};
    double minimum{};
    double maximum{};
    double default_number{};
    Color default_colour{};
    std::string default_choice{};
    bool animated{};
    std::vector<std::string> choices{};
};

// A declared primitive's stand-in: the descriptor read, over text it owns
// (made once by finish, as DeclaredControl's), drawing nothing. It derives
// zeros and fills transparent pixels, and says it is blank, so the engine
// composites nothing for it.
struct DeclaredPrimitive final : public EnginePrimitive, public LibraryAllocated {
    std::size_t line{};
    std::string name{};
    EngineVersion introduced{};
    std::vector<PartRole> roles{};
    std::vector<AnatomyState> states_read{};
    std::vector<EngineInput> inputs_read{};
    PrimitiveCost cost{};
    Insets outsets{};
    std::size_t prepared_values{};
    std::vector<DeclaredParameterText> parameters{};

    void finish() {
        parameter_choices_.assign(parameters.size(), {});
        parameter_declarations_.clear();
        for (std::size_t index = 0U; index < parameters.size(); ++index) {
            for (const std::string& choice : parameters[index].choices) {
                parameter_choices_[index].push_back(choice);
            }
        }
        for (std::size_t index = 0U; index < parameters.size(); ++index) {
            const DeclaredParameterText& parameter = parameters[index];
            PrimitiveParameterDeclaration declaration{};
            declaration.name = parameter.name;
            declaration.kind = parameter.kind;
            declaration.minimum = parameter.minimum;
            declaration.maximum = parameter.maximum;
            declaration.default_number = parameter.default_number;
            declaration.default_colour = parameter.default_colour;
            declaration.animated = parameter.animated;
            declaration.choices = parameter_choices_[index];
            parameter_declarations_.push_back(declaration);
        }
        descriptor_.name = name;
        descriptor_.introduced = introduced;
        descriptor_.roles = roles;
        descriptor_.states_read = states_read;
        descriptor_.parameters = parameter_declarations_;
        descriptor_.cost = cost;
        descriptor_.outsets = outsets;
        descriptor_.prepared_values = prepared_values;
        descriptor_.inputs_read = inputs_read;
    }

    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override { return descriptor_; }
    [[nodiscard]] bool blank(const PrimitiveParameterBlock&) const noexcept override { return true; }

private:
    void derive(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<double> values) const noexcept override {
        for (double& value : values) {
            value = 0.0;
        }
    }
    FillOutcome fill(const PrimitiveParameterBlock&, const PrimitiveTarget&, std::span<const double>,
              const PartRasterView& destination) const noexcept override {
        const std::size_t row = static_cast<std::size_t>(destination.extent.width) * 4U;
        for (std::uint32_t y = 0U; y < destination.extent.height; ++y) {
            const std::span<std::uint8_t> pixels =
                destination.pixels.subspan(static_cast<std::size_t>(y) * destination.row_bytes, row);
            std::fill(pixels.begin(), pixels.end(), std::uint8_t{0});
        }
        return FillOutcome::drawn;
    }

    std::vector<std::vector<std::string_view>> parameter_choices_{};
    std::vector<PrimitiveParameterDeclaration> parameter_declarations_{};
    PrimitiveDescriptor descriptor_{};
};

// A declared effect's stand-in: its declaration over text it owns, and an
// entry whose thunks do nothing (a one-byte state constructed in place, a
// frame that draws nothing), so EffectRegistry::add checks it as it checks
// the program's own entry. Never attached: a theme check only finds it.
struct DeclaredEffect final : public LibraryAllocated {
    std::size_t line{};
    std::string name{};
    std::string parent{};
    EffectDeclaration declaration{};
    EffectEntry entry{};
};

} // namespace detail

namespace {

void* stand_in_construct(void* const storage) noexcept {
    return storage;
}

void stand_in_run(void* const, const void* const, const EffectFrame&, EffectCanvas&) noexcept {}

std::string_view effect_outcome_name(const EffectRegistrationOutcome outcome) noexcept {
    switch (outcome) {
    case EffectRegistrationOutcome::registered: return "registered";
    case EffectRegistrationOutcome::registry_full: return "registry_full";
    case EffectRegistrationOutcome::name_not_snake_case: return "name_not_snake_case";
    case EffectRegistrationOutcome::duplicate_name: return "duplicate_name";
    case EffectRegistrationOutcome::no_parent: return "no_parent";
    case EffectRegistrationOutcome::setup_without_budget: return "setup_without_budget";
    case EffectRegistrationOutcome::frame_rate_out_of_range: return "frame_rate_out_of_range";
    case EffectRegistrationOutcome::outsets_out_of_range: return "outsets_out_of_range";
    case EffectRegistrationOutcome::backdrop_out_of_range: return "backdrop_out_of_range";
    case EffectRegistrationOutcome::vocabulary_version_unknown: return "vocabulary_version_unknown";
    }
    return "unknown";
}

constexpr std::string_view declarations_header = "# gui-forms control declarations 1";

std::string kebab_of(const std::string_view snake) {
    std::string kebab(snake);
    std::replace(kebab.begin(), kebab.end(), '_', '-');
    return kebab;
}

std::string snake_of(const std::string_view kebab) {
    std::string snake(kebab);
    std::replace(snake.begin(), snake.end(), '-', '_');
    return snake;
}

// The shortest text that reads back `value`.
std::string number_text(const double value) {
    stx::Array<char, 64> buffer{};
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string text(buffer.data(), written.ptr);
    return text;
}

const std::array<char, 16> hex_digits{'0', '1', '2', '3', '4', '5', '6', '7',
                                      '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

void append_hex_byte(std::string& text, const std::uint8_t byte) {
    text += hex_digits[static_cast<std::size_t>(byte >> 4U)];
    text += hex_digits[static_cast<std::size_t>(byte & 0x0FU)];
}

std::string colour_text(const Color colour) {
    std::string text = "#";
    append_hex_byte(text, colour.red);
    append_hex_byte(text, colour.green);
    append_hex_byte(text, colour.blue);
    append_hex_byte(text, colour.alpha);
    return text;
}

void append_states(std::string& text, const std::span<const AnatomyState> states) {
    if (states.empty()) {
        return;
    }
    text += " states=";
    for (std::size_t index = 0U; index < states.size(); ++index) {
        if (index > 0U) {
            text += ',';
        }
        text += kebab_of(anatomy_state_name(states[index]));
    }
}

void append_part(std::string& text, const PartDeclaration& part) {
    text += kebab_of(part.name);
    text += ' ';
    text += kebab_of(part_role_name(part.role));
    if (!part.composed_from.empty()) {
        text += " composed-from=";
        text += kebab_of(part.composed_from);
    }
    append_states(text, part.states);
    text += '\n';
}

void append_style(std::string& text, const StylePropertyDeclaration& style) {
    text += "style ";
    text += style.name;
    text += ' ';
    text += style.part.empty() ? std::string("-") : kebab_of(style.part);
    text += ' ';
    text += style_property_kind_name(style.kind);
    text += " use=";
    text += style_property_use_name(style.use);
    switch (style.kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::length:
    case StylePropertyKind::angle:
    case StylePropertyKind::integer:
        text += " minimum=" + number_text(style.minimum);
        text += " maximum=" + number_text(style.maximum);
        text += " initial=" + number_text(style.initial_number);
        break;
    case StylePropertyKind::colour: text += " initial=" + colour_text(style.initial_colour); break;
    case StylePropertyKind::choice: {
        text += " choices=";
        for (std::size_t index = 0U; index < style.choices.size(); ++index) {
            if (index > 0U) {
                text += ',';
            }
            text += style.choices[index];
        }
        if (style.initial_choice < style.choices.size()) {
            text += " initial=";
            text += style.choices[style.initial_choice];
        }
        break;
    }
    case StylePropertyKind::boolean: text += style.initial_boolean ? " initial=true" : " initial=false"; break;
    default:
        // A kind outside the enumeration: validate_control_anatomy admits none; no
        // range or initial value is written.
        break;
    }
    if (style.animatable) {
        text += " animatable=yes";
    }
    text += '\n';
}

void append_control(std::string& text, const ControlAnatomy& anatomy) {
    text += "control ";
    text += kebab_of(anatomy.control_id);
    text += '\n';
    for (const PartDeclaration& part : anatomy.parts) {
        text += "part ";
        append_part(text, part);
    }
    for (const AnatomyState state : anatomy.states) {
        text += "publish ";
        text += kebab_of(anatomy_state_name(state));
        text += '\n';
    }
    for (const CustomStateDeclaration& state : anatomy.custom_states) {
        text += "state ";
        text += kebab_of(state.name);
        text += '\n';
    }
    for (const ItemSystemDeclaration& system : anatomy.item_systems) {
        const std::string system_name = kebab_of(system.name);
        text += "item " + system_name + "\n";
        for (const PartDeclaration& part : system.parts) {
            text += "item-part " + system_name + " ";
            append_part(text, part);
        }
        for (const AnatomyState state : system.states) {
            text += "item-publish " + system_name + " " + kebab_of(anatomy_state_name(state)) + "\n";
        }
        for (const CustomStateDeclaration& state : system.custom_states) {
            text += "item-state " + system_name + " " + kebab_of(state.name) + "\n";
        }
    }
    for (const StylePropertyDeclaration& style : anatomy.style_properties) {
        append_style(text, style);
    }
}

std::string_view parameter_kind_name(const PrimitiveParameterKind kind) noexcept {
    switch (kind) {
    case PrimitiveParameterKind::number: return "number";
    case PrimitiveParameterKind::colour: return "colour";
    case PrimitiveParameterKind::choice: return "choice";
    }
    return "number";
}

void append_primitive(std::string& text, const PrimitiveDescriptor& descriptor) {
    text += "primitive ";
    text += kebab_of(descriptor.name);
    text += " introduced=" + std::to_string(descriptor.introduced.major) + "." +
            std::to_string(descriptor.introduced.minor);
    text += " roles=";
    for (std::size_t index = 0U; index < descriptor.roles.size(); ++index) {
        if (index > 0U) {
            text += ',';
        }
        text += kebab_of(part_role_name(descriptor.roles[index]));
    }
    text += " cost=" + std::to_string(descriptor.cost.per_device_pixel) + "," + std::to_string(descriptor.cost.fixed) +
            "," + std::to_string(descriptor.cost.preparation_per_device_pixel);
    append_states(text, descriptor.states_read);
    if (!descriptor.inputs_read.empty()) {
        text += " inputs=";
        for (std::size_t index = 0U; index < descriptor.inputs_read.size(); ++index) {
            if (index > 0U) {
                text += ',';
            }
            text += kebab_of(engine_input_name(descriptor.inputs_read[index]));
        }
    }
    const Insets& outsets = descriptor.outsets;
    const bool outside = outsets.left != 0.0 || outsets.top != 0.0 || outsets.right != 0.0 || outsets.bottom != 0.0;
    if (outside) {
        text += " outsets=" + number_text(outsets.left) + "," + number_text(outsets.top) + "," +
                number_text(outsets.right) + "," + number_text(outsets.bottom);
    }
    if (descriptor.prepared_values != 0U) {
        text += " prepared=" + std::to_string(descriptor.prepared_values);
    }
    text += '\n';
    for (const PrimitiveParameterDeclaration& parameter : descriptor.parameters) {
        text += "parameter ";
        text += kebab_of(parameter.name);
        text += ' ';
        text += parameter_kind_name(parameter.kind);
        if (parameter.kind == PrimitiveParameterKind::number) {
            text += " minimum=" + number_text(parameter.minimum);
            text += " maximum=" + number_text(parameter.maximum);
            text += " default=" + number_text(parameter.default_number);
        } else if (parameter.kind == PrimitiveParameterKind::colour) {
            text += " default=" + colour_text(parameter.default_colour);
        } else {
            text += " choices=";
            for (std::size_t index = 0U; index < parameter.choices.size(); ++index) {
                if (index > 0U) {
                    text += ',';
                }
                text += kebab_of(parameter.choices[index]);
            }
            const double position = parameter.default_number;
            const bool listed = position >= 0.0 && position < static_cast<double>(parameter.choices.size());
            if (listed) {
                text += " default=";
                text += kebab_of(parameter.choices[static_cast<std::size_t>(position)]);
            }
        }
        if (parameter.animated) {
            text += " animated=yes";
        }
        text += '\n';
    }
}

void append_effect(std::string& text, const EffectEntry& entry) {
    const EffectDeclaration& declaration = *entry.declaration;
    text += "effect ";
    text += kebab_of(declaration.name);
    text += " parent=";
    text += kebab_of(entry.parent);
    text += " version=" + std::to_string(declaration.engine_version);
    text += " rate=" + number_text(declaration.frames_per_second);
    const Insets& outsets = declaration.outsets;
    const bool outside = outsets.left != 0.0 || outsets.top != 0.0 || outsets.right != 0.0 || outsets.bottom != 0.0;
    if (outside) {
        text += " outsets=" + number_text(outsets.left) + "," + number_text(outsets.top) + "," +
                number_text(outsets.right) + "," + number_text(outsets.bottom);
    }
    if (declaration.backdrop) {
        text += " backdrop=" + number_text(declaration.backdrop_margin);
    }
    text += '\n';
}

// -- reading -------------------------------------------------------------------

// The whitespace-separated words of one line, borrowed from it.
void split_words(const std::string_view line, stx::Vector<std::string_view>& words) {
    words.clear();
    std::size_t at = 0U;
    while (at < line.size()) {
        while (at < line.size() && (line[at] == ' ' || line[at] == '\t' || line[at] == '\r')) {
            ++at;
        }
        const std::size_t start = at;
        while (at < line.size() && line[at] != ' ' && line[at] != '\t' && line[at] != '\r') {
            ++at;
        }
        if (at > start) {
            words.append_or_throw(line.substr(start, at - start));
        }
    }
}

// Splits a comma-separated list, borrowed from `text`; an empty text is no
// item.
void split_list(const std::string_view text, stx::Vector<std::string_view>& items) {
    items.clear();
    std::size_t start = 0U;
    while (start <= text.size() && !text.empty()) {
        const std::size_t comma = text.find(',', start);
        const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
        items.append_or_throw(text.substr(start, end - start));
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1U;
    }
}

std::optional<double> read_number(const std::string_view text) {
    double value{};
    const char* const last = text.data() + text.size();
    const std::from_chars_result result = std::from_chars(text.data(), last, value);
    if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::uint32_t> read_unsigned(const std::string_view text) {
    std::uint32_t value{};
    const char* const last = text.data() + text.size();
    const std::from_chars_result result = std::from_chars(text.data(), last, value);
    if (result.ec != std::errc{} || result.ptr != last) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::uint8_t> read_hex_byte(const std::string_view text) {
    std::uint32_t value{};
    const char* const last = text.data() + text.size();
    const std::from_chars_result result = std::from_chars(text.data(), last, value, 16);
    if (result.ec != std::errc{} || result.ptr != last || value > 255U) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(value);
}

// `#rrggbb` or `#rrggbbaa`.
std::optional<Color> read_colour(const std::string_view text) {
    if ((text.size() != 7U && text.size() != 9U) || text[0] != '#') {
        return std::nullopt;
    }
    Color colour{};
    const std::optional<std::uint8_t> red = read_hex_byte(text.substr(1U, 2U));
    const std::optional<std::uint8_t> green = read_hex_byte(text.substr(3U, 2U));
    const std::optional<std::uint8_t> blue = read_hex_byte(text.substr(5U, 2U));
    if (!red || !green || !blue) {
        return std::nullopt;
    }
    colour.red = *red;
    colour.green = *green;
    colour.blue = *blue;
    if (text.size() == 9U) {
        const std::optional<std::uint8_t> alpha = read_hex_byte(text.substr(7U, 2U));
        if (!alpha) {
            return std::nullopt;
        }
        colour.alpha = *alpha;
    }
    return colour;
}

} // namespace

// The reader's state over one text: the declarations being filled, the
// entry it is in, and the first defect.
struct ControlDeclarationsReader final {
    ControlDeclarations& output;
    std::size_t line{};
    std::string error{};
    stx::Vector<std::string_view> words{};
    stx::Vector<std::string_view> items{};
    detail::DeclaredControl* control{};
    detail::DeclaredPrimitive* primitive{};

    [[nodiscard]] bool finish(ControlDeclarationsRead& result);

    bool fail(std::string message) {
        if (error.empty()) {
            error = std::move(message);
        }
        return false;
    }

    [[nodiscard]] std::string_view word_at(const std::size_t index) const {
        const stx::Vector<std::string_view>::Read values = words.view();
        if (index >= values.size()) {
            throw std::out_of_range("control declaration token");
        }
        return *(values.begin() + static_cast<std::ptrdiff_t>(index));
    }

    [[nodiscard]] std::string_view item_at(const std::size_t index) const {
        const stx::Vector<std::string_view>::Read values = items.view();
        if (index >= values.size()) {
            throw std::out_of_range("control declaration token");
        }
        return *(values.begin() + static_cast<std::ptrdiff_t>(index));
    }

    // The value of `key=` among the words from `first`, or none.
    [[nodiscard]] std::optional<std::string_view> attribute(const std::size_t first, const std::string_view key) const {
        stx::Vector<std::string_view>::Read suffix = words.view();
        static_cast<void>(suffix.take(std::min(first, suffix.size())));
        for (const std::string_view word : suffix) {
            if (word.size() > key.size() && word.substr(0U, key.size()) == key && word[key.size()] == '=') {
                return word.substr(key.size() + 1U);
            }
        }
        return std::nullopt;
    }

    // Every word from `first` is `key=value` with a key `admitted` lists.
    bool attributes_known(const std::size_t first, const std::span<const std::string_view> admitted) {
        stx::Vector<std::string_view>::Read suffix = words.view();
        static_cast<void>(suffix.take(std::min(first, suffix.size())));
        for (const std::string_view word : suffix) {
            const std::size_t equals = word.find('=');
            if (equals == std::string_view::npos) {
                return fail("'" + std::string(word) + "' is not key=value");
            }
            const std::string_view key = word.substr(0U, equals);
            bool known = false;
            for (const std::string_view name : admitted) {
                known = known || name == key;
            }
            if (!known) {
                return fail("unknown attribute '" + std::string(key) + "'");
            }
        }
        return true;
    }

    bool read_states(const std::optional<std::string_view> list, std::vector<AnatomyState>& states) {
        states.clear();
        if (!list) {
            return true;
        }
        split_list(*list, items);
        for (const std::string_view item : items.view()) {
            const stxlib::Optional<AnatomyState> state = anatomy_state_from_name(snake_of(item));
            if (state.absent()) {
                return fail("unknown state '" + std::string(item) + "'");
            }
            states.push_back(*state.value());
        }
        return true;
    }

    bool read_part(const std::size_t first, detail::DeclaredPartText& part) {
        constexpr stx::Array<std::string_view, 2> admitted{"composed-from", "states"};
        if (words.size() < first + 2U) {
            return fail("a part is `<name> <role>`");
        }
        if (!attributes_known(first + 2U, admitted)) {
            return false;
        }
        part.name = snake_of(word_at(first));
        const stxlib::Optional<PartRole> role = part_role_from_name(snake_of(word_at(first + 1U)));
        if (role.absent()) {
            return fail("unknown part role '" + std::string(word_at(first + 1U)) + "'");
        }
        part.role = *role.value();
        const std::optional<std::string_view> composed = attribute(first + 2U, "composed-from");
        if (composed) {
            part.composed_from = snake_of(*composed);
        }
        return read_states(attribute(first + 2U, "states"), part.states);
    }

    detail::DeclaredSystemText* system_named(const std::string_view written) {
        if (control == nullptr) {
            return nullptr;
        }
        const std::string name = snake_of(written);
        for (detail::DeclaredSystemText& system : (*control).systems) {
            if (system.name == name) {
                return &system;
            }
        }
        return nullptr;
    }

    bool read_number_range(const std::size_t first, double& minimum, double& maximum, double& initial,
                           const std::string_view initial_key) {
        const std::optional<std::string_view> low = attribute(first, "minimum");
        const std::optional<std::string_view> high = attribute(first, "maximum");
        const std::optional<std::string_view> start = attribute(first, initial_key);
        if (!low || !high || !start) {
            return fail("a number needs minimum, maximum and " + std::string(initial_key));
        }
        const std::optional<double> low_value = read_number(*low);
        const std::optional<double> high_value = read_number(*high);
        const std::optional<double> start_value = read_number(*start);
        if (!low_value || !high_value || !start_value) {
            return fail("a malformed number");
        }
        minimum = *low_value;
        maximum = *high_value;
        initial = *start_value;
        return true;
    }

    bool read_style() {
        constexpr stx::Array<std::string_view, 6> admitted{"use", "minimum", "maximum", "initial", "choices", "animatable"};
        if (control == nullptr) {
            return fail("a style entry before any control");
        }
        if (words.size() < 4U) {
            return fail("a style is `<--name> <part> <kind> use=<use> ...`");
        }
        if (!attributes_known(4U, admitted)) {
            return false;
        }
        detail::DeclaredStyleText style{};
        style.name = std::string(word_at(1));
        if (word_at(2) != "-") {
            style.part = snake_of(word_at(2));
        }
        const stxlib::Optional<StylePropertyKind> kind = style_property_kind_from_name(word_at(3));
        if (kind.absent()) {
            return fail("unknown style kind '" + std::string(word_at(3)) + "'");
        }
        style.kind = *kind.value();
        const std::optional<std::string_view> use = attribute(4U, "use");
        if (!use) {
            return fail("a style needs use=");
        }
        const stxlib::Optional<StylePropertyUse> known_use = style_property_use_from_name(*use);
        if (known_use.absent()) {
            return fail("unknown style use '" + std::string(*use) + "'");
        }
        style.use = *known_use.value();
        const std::optional<std::string_view> animatable = attribute(4U, "animatable");
        if (animatable && *animatable != "yes" && *animatable != "no") {
            return fail("animatable is yes or no");
        }
        style.animatable = animatable && *animatable == "yes";
        const std::optional<std::string_view> initial = attribute(4U, "initial");
        switch (style.kind) {
        case StylePropertyKind::number:
        case StylePropertyKind::length:
        case StylePropertyKind::angle:
        case StylePropertyKind::integer:
            if (!read_number_range(4U, style.minimum, style.maximum, style.initial_number, "initial")) {
                return false;
            }
            break;
        case StylePropertyKind::colour: {
            if (!initial) {
                return fail("a colour needs initial=");
            }
            const std::optional<Color> colour = read_colour(*initial);
            if (!colour) {
                return fail("a malformed colour");
            }
            style.initial_colour = *colour;
            break;
        }
        case StylePropertyKind::choice: {
            const std::optional<std::string_view> choices = attribute(4U, "choices");
            if (!choices || !initial) {
                return fail("a choice needs choices= and initial=");
            }
            split_list(*choices, items);
            for (const std::string_view item : items.view()) {
                style.choices.push_back(std::string(item));
            }
            const std::vector<std::string>::const_iterator found =
                std::find(style.choices.begin(), style.choices.end(), *initial);
            if (found == style.choices.end()) {
                return fail("initial is not one of the choices");
            }
            style.initial_choice = static_cast<std::uint32_t>(found - style.choices.begin());
            break;
        }
        case StylePropertyKind::boolean:
            if (!initial || (*initial != "true" && *initial != "false")) {
                return fail("a boolean needs initial=true|false");
            }
            style.initial_boolean = *initial == "true";
            break;
        default:
            // A kind outside the enumeration: the kind word was read from the
            // vocabulary above, so none reaches here.
            return fail("an unknown style property kind");
        }
        (*control).styles.push_back(std::move(style));
        return true;
    }

    bool read_primitive() {
        constexpr stx::Array<std::string_view, 7> admitted{"introduced", "roles",   "cost",    "states",
                                                           "inputs",     "outsets", "prepared"};
        if (words.size() < 2U) {
            return fail("a primitive is `<name> ...`");
        }
        if (!attributes_known(2U, admitted)) {
            return false;
        }
        std::unique_ptr<detail::DeclaredPrimitive> made = std::make_unique<detail::DeclaredPrimitive>();
        detail::DeclaredPrimitive& declared = *made;
        declared.line = line;
        declared.name = snake_of(word_at(1));
        const std::optional<std::string_view> introduced = attribute(2U, "introduced");
        const std::optional<std::string_view> roles = attribute(2U, "roles");
        const std::optional<std::string_view> cost = attribute(2U, "cost");
        if (!introduced || !roles || !cost) {
            return fail("a primitive needs introduced=, roles= and cost=");
        }
        const std::size_t dot = (*introduced).find('.');
        if (dot == std::string_view::npos) {
            return fail("introduced is <major>.<minor>");
        }
        const std::optional<std::uint32_t> major = read_unsigned((*introduced).substr(0U, dot));
        const std::optional<std::uint32_t> minor = read_unsigned((*introduced).substr(dot + 1U));
        if (!major || !minor || *major > 65535U || *minor > 65535U) {
            return fail("introduced is <major>.<minor>");
        }
        declared.introduced = EngineVersion{static_cast<std::uint16_t>(*major), static_cast<std::uint16_t>(*minor)};
        split_list(*roles, items);
        for (const std::string_view item : items.view()) {
            const stxlib::Optional<PartRole> role = part_role_from_name(snake_of(item));
            if (role.absent()) {
                return fail("unknown part role '" + std::string(item) + "'");
            }
            declared.roles.push_back(*role.value());
        }
        split_list(*cost, items);
        if (items.size() != 3U) {
            return fail("cost is <per-pixel>,<fixed>,<preparation>");
        }
        const std::optional<std::uint32_t> per_pixel = read_unsigned(item_at(0));
        const std::optional<std::uint32_t> fixed = read_unsigned(item_at(1));
        const std::optional<std::uint32_t> preparation = read_unsigned(item_at(2));
        if (!per_pixel || !fixed || !preparation) {
            return fail("cost is three whole numbers");
        }
        declared.cost = PrimitiveCost{*per_pixel, *fixed, *preparation};
        if (!read_states(attribute(2U, "states"), declared.states_read)) {
            return false;
        }
        const std::optional<std::string_view> inputs = attribute(2U, "inputs");
        if (inputs) {
            split_list(*inputs, items);
            for (const std::string_view item : items.view()) {
                bool known = false;
                for (std::size_t input = 0U; input < engine_input_count; ++input) {
                    const EngineInput named = static_cast<EngineInput>(input);
                    if (kebab_of(engine_input_name(named)) != item) {
                        continue;
                    }
                    declared.inputs_read.push_back(named);
                    known = true;
                }
                if (!known) {
                    return fail("unknown engine input '" + std::string(item) + "'");
                }
            }
        }
        const std::optional<std::string_view> outsets = attribute(2U, "outsets");
        if (outsets) {
            split_list(*outsets, items);
            if (items.size() != 4U) {
                return fail("outsets is <left>,<top>,<right>,<bottom>");
            }
            const std::optional<double> left = read_number(item_at(0));
            const std::optional<double> top = read_number(item_at(1));
            const std::optional<double> right = read_number(item_at(2));
            const std::optional<double> bottom = read_number(item_at(3));
            if (!left || !top || !right || !bottom) {
                return fail("a malformed number");
            }
            declared.outsets = Insets{*left, *top, *right, *bottom};
        }
        const std::optional<std::string_view> prepared = attribute(2U, "prepared");
        if (prepared) {
            const std::optional<std::uint32_t> count = read_unsigned(*prepared);
            if (!count) {
                return fail("prepared is a whole number");
            }
            declared.prepared_values = *count;
        }
        output.declared_primitives_.push_back(std::move(made));
        primitive = output.declared_primitives_.back().get();
        control = nullptr;
        return true;
    }

    bool read_effect() {
        constexpr stx::Array<std::string_view, 5> admitted{"parent", "version", "rate", "outsets", "backdrop"};
        if (words.size() < 2U) {
            return fail("an effect is `<name> parent=<type> version=<n> rate=<n> ...`");
        }
        if (!attributes_known(2U, admitted)) {
            return false;
        }
        std::unique_ptr<detail::DeclaredEffect> made = std::make_unique<detail::DeclaredEffect>();
        detail::DeclaredEffect& declared = *made;
        declared.line = line;
        declared.name = snake_of(word_at(1));
        const std::optional<std::string_view> parent = attribute(2U, "parent");
        const std::optional<std::string_view> version = attribute(2U, "version");
        const std::optional<std::string_view> rate = attribute(2U, "rate");
        if (!parent || !version || !rate) {
            return fail("an effect needs parent=, version= and rate=");
        }
        declared.parent = snake_of(*parent);
        const std::optional<std::uint32_t> read_version = read_unsigned(*version);
        const std::optional<double> read_rate = read_number(*rate);
        if (!read_version || !read_rate) {
            return fail("a malformed number");
        }
        declared.declaration.engine_version = *read_version;
        declared.declaration.frames_per_second = *read_rate;
        const std::optional<std::string_view> outsets = attribute(2U, "outsets");
        if (outsets) {
            split_list(*outsets, items);
            if (items.size() != 4U) {
                return fail("outsets is <left>,<top>,<right>,<bottom>");
            }
            const std::optional<double> left = read_number(item_at(0));
            const std::optional<double> top = read_number(item_at(1));
            const std::optional<double> right = read_number(item_at(2));
            const std::optional<double> bottom = read_number(item_at(3));
            if (!left || !top || !right || !bottom) {
                return fail("a malformed number");
            }
            declared.declaration.outsets = Insets{*left, *top, *right, *bottom};
        }
        const std::optional<std::string_view> backdrop = attribute(2U, "backdrop");
        if (backdrop) {
            const std::optional<double> margin = read_number(*backdrop);
            if (!margin) {
                return fail("a malformed number");
            }
            declared.declaration.backdrop = true;
            declared.declaration.backdrop_margin = *margin;
        }
        output.declared_effects_.push_back(std::move(made));
        control = nullptr;
        primitive = nullptr;
        return true;
    }

    bool read_parameter() {
        constexpr stx::Array<std::string_view, 5> admitted{"minimum", "maximum", "default", "choices", "animated"};
        if (primitive == nullptr) {
            return fail("a parameter before any primitive");
        }
        if (words.size() < 3U) {
            return fail("a parameter is `<name> <kind> ...`");
        }
        if (!attributes_known(3U, admitted)) {
            return false;
        }
        detail::DeclaredParameterText parameter{};
        parameter.name = snake_of(word_at(1));
        const std::optional<std::string_view> animated = attribute(3U, "animated");
        if (animated && *animated != "yes" && *animated != "no") {
            return fail("animated is yes or no");
        }
        parameter.animated = animated && *animated == "yes";
        const std::optional<std::string_view> given = attribute(3U, "default");
        if (word_at(2) == "number") {
            parameter.kind = PrimitiveParameterKind::number;
            if (!read_number_range(3U, parameter.minimum, parameter.maximum, parameter.default_number, "default")) {
                return false;
            }
        } else if (word_at(2) == "colour") {
            parameter.kind = PrimitiveParameterKind::colour;
            if (!given) {
                return fail("a colour needs default=");
            }
            const std::optional<Color> colour = read_colour(*given);
            if (!colour) {
                return fail("a malformed colour");
            }
            parameter.default_colour = *colour;
        } else if (word_at(2) == "choice") {
            parameter.kind = PrimitiveParameterKind::choice;
            const std::optional<std::string_view> choices = attribute(3U, "choices");
            if (!choices || !given) {
                return fail("a choice needs choices= and default=");
            }
            split_list(*choices, items);
            for (const std::string_view item : items.view()) {
                parameter.choices.push_back(snake_of(item));
            }
            const std::string chosen = snake_of(*given);
            const std::vector<std::string>::const_iterator found =
                std::find(parameter.choices.begin(), parameter.choices.end(), chosen);
            if (found == parameter.choices.end()) {
                return fail("default is not one of the choices");
            }
            parameter.default_number = static_cast<double>(found - parameter.choices.begin());
        } else {
            return fail("unknown parameter kind '" + std::string(word_at(2)) + "'");
        }
        (*primitive).parameters.push_back(std::move(parameter));
        return true;
    }

    bool read_control_entry() {
        const std::string_view category = word_at(0);
        if (category == "control") {
            if (words.size() != 2U) {
                return fail("a control is `control <type>`");
            }
            std::unique_ptr<detail::DeclaredControl> made = std::make_unique<detail::DeclaredControl>();
            (*made).line = line;
            (*made).control_id = snake_of(word_at(1));
            output.storage_.push_back(std::move(made));
            control = output.storage_.back().get();
            primitive = nullptr;
            return true;
        }
        if (category == "primitive") {
            return read_primitive();
        }
        if (category == "effect") {
            return read_effect();
        }
        if (category == "published-value") {
            if (words.size() != 2U) {
                return fail("`published-value <name>`");
            }
            const std::string name(word_at(1));
            const bool repeated = std::find(output.published_values_.begin(), output.published_values_.end(), name) !=
                                  output.published_values_.end();
            if (repeated) {
                return fail("published value '" + name + "' is named twice");
            }
            output.published_values_.push_back(name);
            control = nullptr;
            primitive = nullptr;
            return true;
        }
        if (category == "parameter") {
            return read_parameter();
        }
        if (category == "style") {
            return read_style();
        }
        if (control == nullptr) {
            return fail("'" + std::string(category) + "' before any control");
        }
        if (category == "part") {
            detail::DeclaredPartText part{};
            if (!read_part(1U, part)) {
                return false;
            }
            (*control).parts.push_back(std::move(part));
            return true;
        }
        if (category == "publish" || category == "state") {
            if (words.size() != 2U) {
                return fail("`" + std::string(category) + " <state>`");
            }
            if (category == "state") {
                (*control).custom_states.push_back(snake_of(word_at(1)));
                return true;
            }
            std::vector<AnatomyState> one{};
            if (!read_states(word_at(1), one)) {
                return false;
            }
            (*control).states.push_back(one[0]);
            return true;
        }
        if (category == "item") {
            if (words.size() != 2U) {
                return fail("`item <system>`");
            }
            detail::DeclaredSystemText system{};
            system.name = snake_of(word_at(1));
            (*control).systems.push_back(std::move(system));
            return true;
        }
        if (category == "item-part" || category == "item-publish" || category == "item-state") {
            if (words.size() < 3U) {
                return fail("`" + std::string(category) + " <system> ...`");
            }
            detail::DeclaredSystemText* const system = system_named(word_at(1));
            if (system == nullptr) {
                return fail("no item system '" + std::string(word_at(1)) + "'");
            }
            if (category == "item-part") {
                detail::DeclaredPartText part{};
                if (!read_part(2U, part)) {
                    return false;
                }
                (*system).parts.push_back(std::move(part));
                return true;
            }
            if (words.size() != 3U) {
                return fail("`" + std::string(category) + " <system> <state>`");
            }
            if (category == "item-state") {
                (*system).custom_states.push_back(snake_of(word_at(2)));
                return true;
            }
            std::vector<AnatomyState> one{};
            if (!read_states(word_at(2), one)) {
                return false;
            }
            (*system).states.push_back(one[0]);
            return true;
        }
        return fail("unknown entry '" + std::string(category) + "'");
    }
};

std::string write_control_declarations(const std::span<const ControlAnatomy> controls,
                                       const PrimitiveRegistry* const primitives) {
    ControlDeclarationsSource source{};
    source.controls = controls;
    source.primitives = primitives;
    std::string text = write_control_declarations(source);
    return text;
}

std::string write_control_declarations(const ControlDeclarationsSource& source) {
    std::string text(declarations_header);
    text += '\n';
    for (const ControlAnatomy& anatomy : source.controls) {
        append_control(text, anatomy);
    }
    if (source.primitives != nullptr) {
        const std::span<const EnginePrimitive* const> builtin = builtin_primitive_registry().primitives();
        for (const EnginePrimitive* const primitive : (*source.primitives).primitives()) {
            const bool built_in = std::find(builtin.begin(), builtin.end(), primitive) != builtin.end();
            if (built_in) {
                continue;
            }
            append_primitive(text, (*primitive).descriptor());
        }
    }
    if (source.effects != nullptr) {
        for (std::size_t index = 0U; index < (*source.effects).count(); ++index) {
            const EffectEntry& entry = (*source.effects).at(index);
            const std::string_view name = (*entry.declaration).name;
            const bool built_in = source.built_in_effects != nullptr && (*source.built_in_effects).find(name) != nullptr;
            if (built_in) {
                continue;
            }
            append_effect(text, entry);
        }
    }
    for (const std::string& value : source.published_values) {
        text += "published-value " + value + "\n";
    }
    return text;
}

// The read entries made into the declarations: each anatomy made over text
// no longer changed and checked, the primitives and effects registered;
// false with `result`'s line and error at the first refused.
bool ControlDeclarationsReader::finish(ControlDeclarationsRead& result) {
    // The anatomies, each made over text no longer changed, and checked.
    ControlDeclarations& made = output;
    for (const std::unique_ptr<detail::DeclaredControl>& made_control : made.storage_) {
        const ControlAnatomy anatomy = (*made_control).finish();
        const AnatomyValidation validation = validate_control_anatomy(anatomy);
        if (validation.defect != AnatomyDefect::none) {
            result.line = (*made_control).line;
            result.error = std::string(anatomy_defect_name(validation.defect));
            return false;
        }
        made.anatomies_.push_back(anatomy);
    }
    // The built-in primitives, then the declared stand-ins, each checked as
    // the registry checks a program's.
    made.registry_ = builtin_primitive_registry();
    for (const std::unique_ptr<detail::DeclaredPrimitive>& made_primitive : made.declared_primitives_) {
        (*made_primitive).finish();
        const RegistrationOutcome outcome = made.registry_.register_primitive(*made_primitive);
        if (outcome != RegistrationOutcome::registered) {
            result.line = (*made_primitive).line;
            result.error = std::string(registration_outcome_name(outcome));
            return false;
        }
    }
    // The declared effects' stand-ins, each checked as the registry checks
    // a program's entry.
    for (const std::unique_ptr<detail::DeclaredEffect>& effect : made.declared_effects_) {
        detail::DeclaredEffect& declared = *effect;
        declared.declaration.name = declared.name;
        declared.entry.declaration = &declared.declaration;
        declared.entry.parent = declared.parent;
        declared.entry.size = 1U;
        declared.entry.alignment = 1U;
        declared.entry.construct = &stand_in_construct;
        declared.entry.run = &stand_in_run;
        const EffectRegistrationOutcome outcome = made.effects_.add(declared.entry);
        if (outcome != EffectRegistrationOutcome::registered) {
            result.line = declared.line;
            result.error = "effect " + declared.name + ": " + std::string(effect_outcome_name(outcome));
            return false;
        }
    }
    return true;
}

ControlDeclarations::ControlDeclarations() = default;
ControlDeclarations::~ControlDeclarations() = default;

ControlDeclarationsRead read_control_declarations(const std::string_view text) {
    ControlDeclarationsRead result{};
    std::unique_ptr<ControlDeclarations> declarations = std::make_unique<ControlDeclarations>();
    ControlDeclarationsReader reader{*declarations};
    std::size_t line_start = 0U;
    bool header_seen = false;
    while (line_start < text.size()) {
        std::size_t line_end = text.find('\n', line_start);
        if (line_end == std::string_view::npos) {
            line_end = text.size();
        }
        std::string_view line = text.substr(line_start, line_end - line_start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1U);
        }
        line_start = line_end + 1U;
        reader.line = reader.line + 1U;
        if (!header_seen) {
            header_seen = true;
            if (line != declarations_header) {
                result.line = reader.line;
                result.error = "the text begins `" + std::string(declarations_header) + "`";
                return result;
            }
            continue;
        }
        split_words(line, reader.words);
        if (reader.words.empty() || reader.word_at(0).starts_with("#")) {
            continue;
        }
        if (!reader.read_control_entry()) {
            result.line = reader.line;
            result.error = reader.error;
            return result;
        }
    }
    if (!header_seen) {
        result.line = 1U;
        result.error = "the text is empty";
        return result;
    }
    if (!reader.finish(result)) {
        return result;
    }
    result.declarations = std::move(declarations);
    return result;
}

} // namespace gui_forms
