#include "demo_parts.hpp"
#include "composition_support.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "mail-desk_form.hpp"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

struct Letter final {
    std::string_view sender;
    std::string_view subject;
    std::string_view time;
    std::string_view body;
};

constexpr std::array<Letter, 16> correspondence{{
    {"Ada Reyes", "Lake proofs", "Today, 10.42 am",
     "The evening proof is on my desk. The reflection on the water comes through beautifully on the matte paper.\n\n"
     "Can we put the morning and evening prints side by side for the cover meeting?"},
    {"Hiro Tan", "Print schedule", "Today, 9.20 am",
     "The press is free at two tomorrow. I can fit both covers on one sheet if we have the artwork before lunch."},
    {"Vera Lane", "Winter captions", "Yesterday, 4.18 pm",
     "I found the original caption for Early crossing. The ferry left just after six. Could we use that in the opening spread?"},
    {"Otto Lim", "Frame stock", "Yesterday, 3.04 pm",
     "We have six maple frames left and four ash. I can bring a corner of each to the studio."},
    {"June Park", "Opening hours", "Yesterday, 1.00 pm",
     "The hall opens at ten on Saturday. We can get in through the west entrance from eight to hang the pictures."},
    {"Mira Noel", "Endpapers", "Yesterday, 10.50 am",
     "I cut two sets of folded samples. The lighter paper works better with the blue cloth on the spine."},
    {"Hiro Tan", "Paper order", "16 December",
     "The uncoated sheets arrived with the envelopes. I left the box beside the flat files."},
    {"Ada Reyes", "Blue hour", "15 December",
     "The lights on the far shore are much clearer in this version. Let's keep the dark sky."},
    {"Vera Lane", "Index entries", "14 December", "I put the place names in order. There are two references to North Shore."},
    {"June Park", "Floor plan", "13 December", "The north wall is free. It has room for all three large prints."},
    {"Theo West", "Morning ferry", "12 December", "The early service starts again on Monday. Would you like a place on deck?"},
    {"Otto Lim", "Oak samples", "11 December", "I left the samples at reception. The finish is a little warmer in daylight."},
    {"Mira Noel", "Binding date", "10 December", "We can start sewing on the fifth if the printed sections arrive on time."},
    {"Hiro Tan", "Proof sheets", "8 December", "I kept the last two sheets so that we can compare the inks."},
    {"Theo West", "Lake map", "6 December", "I marked the old landing on a copy of the chart."},
    {"June Park", "Key collection", "4 December", "I'll meet you by the side door at nine."}
}};

struct MailRecord final {
    bool starred{};
    bool archived{};
    std::string draft{};
    std::string reply{};
};

bool in_folder(const MailRecord& record, std::size_t folder) {
    switch (folder) {
    case 0U: return !record.archived;
    case 1U: return record.starred;
    case 2U: return !record.draft.empty();
    case 3U: return record.archived;
    default: return false;
    }
}

// Each conversation retains any unfinished edit separately from the last
// saved draft. Changing folders or searching never commits a reply.
class MailDesk final : public Component {
public:
    explicit MailDesk(Surface& body) {
        view_.initialize_component(*this);
        mount_form_children(*view_.gallery_mail_document, body);
        records_[0].starred = true;
        records_[0].draft = "Yes, I'll bring both prints to the meeting.";
        records_[0].reply = records_[0].draft;
        records_[3].starred = true;
        records_[14].archived = true;
        records_[15].archived = true;
        (*view_.gallery_mail_body).word_wrap = true;
        (*view_.gallery_mail_reply).word_wrap = true;
        ListBox& folders = *view_.gallery_mail_folder;
        folders.item_height = 27.0;
        folders.select_index(0U);
        ListView& list = *view_.gallery_mail_list;
        list.multi_select = false;
        list.full_row_select = true;
        list.view = ListViewView::details;
        list.header_style = ListViewHeaderStyle::nonclickable;
        list.set_columns({{.stable_id = "author", .text = "From", .width = 126.0},
                          {.stable_id = "subject", .text = "Subject", .width = 189.0}});
        rows_.reserve(records_.size());
        on(folders.selected_index_changed(), *this, &MailDesk::change_folder);
        on(list.selection_changed(), *this, &MailDesk::read_message);
        on((*view_.gallery_mail_search).text_changed(), *this, &MailDesk::show_folder);
        on((*view_.gallery_mail_clear).clicked(), *this, &MailDesk::clear_search);
        on((*view_.gallery_mail_star).clicked(), *this, &MailDesk::star);
        on((*view_.gallery_mail_archive).clicked(), *this, &MailDesk::archive);
        on((*view_.gallery_mail_reply).text_changed(), *this, &MailDesk::edit);
        on((*view_.gallery_mail_save).clicked(), *this, &MailDesk::save);
        on((*view_.gallery_mail_discard).clicked(), *this, &MailDesk::discard);
        show_folder();
    }

private:
    void clear_search() { (*view_.gallery_mail_search).text = ""; }
    void change_folder() {
        {
            const DisplayRecord guard(displaying_);
            clear_search();
        }
        show_folder();
    }
    void show_folder() {
        if (displaying_) return;
        const ListBox& folders = *view_.gallery_mail_folder;
        const std::size_t folder = folders.selected_index().value_or(0U);
        (*view_.gallery_mail_heading).text = folders.items[folder];
        const std::string query = ascii_lower((*view_.gallery_mail_search).text.read());
        std::vector<ListViewItem> entries{};
        entries.reserve(records_.size());
        std::size_t focus = 0U;
        std::size_t drafts = 0U;
        rows_.clear();
        for (std::size_t index = 0U; index < records_.size(); ++index) {
            const MailRecord& state = records_[index];
            const Letter& letter = correspondence[index];
            if (!state.draft.empty()) ++drafts;
            if (!in_folder(state, folder)) continue;
            if (!query.empty() && ascii_lower(letter.subject).find(query) == std::string::npos &&
                ascii_lower(letter.sender).find(query) == std::string::npos) continue;
            if (index == current_) focus = rows_.size();
            rows_.push_back(index);
            ListViewItem row{};
            row.stable_id = "mail.item." + std::to_string(index);
            row.text = std::string(letter.sender);
            const std::string prefix = state.starred ? "★  " : "";
            row.sub_items = {prefix + std::string(letter.subject)};
            entries.push_back(std::move(row));
        }
        const std::size_t count = entries.size();
        (*view_.gallery_mail_count).text = std::to_string(count) + (count == 1U ? " conversation" : " conversations");
        (*view_.gallery_mail_totals).text = std::to_string(drafts) + (drafts == 1U ? " saved draft" : " saved drafts");
        (*view_.gallery_mail_clear).enabled = !query.empty();
        {
            const DisplayRecord guard(displaying_);
            ListView& list = *view_.gallery_mail_list;
            list.set_items(std::move(entries));
            select_record(list, focus);
        }
        read_message();
    }

    void read_message() {
        if (displaying_) return;
        const DisplayRecord guard(displaying_);
        const std::vector<std::size_t> selected = (*view_.gallery_mail_list).selected_indices();
        const std::size_t row = selected.empty() ? rows_.size() : selected.front();
        const bool valid = row < rows_.size();
        current_ = valid ? rows_[row] : records_.size();
        (*view_.gallery_mail_star).enabled = valid;
        (*view_.gallery_mail_archive).enabled = valid;
        (*view_.gallery_mail_reply).enabled = valid;
        if (!valid) {
            (*view_.gallery_mail_subject).text = rows_.empty() ? "No conversations" : "Choose a conversation";
            (*view_.gallery_mail_byline).text = "";
            (*view_.gallery_mail_body).text = "";
            (*view_.gallery_mail_reply).text = "";
            (*view_.gallery_mail_star).text = "Star";
            (*view_.gallery_mail_archive).text = "Archive";
        } else {
            const Letter& letter = correspondence[current_];
            const MailRecord& state = records_[current_];
            (*view_.gallery_mail_subject).text = std::string(letter.subject);
            (*view_.gallery_mail_byline).text = std::string(letter.sender) + "    ·    " + std::string(letter.time);
            (*view_.gallery_mail_body).text = std::string(letter.body);
            (*view_.gallery_mail_reply).text = state.reply;
            (*view_.gallery_mail_star).text = state.starred ? "Unstar" : "Star";
            (*view_.gallery_mail_archive).text = state.archived ? "Restore" : "Archive";
        }
        update_actions();
    }
    void update_actions() {
        const bool valid = current_ < records_.size();
        const bool saved = valid && !records_[current_].draft.empty();
        const bool changed = valid && records_[current_].reply != records_[current_].draft;
        (*view_.gallery_mail_save).enabled = changed && !records_[current_].reply.empty();
        (*view_.gallery_mail_discard).enabled = changed || saved;
        (*view_.gallery_mail_status).text = changed ? "Edited" : (saved ? "Draft saved" : "");
    }
    void star() {
        if (current_ >= records_.size()) return;
        records_[current_].starred = !records_[current_].starred;
        show_folder();
    }
    void archive() {
        if (current_ >= records_.size()) return;
        records_[current_].archived = !records_[current_].archived;
        show_folder();
    }
    void edit() {
        if (displaying_ || current_ >= records_.size()) return;
        records_[current_].reply = (*view_.gallery_mail_reply).text.read();
        update_actions();
    }
    void save() {
        if (current_ >= records_.size()) return;
        records_[current_].draft = records_[current_].reply;
        show_folder();
    }
    void discard() {
        if (current_ >= records_.size()) return;
        records_[current_].reply.clear();
        records_[current_].draft.clear();
        show_folder();
    }

    std::array<MailRecord, correspondence.size()> records_{};
    std::vector<std::size_t> rows_{};
    std::size_t current_{};
    bool displaying_{};
    MailDeskDocument<MailDesk> view_{};
};
} // namespace

void add_mail_desk(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<MailDesk>(*page));
}
} // namespace gui_forms::gallery::pages
