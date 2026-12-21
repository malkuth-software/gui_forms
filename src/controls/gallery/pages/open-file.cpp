#include "demo_parts.hpp"
#include "composition_support.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/picture_box.hpp"
#include "gui_forms/controls/tree_view.hpp"
#include "gui_forms/image_list.hpp"
#include "open-file_form.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::gallery::pages {
namespace {

enum class Subject : std::uint8_t { morning, sunset, evening, note };

struct LibraryFile final {
    std::string_view name;
    Subject subject;
    std::string_view date;
    std::uint32_t kib;
    bool favourite;
    std::string_view note;
};

// Newest first. The three proofs are shared with Snapshot studio.
constexpr std::array<LibraryFile, 15> library{{
    {"North Shore.png", Subject::sunset, "18 Dec 2026", 4920, true, "Cover proof for the winter collection."},
    {"Printer notes.txt", Subject::note, "18 Dec 2026", 3, false,
     "Use the matte sample for the first proof. Check the sand and sky against the warm paper in daylight."},
    {"Early crossing.png", Subject::morning, "17 Dec 2026", 3120, true, "Morning study for the opening spread."},
    {"Blue hour.png", Subject::evening, "16 Dec 2026", 3824, false, "Deep shadows and the last reflection on the lake."},
    {"Cover copy.txt", Subject::note, "16 Dec 2026", 2, true,
     "North Shore. Three crossings of the same lake, from daybreak until the first lights come on along the pier."},
    {"First light.png", Subject::morning, "13 Dec 2026", 2634, false, "A small morning proof for the picture index."},
    {"Quiet water.png", Subject::evening, "12 Dec 2026", 3800, true, "Evening illustration for the closing pages."},
    {"Contact sheet.txt", Subject::note, "11 Dec 2026", 4, false,
     "Cover, opening spread and endpaper. Keep the page numbers out of the picture and use the full width of the spread."},
    {"Amber sky.png", Subject::sunset, "10 Dec 2026", 3855, false, "Alternate cover, warm sky."},
    {"Lake at dawn.png", Subject::morning, "08 Dec 2026", 2040, false, "A daylight proof of the printed card."},
    {"Winter sailing.png", Subject::evening, "05 Dec 2026", 2876, false, "A late crossing for the winter card."},
    {"Captions.txt", Subject::note, "04 Dec 2026", 1, false,
     "Two sailboats return as the sun sets. Beyond the pines the hills turn from violet to blue."},
    {"The return.png", Subject::sunset, "03 Dec 2026", 3008, false, "The setting sun above the landing."},
    {"First sailing.png", Subject::morning, "02 Dec 2026", 2444, false, "An early version of the frontispiece."},
    {"After sunset.png", Subject::evening, "01 Dec 2026", 2344, false, "The closing spread, after the sun has set."}
}};

constexpr std::array<std::string_view, 7> places{{"all", "pictures", "morning", "evening", "notes", "stars", "recent"}};

bool in_place(std::size_t place, std::size_t index) {
    const LibraryFile& file = library[index];
    switch (place) {
    case 0U: return true;
    case 1U: return file.subject != Subject::note;
    case 2U: return file.subject == Subject::morning;
    case 3U: return file.subject == Subject::sunset || file.subject == Subject::evening;
    case 4U: return file.subject == Subject::note;
    case 5U: return file.favourite;
    case 6U: return index < 5U;
    default: return false;
    }
}

struct FileOrder final {
    std::size_t column{};
    bool operator()(std::size_t left, std::size_t right) const {
        if (column == 1U) {
            return library[left].name < library[right].name;
        }
        if (column == 2U && library[left].kib != library[right].kib) {
            return library[left].kib > library[right].kib;
        }
        return left < right;
    }
};

class OpenFilePage final : public Component {
public:
    OpenFilePage(Surface& body, PageContext& context) : pictures_(snapshot_artwork(context)) {
        view_.initialize_component(*this);
        mount_form_children(*view_.gallery_open_document, body);
        set_location_arrow(*view_.gallery_open_back, false);
        set_location_arrow(*view_.gallery_open_forward, true);
        TreeView& folders = *view_.gallery_open_places;
        folders.item_height = 26.0;
        folders.set_items({{"all", "North Shore", 0U, true, true}, {"pictures", "Pictures", 1U, true, true},
                           {"morning", "Morning", 2U}, {"evening", "Evening", 2U}, {"notes", "Notes", 1U},
                           {"stars", "Favourites"}, {"recent", "Recent files"}});
        ListView& files = *view_.gallery_open_files;
        files.multi_select = false;
        files.full_row_select = true;
        files.view = ListViewView::details;
        files.header_style = ListViewHeaderStyle::nonclickable;
        files.set_columns({{.stable_id = "name", .text = "Name", .width = 236.0},
                           {.stable_id = "modified", .text = "Date modified", .width = 137.0},
                           {.stable_id = "size", .text = "Size", .width = 98.0, .alignment = ListViewAlignment::right}});
        Window& window = *(*context.compiled).window;
        std::shared_ptr<ImageList> icons = gui_forms::detail::make_library_shared<ImageList>(window, Size{26.0, 17.0});
        (*icons).add_image("dawn", pictures_.morning);
        (*icons).add_image("day", pictures_.sunset);
        (*icons).add_image("dusk", pictures_.evening);
        files.small_image_list = std::move(icons);
        rows_.reserve(library.size());
        on(folders.selection_changed(), *this, &OpenFilePage::choose_folder);
        on((*view_.gallery_open_path).selected_index_changed(), *this, &OpenFilePage::choose_path);
        on((*view_.gallery_open_back).clicked(), *this, &OpenFilePage::back);
        on((*view_.gallery_open_forward).clicked(), *this, &OpenFilePage::forward);
        on((*view_.gallery_open_preview).checked_changed(), *this, &OpenFilePage::show_preview);
        on((*view_.gallery_open_order).selected_index_changed(), *this, &OpenFilePage::refresh);
        on((*view_.gallery_open_kind).selected_index_changed(), *this, &OpenFilePage::refresh);
        on((*view_.gallery_open_search).text_changed(), *this, &OpenFilePage::refresh);
        on((*view_.gallery_open_filename).text_changed(), *this, &OpenFilePage::check_name);
        on(files.selection_changed(), *this, &OpenFilePage::show_file);
        on(files.item_activated(), *this, &OpenFilePage::open);
        on((*view_.gallery_open_accept).clicked(), *this, &OpenFilePage::open);
        on((*view_.gallery_open_cancel).clicked(), *this, &OpenFilePage::cancel);
        on((*view_.gallery_open_close).clicked(), *this, &OpenFilePage::close);
        display_folder();
    }

private:
    void choose_folder(const TreeSelectionChange& selection) {
        if (displaying_) return;
        for (std::size_t i = 0U; i < places.size(); ++i) {
            if (places[i] == selection.current_id) {
                visit(i);
                return;
            }
        }
    }
    void choose_path() {
        if (!displaying_) {
            visit((*view_.gallery_open_path).selected_index.read().value_or(0U));
        }
    }
    void visit(std::size_t place) {
        if (place >= places.size() || history_[position_] == place) return;
        if (position_ + 1U == history_.size()) {
            std::shift_left(history_.begin(), history_.end(), 1);
            --position_;
        }
        ++position_;
        history_[position_] = place;
        last_ = position_;
        display_folder();
    }
    void back() {
        if (position_ == 0U) return;
        --position_;
        display_folder();
    }
    void forward() {
        if (position_ >= last_) return;
        ++position_;
        display_folder();
    }
    void display_folder() {
        const std::size_t place = history_[position_];
        {
            const DisplayRecord guard(displaying_);
            (*view_.gallery_open_path).selected_index = stxlib::Optional<std::size_t>::of(place);
            (*view_.gallery_open_places).selected_id = std::string(places[place]);
            (*view_.gallery_open_back).enabled = position_ > 0U;
            (*view_.gallery_open_forward).enabled = position_ < last_;
            (*view_.gallery_open_search).text = "";
        }
        refresh();
    }

    void refresh() {
        if (displaying_) return;
        ListView& list = *view_.gallery_open_files;
        const std::string keep = (*view_.gallery_open_filename).text.read();
        const std::string query = ascii_lower((*view_.gallery_open_search).text.read());
        const std::size_t type = (*view_.gallery_open_kind).selected_index.read().value_or(0U);
        const std::size_t order = (*view_.gallery_open_order).selected_index.read().value_or(0U);
        rows_.clear();
        for (std::size_t i = 0U; i < library.size(); ++i) {
            const bool picture = library[i].subject != Subject::note;
            if (!in_place(history_[position_], i) || (type == 1U && !picture) || (type == 2U && picture)) continue;
            if (query.empty() || ascii_lower(library[i].name).find(query) != std::string::npos) {
                rows_.push_back(i);
            }
        }
        std::sort(rows_.begin(), rows_.end(), FileOrder{order});
        std::vector<ListViewItem> items{};
        items.reserve(rows_.size());
        std::size_t focus = 0U;
        for (const std::size_t index : rows_) {
            const LibraryFile& file = library[index];
            if (keep == file.name) focus = items.size();
            ListViewItem row{};
            row.stable_id = "open.item." + std::to_string(index);
            row.text = std::string(file.name);
            row.sub_items = {std::string(file.date), std::to_string(file.kib) + " KB"};
            switch (file.subject) {
            case Subject::morning: row.image_key = "dawn"; break;
            case Subject::sunset: row.image_key = "day"; break;
            case Subject::evening: row.image_key = "dusk"; break;
            default: break; // A note has no picture: its row shows no image.
            }
            items.push_back(std::move(row));
        }
        {
            const DisplayRecord guard(displaying_);
            list.set_items(std::move(items));
            select_record(list, focus);
        }
        const std::size_t count = rows_.size();
        (*view_.gallery_open_count).text = std::to_string(count) + (count == 1U ? " file" : " files");
        show_file();
    }
    ImageId picture(Subject subject) const noexcept {
        switch (subject) {
        case Subject::morning: return pictures_.morning;
        case Subject::sunset: return pictures_.sunset;
        case Subject::evening: return pictures_.evening;
        default: return {}; // A note has no picture.
        }
    }
    void show_preview() {
        (*view_.gallery_open_inspector).visible = (*view_.gallery_open_preview).checked.read();
    }
    void show_file() {
        if (displaying_) return;
        const ListView& files = *view_.gallery_open_files;
        const std::vector<std::size_t> chosen = files.selected_indices();
        const std::size_t i = chosen.empty() ? rows_.size() : chosen.front();
        std::string filename{};
        if (i < rows_.size()) filename = std::string(library[rows_[i]].name);
        (*view_.gallery_open_filename).text = std::move(filename);
        check_name();
    }
    std::size_t named_file() const {
        const std::string name = ascii_lower((*view_.gallery_open_filename).text.read());
        for (const std::size_t i : rows_) {
            if (ascii_lower(library[i].name) == name) return i;
        }
        return library.size();
    }
    void check_name() {
        const std::size_t i = named_file();
        const bool found = i < library.size();
        (*view_.gallery_open_accept).enabled = found;
        const ImageId image = found ? picture(library[i].subject) : ImageId{};
        (*view_.gallery_open_picture).visible = image.value != 0U;
        if (image.value != 0U) (*view_.gallery_open_picture).image = image;
        (*view_.gallery_open_caption).text = found ? std::string(library[i].name) : "No selection";
        (*view_.gallery_open_description).text = found ? std::string(library[i].note) : "";
        if (rows_.empty()) {
            (*view_.gallery_open_message).text = "No files match. Try another name or type.";
        } else if (found) {
            (*view_.gallery_open_message).text = std::string(library[i].date) + "    ·    " +
                                                std::to_string(library[i].kib) + " KB";
        } else {
            (*view_.gallery_open_message).text = "Choose a file or type its full name.";
        }
    }
    void reader(bool opened) {
        (*view_.gallery_open_location).visible = !opened;
        (*view_.gallery_open_options).visible = !opened;
        (*view_.gallery_open_browser).visible = !opened;
        (*view_.gallery_open_fields).visible = !opened;
        (*view_.gallery_open_actions).visible = !opened;
        (*view_.gallery_open_reader).visible = opened;
    }
    void open() {
        const std::size_t index = named_file();
        if (index >= library.size()) return;
        const LibraryFile& file = library[index];
        const ImageId image = picture(file.subject);
        (*view_.gallery_open_title).text = std::string(file.name);
        (*view_.gallery_open_proof).visible = image.value != 0U;
        if (image.value != 0U) (*view_.gallery_open_proof).image = image;
        (*view_.gallery_open_note).text = std::string(file.note);
        reader(true);
    }
    void close() { reader(false); }
    void cancel() {
        (*view_.gallery_open_files).clear_selection();
        (*view_.gallery_open_filename).text = "";
        (*view_.gallery_open_message).text = "Selection cancelled.";
    }

    // The fixed history evicts the oldest folder on overflow.
    std::array<std::size_t, 24> history_{};
    std::size_t position_{};
    std::size_t last_{};
    bool displaying_{};
    ShorePictures pictures_{};
    std::vector<std::size_t> rows_{};
    OpenFileDocument<OpenFilePage> view_{};
};
} // namespace

void add_open_file(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<OpenFilePage>(*page, *context));
}
} // namespace gui_forms::gallery::pages
