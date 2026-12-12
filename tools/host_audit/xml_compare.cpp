#include "stxlib/xml.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace {
using namespace stxlib::xml;

void record(std::size_t value) {
    if (std::fwrite(&value, sizeof(value), 1, stdout) != 1) { std::abort(); }
}

void text(stxlib::TextView value) {
    record(value.count());
    if (value.count() && std::fwrite(value.data(), 1, value.count(), stdout) != value.count()) { std::abort(); }
}

void sample(const std::string& source, ReadMode mode, std::size_t room, std::size_t maximum) {
    StorageBlock<8192> memory;
    Limits limits{};
    limits.maximum_depth = 8;
    limits.maximum_value_bytes = maximum;
    StorageLimits plan{};
    plan.maximum_nodes = 16;
    plan.maximum_depth = 8;
    plan.maximum_attributes = 16;
    plan.maximum_arena_bytes = room;
    plan.locations = true;
    Storage storage{};
    if (storage.set_up(memory.bytes, sizeof(memory.bytes), plan) != SetUp::accepted) { std::abort(); }
    const ReadResult result = storage.read({source.data(),source.size()},limits,mode);
    record(result.succeeded());
    if (const ReadFailure* failure = result.error()) {
        record(static_cast<std::size_t>((*failure).error));
        record((*failure).position.byte_offset);
        record((*failure).position.line);
        record((*failure).position.column);
        return;
    }
    const Document& doc = *result.document();
    record(doc.node_count());
    for (stxlib::u32 i=0; i<doc.node_count(); ++i) {
        const NodeRef node{i};
        record(doc.is_element(node));
        if (!doc.is_element(node)) {
            text(doc.text(node));
            continue;
        }
        const ElementLocation loc = doc.location(node);
        record(loc.start_offset);
        record(loc.start_tag_end);
        record(loc.end_tag_offset);
        record(loc.end_offset);
        record(loc.empty_element_tag);
        text(doc.name(node));
        record(doc.attribute_count(node));
        for (std::size_t j=0; j<doc.attribute_count(node); ++j) {
            const AttributeLocation attr = doc.attribute_location(node,j);
            record(attr.name_offset);
            record(attr.value_offset);
            record(attr.value_end);
            text(doc.attribute_name(node,j));
            text(doc.attribute_value(node,j));
            const stxlib::Optional<stxlib::TextView> lookup = doc.find_attribute(node,doc.attribute_name(node,j));
            if (!lookup.present() || *lookup.value() != doc.attribute_value(node,j)) { std::abort(); }
        }
    }
    WriteOptions opts{};
    opts.allow_mixed_content = true;
    opts.indent_spaces = 0;
    StorageBlock<4096> output;
    Writer writer(output.bytes,sizeof(output.bytes),opts,limits);
    writer.copy(doc,doc.root());
    record(static_cast<std::size_t>(writer.finish()));
    text(writer.output());
}
}

int main() {
    constexpr std::string_view openings[]{"<a n='","<a n=\"","<a>","<a><![CDATA[","<a a","<a"};
    constexpr std::string_view endings[]{"'/>","\"/>","</a>","]]></a>","='v'/>","/>"};
    for (unsigned context=0;context<6;++context) {
        for (unsigned position=0;position<17;++position) {
            for (unsigned byte=0;byte<256;++byte) {
                const std::string source = std::string(openings[context]) + std::string(position,'x') +
                    static_cast<char>(byte) + std::string(19-position,'y') + std::string(endings[context]);
                for (ReadMode mode : {ReadMode::strict,ReadMode::lenient}) {
                    sample(source,mode,128,128);
                    sample(source,mode,position+2,position);
                }
            }
        }
    }
    for (std::size_t room=0;room<48;++room) {
        for (std::size_t bound=0;bound<40;++bound) {
            for (const char* source : {"<a>12345678&amp;abcdefgh\r\n0123456789</a>",
                    "<a b='abcdé1234 &#10;abcdefgh'/>","<a>abcdefgh]]></a>",
                    "<a><![CDATA[abcdefghijklmnopqrst]]></a>","<a p='v' a='1' aa='2' p='v'/>"}) {
                sample(source,ReadMode::lenient,room,bound);
            }
        }
    }
    return std::fflush(stdout) == 0 ? 0 : 1;
}
