#include "demo_parts.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/commands/command/command.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/flex_panel.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/image_list.hpp"
#include "gui_forms/controls/picture_box.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "gui_forms/controls/ribbon.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "snapshot-studio_form.hpp"

namespace gui_forms::gallery::pages {
namespace {

namespace shore {
#include "snapshot_shore.inc"
}
namespace dawn {
#include "snapshot_dawn.inc"
}
namespace dusk {
#include "snapshot_dusk.inc"
}
// These are the CPU renderer's 68 × 44 proofs of the originals.
// The list can realize its rows without reducing every full-size
// photograph at first paint.
namespace shore_small {
#include "snapshot_shore_small.inc"
}
namespace dawn_small {
#include "snapshot_dawn_small.inc"
}
namespace dusk_small {
#include "snapshot_dusk_small.inc"
}
namespace camera {
#include "snapshot_new.inc"
}
namespace folder {
#include "snapshot_open.inc"
}
namespace compare {
#include "snapshot_compare.inc"
}
namespace preview {
#include "snapshot_preview.inc"
}
namespace print {
#include "snapshot_print.inc"
}
namespace send {
#include "snapshot_export.inc"
}

// embed_text_file appends a zero. Only the PNG bytes belong to the image.
ImageId load_picture(Window& window, std::span<const unsigned char> data) {
    const ImageLoadResult result = window.load_png(std::as_bytes(data.first(data.size() - 1U)));
    if (!result) {
        throw std::logic_error("Cannot load the Gallery's snapshot artwork");
    }
    return result.image;
}

struct Version final {
    std::string name;
    std::string time;
    ImageId image{};
    bool named{};
    bool morning{};
};

// A local history. The list owns its strings and visible_ maps the filtered
// rows back to versions. No operation reads or replaces the user's files.
class SnapshotStudio final : public Component {
public:
    SnapshotStudio(Surface& body, const std::shared_ptr<PageContext>& context) : context_(context) {
        PageContext& owner = *context;
        Window& window = *(*owner.compiled).window;
        const ShorePictures pictures = snapshot_artwork(owner);
        const ImageId sunset = pictures.sunset;
        const ImageId morning = pictures.morning;
        const ImageId evening = pictures.evening;
        versions_.reserve(history_limit + 1U);
        visible_.reserve(history_limit);
        versions_ = {{"Current version", "12:16 pm", morning},
                     {"Warmer sky", "11:42 am", sunset, true, true},
                     {"Dusk study", "10:08 am", evening, true, true},
                     {"Morning light", "9:34 am", morning, true, true},
                     {"Evening light", "Yesterday", evening, true},
                     {"Lake reflections", "16 Dec", sunset, true},
                     {"Mountain study", "15 Dec", morning, true},
                     {"Autosave 4", "14 Dec", evening},
                     {"Autosave 3", "13 Dec", sunset},
                     {"Autosave 2", "12 Dec", morning},
                     {"Autosave 1", "11 Dec", sunset}};
        view_.initialize_component(*this);
        // A centred stock vector uses the control's glyph ink. The two
        // directions have the same drawing grid, independently of the font.
        const StockIcon left_chevron{.name = "chevron-left", .style = StockIconStyle::solid, .size = StockIconSize::grid_20};
        const StockIcon right_chevron{.name = "chevron-right", .style = StockIconStyle::solid, .size = StockIconSize::grid_20};
        (*view_.gallery_snap_back).content_padding = Insets{4.0, 4.0, 4.0, 4.0};
        (*view_.gallery_snap_forward).content_padding = Insets{4.0, 4.0, 4.0, 4.0};
        (*view_.gallery_snap_back).image = stock_icon_image(left_chevron);
        (*view_.gallery_snap_forward).image = stock_icon_image(right_chevron);
        mount_form_children(*view_.gallery_snap_document, body);
        ListView& list = *view_.gallery_snap_list;
        std::shared_ptr<ImageList> images = gui_forms::detail::make_library_shared<ImageList>(window, Size{34.0, 22.0});
        const ImageId dawn_tile = load_picture(window, dawn_small::embedded_source_bytes);
        const ImageId dusk_tile = load_picture(window, dusk_small::embedded_source_bytes);
        const ImageId shore_tile = load_picture(window, shore_small::embedded_source_bytes);
        (*images).add_image("dawn", dawn_tile);
        (*images).add_image("dusk", dusk_tile);
        (*images).add_image("shore", shore_tile);
        morning_ = morning;
        evening_ = evening;
        list.small_image_list = std::move(images);
        list.view = ListViewView::details;
        list.multi_select = false;
        list.full_row_select = true;
        list.header_style = ListViewHeaderStyle::none;
        list.set_columns({{.stable_id = "version", .text = "Version", .width = 211.0},
                          {.stable_id = "time", .text = "Saved", .width = 110.0, .alignment = ListViewAlignment::right}});
        build_ribbon(window);
        on((*view_.gallery_snap_list).selection_changed(), *this, &SnapshotStudio::show);
        on((*view_.gallery_snap_folder).selected_index_changed(), *this, &SnapshotStudio::filter);
        on((*view_.gallery_snap_zoom).selected_index_changed(), *this, &SnapshotStudio::zoom);
        on((*view_.gallery_snap_restore).clicked(), *this, &SnapshotStudio::restore);
        on((*view_.gallery_snap_cancel).clicked(), *this, &SnapshotStudio::revert);
        on((*view_.gallery_snap_back).clicked(), *this, &SnapshotStudio::older);
        on((*view_.gallery_snap_forward).clicked(), *this, &SnapshotStudio::newer);
        filter();
        choose(1U);
        // The detached list has no viewport yet. Keep the current
        // version in the first row for the first real arrangement.
        list.ensure_visible(0U);
        zoom();
    }

private:
    static constexpr std::size_t history_limit = 32U;

    void filter() {
        const std::size_t mode = (*view_.gallery_snap_folder).selected_index.read().value_or(0U);
        const std::string query = ascii_lower((*search_).text.read());
        std::vector<ListViewItem> rows{};
        rows.reserve(versions_.size());
        visible_.clear();
        for (std::size_t index = 0U; index < versions_.size(); ++index) {
            const Version& version = versions_[index];
            if ((mode == 1U && !version.named) || (mode == 2U && !version.morning)) {
                continue;
            }
            if (!query.empty() && ascii_lower(version.name).find(query) == std::string::npos) {
                continue;
            }
            visible_.push_back(index);
            ListViewItem item{};
            item.stable_id = "snap.version." + std::to_string(index);
            item.text = version.name;
            item.sub_items.push_back(version.time);
            item.image_key = version.image == morning_ ? "dawn" : version.image == evening_ ? "dusk" : "shore";
            rows.push_back(std::move(item));
        }
        const std::size_t count = rows.size();
        (*view_.gallery_snap_count).text = std::to_string(count) + " saved";
        (*view_.gallery_snap_list).set_items(std::move(rows));
        if (!visible_.empty()) {
            choose(0U);
        }
        show();
    }

    void choose(std::size_t index) {
        ListView& list = *view_.gallery_snap_list;
        if (index >= visible_.size()) {
            return;
        }
        list.set_focused_index(stxlib::Optional<std::size_t>::of(index));
        list.set_selected(index, true);
    }

    [[nodiscard]] std::size_t selected_row() const {
        const ListView& list = *view_.gallery_snap_list;
        const std::size_t focused = list.focused_index().value_or(visible_.size());
        if (focused < visible_.size() && list.is_selected(focused)) {
            return focused;
        }
        const std::vector<std::size_t> selected = list.selected_indices();
        const std::size_t index = selected.empty() ? visible_.size() : selected.front();
        return index;
    }

    void show() {
        const std::size_t row = selected_row();
        const bool selected = row < visible_.size();
        (*compare_).set_checked(false);
        (*split_).set_enabled(selected && visible_[row] != 0U);
        if (!selected || visible_[row] == 0U) {
            arrange_proofs(false);
        }
        (*view_.gallery_snap_type).text = "Preview";
        (*save_).set_enabled(selected);
        (*print_job_).set_enabled(selected);
        (*previous_).set_enabled(selected && row + 1U < visible_.size());
        (*next_).set_enabled(selected && row > 0U);
        if (!selected) {
            (*view_.gallery_snap_picture).clear_image();
            (*view_.gallery_snap_version).text = "No version selected";
            (*view_.gallery_snap_time).text = "";
            (*view_.gallery_snap_back).enabled = false;
            (*view_.gallery_snap_forward).enabled = false;
            (*view_.gallery_snap_restore).enabled = false;
            (*apply_).set_enabled(false);
            (*compare_).set_enabled(false);
            (*view_.gallery_snap_message).text = "Clear the search or choose a version";
            return;
        }
        const Version version = versions_[visible_[row]];
        (*apply_).set_enabled(visible_[row] != 0U);
        (*view_.gallery_snap_version).text = version.name;
        (*view_.gallery_snap_time).text = version.time;
        (*view_.gallery_snap_picture).image = version.image;
        (*view_.gallery_snap_back).enabled = row + 1U < visible_.size();
        (*view_.gallery_snap_forward).enabled = row > 0U;
        (*view_.gallery_snap_restore).enabled = visible_[row] != 0U;
        (*compare_).set_enabled(visible_[row] != 0U);
        if (visible_[row] != 0U) {
            show_pair();
        }
        (*view_.gallery_snap_message).text = "";
    }

    void zoom() {
        const std::size_t fit = (*view_.gallery_snap_zoom).selected_index.read().value_or(0U);
        PictureBoxSizeMode mode = PictureBoxSizeMode::zoom;
        if (fit == 1U) {
            mode = PictureBoxSizeMode::center_image;
        } else if (fit == 2U) {
            mode = PictureBoxSizeMode::stretch_image;
        }
        (*fit_image_).set_checked(fit == 0U);
        (*pixels_).set_checked(fit == 1U);
        (*stretch_image_).set_checked(fit == 2U);
        (*view_.gallery_snap_original).size_mode = mode;
        (*view_.gallery_snap_picture).size_mode = mode;
    }

    void older() {
        const std::size_t row = selected_row();
        if (row + 1U < visible_.size()) {
            choose(row + 1U);
        }
    }

    void newer() {
        const std::size_t row = selected_row();
        if (row > 0U && row < visible_.size()) {
            choose(row - 1U);
        }
    }

    void clear_search() { (*search_).text = ""; }

    void named_only() {
        (*view_.gallery_snap_folder).selected_index = stxlib::Optional<std::size_t>::of(1U);
    }

    void revert() {
        clear_search();
        (*view_.gallery_snap_folder).selected_index = stxlib::Optional<std::size_t>::of(0U);
        choose(0U);
    }

    void save_copy() {
        const std::size_t row = selected_row();
        if (row >= visible_.size()) {
            return;
        }
        const ImageId image = versions_[visible_[row]].image;
        preserve(image);
        revert();
        filter();
        choose(1U);
        (*view_.gallery_snap_message).text = "Snapshot saved in memory";
    }

    void preserve(ImageId image) {
        ++copies_;
        Version copy{"Copy " + std::to_string(copies_), "Just now", image, true};
        std::vector<Version>::const_iterator after_current = versions_.cbegin();
        ++after_current;
        versions_.insert(after_current, std::move(copy));
        if (versions_.size() > history_limit) {
            versions_.pop_back();
        }
    }

    void restore() {
        const std::size_t row = selected_row();
        if (row >= visible_.size() || visible_[row] == 0U) {
            return;
        }
        const Version chosen = versions_[visible_[row]];
        if ((*view_.gallery_snap_copy).checked.read()) {
            preserve(versions_.front().image);
        }
        versions_.front().image = chosen.image;
        versions_.front().time = "Just now";
        revert();
        filter();
        (*view_.gallery_snap_message).text = "Restored " + chosen.name;
    }

    // One proof or two. The 388 by 244 fixtures have a common aspect
    // ratio. Keep the work area fixed while fitting one or two pictures.
    void arrange_proofs(bool paired) {
        if ((*view_.gallery_snap_original).visible.read() == paired) {
            return;
        }
        FlexPanel& proofs = *view_.gallery_snap_proofs;
        PictureBox& selected = *view_.gallery_snap_picture;
        const double width = paired ? 264.0 : 408.0;
        const double height = paired ? 166.0 : 256.0;
        FlexItemLayout layout = proofs.item_layout(selected);
        layout.width = SizeValue{SizeKind::length_percentage, {.length = LogicalLength{width}}};
        layout.height = SizeValue{SizeKind::length_percentage, {.length = LogicalLength{height}}};
        proofs.set_item_layout(selected, layout);
        (*view_.gallery_snap_original).visible = paired;
    }

    void show_pair() {
        const bool paired = (*split_).state().checked;
        (*view_.gallery_snap_original).image = versions_.front().image;
        arrange_proofs(paired);
        (*view_.gallery_snap_type).text = paired ? "Current / Selected" : "Preview";
    }

    void toggle_compare() {
        if ((*compare_).state().checked) {
            (*split_).set_checked(false);
            arrange_proofs(false);
            (*view_.gallery_snap_type).text = "Comparing";
            const Version current = versions_.front();
            (*view_.gallery_snap_picture).image = current.image;
            (*view_.gallery_snap_version).text = current.name;
            (*view_.gallery_snap_time).text = current.time;
            (*view_.gallery_snap_message).text = "Comparing with current version";
        } else {
            show();
        }
    }

    void actual_size() {
        (*view_.gallery_snap_zoom).selected_index = stxlib::Optional<std::size_t>::of(1U);
    }

    void fit() {
        (*view_.gallery_snap_zoom).selected_index = stxlib::Optional<std::size_t>::of(0U);
    }

    void stretch() {
        (*view_.gallery_snap_zoom).selected_index = stxlib::Optional<std::size_t>::of(2U);
    }

    void print_page() {
        const std::shared_ptr<PageContext> context = context_.lock();
        Window* const window = (*view_.gallery_snap_picture).attached_window();
        if (!context || window == nullptr) {
            return;
        }
        const ImageId image = (*view_.gallery_snap_picture).image.read();
        if (select_gallery_page(*window, "print-workshop")) {
            gui_forms::detail::call_out_last((*context).print_requested, image);
        }
    }

    void show_ribbon_help(const RibbonHelpRequest& request) {
        if (request.tab_id == "snap.view") {
            (*view_.gallery_snap_message).text = "Fit to window shows the whole picture.";
            return;
        }
        (*view_.gallery_snap_message).text = "Pick a version, then choose Side by side to compare.";
    }

    void build_ribbon(Window& window) {
        const ImageId photo = load_picture(window, camera::embedded_source_bytes);
        const ImageId open = load_picture(window, folder::embedded_source_bytes);
        const ImageId magnifier = load_picture(window, preview::embedded_source_bytes);
        const ImageId pair = load_picture(window, compare::embedded_source_bytes);
        const ImageId printer = load_picture(window, print::embedded_source_bytes);
        const ImageId transfer = load_picture(window, send::embedded_source_bytes);
        save_ = gui_forms::detail::make_library_shared<Command>("snap.save", "New copy");
        const std::shared_ptr<Command> current = gui_forms::detail::make_library_shared<Command>("snap.current", "Current");
        apply_ = gui_forms::detail::make_library_shared<Command>("snap.apply", "Restore");
        print_job_ = gui_forms::detail::make_library_shared<Command>("snap.print", "Print");
        fit_image_ = gui_forms::detail::make_library_shared<Command>("snap.fit", "Fit to window");
        pixels_ = gui_forms::detail::make_library_shared<Command>("snap.zoom", "Actual pixels");
        previous_ = gui_forms::detail::make_library_shared<Command>("snap.older", "Older version");
        next_ = gui_forms::detail::make_library_shared<Command>("snap.newer", "Newer version");
        stretch_image_ = gui_forms::detail::make_library_shared<Command>("snap.stretch", "Stretch to frame");
        on((*stretch_image_).invoked(), *this, &SnapshotStudio::stretch);
        const std::shared_ptr<Command> clear = gui_forms::detail::make_library_shared<Command>("snap.clear", "Clear search");
        const std::shared_ptr<Command> named = gui_forms::detail::make_library_shared<Command>("snap.named", "Named versions");
        on((*previous_).invoked(), *this, &SnapshotStudio::older);
        on((*next_).invoked(), *this, &SnapshotStudio::newer);
        on((*clear).invoked(), *this, &SnapshotStudio::clear_search);
        on((*named).invoked(), *this, &SnapshotStudio::named_only);
        compare_ = gui_forms::detail::make_library_shared<Command>("snap.compare", "Show current");
        (*compare_).set_checked(false);
        split_ = gui_forms::detail::make_library_shared<Command>("snap.split", "Side by side");
        on((*split_).invoked(), *this, &SnapshotStudio::show);
        on((*save_).invoked(), *this, &SnapshotStudio::save_copy);
        on((*current).invoked(), *this, &SnapshotStudio::revert);
        on((*apply_).invoked(), *this, &SnapshotStudio::restore);
        on((*print_job_).invoked(), *this, &SnapshotStudio::print_page);
        on((*fit_image_).invoked(), *this, &SnapshotStudio::fit);
        on((*pixels_).invoked(), *this, &SnapshotStudio::actual_size);
        on((*compare_).invoked(), *this, &SnapshotStudio::toggle_compare);
        RibbonGroupSpec history{.stable_id = "snap.history", .caption = "Snapshots"};
        history.commands = {{.stable_id = "snap.new-copy", .command = save_, .image = photo},
                            {.stable_id = "snap.latest", .command = current, .image = open},
                            {.stable_id = "snap.restore", .command = apply_, .image = transfer}};
        RibbonGroupSpec browse{.stable_id = "snap.browse", .caption = "Version"};
        browse.commands = {{.stable_id = "snap.before", .size = RibbonCommandSize::compact, .command = previous_},
                           {.stable_id = "snap.after", .size = RibbonCommandSize::compact, .command = next_},
                           {.stable_id = "snap.list-named", .size = RibbonCommandSize::compact, .command = named}};
        RibbonGroupSpec find{.stable_id = "snap.find", .caption = "Find"};
        find.commands = {{.stable_id = "snap.search", .kind = RibbonCommandKind::text_box,
                          .text = "Search versions", .width = 184.0},
                         {.stable_id = "snap.clear-query", .size = RibbonCommandSize::compact, .command = clear}};
        RibbonGroupSpec display{.stable_id = "snap.display", .caption = "Preview"};
        display.commands = {{.stable_id = "snap.compare-current", .kind = RibbonCommandKind::toggle,
                             .command = compare_, .image = pair},
                            {.stable_id = "snap.side-by-side", .kind = RibbonCommandKind::toggle,
                             .command = split_, .image = magnifier},
                            {.stable_id = "snap.output", .command = print_job_, .image = printer}};
        RibbonGroupSpec size{.stable_id = "snap.size", .caption = "Zoom"};
        size.commands = {{.stable_id = "snap.fill", .command = fit_image_, .image = magnifier},
                         {.stable_id = "snap.actual", .command = pixels_, .image = photo}};
        RibbonGroupSpec scaling{.stable_id = "snap.scaling", .caption = "Picture size"};
        scaling.commands = {{.stable_id = "snap.fit-mode", .size = RibbonCommandSize::compact, .command = fit_image_},
                            {.stable_id = "snap.native-mode", .size = RibbonCommandSize::compact, .command = pixels_},
                            {.stable_id = "snap.stretch-mode", .size = RibbonCommandSize::compact, .command = stretch_image_}};
        RibbonTabSpec home{.stable_id = "snap.home", .text = "Home"};
        home.groups.push_back(std::move(history));
        home.groups.push_back(std::move(browse));
        home.groups.push_back(std::move(display));
        home.groups.push_back(std::move(scaling));
        home.groups.push_back(std::move(find));
        RibbonTabSpec view{.stable_id = "snap.view", .text = "View"};
        view.groups.push_back(std::move(size));
        Ribbon& ribbon = *view_.gallery_snap_ribbon;
        ribbon.set_tabs({std::move(home), std::move(view)});
        ribbon.help_button_visible = true;
        on(ribbon.help_button_clicked(), *this, &SnapshotStudio::show_ribbon_help);
        search_ = ribbon.text_box("snap.search");
        on((*search_).text_changed(), *this, &SnapshotStudio::filter);
        ribbon.set_application_menu({MenuItemSpec("snap.file.new", MenuItemKind::command, save_),
                                     MenuItemSpec("snap.file.print", MenuItemKind::command, print_job_)});
    }

    std::weak_ptr<PageContext> context_{};
    std::vector<Version> versions_{};
    std::vector<std::size_t> visible_{};
    std::size_t copies_{};
    ImageId morning_{};
    ImageId evening_{};
    std::shared_ptr<TextBox> search_{};
    std::shared_ptr<Command> previous_{};
    std::shared_ptr<Command> next_{};
    std::shared_ptr<Command> print_job_{};
    std::shared_ptr<Command> save_{};
    std::shared_ptr<Command> pixels_{};
    std::shared_ptr<Command> stretch_image_{};
    std::shared_ptr<Command> fit_image_{};
    std::shared_ptr<Command> apply_{};
    std::shared_ptr<Command> compare_{};
    std::shared_ptr<Command> split_{};
    SnapshotStudioDocument<SnapshotStudio> view_{};
};
} // namespace

ShorePictures snapshot_artwork(PageContext& context) {
    Window& window = *(*context.compiled).window;
    ShorePictures& pictures = context.pictures;
    if (pictures.sunset.value == 0U) {
        pictures.sunset = load_picture(window, shore::embedded_source_bytes);
    }
    if (pictures.morning.value == 0U) {
        pictures.morning = load_picture(window, dawn::embedded_source_bytes);
    }
    if (pictures.evening.value == 0U) {
        pictures.evening = load_picture(window, dusk::embedded_source_bytes);
    }
    return pictures;
}

void add_snapshot_studio(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<SnapshotStudio>(*page, context));
}
} // namespace gui_forms::gallery::pages
