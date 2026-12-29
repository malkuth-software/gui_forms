// The GUI.Forms form compiler (stage FD, phase FD5; owner decision FD-4):
// generates a form document's C++ header with the same parser, model and
// checks the run-time loader uses. Shipped in the SDK.
//
//   gui_forms_form_compiler <document.form> --class <Name> --output <header>
//                           [--namespace <a::b>] [--type <description>]...
//                           [--composite <description>]... [--check]
//   gui_forms_form_compiler <document.control> --control --class <Name> --output <header>
//                           [--namespace <a::b>] [--type <description>]... [--check]
//   gui_forms_form_compiler --schema --output <schema.json>
//                           [--type <description>]... [--composite <description>]...
//                           [--controls <declarations file>]... [--check]
//   gui_forms_form_compiler <document.settings> --settings --class <Name> --output <header>
//                           --form <settings.form> [--namespace <a::b>] [--form-root <id>]
//                           [--form-source <member>] [--check]
//   gui_forms_form_compiler <document.form> --fixture <fixture file> --check
//                           [--type <description>]... [--composite <description>]...
//
// With --fixture the document is a mockup's form and the file its fixture
// (form_fixture.hpp): both are read as a mockup load reads them, the
// fixture is checked against the form's model (check_form_fixture), and
// its refusals (E807 and the others of its reading, E819 against the form)
// are reported as the load would report them. It writes nothing, so
// --check is required and there is no --class or --output.
//
// With --settings the document is a settings schema
// (src/core/form_language/settings_schema): the header holds its typed
// class over gui_forms::SettingsFields, and --form names the settings form
// document written beside it, which a build compiles like any form. Its
// root is --form-root (default `settings`) and its bindings read the
// owner's --form-source (default `settings`).
//
// With --schema there is no document: the output is the form schema as a
// designer reads it (form_schema_export.hpp), every type a document
// compiled with the same --type and --composite options may name.
//
// With --control the document is a composite control (cp34): it is read,
// checked and compiled as load_composite_definition does, and the header
// holds a CompositeControl class embedding it (control_generator.hpp).
// A lock beside the document (<document.control>.lock, control_lock.hpp)
// is checked against its model first: a renamed or removed name, or a
// changed kind, within the locked major version is E923.
//
// Each --type adds an application type the document may name:
// "<name>,<C++ class>,<registry base type>,<header>" (add_application_type
// in form_catalog.hpp), for example
// "note_card,my_app::NoteCard,user_control,my_app/note_card.hpp".
//
// Each --composite adds a composite control's type (cp34):
// "<document.control>,<C++ class>,<header>" (add_composite_type), the
// class and header gui_forms_add_control generates from that document. A
// form names it by the document's name and fills its slot with its
// children; a composite document may name the composites before it.
//
// Each --controls (schema mode) reads a control declarations file
// (gui_forms/engine/control_declarations) and lists, for each --type it
// declares, the type's registered style properties.
//
// Writes the header only when its bytes change, so a build that runs the
// compiler on every configure rebuilds nothing. With --check it writes
// nothing and fails when the header differs from what it would write.
// Diagnostics go to standard error, one per line, located by file, line
// and column. Exit status: 0 done, 1 refused or stale, 2 usage or I/O.

#include "form_catalog.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/engine/control_declarations/control_declarations.hpp"

#include "../../src/core/control_language/composite_definition/composite_definition.hpp"
#include "../../src/core/control_language/control_generator/control_generator.hpp"
#include "../../src/core/control_language/control_lock/control_lock.hpp"
#include "../../src/core/control_language/control_model/control_model.hpp"
#include "../../src/core/form_language/form_fixture/form_fixture.hpp"
#include "../../src/core/form_language/form_generator/form_generator.hpp"
#include "../../src/core/form_language/form_model/form_model.hpp"
#include "../../src/core/form_language/form_schema_export/form_schema_export.hpp"
#include "../../src/core/form_language/form_xml/form_xml.hpp"
#include "../../src/core/form_language/settings_schema/settings_schema.hpp"
#include "../../src/core/theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../src/core/theme_language/source_text/theme_source_text.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using gui_forms::form_language::FormGenerateOutcome;
using gui_forms::form_language::FormGeneratorOptions;
using gui_forms::form_language::FormModel;
using gui_forms::form_language::FormModelOutcome;
using gui_forms::form_language::FormSchema;
using gui_forms::form_language::FormSyntax;
using gui_forms::theme_language::ThemeDiagnostic;
using gui_forms::theme_language::ThemeDiagnosticList;
using gui_forms::theme_language::ThemeSource;

constexpr std::int32_t exit_done = 0;
constexpr std::int32_t exit_refused = 1;
constexpr std::int32_t exit_usage = 2;

struct Arguments final {
    std::string input{};
    std::string output{};
    FormGeneratorOptions options{};
    // The --type descriptions, in command-line order.
    std::vector<std::string> types{};
    // The --composite descriptions, in command-line order, after the
    // application types: a composite's children may name those and the
    // composites before it.
    std::vector<std::string> composites{};
    bool check{};
    // A composite control document instead of a form.
    bool control{};
    // The form schema as JSON instead of a document's header.
    bool schema{};
    // Control declarations files whose types' style properties the schema
    // lists (--controls, schema mode).
    std::vector<std::string> controls{};
    // A settings schema instead of a form (--settings): its form document's
    // path and the options both outputs share.
    bool settings{};
    std::string form_output{};
    gui_forms::form_language::SettingsGeneratorOptions settings_options{};
    // A mockup fixture to check against the document (--fixture).
    std::string fixture{};
};

void print_usage() {
    std::cerr << "usage: gui_forms_form_compiler <document.form> --class <Name> --output <header>\n"
                 "                               [--namespace <a::b>] [--type <name>,<class>,<base>,<header>]...\n"
                 "                               [--composite <document>,<class>,<header>]...\n"
                 "                               [--derived] [--model <a::Type>] [--model-header <header>]\n"
                 "                               [--export-document] [--check]\n"
                 "       gui_forms_form_compiler <document.control> --control --class <Name> --output <header>\n"
                 "                               [--namespace <a::b>] [--type <name>,<class>,<base>,<header>]...\n"
                 "                               [--composite <document>,<class>,<header>]... [--check]\n"
                 "       gui_forms_form_compiler --schema --output <schema.json>\n"
                 "                               [--type <name>,<class>,<base>,<header>]...\n"
                 "                               [--composite <document>,<class>,<header>]...\n"
                 "                               [--controls <declarations file>]... [--check]\n"
                 "       gui_forms_form_compiler <document.settings> --settings --class <Name> --output <header>\n"
                 "                               --form <settings.form> [--namespace <a::b>] [--form-root <id>]\n"
                 "                               [--form-source <member>] [--check]\n"
                 "       gui_forms_form_compiler <document.form> --fixture <fixture file> --check\n"
                 "                               [--type <name>,<class>,<base>,<header>]...\n"
                 "                               [--composite <document>,<class>,<header>]...\n";
}

// The command line as views. The elements before argc are never null; one
// that were would read as empty.
std::vector<std::string_view> command_words(const std::span<char* const> given) {
    std::vector<std::string_view> words;
    words.reserve(given.size());
    for (const char* const word : given) {
        words.push_back(word != nullptr ? std::string_view(word) : std::string_view{});
    }
    return words;
}

// Reads the command line; none when it is malformed.
std::optional<Arguments> read_arguments(const std::span<const std::string_view> words) {
    Arguments arguments{};
    for (std::size_t index = 1U; index < words.size(); ++index) {
        const std::string_view word = words[index];
        const bool has_value = index + 1U < words.size();
        if (word == "--check") {
            arguments.check = true;
        } else if (word == "--control") {
            arguments.control = true;
        } else if (word == "--schema") {
            arguments.schema = true;
        } else if (word == "--settings") {
            arguments.settings = true;
        } else if (word == "--fixture" && has_value) {
            ++index;
            arguments.fixture = words[index];
        } else if (word == "--form" && has_value) {
            ++index;
            arguments.form_output = words[index];
        } else if (word == "--form-root" && has_value) {
            ++index;
            arguments.settings_options.form_root_id = words[index];
        } else if (word == "--form-source" && has_value) {
            ++index;
            arguments.settings_options.form_source = words[index];
        } else if (word == "--class" && has_value) {
            ++index;
            arguments.options.class_name = words[index];
        } else if (word == "--namespace" && has_value) {
            ++index;
            arguments.options.namespace_name = words[index];
        } else if (word == "--type" && has_value) {
            ++index;
            arguments.types.emplace_back(words[index]);
        } else if (word == "--composite" && has_value) {
            ++index;
            arguments.composites.emplace_back(words[index]);
        } else if (word == "--controls" && has_value) {
            ++index;
            arguments.controls.emplace_back(words[index]);
        } else if (word == "--derived") {
            arguments.options.derived = true;
        } else if (word == "--export-document") {
            arguments.options.export_document = true;
        } else if (word == "--model" && has_value) {
            ++index;
            arguments.options.derived = true;
            arguments.options.model_type = words[index];
        } else if (word == "--model-header" && has_value) {
            ++index;
            arguments.options.model_header = words[index];
        } else if (word == "--output" && has_value) {
            ++index;
            arguments.output = words[index];
        } else if (!word.starts_with("--") && arguments.input.empty()) {
            arguments.input = std::string(word);
        } else {
            return std::nullopt;
        }
    }
    // The schema mode reads no document and generates no class.
    if (arguments.schema) {
        const bool alone = arguments.input.empty() && arguments.options.class_name.empty() && !arguments.control &&
                           !arguments.options.derived && arguments.options.namespace_name.empty() &&
                           arguments.options.model_header.empty() && !arguments.options.export_document;
        if (!alone || arguments.output.empty()) {
            return std::nullopt;
        }
        return arguments;
    }
    // --controls is the schema mode's.
    if (!arguments.controls.empty()) {
        return std::nullopt;
    }
    // A fixture check reads a form and a fixture, generates nothing and
    // writes nothing.
    if (!arguments.fixture.empty()) {
        const bool alone = arguments.check && !arguments.input.empty() && arguments.output.empty() &&
                           arguments.options.class_name.empty() && !arguments.control && !arguments.settings &&
                           !arguments.options.derived && arguments.options.namespace_name.empty() &&
                           arguments.options.model_header.empty() && !arguments.options.export_document &&
                           arguments.form_output.empty();
        if (!alone) {
            return std::nullopt;
        }
        return arguments;
    }
    // A settings schema names no types and makes no form class of its own;
    // --form and the form options are its alone.
    if (arguments.settings) {
        const bool alone = !arguments.control && !arguments.options.derived &&
                           arguments.options.model_header.empty() && !arguments.options.export_document &&
                           arguments.types.empty() && arguments.composites.empty();
        if (!alone || arguments.input.empty() || arguments.output.empty() || arguments.form_output.empty() ||
            arguments.options.class_name.empty()) {
            return std::nullopt;
        }
        arguments.settings_options.class_name = arguments.options.class_name;
        arguments.settings_options.namespace_name = arguments.options.namespace_name;
        return arguments;
    }
    if (!arguments.form_output.empty()) {
        return std::nullopt;
    }
    if (arguments.input.empty() || arguments.output.empty() || arguments.options.class_name.empty()) {
        return std::nullopt;
    }
    // A composite control is always a CompositeControl subclass: no
    // derived form or model.
    if (arguments.control && (arguments.options.derived || !arguments.options.model_header.empty() ||
                              arguments.options.export_document)) {
        return std::nullopt;
    }
    return arguments;
}

// The whole file's bytes, or none when it cannot be read.
std::optional<std::string> read_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    std::ostringstream contents{};
    contents << stream.rdbuf();
    if (stream.bad()) {
        return std::nullopt;
    }
    std::string text = contents.str();
    return text;
}

// The file name without its directories, as the generated header cites it.
std::string file_name(const std::string& path) {
    const std::size_t separator = path.find_last_of("/\\");
    if (separator == std::string::npos) {
        return path;
    }
    std::string name = path.substr(separator + 1U);
    return name;
}

// One line per diagnostic, in the form compilers and editors read:
// `file:line:column: error: E812 form_generation_refused: rule property: detail`.
void print_diagnostics(const ThemeDiagnosticList& diagnostics) {
    for (const ThemeDiagnostic& record : diagnostics.records()) {
        const bool error = gui_forms::theme_language::diagnostic_severity(record.code) ==
                           gui_forms::theme_language::DiagnosticSeverity::error;
        std::cerr << record.file << ':' << record.position.line.value << ':' << record.position.column.value << ": "
                  << (error ? "error" : "warning") << ": "
                  << gui_forms::theme_language::diagnostic_code_label(record.code) << ' '
                  << gui_forms::theme_language::diagnostic_code_name(record.code) << ": " << record.rule;
        if (!record.property.empty()) {
            std::cerr << ' ' << record.property;
        }
        std::cerr << ": " << record.detail << '\n';
    }
}

// The document's physical lengths (gui-study item 25), the audited
// exceptions to lengths following the scale, one line each on standard
// output: `file:line:column: note: physical length 1dpx: <id> <property>`.
void print_physical_lengths(const ThemeSource& source, const FormModel& model) {
    for (const gui_forms::form_language::FormPhysicalLength& length : model.physical_lengths) {
        const std::string& owner = model.objects[length.object.value].stable_id;
        std::cout << source.file << ':' << length.position.line.value << ':' << length.position.column.value
                  << ": note: physical length " << length.written << ": " << owner << ' ' << length.property << '\n';
    }
}

// A form document's header in `generated`; false, with the diagnostics
// printed, when the document or the generation is refused.
bool generate_form(const Arguments& arguments, const ThemeSource& source, const FormSchema& schema,
                   std::string& generated) {
    FormGeneratorOptions options = arguments.options;
    options.source_name = file_name(arguments.input);
    FormSyntax syntax{};
    ThemeDiagnosticList diagnostics{};
    FormModel model{};
    const FormModelOutcome built =
        gui_forms::form_language::read_form_model(source, syntax, schema, model, diagnostics);
    if (built != FormModelOutcome::model_built) {
        print_diagnostics(diagnostics);
        return false;
    }
    print_physical_lengths(source, model);
    const FormGenerateOutcome outcome = gui_forms::form_language::generate_form_cpp(source, schema, model, options,
                                                                                    generated, diagnostics);
    print_diagnostics(diagnostics);
    const bool made = outcome == FormGenerateOutcome::generated;
    return made;
}

// A composite control document's header in `generated` (--control): read,
// checked and compiled as load_composite_definition does, so the build
// refuses what the run time would.
bool generate_control(const Arguments& arguments, const ThemeSource& source, FormSchema schema,
                      std::string& generated) {
    gui_forms::control_language::ControlSyntax syntax{};
    gui_forms::control_language::ControlModel model{};
    ThemeDiagnosticList diagnostics{};
    const gui_forms::control_language::ControlModelOutcome read =
        gui_forms::control_language::read_control_model(source, syntax, schema, model, diagnostics);
    if (read != gui_forms::control_language::ControlModelOutcome::model_built) {
        print_diagnostics(diagnostics);
        return false;
    }
    // The type's lock, committed beside the document (`<name>.control.lock`,
    // control_lock.hpp): a model that breaks its contract is refused (E923).
    const std::string lock_path = arguments.input + ".lock";
    const std::optional<std::string> lock = read_file(lock_path);
    if (lock) {
        const gui_forms::control_language::ControlLockOutcome locked =
            gui_forms::control_language::check_control_lock(model, *lock, lock_path, diagnostics);
        if (locked == gui_forms::control_language::ControlLockOutcome::violated) {
            print_diagnostics(diagnostics);
            return false;
        }
    }
    const std::shared_ptr<const gui_forms::CompositeDefinition> definition =
        gui_forms::control_language::compile_composite_definition(source, syntax, model, std::move(schema),
                                                                  diagnostics);
    if (definition == nullptr) {
        print_diagnostics(diagnostics);
        return false;
    }
    gui_forms::control_language::ControlGeneratorOptions options{};
    options.class_name = arguments.options.class_name;
    options.namespace_name = arguments.options.namespace_name;
    options.source_name = file_name(arguments.input);
    const gui_forms::control_language::ControlGenerateOutcome outcome =
        gui_forms::control_language::generate_control_cpp(source, *definition, options, generated, diagnostics);
    print_diagnostics(diagnostics);
    const bool made = outcome == gui_forms::control_language::ControlGenerateOutcome::generated;
    return made;
}

// Writes `generated` to `path` when its bytes change; with --check, writes
// nothing and fails when they would. Returns the exit status.
std::int32_t write_output(const Arguments& arguments, const std::string& path, const std::string& generated) {
    const std::optional<std::string> existing = read_file(path);
    const bool current = existing && *existing == generated;
    if (arguments.check) {
        if (current) {
            return exit_done;
        }
        std::cerr << path << ": stale; generate it again"
                  << (arguments.schema ? std::string() : " from " + arguments.input) << '\n';
        return exit_refused;
    }
    if (current) {
        return exit_done;
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << generated;
    stream.close();
    if (!stream) {
        std::cerr << path << ": cannot be written\n";
        return exit_usage;
    }
    return exit_done;
}

// A settings schema's class and form (--settings); returns the exit status.
std::int32_t compile_settings(const Arguments& arguments) {
    const std::optional<std::string> text = read_file(arguments.input);
    if (!text) {
        std::cerr << arguments.input << ": cannot be read\n";
        return exit_usage;
    }
    ThemeSource source{};
    source.file = arguments.input;
    source.text = *text;
    gui_forms::form_language::SettingsSchemaDocument document{};
    ThemeDiagnosticList diagnostics{};
    const gui_forms::form_language::SettingsSchemaOutcome read =
        gui_forms::form_language::read_settings_schema(source, document, diagnostics);
    print_diagnostics(diagnostics);
    if (read != gui_forms::form_language::SettingsSchemaOutcome::read) {
        return exit_refused;
    }
    gui_forms::form_language::SettingsGeneratorOptions options = arguments.settings_options;
    options.source_name = file_name(arguments.input);
    std::string header{};
    std::string form{};
    gui_forms::form_language::generate_settings_cpp(document, options, header);
    gui_forms::form_language::generate_settings_form(document, options, form);
    const std::int32_t header_status = write_output(arguments, arguments.output, header);
    const std::int32_t form_status = write_output(arguments, arguments.form_output, form);
    const std::int32_t status = header_status != exit_done ? header_status : form_status;
    return status;
}

// A mockup's fixture checked against its form (--fixture); returns the exit
// status. The form is read as a mockup reads it (handlers admitted).
std::int32_t check_fixture(const Arguments& arguments, const ThemeSource& source, const FormSchema& schema) {
    const std::optional<std::string> fixture_text = read_file(arguments.fixture);
    if (!fixture_text) {
        std::cerr << arguments.fixture << ": cannot be read\n";
        return exit_usage;
    }
    ThemeSource fixture_source{};
    fixture_source.file = arguments.fixture;
    fixture_source.text = *fixture_text;
    ThemeDiagnosticList diagnostics{};
    gui_forms::form_language::FormFixture fixture{};
    const gui_forms::form_language::FormFixtureOutcome read =
        gui_forms::form_language::read_form_fixture(fixture_source, fixture, diagnostics);
    gui_forms::form_language::FormModelOptions options{};
    options.admit_handlers = true;
    FormSyntax syntax{};
    FormModel model{};
    const FormModelOutcome built =
        gui_forms::form_language::read_form_model(source, syntax, schema, options, model, diagnostics);
    bool clean = read == gui_forms::form_language::FormFixtureOutcome::read && built == FormModelOutcome::model_built;
    if (clean) {
        clean = gui_forms::form_language::check_form_fixture(fixture_source, fixture, schema, model, diagnostics);
    }
    print_diagnostics(diagnostics);
    return clean ? exit_done : exit_refused;
}

// Reads, checks and generates; returns the exit status.
std::int32_t compile(const Arguments& arguments) {
    // A settings schema needs no form schema: it names no control.
    if (arguments.settings) {
        const std::int32_t status = compile_settings(arguments);
        return status;
    }
    FormSchema schema = gui_forms::form_compiler::registry_form_schema();
    for (const std::string& type : arguments.types) {
        gui_forms::form_compiler::add_application_type(schema, type);
    }
    for (const std::string& composite : arguments.composites) {
        ThemeDiagnosticList refusals{};
        const bool added = gui_forms::form_compiler::add_composite_type(schema, composite, refusals);
        if (!added) {
            print_diagnostics(refusals);
            return exit_refused;
        }
    }
    std::optional<std::string> text{};
    ThemeSource source{};
    if (!arguments.schema) {
        text = read_file(arguments.input);
        if (!text) {
            std::cerr << arguments.input << ": cannot be read\n";
            return exit_usage;
        }
        source.file = arguments.input;
        source.text = *text;
    }
    // The declarations outlive the schema, whose types borrow their style
    // properties.
    std::vector<std::unique_ptr<const gui_forms::ControlDeclarations>> declared{};
    for (const std::string& path : arguments.controls) {
        const std::optional<std::string> declarations_text = read_file(path);
        if (!declarations_text) {
            std::cerr << path << ": cannot be read\n";
            return exit_usage;
        }
        gui_forms::ControlDeclarationsRead read = gui_forms::read_control_declarations(*declarations_text);
        if (read.declarations == nullptr) {
            std::cerr << path << ":" << read.line << ": " << read.error << '\n';
            return exit_refused;
        }
        for (const gui_forms::ControlAnatomy& anatomy : (*read.declarations).controls()) {
            for (gui_forms::form_language::FormSchemaType& type : schema.types) {
                if (type.name == anatomy.control_id) {
                    type.style_properties = anatomy.style_properties;
                }
            }
        }
        declared.push_back(std::move(read.declarations));
    }
    if (!arguments.fixture.empty()) {
        const std::int32_t status = check_fixture(arguments, source, schema);
        return status;
    }
    std::string generated{};
    bool made = false;
    if (arguments.schema) {
        generated = gui_forms::form_language::form_schema_json(schema);
        made = true;
    } else if (arguments.control) {
        made = generate_control(arguments, source, std::move(schema), generated);
    } else {
        made = generate_form(arguments, source, schema, generated);
    }
    if (!made) {
        return exit_refused;
    }
    const std::int32_t status = write_output(arguments, arguments.output, generated);
    return status;
}

// The program, relayed by main: a std::exception it throws reaches main's
// handler; anything else is a defect and fails fast.
struct ProgramRun final {
    std::span<char* const> words;

    std::int32_t operator()() const {
        const std::vector<std::string_view> views = command_words(words);
        const std::optional<Arguments> arguments = read_arguments(views);
        if (!arguments) {
            print_usage();
            return exit_usage;
        }
        const std::int32_t status = compile(*arguments);
        return status;
    }
};

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> words(argv, static_cast<std::size_t>(argc));
    // Reading the arguments allocates too, so it is inside the boundary
    // (STXC A5).
    try {
        const ProgramRun run{words};
        const std::int32_t status = gui_forms::detail::call_object_relaying("form_compiler.main", run);
        return status;
    } catch (const std::exception& failure) {
        // The program's boundary: a refused option, an application type
        // that cannot be added, or a prototype that could not be made.
        std::cerr << "gui_forms_form_compiler: " << failure.what() << '\n';
        return exit_usage;
    }
}
