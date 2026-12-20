#pragma once

#include "../../../core/collections/vector.hpp"
#include "gallery_pages.hpp"
#include "gui_forms/application/application.hpp"
#include "gui_forms/binding/binding_source/binding_source.hpp"
#include "gui_forms/components/error_provider/error_provider.hpp"
#include "gui_forms/components/help_provider/help_provider.hpp"
#include "gui_forms/components/ribbon_tool_tip/ribbon_tool_tip.hpp"
#include "gui_forms/components/tool_tip/tool_tip.hpp"
#include "gui_forms/controls/binding_navigator.hpp"
#include "gui_forms/controls/date_time_format_provider.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/controls/metrics_view.hpp"
#include "gui_forms/controls/progress_bar.hpp"
#include "gui_forms/controls/scaled_group_box.hpp"
#include "gui_forms/controls/scaled_panel.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/track_bar.hpp"
#include "gui_forms/event/event/event.hpp"
#include "gui_forms/timer/timer/timer.hpp"

#include "gallery.hpp"
#include "gallery_page_specs.hpp"
#include "gui_forms_demo/easing_preview.hpp"

#include <algorithm>
#include <any>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <stxlib/optional.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// Shared by every page builder under src/controls/gallery/pages/ and by the
// Gallery shell (src/controls/gallery_pages.cpp): the retained page context
// stored in the shell root's Tag, the page palette and the small
// helpers the builders compose pages from. Builder-local classes stay inside
// their builder.
namespace gui_forms::gallery::pages {

constexpr Color shell_blue = Color::rgba(39, 71, 101);
constexpr Color shell_blue_dark = Color::rgba(24, 45, 66);
constexpr Color shell_blue_light = Color::rgba(83, 127, 164);
constexpr Color canvas = Color::rgba(239, 243, 247);
constexpr Color paper = Color::rgba(255, 255, 255);
constexpr Color rule = Color::rgba(166, 179, 191);
constexpr Color ink = Color::rgba(28, 39, 50);
constexpr Color muted = Color::rgba(91, 107, 121);
constexpr Color accent = Color::rgba(39, 116, 184);
constexpr Color green = Color::rgba(49, 139, 94);
constexpr Color orange = Color::rgba(211, 121, 42);
constexpr Color violet = Color::rgba(116, 82, 153);

using LayoutPanel = ScaledPanel;
using LayoutGroup = ScaledGroupBox;

using Surface = ScaledPanel;

using EasingBoard = EasingPreview;

using DiagnosticsCard = MetricsView;
using DrawingEffectsBoard = DrawingSurface;

// Shared proofs. Each id belongs to this window's image registry.
struct ShorePictures final {
    ImageId sunset{};
    ImageId morning{};
    ImageId evening{};
};

struct PageContext final {
    ShorePictures pictures{};
    // The print page subscribes on first use. Its component and the
    // version browser release their connections before this event dies.
    Event<ImageId> print_requested;
    std::vector<Control::Ptr> pages;
    // The page navigation: one ListView whose rows are the pages in
    // navigation order (build_gallery_shell).
    std::shared_ptr<ListView> navigation;
    std::shared_ptr<Label> status;
    std::shared_ptr<EasingBoard> easing;
    std::shared_ptr<Button> motion_pause;
    std::vector<std::shared_ptr<ProgressBar>> animated_progress;
    // The run's handle to the Gallery window and the stable id the run gave
    // it, once the program runs the Gallery as an application and hands
    // them over (attach_gallery_window); inactive and empty in a
    // single-window run and in tests without an application. Raised once,
    // then, for the pages that open windows of their own (docking-panels'
    // floating windows): a page built afterwards reads `main_window`.
    // Declared before `components`, so the pages' subscriptions end first.
    ApplicationWindowHandle main_window;
    std::string main_window_id;
    Event<const ApplicationWindowHandle&, std::string_view> window_attached;
    ComponentContainer components;
    std::shared_ptr<Timer> ui_timer;
    std::shared_ptr<ToolTip> tooltips;
    std::shared_ptr<RibbonToolTip> ribbon_tooltips;
    std::shared_ptr<ErrorProvider> error_provider;
    std::shared_ptr<HelpProvider> help_provider;
    std::shared_ptr<BindingSource> binding_source;
    std::shared_ptr<Label> timer_status;
    std::shared_ptr<ProgressBar> timer_progress;
    std::shared_ptr<TrackBar> timer_interval;
    std::shared_ptr<ScaledPanel> timer_motion;
    std::shared_ptr<Button> timer_motion_target;
    std::shared_ptr<Button> timer_start;
    std::shared_ptr<Button> timer_stop;
    std::shared_ptr<Button> tooltip_show_disabled;
    std::shared_ptr<Button> tooltip_disabled_target;
    std::shared_ptr<TextBox> provider_error_target;
    std::shared_ptr<Button> provider_error_toggle;
    std::shared_ptr<TextBox> binding_editor;
    std::shared_ptr<CheckBox> binding_enabled;
    std::shared_ptr<TrackBar> binding_gain;
    std::shared_ptr<Button> binding_previous;
    std::shared_ptr<Button> binding_next;
    std::shared_ptr<Label> binding_status;
    std::shared_ptr<BindingNavigator> binding_navigator;
    std::uint64_t timer_ticks{};
    std::size_t selected_page{};
    // Registry-driven shell state: page ids and titles in navigation order,
    // the index of the page whose UI Timer runs while shown, and the
    // Gallery's context (its model and window) so page selection is
    // observable in GalleryModel. The shell's root Tag owns this context,
    // and this context owns the Gallery's.
    std::vector<std::string_view> page_ids;
    std::vector<std::string_view> page_titles;
    std::size_t timing_page{static_cast<std::size_t>(-1)};
    std::shared_ptr<GalleryContext> compiled;
    bool live_motion{true};
    bool user_paused{};
    bool reduced_motion{};

    [[nodiscard]] MotionPolicy motion_policy() const noexcept {
        return {live_motion, user_paused, reduced_motion};
    }

    void update_motion_status() {
        if (!status) {
            return;
        }
        const MotionPolicy policy = motion_policy();
        if (!policy.enabled) {
            (*status).text = "Motion disabled · zero animation wakeups";
        } else if (policy.paused && policy.reduced) {
            (*status).text =
                "Reduced motion + paused · phase retained · zero animation wakeups";
        } else if (policy.paused) {
            (*status).text = "Motion paused · phase retained · zero animation wakeups";
        } else if (policy.reduced) {
            (*status).text =
                "Reduced motion · low cadence · limited excursion · animation active";
        } else {
            (*status).text = "Full motion · continuous retained animation active";
        }
    }

    void apply_motion_policy() {
        const MotionPolicy policy = motion_policy();
        if (easing) {
            (*easing).motion_policy = policy;
        }
        for (const std::shared_ptr<gui_forms::ProgressBar>& progress : animated_progress) {
            (*progress).motion_policy = policy;
        }
        if (motion_pause) {
            (*motion_pause).enabled = live_motion;
            (*motion_pause).text = !live_motion ? "Motion disabled"
                                                   : user_paused ? "Resume motion"
                                                                 : "Pause motion";
        }
        update_motion_status();
    }

    // The model's live-motion switch changed (gallery.status.live writes it
    // through its binding).
    static void live_motion_changed(PageContext& context, const RuleFiring& firing) {
        static_cast<void>(firing);
        if (!context.compiled) {
            return;
        }
        context.live_motion = (*context.compiled).model.live_motion.get();
        context.apply_motion_policy();
    }

    void select_page(std::size_t index) {
        if (index >= pages.size()) {
            return;
        }
        selected_page = index;
        for (std::size_t page = 0; page < pages.size(); ++page) {
            (*pages[page]).visible = page == selected_page;
        }
        // The open page's row is the list's selection, focused and in view.
        if (navigation && index < (*navigation).item_count()) {
            (*navigation).set_selected(index, true);
            (*navigation).set_focused_index(stxlib::Optional<std::size_t>::of(index));
            (*navigation).ensure_visible(index);
        }
        if (ui_timer) {
            if (selected_page == timing_page) {
                (*ui_timer).start();
            } else if ((*ui_timer).enabled()) {
                (*ui_timer).stop();
            }
        }
        (*status).text = std::string(page_titles[index]) +
                         "  ·  public GUI.Forms behavior  ·  CPU retained renderer";
        if (compiled) {
            static_cast<void>((*compiled).model.select_page(page_ids[index]));
            (*compiled).synchronize(std::string(navigation_id_prefix) +
                                    std::string(page_ids[index]));
        }
    }
};

// A page label. `role_class` is the Gallery theme package's text role
// class ("ink", "muted", "heading"): colour lives in the theme, with its
// light and dark variants, never inline (W404).
inline std::shared_ptr<Label> label(std::string id, std::string text,
                             double size = 12.0, std::int32_t weight = 400,
                             std::string_view role_class = "ink") {
    std::shared_ptr<gui_forms::Label> control = make_control<Label>(StableId(std::move(id)), std::move(text));
    (*control).font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::content, size, static_cast<std::uint16_t>(weight), false});
    static_cast<void>((*control).add_class(role_class));
    return control;
}

inline std::shared_ptr<LayoutGroup> group(std::string id, std::string title,
                                   Size design_size) {
    std::shared_ptr<gui_forms::ScaledGroupBox> control = make_control<LayoutGroup>(StableId(std::move(id)),
                                             std::move(title), design_size);
    static_cast<void>((*control).add_class("paper"));
    static_cast<void>((*control).add_class("group-caption"));
    return control;
}

// Moves the children of a form document's root, a declared boundary only,
// into the shell's page body in document order; each keeps its authored
// bounds as its design slot there. A flow page's root holds one layout
// panel, which the shell then puts in the body's place (gallery_pages.cpp,
// flow_page_content). The copy of the child list keeps the
// iteration valid while the root shrinks. The root is left empty.
inline void mount_form_children(Control& root, Surface& body) {
    const stx::Vector<Control::Ptr> children = stx::Vector<Control::Ptr>::snapshot(root.children());
    for (const Control::Ptr& child : children.view()) {
        Control::Ptr moved = root.remove_child((*child).runtime_id());
        body.add_child(std::move(moved));
    }
}

// Adds `child`, a control a form document cannot make (it needs a
// constructor argument such as a workspace or a page set), to `group` at
// `design_bounds`, and moves it in front of `successor`, a child of the
// group, so that the page keeps the child order (and so the paint, dock
// and tab order) of the page it replaces. Throws std::logic_error when
// `successor` is not the group's child, leaving `child` added last.
inline void insert_before(ScaledGroupBox& group, Control::Ptr child, Rect design_bounds,
                          const Control& successor) {
    const RuntimeId id = (*child).runtime_id();
    group.add_at(std::move(child), design_bounds);
    const stxlib::Optional<std::size_t> index = group.child_index_from_top(successor.runtime_id());
    if (index.absent() || !group.set_child_index_from_top(id, *index.value())) {
        throw std::logic_error("insert_before: the successor is not the group's child");
    }
}

// The same for a flow page (layout study, stage D): `child` joins
// `container`, a layout panel or a group's content panel, in front of
// `successor`, and the container places it in that order. Throws
// std::logic_error when `successor` is not the container's child, leaving
// `child` added last.
inline void insert_before(Control& container, Control::Ptr child, const Control& successor) {
    const RuntimeId id = (*child).runtime_id();
    container.add_child(std::move(child));
    const stxlib::Optional<std::size_t> index = container.child_index_from_top(successor.runtime_id());
    if (index.absent() || !container.set_child_index_from_top(id, *index.value())) {
        throw std::logic_error("insert_before: the successor is not the container's child");
    }
}

inline DateTimeFormatProvider french_date_provider() {
    DateTimeFormatProvider provider =
        DateTimeFormatProvider::english_united_states();
    provider.month_names = {
        "janvier", "février", "mars", "avril", "mai", "juin",
        "juillet", "août", "septembre", "octobre", "novembre", "décembre"};
    provider.abbreviated_month_names = {
        "janv.", "févr.", "mars", "avr.", "mai", "juin",
        "juil.", "août", "sept.", "oct.", "nov.", "déc."};
    provider.day_names = {
        "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"};
    provider.abbreviated_day_names = {
        "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."};
    provider.long_date_pattern = "dddd d MMMM yyyy";
    provider.short_date_pattern = "dd/MM/yyyy";
    provider.time_pattern = "HH:mm";
    provider.am_designator.clear();
    provider.pm_designator.clear();
    return provider;
}

class DrawingEffectsPaint final {
public:
    void operator()(Painter& painter, Rect bounds, Rect) const
    {
        const double board_width = bounds.width;
        const double board_height = bounds.height;
        painter.fill_rect(bounds, Color::rgba(26, 39, 52));
        painter.fill_rect({0.0, 0.0, board_width, 4.0}, accent);
        painter.draw_text_utf8(
            {18.0, 27.0}, "RETAINED PAINTER COMPOSITION",
            {FontRole::control, 12.0, 700, false},
            Color::rgba(230, 240, 247));
        painter.draw_text_utf8(
            {18.0, 48.0},
            "save · clip · translate · fill · stroke · line · UTF-8",
            {FontRole::content, 10.0, 400, false},
            Color::rgba(164, 192, 211));
        painter.save();
        painter.clip_rect(
            {18.0, 62.0, board_width - 36.0, board_height - 78.0});
        painter.translate({18.0, 62.0});
        const double width = board_width - 36.0;
        for (std::size_t index = 0; index < 12U; ++index) {
            const double x = static_cast<double>(index) * width / 11.0;
            const Color color = index % 3U == 0U ? accent
                : index % 3U == 1U ? green : orange;
            painter.draw_line({0.0, 66.0}, {x, 0.0}, color, 1.5);
        }
        painter.fill_rect(
            {8.0, 20.0, width * 0.30, 38.0}, Color::rgba(43, 82, 112));
        painter.stroke_rect(
            {8.5, 20.5, width * 0.30 - 1.0, 37.0},
            Color::rgba(211, 228, 239), 1.0);
        painter.fill_rect(
            {width * 0.37, 12.0, width * 0.25, 54.0}, violet);
        painter.stroke_rect(
            {width * 0.37 + 0.5, 12.5, width * 0.25 - 1.0, 53.0},
            Color::rgba(234, 220, 244), 1.0);
        painter.fill_rect(
            {width * 0.68, 28.0, width * 0.29, 22.0}, green);
        painter.restore();
    }
};

} // namespace gui_forms::gallery::pages
