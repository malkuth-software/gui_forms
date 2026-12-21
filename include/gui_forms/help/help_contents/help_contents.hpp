#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/control/stable_id/stable_id.hpp"
#include "gui_forms/help/help_records/help_records.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class SurfaceRoot;

// Where a stand-alone topic goes in the generated contents (help system
// study, section 4): after the record it names (its next sibling, after the
// record's own subtree), as the last child of the record it names, or at
// the top of the contents. A place whose record has no page in the
// contents falls back to the end of the top level.
enum class HelpPlaceKind : std::uint8_t { after, under, top };

class GUI_FORMS_API HelpPlace final {
public:
    // After `anchor` (a stable ID; checked when the program is compiled).
    [[nodiscard]] static HelpPlace after(StableIdLiteral anchor) {
        return HelpPlace(HelpPlaceKind::after, anchor.value());
    }
    // The last child of `anchor`.
    [[nodiscard]] static HelpPlace under(StableIdLiteral anchor) {
        return HelpPlace(HelpPlaceKind::under, anchor.value());
    }
    // The start of the top level: a welcome or home topic.
    [[nodiscard]] static HelpPlace top() { return HelpPlace(HelpPlaceKind::top, {}); }
    // A place read at run time (the C ABI's "after:<id>", "under:<id>",
    // "top"). Throws std::invalid_argument for any other text or an anchor
    // that is not a stable ID. The anchor is copied.
    [[nodiscard]] static HelpPlace parse(std::string_view text);

    [[nodiscard]] HelpPlaceKind kind() const noexcept { return kind_; }
    [[nodiscard]] std::string_view anchor() const& noexcept { return anchor_; }
    std::string_view anchor() const&& = delete;

private:
    HelpPlace(HelpPlaceKind kind, std::string_view anchor) : kind_(kind), anchor_(anchor) {}

    HelpPlaceKind kind_{HelpPlaceKind::top};
    std::string anchor_{};
};

// A stand-alone topic ("Make your first picture"): an ordinary help record
// that no control holds, declared like a message,
//
//   inline const gui_forms::HelpTopic first_picture{
//       gui_forms::StableId("help.first-picture"), "Make your first picture",
//       first_picture_body, gui_forms::HelpPlace::after("main")};
//
// Its title is the record's `text`, its body the record's `help`. The text
// given here is the built-in language's; a language file translates it by
// the topic's stable ID. A declaration joins the process's topic list when
// it is made and leaves it when destroyed, so a topic at namespace scope is
// declared for the whole run. Declarations are made during static
// initialization or on the UI thread, never concurrently.
class GUI_FORMS_API HelpTopic final {
public:
    HelpTopic(StableId stable_id, std::string title, std::string body, HelpPlace place,
              std::string help_line = {}, std::string keywords = {});
    ~HelpTopic();
    HelpTopic(const HelpTopic&) = delete;
    HelpTopic& operator=(const HelpTopic&) = delete;
    HelpTopic(HelpTopic&&) = delete;
    HelpTopic& operator=(HelpTopic&&) = delete;

    [[nodiscard]] const StableId& stable_id() const noexcept { return stable_id_; }
    [[nodiscard]] std::string_view title() const& noexcept { return title_; }
    std::string_view title() const&& = delete;
    [[nodiscard]] std::string_view body() const& noexcept { return body_; }
    std::string_view body() const&& = delete;
    [[nodiscard]] const HelpPlace& place() const noexcept { return place_; }
    [[nodiscard]] std::string_view help_line() const& noexcept { return help_line_; }
    std::string_view help_line() const&& = delete;
    [[nodiscard]] std::string_view keywords() const& noexcept { return keywords_; }
    std::string_view keywords() const&& = delete;

    // The first declared topic, in declaration order, or null; `next` walks
    // the rest. The pointers stay valid while the topics live.
    [[nodiscard]] static const HelpTopic* first() noexcept;
    [[nodiscard]] const HelpTopic* next() const noexcept { return next_; }

private:
    StableId stable_id_;
    LibraryString title_;
    LibraryString body_;
    HelpPlace place_;
    LibraryString help_line_;
    LibraryString keywords_;
    HelpTopic* previous_{};
    HelpTopic* next_{};
};

// Where a topic of a constant table goes (HelpTopicRecord): the same
// places as HelpPlace, made when the program is compiled, so the anchor is
// checked then and the table needs nothing at run time.
struct GUI_FORMS_API HelpTopicPlace final {
    HelpPlaceKind kind{HelpPlaceKind::top};
    std::string_view anchor{};

    // After `anchor`.
    [[nodiscard]] static consteval HelpTopicPlace after(StableIdLiteral anchor) {
        return HelpTopicPlace{HelpPlaceKind::after, anchor.value()};
    }
    // The last child of `anchor`.
    [[nodiscard]] static consteval HelpTopicPlace under(StableIdLiteral anchor) {
        return HelpTopicPlace{HelpPlaceKind::under, anchor.value()};
    }
    // The start of the top level.
    [[nodiscard]] static consteval HelpTopicPlace top() { return HelpTopicPlace{}; }
};

// A stand-alone topic as constant data: a HelpTopic's fields, held as views
// of text that lives for the whole run (string literals). A table of them
// is constant-initialized, so nothing runs or allocates before main:
//
//   constexpr gui_forms::HelpTopicRecord topics[] = {
//       {gui_forms::StableIdLiteral("help.first-picture"), "Make your first picture",
//        first_picture_body, gui_forms::HelpTopicPlace::after("main")},
//   };
//   help.add_topics(topics);  // a HelpBookSystem, at run time
//
// The table's topics join that system's contents and template export after
// the declared HelpTopics, in table order; the text is the built-in
// language's, translated by stable ID like a HelpTopic's.
struct GUI_FORMS_API HelpTopicRecord final {
    StableIdLiteral stable_id;
    std::string_view title{};
    std::string_view body{};
    HelpTopicPlace place{};
    std::string_view help_line{};
    std::string_view keywords{};
};

// A topic's place in the contents, as the contents generator reads it: from
// a HelpTopic or from a run-time declaration (HelpBookSystem::declare_topic).
struct GUI_FORMS_API HelpTopicPlacement final {
    std::string stable_id{};
    HelpPlaceKind kind{HelpPlaceKind::top};
    std::string anchor{};
};

// Fills `placements` (cleared first) from every declared HelpTopic, in
// declaration order.
GUI_FORMS_API void collect_declared_topics(std::vector<HelpTopicPlacement>& placements);

// The program's help contents' generation: it moves with every HelpTopic
// declared or destroyed (a topic changes no other way), so a reader of the
// topics (the MCP skills) compares one number at the settle. UI thread,
// like the declarations.
[[nodiscard]] GUI_FORMS_API std::uint64_t declared_topic_generation() noexcept;

// Writes every declared HelpTopic's text into `layer` (the built-in layer):
// title, body, help line and keywords.
GUI_FORMS_API void put_declared_topics(HelpRecordLayer& layer);
// The same, as language-file records (text, help, help-line, keywords), for
// the template export.
GUI_FORMS_API void put_declared_topics(LocaleLayer& layer);

// Appends the places of `records`' topics to `placements`, in order.
GUI_FORMS_API void append_topic_records(std::span<const HelpTopicRecord> records,
                                        std::vector<HelpTopicPlacement>& placements);
// Writes `records`' text into `layer` (the built-in layer), as
// put_declared_topics does for the declared topics.
GUI_FORMS_API void put_topic_records(std::span<const HelpTopicRecord> records, HelpRecordLayer& layer);
// The same, as language-file records, for the template export.
GUI_FORMS_API void put_topic_records(std::span<const HelpTopicRecord> records, LocaleLayer& layer);

// What a node of the program's structure is, as the contents tree arranges
// it: a window, a group that holds other controls (a panel, a group box, a
// page), or a control.
enum class HelpSkeletonKind : std::uint8_t { window, group, control };

// One node of the program's structure, in the order the skeleton walk
// enumerates it (depth first, children in order). `depth` is 0 for a
// window. `name` is the control's accessible name or text, the title the
// contents uses when no record gives one.
struct GUI_FORMS_API HelpSkeletonNode final {
    std::string stable_id{};
    std::string name{};
    std::uint32_t depth{};
    HelpSkeletonKind kind{HelpSkeletonKind::control};
};

// Appends `window`'s structure to `nodes`: its root as the window, then
// every control of its tree, depth first. Overlays and controls without a
// stable ID path under the root are not part of the structure. UI thread.
GUI_FORMS_API void append_help_skeleton(const SurfaceRoot& window, std::vector<HelpSkeletonNode>& nodes);

// Puts the help fields `window`'s controls hold in code (Control::help_line,
// help and keywords; HelpProvider writes the first and last) into `layer`
// as program values, keyed by each control's stable ID: only the non-empty
// fields, over what `layer` held for that ID. The same walk as
// append_help_skeleton (an explicit stack, bounded by the window's own
// nesting limit). UI thread.
GUI_FORMS_API void append_control_help_fields(const SurfaceRoot& window, LocaleLayer& layer);

inline constexpr std::uint32_t help_no_parent = 0xFFFFFFFFU;

// One page of the generated contents, in preorder. `parent` indexes the
// tree's nodes (help_no_parent at the top level). Titles come from the
// catalog in force, so they differ by language; the shape does not.
struct GUI_FORMS_API HelpContentsNode final {
    std::string stable_id{};
    std::string title{};
    std::uint32_t parent{help_no_parent};
    std::uint32_t depth{};
    // A stand-alone topic rather than a part of the program's structure.
    bool topic{};
};

// A control with a help line but no help body: listed on the page of its
// nearest ancestor that has one (`page` indexes the tree's nodes).
struct GUI_FORMS_API HelpContentsLine final {
    std::uint32_t page{};
    std::string stable_id{};
    std::string title{};
    std::string help_line{};
};

struct GUI_FORMS_API HelpContentsTree final {
    std::vector<HelpContentsNode> nodes{};
    std::vector<HelpContentsLine> lines{};

    // The node holding `stable_id`, or help_no_parent.
    [[nodiscard]] std::uint32_t find(std::string_view stable_id) const noexcept;
    void clear() noexcept;
};

// Generates the contents (help system study, ruling A): the skeleton's
// windows, groups and controls, in skeleton order, keeping only records with
// a `help` body as pages; a record with only a `help-line` becomes a line on
// its nearest page; then each placement slotted in at its place, in order.
// A placement whose record has no body is left out. Titles are the resolved
// `text`, else the skeleton's name, else the ID's last segment. `tree` is
// replaced.
GUI_FORMS_API void build_help_contents(std::span<const HelpSkeletonNode> skeleton, std::span<const HelpTopicPlacement> topics,
                         const HelpCatalog& catalog, HelpContentsTree& tree);

} // namespace gui_forms
