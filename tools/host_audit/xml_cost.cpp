#include "../../src/core/form_language/form_xml/form_xml.hpp"
#include "../../src/controls/form_catalog/form_catalog.hpp"
#include "stxlib/xml.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {
using namespace stxlib::xml;
using Clock = std::chrono::steady_clock;
using Bytes = stxlib::View<char>;
using namespace gui_forms::form_language;
struct alignas(16) Block final { unsigned char bytes[16]; };
void check(bool ok) {
    if (!ok) { std::abort(); }
}
enum class Work { setup, bounded, owned, write, query };
void time_case(const char* name, const std::string& source, unsigned count, Work work) {
    const Bytes bytes(source.data(),source.size());
    Limits limits{};
    limits.maximum_input_bytes = source.size();
    const StorageLimits plan = storage_limits_for(limits,ReadMode::strict);
    const std::size_t needed = storage_bytes(plan);
    std::vector<Block> block((needed+15)/16);
    // Leave room for the writer's final newline.
    limits.maximum_input_bytes += 1024;
    Storage storage{};
    check(storage.set_up(block.data(),needed,plan)==SetUp::accepted);
    const ReadResult held = read(bytes,limits,ReadMode::strict);
    check(held.succeeded());
    const Document& doc = *held.document();
    std::vector<Block> output(source.size()+512);
    std::array<double,5> samples{};
    std::size_t sum = 0;
    for (double& sample : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i=0; i<count; ++i) {
            if (work == Work::setup) {
                Storage once{};
                check(once.set_up(block.data(),needed,plan)==SetUp::accepted);
                sum += needed;
            } else if (work == Work::write) {
                Writer writer(output.data(),output.size()*16,WriteOptions{},limits);
                writer.copy(doc,doc.root());
                check(writer.finish()==Error::none);
                sum += writer.output().count();
            } else if (work == Work::query) {
                sum += doc.find_attribute(doc.root(),"data-63").present();
            } else {
                const ReadResult result = work == Work::owned ? read(bytes,limits,ReadMode::strict) : storage.read(bytes,limits,ReadMode::strict);
                check(result.succeeded());
                sum += (*result.document()).node_count();
            }
        }
        sample = std::chrono::duration<double,std::nano>(Clock::now()-start).count()/count;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("%s %.2f ns %zu\n",name,samples[2],sum);
}
}
int main(int argc,char** argv) {
    const FormSchema schema = gui_forms::form_catalog::registry_form_schema();
    std::vector<std::string> files{};
    for (int i=1;i<argc;++i) {
        std::ifstream stream(argv[i]);
        files.emplace_back(std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>());
        check(!files.back().empty());
    }
    std::string tag = "<g";
    for (int i=0;i<64;++i) { tag += " data-"+std::to_string(i)+"='abcdefghijklmnop'"; }
    tag += "/>";
    const std::string path = "<path d='"+std::string(32000,'7')+"'/>";
    const std::string prose = "<label>"+std::string(32000,'W')+"</label>";
    std::string international = "<label>";
    std::string mixed = "<label>";
    for (unsigned i=0; i<1000; ++i) {
        international += "大阪京都東京博多";
        mixed += "Station 12 春 東京 / München ";
    }
    international += "</label>";
    mixed += "</label>";
    time_case("international",international,80,Work::bounded);
    time_case("mixed",mixed,80,Work::bounded);
    time_case("write-mixed",mixed,80,Work::write);
    time_case("setup-32k",path,300,Work::setup);
    time_case("path-32k",path,250,Work::bounded);
    time_case("text-32k",prose,250,Work::bounded);
    time_case("wide",tag,500,Work::bounded);
    time_case("last-attribute",tag,10000,Work::query);
    time_case("write-wide",tag,300,Work::write);
    time_case("write-text",prose,250,Work::write);
    time_case("small","<b x='2' y='4'/>",20000,Work::bounded);
    time_case("form-owned",files.at(0),100,Work::owned);
    FormSyntax syntax{};
    gui_forms::theme_language::ThemeDiagnosticList diagnostics{};
    std::array<double,5> samples{};
    std::size_t elements = 0;
    for (double& sample : samples) {
        const Clock::time_point start = Clock::now();
        for (unsigned i=0;i<6;++i) {
            for (const std::string& document : files) {
                diagnostics.clear();
                check(read_form_syntax({"gallery.form",document},syntax,diagnostics)==FormSyntaxOutcome::read);
                elements += syntax.document().node_count();
                syntax.release();
            }
        }
        sample = std::chrono::duration<double,std::milli>(Clock::now()-start).count()/6;
    }
    std::sort(samples.begin(),samples.end());
    std::printf("%zu gallery pages %.3f ms %zu\n",files.size(),samples[2],elements);
    for (const unsigned count : {8U,512U}) {
        std::string source = "<panel xmlns='urn:gui-forms:form:1' id='settings.root'>";
        for (unsigned i=0;i<count;++i) {
            source += "<button id='settings.command." + std::to_string(i) +
                      "' text='Apply' bounds='0 0 140 28' margin='0' accessible-name='Apply settings'/>";
        }
        source += "</panel>";
        const unsigned runs = count == 8 ? 300 : 10;
        for (double& sample : samples) {
            const Clock::time_point start = Clock::now();
            for (unsigned i=0; i<runs; ++i) {
                diagnostics.clear();
                FormModel model{};
                check(read_form_model({"settings.form",source},syntax,schema,model,diagnostics) ==
                      FormModelOutcome::model_built);
                check(model.objects.size() == count + 1 && model.properties.size() == 4 * count);
                for (unsigned k = 0; k < count; ++k) {
                    check(model.objects[k+1].stable_id.starts_with("settings.command."));
                }
            }
            sample = std::chrono::duration<double,std::micro>(Clock::now()-start).count()/runs;
        }
        std::sort(samples.begin(), samples.end());
        std::printf("model %u buttons %.2f us\n",count,samples[2]);
    }
}
