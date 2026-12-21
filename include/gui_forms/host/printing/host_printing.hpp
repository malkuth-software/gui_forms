#pragma once

// Printing through the host's print facility (HostCapability::printing):
// what a program hands HostServices::print_sheets, and the PostScript the
// X11 host gives `lp`. Programs print through PrintDialog
// (gui_forms/components/print_dialog/print_dialog.hpp), which asks the
// host's own dialog where it has one (HostCapability::print_dialog) and
// GUI.Forms' print settings panel where it does not.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host/image/host_image.hpp"
#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// Paper and margins in millimetres. The sheets are fitted inside the
// margins, centred, at their own aspect.
struct GUI_FORMS_API HostPrintPaper final {
    static constexpr double minimum_side_mm = 25.0;
    static constexpr double maximum_side_mm = 2000.0;
    static constexpr double maximum_margin_mm = 200.0;
    // A4 by default.
    double width_mm{210.0};
    double height_mm{297.0};
    double margin_mm{12.0};
};

// What a print job is printed with where the host's facility asks no
// questions of its own (HostCapability::print_dialog absent): the answers
// of GUI.Forms' print settings panel.
struct GUI_FORMS_API HostPrintSettings final {
    static constexpr std::uint32_t maximum_copies = 999U;
    static constexpr std::size_t maximum_printer_bytes = 255U;
    // The printer as list_printers names it; empty for the host's default.
    std::string printer{};
    std::uint32_t copies{1U};
    HostPrintPaper paper{};
};

// Whether `settings` can be printed with: copies 1 to maximum_copies, each
// side of the paper within its bounds, a margin from 0 that leaves room on
// both axes, and a printer name of valid UTF-8 within its bound, with no
// control character, that does not begin with '-'.
[[nodiscard]] GUI_FORMS_API bool valid_print_settings(const HostPrintSettings& settings) noexcept;

// The sheets of a print job, rendered one at a time as the host's facility
// asks for them, so a long job never holds every sheet's pixels. Called on
// the UI thread, inside print_sheets.
class GUI_FORMS_API HostPrintSource {
public:
    HostPrintSource() = default;
    virtual ~HostPrintSource();
    HostPrintSource(const HostPrintSource&) = delete;
    HostPrintSource& operator=(const HostPrintSource&) = delete;
    HostPrintSource(HostPrintSource&&) = delete;
    HostPrintSource& operator=(HostPrintSource&&) = delete;

    [[nodiscard]] virtual std::size_t sheet_count() const = 0;
    // Renders sheet `sheet` (below sheet_count) at `scale` device pixels a
    // logical unit into `image`, replaced: premultiplied BGRA8 the sheet's
    // size times `scale`, rounded up, with every pixel nothing is drawn on
    // white. False when it cannot; the job then ends with backend_failure.
    [[nodiscard]] virtual bool render_sheet(std::size_t sheet, double scale, HostImage& image) = 0;
};

struct GUI_FORMS_API HostPrintRequest final {
    // The job's name in the print queue; "Document" when empty.
    std::string title{};
    // Every sheet's size in logical units (96 a inch): US Letter by default.
    Size sheet{816.0, 1056.0};
    // Borrowed for the call.
    HostPrintSource* source{};
    // What to print with where the host asks no questions of its own
    // (print_dialog absent); the host's dialog answers them where it has one.
    HostPrintSettings settings{};
};

struct GUI_FORMS_API HostPrintResult final {
    HostServiceStatus status{};
    // Whether the job went to the printer (print_sheets) or the page setup
    // was accepted (show_page_setup): false with an accepted status when the
    // user cancelled the host's dialog.
    bool completed{};
};

struct GUI_FORMS_API HostPrintersResult final {
    HostServiceStatus status{};
    // The printers the host's facility knows, as it names them.
    std::vector<std::string> printers{};
};

// The PostScript program the X11 host hands `lp` (DSC 3.0, level 2): one
// page a sheet, each sheet an RGB image composited onto white, fitted
// inside the paper's margins and centred. Written in three parts so a job
// renders and writes one sheet at a time. Each replaces `text`.
GUI_FORMS_API void print_postscript_prologue(std::string_view title, const HostPrintPaper& paper,
                                             std::size_t sheet_count, std::string& text);
// Sheet `number` (from 1) of the job: `image` is premultiplied BGRA8.
GUI_FORMS_API void print_postscript_sheet(std::size_t number, HostImageView image, const HostPrintPaper& paper,
                                          std::string& text);
GUI_FORMS_API void print_postscript_trailer(std::string& text);

} // namespace gui_forms
