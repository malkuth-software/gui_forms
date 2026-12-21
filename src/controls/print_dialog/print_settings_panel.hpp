#pragma once

// GUI.Forms' print settings panel (PrintDialog, where the host's print
// facility asks no questions of its own) and the layer under it.

#include "gui_forms/components/print_dialog/print_dialog.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/host/printing/host_printing.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gui_forms {

class Button;
class ButtonBase;
class ComboBox;
class Label;
class NumericUpDown;

namespace detail {

// The panel: paper width, height and margin in millimetres with A4, Letter
// and Swap orientation; in a print, the printer and copies too; OK (Print)
// and Cancel. answered reports true for OK with settings that can be
// printed with, false for Cancel and Escape. OK with margins that leave no
// room keeps the panel open and says so. Laid out at fixed positions in
// logical units, at the size measure gives.
class PrintSettingsPanel final : public Panel {
public:
    static constexpr bool initialize_tree_after_construction = true;
    PrintSettingsPanel(StableId stable_id, PrintDialogLabels labels, bool page_setup, HostPrintSettings start,
                       std::vector<std::string> printers);
    ~PrintSettingsPanel() override;
    PrintSettingsPanel(const PrintSettingsPanel&) = delete;
    PrintSettingsPanel& operator=(const PrintSettingsPanel&) = delete;
    PrintSettingsPanel(PrintSettingsPanel&&) = delete;
    PrintSettingsPanel& operator=(PrintSettingsPanel&&) = delete;
    void initialize_control_tree();

    // The settings the controls show now.
    [[nodiscard]] HostPrintSettings settings() const;
    [[nodiscard]] Event<bool>& answered() noexcept { return answered_; }

    [[nodiscard]] Size measure(Size available) override;
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void arrange(Rect final_bounds) override;
    void on_key_preview(KeyEvent& event) override;

    // Where focus starts when the panel opens: the first field's own
    // focusable part (a NumericUpDown takes focus in its editor), or null
    // when nothing there can take focus now.
    [[nodiscard]] Control::Ptr first_field() const;

private:
    [[nodiscard]] Size panel_size() const noexcept;
    std::shared_ptr<Label> add_label(const std::string& suffix, const std::string& text, Rect bounds);
    std::shared_ptr<NumericUpDown> add_number(const std::string& suffix, const std::string& spoken_name, Rect bounds,
                                              double minimum, double maximum, double value, std::int32_t decimals);
    std::shared_ptr<Button> add_button(const std::string& suffix, const std::string& text, Rect bounds);
    void on_ok(ButtonBase& button);
    void on_cancel(ButtonBase& button);
    void on_a4(ButtonBase& button);
    void on_letter(ButtonBase& button);
    void on_swap(ButtonBase& button);

    PrintDialogLabels labels_;
    bool page_setup_;
    HostPrintSettings start_;
    std::vector<std::string> printers_;
    std::shared_ptr<NumericUpDown> width_{};
    std::shared_ptr<NumericUpDown> height_{};
    std::shared_ptr<NumericUpDown> margin_{};
    std::shared_ptr<NumericUpDown> copies_{};
    std::shared_ptr<ComboBox> printer_{};
    std::shared_ptr<Label> problem_{};
    std::vector<Control::Ptr> placed_{};
    Event<bool> answered_{};
};

// The layer under the open panel: it covers the owner's window, takes the
// presses outside the panel, paints nothing, and centres the panel at the
// size it measures at each layout.
class PrintSettingsLayer final : public Panel {
public:
    explicit PrintSettingsLayer(StableId stable_id);
    void arrange(Rect final_bounds) override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
};

} // namespace detail
} // namespace gui_forms
