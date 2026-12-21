// NSAccessibility publication of a window's semantic tree
// (macos_accessibility_element.hpp): the element class, its native entries
// and the reconciliation that keeps elements across rebuilds.

#include "macos_accessibility_element.hpp"
#include "macos_accessibility_text.hpp"
#include "../application/macos_values.hpp"
#include "../view/macos_view.hpp"

namespace {

// Whether `state` is set in one node and not the other.
bool semantic_state_differs(const SemanticNode& before, const SemanticNode& after, const SemanticState state) {
    const bool was = gui_forms::has_semantic_state(before.states, state);
    const bool is = gui_forms::has_semantic_state(after.states, state);
    return was != is;
}

// Whether what answerAccessibilityValue publishes differs between the two
// nodes: the text value, the numeric value, the checked and mixed states
// (check boxes, check list items, radio buttons, switches) and a tab's
// selection.
bool semantic_value_differs(const SemanticNode& before, const SemanticNode& after) {
    if (before.value != after.value) {
        return true;
    }
    if (before.numeric_value != after.numeric_value) {
        return true;
    }
    if (semantic_state_differs(before, after, SemanticState::checked)) {
        return true;
    }
    if (semantic_state_differs(before, after, SemanticState::mixed)) {
        return true;
    }
    const bool tab = after.role == SemanticRole::tab;
    return tab && semantic_state_differs(before, after, SemanticState::selected);
}

NSString* native_accessibility_role(SemanticRole role) {
    switch (role) {
    case SemanticRole::group: return NSAccessibilityGroupRole;
    case SemanticRole::static_text: return NSAccessibilityStaticTextRole;
    case SemanticRole::button: return NSAccessibilityButtonRole;
    // A switch is a check box with AppKit's switch subrole.
    case SemanticRole::check_box:
    case SemanticRole::toggle_switch: return NSAccessibilityCheckBoxRole;
    case SemanticRole::radio_button: return NSAccessibilityRadioButtonRole;
    case SemanticRole::toolbar: return NSAccessibilityToolbarRole;
    case SemanticRole::radio_group: return NSAccessibilityRadioGroupRole;
    case SemanticRole::link: return NSAccessibilityLinkRole;
    // A search box is a text field with AppKit's search-field subrole.
    case SemanticRole::text_box:
    case SemanticRole::search_box:
    case SemanticRole::numeric_field: return NSAccessibilityTextFieldRole;
    case SemanticRole::list: return NSAccessibilityListRole;
    case SemanticRole::list_item: return NSAccessibilityRowRole;
    case SemanticRole::check_list_item: return NSAccessibilityCheckBoxRole;
    case SemanticRole::combo_box: return NSAccessibilityComboBoxRole;
    case SemanticRole::slider: return NSAccessibilitySliderRole;
    case SemanticRole::scroll_bar: return NSAccessibilityScrollBarRole;
    case SemanticRole::progress_bar: return NSAccessibilityProgressIndicatorRole;
    // AppKit has no chart role: a figure is an image with its summary as
    // the description.
    case SemanticRole::image:
    case SemanticRole::figure: return NSAccessibilityImageRole;
    // AppKit has no public document role: a document is a group. A heading
    // is AXHeading, the role WebKit publishes and VoiceOver's headings rotor
    // reads (NSAccessibilityHeadingRole from the macOS 26 SDK; the string,
    // so the SDK 15 build has it), its level the value.
    case SemanticRole::document: return NSAccessibilityGroupRole;
    case SemanticRole::heading: return @"AXHeading";
    case SemanticRole::tab_group: return NSAccessibilityTabGroupRole;
    case SemanticRole::tab: return NSAccessibilityRadioButtonRole;
    case SemanticRole::split_pane: return NSAccessibilitySplitGroupRole;
    case SemanticRole::tool_tip: return NSAccessibilityStaticTextRole;
    case SemanticRole::date_picker: return NSAccessibilityComboBoxRole;
    case SemanticRole::calendar: return NSAccessibilityGroupRole;
    case SemanticRole::date_cell: return NSAccessibilityButtonRole;
    case SemanticRole::property_grid: return NSAccessibilityGroupRole;
    case SemanticRole::property_group: return NSAccessibilityGroupRole;
    case SemanticRole::property_row: return NSAccessibilityStaticTextRole;
    case SemanticRole::menu_bar: return NSAccessibilityMenuBarRole;
    case SemanticRole::menu_bar_item: return NSAccessibilityMenuBarItemRole;
    case SemanticRole::menu: return NSAccessibilityMenuRole;
    case SemanticRole::menu_item: return NSAccessibilityMenuItemRole;
    // AppKit exposes no separator role. A visual menu separator is structural,
    // never an adjustable splitter, so retain it as a neutral group.
    case SemanticRole::separator: return NSAccessibilityGroupRole;
    // AppKit has no split-button role. The primary action is a press, so a
    // split button is a button; a menu button is AppKit's menu button.
    case SemanticRole::split_button: return NSAccessibilityButtonRole;
    case SemanticRole::menu_button: return NSAccessibilityMenuButtonRole;
    // AppKit has no pane or tab-panel role: both are groups, a tab panel
    // with the AXTabPanel subrole (accessibilitySubrole).
    case SemanticRole::pane: return NSAccessibilityGroupRole;
    case SemanticRole::tab_panel: return NSAccessibilityGroupRole;
    // The stage A vocabulary (12.13), as AppKit's outline and table views
    // and WebKit publish them: a tree and a tree grid are outlines, a tree
    // item and a table row are rows, a cell and a header are cells, and a
    // dialog, a status bar and a live region are groups told apart by their
    // subroles (accessibilitySubrole).
    case SemanticRole::tree: return NSAccessibilityOutlineRole;
    case SemanticRole::tree_item: return NSAccessibilityRowRole;
    case SemanticRole::table: return NSAccessibilityTableRole;
    case SemanticRole::row: return NSAccessibilityRowRole;
    case SemanticRole::cell: return NSAccessibilityCellRole;
    case SemanticRole::column_header: return NSAccessibilityCellRole;
    case SemanticRole::row_header: return NSAccessibilityCellRole;
    case SemanticRole::tree_grid: return NSAccessibilityOutlineRole;
    case SemanticRole::dialog: return NSAccessibilityGroupRole;
    case SemanticRole::status_bar: return NSAccessibilityGroupRole;
    case SemanticRole::live_region: return NSAccessibilityGroupRole;
    case SemanticRole::meter: return NSAccessibilityLevelIndicatorRole;
    case SemanticRole::generic: return NSAccessibilityGroupRole;
    case SemanticRole::count: return NSAccessibilityGroupRole;
    }
    return NSAccessibilityGroupRole;
}

bool semantic_has_action(const SemanticNode& node, SemanticAction action) {
    return std::find(node.actions.begin(), node.actions.end(), action) !=
           node.actions.end();
}

} // namespace

namespace gui_forms::host::macos {

bool operator==(const MacAccessibilityTreeKey& left,
                const MacAccessibilityTreeKey& right) noexcept {
    const bool equal = left.semantic_generation == right.semantic_generation &&
                       left.content_revision == right.content_revision &&
                       left.display_generation == right.display_generation;
    return equal;
}

MacAccessibilityTreeKey read_accessibility_tree_key(const Window& window) {
    MacAccessibilityTreeKey key;
    key.semantic_generation = window.semantic_generation();
    key.content_revision = window.paint_lease_snapshot().content_revision;
    key.display_generation = window.metrics_snapshot().display_generation;
    return key;
}

} // namespace gui_forms::host::macos

// Asks VoiceOver to speak a live region's latest announcement (DK-51) at
// medium priority, the polite setting the other hosts publish. Posted to the
// view's window, or to the application while the view has none.
static void announce_live_region(GUIFormsView* owner, const SemanticNode& node) {
    NSString* const announcement = native_string(node.name);
    // An assertive region (an error toast) interrupts at high priority.
    const NSAccessibilityPriorityLevel priority =
        node.assertive ? NSAccessibilityPriorityHigh : NSAccessibilityPriorityMedium;
    NSDictionary* const info = @{
        NSAccessibilityAnnouncementKey : announcement,
        NSAccessibilityPriorityKey : @(priority),
    };
    NSWindow* const window = owner == nil ? nil : [owner window];
    const id target = window != nil ? static_cast<id>(window) : static_cast<id>(NSApp);
    NSAccessibilityPostNotificationWithUserInfo(target, NSAccessibilityAnnouncementRequestedNotification, info);
}

// Whether `node` publishes text ranges.
static bool publishes_text_ranges(const SemanticNode& node) noexcept {
    const bool text = gui_forms::semantic_node_edits_text(node) && node.text_selection.present() &&
                      node.runtime_id != 0U && !gui_forms::is_virtual_semantic_runtime_id(node.runtime_id) &&
                      !gui_forms::has_semantic_state(node.states, SemanticState::protected_content);
    return text;
}

namespace gui_forms::host::macos {

// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 32 bytes per level
bool contains_text_ranges(const SemanticNode& node) {
    if (publishes_text_ranges(node)) {
        return true;
    }
    for (const SemanticNode& child : node.children) {
        if (contains_text_ranges(child)) {
            return true;
        }
    }
    return false;
}

// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 32 bytes per level
bool contains_live_region(const SemanticNode& node) {
    if (node.role == SemanticRole::live_region) {
        return true;
    }
    for (const SemanticNode& child : node.children) {
        if (contains_live_region(child)) {
            return true;
        }
    }
    return false;
}

} // namespace gui_forms::host::macos

namespace {
// The named targets the fail-fast boundary (call_failing_fast) calls for
// GUIFormsAccessibilityElement's native entries: each sends the entry's answer message.
NSString* run_accessibility_element_accessibility_role(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityRole];
}
NSString* run_accessibility_element_accessibility_label(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityLabel];
}
NSString* run_accessibility_element_accessibility_help(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityHelp];
}
NSString* run_accessibility_element_accessibility_identifier(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityIdentifier];
}
NSArray* run_accessibility_element_accessibility_children(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityChildren];
}
NSRect run_accessibility_element_accessibility_frame(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityFrame];
}
BOOL run_accessibility_element_is_accessibility_enabled(GUIFormsAccessibilityElement* object) {
    return [object answerIsAccessibilityEnabled];
}
BOOL run_accessibility_element_is_accessibility_focused(GUIFormsAccessibilityElement* object) {
    return [object answerIsAccessibilityFocused];
}
BOOL run_accessibility_element_is_accessibility_selected(GUIFormsAccessibilityElement* object) {
    return [object answerIsAccessibilitySelected];
}
BOOL run_accessibility_element_is_accessibility_expanded(GUIFormsAccessibilityElement* object) {
    return [object answerIsAccessibilityExpanded];
}
NSInteger run_accessibility_element_accessibility_index(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityIndex];
}
BOOL run_accessibility_element_is_accessibility_protected_content(GUIFormsAccessibilityElement* object) {
    return [object answerIsAccessibilityProtectedContent];
}
NSString* run_accessibility_element_accessibility_subrole(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilitySubrole];
}
NSInteger run_accessibility_element_accessibility_disclosure_level(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityDisclosureLevel];
}
NSRange run_accessibility_element_accessibility_row_index_range(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityRowIndexRange];
}
NSRange run_accessibility_element_accessibility_column_index_range(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityColumnIndexRange];
}
NSInteger run_accessibility_element_accessibility_row_count(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityRowCount];
}
NSInteger run_accessibility_element_accessibility_column_count(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityColumnCount];
}
BOOL run_accessibility_element_is_accessibility_modal(GUIFormsAccessibilityElement* object) {
    return [object answerIsAccessibilityModal];
}
NSAccessibilityOrientation run_accessibility_element_accessibility_orientation(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityOrientation];
}
NSArray* run_accessibility_element_accessibility_linked_u_i_elements(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityLinkedUIElements];
}
NSArray<NSAccessibilityCustomAction*>* run_accessibility_element_accessibility_custom_actions(
    GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityCustomActions];
}
id run_accessibility_element_accessibility_value(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityValue];
}
id run_accessibility_element_accessibility_min_value(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityMinValue];
}
id run_accessibility_element_accessibility_max_value(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityMaxValue];
}
BOOL run_accessibility_element_accessibility_perform_press(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityPerformPress];
}
void run_accessibility_element_set_accessibility_selected(GUIFormsAccessibilityElement* object, BOOL selected) {
    [object answerSetAccessibilitySelected:selected];
}
BOOL run_accessibility_element_accessibility_perform_show_menu(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityPerformShowMenu];
}
BOOL run_accessibility_element_accessibility_perform_increment(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityPerformIncrement];
}
BOOL run_accessibility_element_accessibility_perform_decrement(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityPerformDecrement];
}
void run_accessibility_element_set_accessibility_focused(GUIFormsAccessibilityElement* object, BOOL focused) {
    [object answerSetAccessibilityFocused:focused];
}
void run_accessibility_element_set_accessibility_value(GUIFormsAccessibilityElement* object, id value) {
    [object answerSetAccessibilityValue:value];
}
NSInteger run_accessibility_element_accessibility_number_of_characters(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityNumberOfCharacters];
}
NSRange run_accessibility_element_accessibility_selected_text_range(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilitySelectedTextRange];
}
void run_accessibility_element_set_accessibility_selected_text_range(
    GUIFormsAccessibilityElement* object, NSRange range) {
    [object answerSetAccessibilitySelectedTextRange:range];
}
NSString* run_accessibility_element_accessibility_selected_text(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilitySelectedText];
}
NSRange run_accessibility_element_accessibility_visible_character_range(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityVisibleCharacterRange];
}
NSInteger run_accessibility_element_accessibility_insertion_point_line_number(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityInsertionPointLineNumber];
}
NSString* run_accessibility_element_accessibility_string_for_range(
    GUIFormsAccessibilityElement* object, NSRange range) {
    return [object answerAccessibilityStringForRange:range];
}
NSAttributedString* run_accessibility_element_accessibility_attributed_string_for_range(
    GUIFormsAccessibilityElement* object, NSRange range) {
    return [object answerAccessibilityAttributedStringForRange:range];
}
NSInteger run_accessibility_element_accessibility_line_for_index(
    GUIFormsAccessibilityElement* object, NSInteger index) {
    return [object answerAccessibilityLineForIndex:index];
}
NSRange run_accessibility_element_accessibility_range_for_line(GUIFormsAccessibilityElement* object, NSInteger line) {
    return [object answerAccessibilityRangeForLine:line];
}
NSRect run_accessibility_element_accessibility_frame_for_range(GUIFormsAccessibilityElement* object, NSRange range) {
    return [object answerAccessibilityFrameForRange:range];
}
NSRange run_accessibility_element_accessibility_range_for_position(
    GUIFormsAccessibilityElement* object, NSPoint point) {
    return [object answerAccessibilityRangeForPosition:point];
}
NSRange run_accessibility_element_accessibility_range_for_index(GUIFormsAccessibilityElement* object, NSInteger index) {
    return [object answerAccessibilityRangeForIndex:index];
}
NSRange run_accessibility_element_accessibility_style_range_for_index(
    GUIFormsAccessibilityElement* object, NSInteger index) {
    return [object answerAccessibilityStyleRangeForIndex:index];
}
BOOL run_accessibility_element_is_accessibility_selector_allowed(GUIFormsAccessibilityElement* object, SEL selector) {
    return [object answerIsAccessibilitySelectorAllowed:selector];
}
id run_accessibility_element_accessibility_title_u_i_element(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityTitleUIElement];
}
NSString* run_accessibility_element_accessibility_placeholder_value(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityPlaceholderValue];
}
NSArray* run_accessibility_element_accessibility_column_header_u_i_elements(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityColumnHeaderUIElements];
}
NSArray* run_accessibility_element_accessibility_attribute_names(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityAttributeNames];
}
id run_accessibility_element_accessibility_attribute_value(GUIFormsAccessibilityElement* object,
                                                           NSAccessibilityAttributeName attribute) {
    return [object answerAccessibilityAttributeValue:attribute];
}
BOOL run_accessibility_element_accessibility_is_attribute_settable(
    GUIFormsAccessibilityElement* object, NSAccessibilityAttributeName attribute) {
    return [object answerAccessibilityIsAttributeSettable:attribute];
}
NSArray* run_accessibility_element_accessibility_action_names(GUIFormsAccessibilityElement* object) {
    return [object answerAccessibilityActionNames];
}
void run_accessibility_element_accessibility_perform_action(GUIFormsAccessibilityElement* object,
                                                            NSAccessibilityActionName action) {
    [object answerAccessibilityPerformAction:action];
}

// The page scroll actions VoiceOver asks of a scroll area (gui-study item
// 13), each one axis's large step.
NSString* const scroll_up_by_page = @"AXScrollUpByPage";
NSString* const scroll_down_by_page = @"AXScrollDownByPage";
NSString* const scroll_left_by_page = @"AXScrollLeftByPage";
NSString* const scroll_right_by_page = @"AXScrollRightByPage";

// The standard actions the element answers through the NSAccessibility
// protocol's perform methods, by name. Overriding the informal
// accessibilityActionNames and accessibilityPerformAction: takes these
// over from AppKit, which then no longer derives them from the perform
// methods; NSAccessibilityElement has no informal answer to fall back on
// (asking super raised, and the gate failed fast: every client lost the
// app at its first action-names query). The element lists and runs them
// itself, as AppKit would: a perform method the element answers and allows
// (isAccessibilitySelectorAllowed:).
struct StandardAction final {
    SEL selector;
    NSAccessibilityActionName name;
};

NSArray* allowed_standard_actions(GUIFormsAccessibilityElement* element) {
    const StandardAction actions[] = {
        {@selector(accessibilityPerformPress), NSAccessibilityPressAction},
        {@selector(accessibilityPerformShowMenu), NSAccessibilityShowMenuAction},
        {@selector(accessibilityPerformIncrement), NSAccessibilityIncrementAction},
        {@selector(accessibilityPerformDecrement), NSAccessibilityDecrementAction},
    };
    NSMutableArray* const names = [NSMutableArray array];
    for (const StandardAction& action : actions) {
        if ([element respondsToSelector:action.selector] && [element isAccessibilitySelectorAllowed:action.selector]) {
            [names addObject:action.name];
        }
    }
    return names;
}

// The text a node adds to its help (gui-study items 3, 5 and 8): its
// shortcuts, item status and type and its length, which AppKit has no
// attribute for, each after ", ".
void append_help_part(std::string& text, std::string_view part) {
    if (part.empty()) {
        return;
    }
    if (!text.empty()) {
        text += ", ";
    }
    text.append(part);
}

std::string extended_help_text(const SemanticNode& node) {
    std::string text = gui_forms::semantic_help_text(node);
    for (const std::string& chord : node.shortcuts) {
        append_help_part(text, chord);
    }
    append_help_part(text, node.item_status);
    append_help_part(text, node.item_type);
    const std::size_t* const length = node.current_length.value();
    const std::size_t* const limit = node.maximum_length.value();
    if (length != nullptr && limit != nullptr) {
        append_help_part(text, std::to_string(*length) + " of " + std::to_string(*limit) + " characters");
    }
    return text;
}
} // namespace

// The target of one custom semantic action (gui-study item 11): AppKit's
// custom action calls it, and it asks its element to perform the action by
// its ID.
@interface GUIFormsSemanticCustomActionTarget : NSObject {
    __weak GUIFormsAccessibilityElement* _element;
    NSString* _identifier;
}
- (instancetype)initWithElement:(GUIFormsAccessibilityElement*)element identifier:(NSString*)identifier;
- (BOOL)performCustomAction;
@end

@interface GUIFormsAccessibilityElement (SemanticCustomActions)
- (BOOL)performSemanticCustomAction:(NSString*)identifier;
@end

@implementation GUIFormsSemanticCustomActionTarget
- (instancetype)initWithElement:(GUIFormsAccessibilityElement*)element identifier:(NSString*)identifier {
    self = [super init];
    if (self != nil) {
        _element = element;
        _identifier = [identifier copy];
    }
    return self;
}
- (BOOL)performCustomAction {
    GUIFormsAccessibilityElement* const element = _element;
    if (element == nil) {
        return NO;
    }
    return [element performSemanticCustomAction:_identifier];
}
@end

@implementation GUIFormsAccessibilityElement

// The children are set by reconcile_accessibility_element, which keys them.
- (instancetype)initWithNode:(const SemanticNode&)node
                       owner:(GUIFormsView*)owner
                      parent:(id)parent
                     control:(std::uint64_t)control
                virtualChild:(const std::string&)virtualChild {
    self = [super init];
    if (self != nil) {
        _owner = owner;
        _node = node;
        _control = control;
        _virtualChild = virtualChild;
        self.accessibilityParent = parent;
        _semanticChildren = @[];
    }
    return self;
}

// A live region whose name changed to a new, non-empty announcement posts
// it (semantic_announcement_due, the rule every host shares; a new element
// announces only when it announces on appearance, reconcile_accessibility_element).
// A text node whose value or selection changed posts it, as AppKit's text
// views do. Every other change a client is told about is returned for the
// view to post once the rebuilt tree is in place.
- (MacAccessibilityNodeChange)updateWithNode:(const SemanticNode&)node
                                       owner:(GUIFormsView*)owner
                                      parent:(id)parent {
    const bool announce = gui_forms::semantic_announcement_due(&_node, node);
    const bool text = publishes_text_ranges(node) && publishes_text_ranges(_node);
    const bool value_changed = text && node.value != _node.value;
    const bool selection_changed = text && node.text_selection != _node.text_selection;
    MacAccessibilityNodeChange change{};
    change.value = !publishes_text_ranges(node) && semantic_value_differs(_node, node);
    change.selected = semantic_state_differs(_node, node, SemanticState::selected);
    change.expanded = semantic_state_differs(_node, node, SemanticState::expanded);
    _owner = owner;
    _node = node;
    self.accessibilityParent = parent;
    if (announce) {
        announce_live_region(owner, node);
    }
    if (value_changed) {
        [owner postAccessibilityNotification:NSAccessibilityValueChangedNotification element:self];
    }
    if (selection_changed) {
        [owner postAccessibilityNotification:NSAccessibilitySelectedTextChangedNotification element:self];
    }
    return change;
}

- (NSAccessibilityNotificationName)childSelectionChangedNotification {
    switch (_node.role) {
    case SemanticRole::list:
    case SemanticRole::tree:
    case SemanticRole::table:
    case SemanticRole::tree_grid:
        return NSAccessibilitySelectedRowsChangedNotification;
    case SemanticRole::generic:
    case SemanticRole::group:
    case SemanticRole::static_text:
    case SemanticRole::button:
    case SemanticRole::check_box:
    case SemanticRole::radio_button:
    case SemanticRole::link:
    case SemanticRole::text_box:
    case SemanticRole::list_item:
    case SemanticRole::check_list_item:
    case SemanticRole::combo_box:
    case SemanticRole::slider:
    case SemanticRole::scroll_bar:
    case SemanticRole::progress_bar:
    case SemanticRole::image:
    case SemanticRole::tab_group:
    case SemanticRole::tab:
    case SemanticRole::split_pane:
    case SemanticRole::numeric_field:
    case SemanticRole::tool_tip:
    case SemanticRole::date_picker:
    case SemanticRole::calendar:
    case SemanticRole::date_cell:
    case SemanticRole::property_grid:
    case SemanticRole::property_group:
    case SemanticRole::property_row:
    case SemanticRole::menu_bar:
    case SemanticRole::menu_bar_item:
    case SemanticRole::menu:
    case SemanticRole::menu_item:
    case SemanticRole::separator:
    case SemanticRole::toolbar:
    case SemanticRole::radio_group:
    case SemanticRole::split_button:
    case SemanticRole::menu_button:
    case SemanticRole::pane:
    case SemanticRole::tab_panel:
    case SemanticRole::tree_item:
    case SemanticRole::row:
    case SemanticRole::cell:
    case SemanticRole::column_header:
    case SemanticRole::row_header:
    case SemanticRole::dialog:
    case SemanticRole::status_bar:
    case SemanticRole::live_region:
    case SemanticRole::meter:
    case SemanticRole::toggle_switch:
    case SemanticRole::search_box:
    case SemanticRole::figure:
    case SemanticRole::document:
    case SemanticRole::heading:
    case SemanticRole::count:
        return NSAccessibilitySelectedChildrenChangedNotification;
    // An out-of-range role selects children, as the other containers do.
    default:
        return NSAccessibilitySelectedChildrenChangedNotification;
    }
}

- (NSAccessibilityNotificationName)expansionChangedNotification {
    const bool expanded = gui_forms::has_semantic_state(_node.states, SemanticState::expanded);
    switch (_node.role) {
    case SemanticRole::tree_item:
    case SemanticRole::row:
        return expanded ? NSAccessibilityRowExpandedNotification : NSAccessibilityRowCollapsedNotification;
    case SemanticRole::generic:
    case SemanticRole::group:
    case SemanticRole::static_text:
    case SemanticRole::button:
    case SemanticRole::check_box:
    case SemanticRole::radio_button:
    case SemanticRole::link:
    case SemanticRole::text_box:
    case SemanticRole::list:
    case SemanticRole::list_item:
    case SemanticRole::check_list_item:
    case SemanticRole::combo_box:
    case SemanticRole::slider:
    case SemanticRole::scroll_bar:
    case SemanticRole::progress_bar:
    case SemanticRole::image:
    case SemanticRole::tab_group:
    case SemanticRole::tab:
    case SemanticRole::split_pane:
    case SemanticRole::numeric_field:
    case SemanticRole::tool_tip:
    case SemanticRole::date_picker:
    case SemanticRole::calendar:
    case SemanticRole::date_cell:
    case SemanticRole::property_grid:
    case SemanticRole::property_group:
    case SemanticRole::property_row:
    case SemanticRole::menu_bar:
    case SemanticRole::menu_bar_item:
    case SemanticRole::menu:
    case SemanticRole::menu_item:
    case SemanticRole::separator:
    case SemanticRole::toolbar:
    case SemanticRole::radio_group:
    case SemanticRole::split_button:
    case SemanticRole::menu_button:
    case SemanticRole::pane:
    case SemanticRole::tab_panel:
    case SemanticRole::tree:
    case SemanticRole::table:
    case SemanticRole::cell:
    case SemanticRole::column_header:
    case SemanticRole::row_header:
    case SemanticRole::tree_grid:
    case SemanticRole::dialog:
    case SemanticRole::status_bar:
    case SemanticRole::live_region:
    case SemanticRole::meter:
    case SemanticRole::toggle_switch:
    case SemanticRole::search_box:
    case SemanticRole::figure:
    case SemanticRole::document:
    case SemanticRole::heading:
    case SemanticRole::count:
        return NSAccessibilityValueChangedNotification;
    // An out-of-range role announces a value change, as the roles without rows do.
    default:
        return NSAccessibilityValueChangedNotification;
    }
}

- (BOOL)holdsSemanticFocus {
    return gui_forms::has_semantic_state(_node.states, SemanticState::focused) ? YES : NO;
}

- (void)setSemanticChildren:(NSArray*)children {
    _semanticChildren = [children copy];
}

- (BOOL)performNodeAction:(SemanticAction)action value:(NSString*)value {
    if (_owner == nil) {
        return NO;
    }
    return [_owner performSemanticAction:action
                                 control:_control
                            virtualChild:_virtualChild
                                stableId:_node.stable_id
                                   value:value];
}

- (BOOL)isAccessibilityElement { return YES; }
// A text box whose text runs over several lines is AppKit's text area.
- (NSString*)accessibilityRole {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityRole", &run_accessibility_element_accessibility_role, self);
}

- (NSString*)answerAccessibilityRole {
    if (_node.role == SemanticRole::text_box && _node.multiline) {
        return NSAccessibilityTextAreaRole;
    }
    // A property row holding its editor is a group, as AppKit has no row
    // outside a table; a read-only row is the static text it shows.
    if (_node.role == SemanticRole::property_row && [_semanticChildren count] != 0U) {
        return NSAccessibilityGroupRole;
    }
    return native_accessibility_role(_node.role);
}
- (NSString*)accessibilityLabel {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityLabel", &run_accessibility_element_accessibility_label, self);
}

- (NSString*)answerAccessibilityLabel { return native_string(_node.name); }
- (NSString*)accessibilityHelp {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityHelp", &run_accessibility_element_accessibility_help, self);
}

// The validation message of an invalid field, else the description (M9).
// The help with the facts AppKit has no attribute for (extended_help_text).
- (NSString*)answerAccessibilityHelp { return native_string(extended_help_text(_node)); }
- (NSString*)accessibilityIdentifier {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityIdentifier",
        &run_accessibility_element_accessibility_identifier, self);
}

- (NSString*)answerAccessibilityIdentifier { return native_string(_node.stable_id); }
- (NSArray*)accessibilityChildren {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityChildren", &run_accessibility_element_accessibility_children, self);
}

- (NSArray*)answerAccessibilityChildren { return _semanticChildren; }
- (NSRect)accessibilityFrame {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityFrame", &run_accessibility_element_accessibility_frame, self);
}

- (NSRect)answerAccessibilityFrame {
    return _owner == nil ? NSZeroRect
                         : [_owner accessibilityFrameForSemanticBounds:_node.bounds];
}
- (BOOL)isAccessibilityEnabled {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilityEnabled",
        &run_accessibility_element_is_accessibility_enabled, self);
}

- (BOOL)answerIsAccessibilityEnabled {
    return gui_forms::has_semantic_state(_node.states, SemanticState::enabled);
}
- (BOOL)isAccessibilityFocused {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilityFocused",
        &run_accessibility_element_is_accessibility_focused, self);
}

- (BOOL)answerIsAccessibilityFocused {
    return gui_forms::has_semantic_state(_node.states, SemanticState::focused);
}
- (BOOL)isAccessibilitySelected {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilitySelected",
        &run_accessibility_element_is_accessibility_selected, self);
}

- (BOOL)answerIsAccessibilitySelected {
    return gui_forms::has_semantic_state(_node.states, SemanticState::selected);
}
- (BOOL)isAccessibilityExpanded {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilityExpanded",
        &run_accessibility_element_is_accessibility_expanded, self);
}

- (BOOL)answerIsAccessibilityExpanded {
    return gui_forms::has_semantic_state(_node.states, SemanticState::expanded);
}
// AppKit's index attribute carries the zero-based position in a set; it has
// no set-size or has-popup attribute (a menu button's role says it opens a
// menu).
- (NSInteger)accessibilityIndex {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityIndex", &run_accessibility_element_accessibility_index, self);
}

- (NSInteger)answerAccessibilityIndex {
    if (_node.position_in_set.absent() || *_node.position_in_set.value() == 0) {
        return 0;
    }
    return static_cast<NSInteger>(*_node.position_in_set.value() - 1);
}
- (BOOL)isAccessibilityProtectedContent {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilityProtectedContent",
        &run_accessibility_element_is_accessibility_protected_content, self);
}

- (BOOL)answerIsAccessibilityProtectedContent {
    return gui_forms::has_semantic_state(
        _node.states, SemanticState::protected_content);
}
// AppKit declares no constant for the tab-panel subrole; WebKit publishes
// ARIA tab panels with this one. A tab is a radio button with AppKit's
// tab-button subrole, as NSTabView's tabs are.
// A tree item is an outline row; a dialog, a status bar and a live region
// carry WebKit's subroles for them. A switch and a search box carry
// AppKit's own.
- (NSString*)accessibilitySubrole {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilitySubrole", &run_accessibility_element_accessibility_subrole, self);
}

- (NSString*)answerAccessibilitySubrole {
    // A landmark's subrole as WebKit publishes it (gui-study item 8); the
    // form landmark's name follows WebKit's ARIA mapping.
    switch (_node.landmark) {
    case gui_forms::SemanticLandmark::main: return @"AXLandmarkMain";
    case gui_forms::SemanticLandmark::navigation: return @"AXLandmarkNavigation";
    case gui_forms::SemanticLandmark::search: return @"AXLandmarkSearch";
    case gui_forms::SemanticLandmark::form: return @"AXLandmarkForm";
    case gui_forms::SemanticLandmark::region: return @"AXLandmarkRegion";
    case gui_forms::SemanticLandmark::none: break;
    default: break; // Not a SemanticLandmark value: no landmark subrole.
    }
    if (_node.role == SemanticRole::toggle_switch) {
        return NSAccessibilitySwitchSubrole;
    }
    if (_node.role == SemanticRole::search_box) {
        return NSAccessibilitySearchFieldSubrole;
    }
    if (_node.role == SemanticRole::tab_panel) {
        return @"AXTabPanel";
    }
    if (_node.role == SemanticRole::tab) {
        return NSAccessibilityTabButtonSubrole;
    }
    if (_node.role == SemanticRole::tree_item) {
        return NSAccessibilityOutlineRowSubrole;
    }
    if (_node.role == SemanticRole::dialog) {
        return @"AXApplicationDialog";
    }
    if (_node.role == SemanticRole::status_bar) {
        return @"AXApplicationStatus";
    }
    if (_node.role == SemanticRole::live_region) {
        return @"AXApplicationLog";
    }
    return [super accessibilitySubrole];
}
// A tree item's depth, counting from zero as AppKit does.
- (NSInteger)accessibilityDisclosureLevel {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityDisclosureLevel",
        &run_accessibility_element_accessibility_disclosure_level, self);
}

- (NSInteger)answerAccessibilityDisclosureLevel {
    if (_node.level.absent() || *_node.level.value() == 0) {
        return 0;
    }
    return static_cast<NSInteger>(*_node.level.value() - 1);
}
// A row's, cell's or header's place in its table, counting from zero, and a
// table's size. A node without an index does not publish the attribute
// (isAccessibilitySelectorAllowed:): AppKit would otherwise send the
// no-range value, {NSNotFound, 0}, which reaches a client as a location of
// LONG_MAX rather than kCFNotFound.
- (NSRange)accessibilityRowIndexRange {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityRowIndexRange",
        &run_accessibility_element_accessibility_row_index_range, self);
}

- (NSRange)answerAccessibilityRowIndexRange {
    if (_node.row_index.absent() || *_node.row_index.value() == 0) {
        return NSMakeRange(NSNotFound, 0);
    }
    return NSMakeRange(static_cast<NSUInteger>(*_node.row_index.value() - 1), 1);
}
- (NSRange)accessibilityColumnIndexRange {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityColumnIndexRange",
        &run_accessibility_element_accessibility_column_index_range, self);
}

- (NSRange)answerAccessibilityColumnIndexRange {
    if (_node.column_index.absent() || *_node.column_index.value() == 0) {
        return NSMakeRange(NSNotFound, 0);
    }
    return NSMakeRange(static_cast<NSUInteger>(*_node.column_index.value() - 1), 1);
}
- (NSInteger)accessibilityRowCount {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityRowCount", &run_accessibility_element_accessibility_row_count, self);
}

- (NSInteger)answerAccessibilityRowCount {
    return _node.row_count.present() ? static_cast<NSInteger>(*_node.row_count.value()) : 0;
}
- (NSInteger)accessibilityColumnCount {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityColumnCount",
        &run_accessibility_element_accessibility_column_count, self);
}

- (NSInteger)answerAccessibilityColumnCount {
    return _node.column_count.present() ? static_cast<NSInteger>(*_node.column_count.value()) : 0;
}
// A dialog that blocks the rest of its window.
- (BOOL)isAccessibilityModal {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilityModal", &run_accessibility_element_is_accessibility_modal, self);
}

- (BOOL)answerIsAccessibilityModal {
    return _node.modal ? YES : NO;
}
// A tab list's orientation.
- (NSAccessibilityOrientation)accessibilityOrientation {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityOrientation",
        &run_accessibility_element_accessibility_orientation, self);
}

- (NSAccessibilityOrientation)answerAccessibilityOrientation {
    if (_node.orientation.absent()) {
        return NSAccessibilityOrientationUnknown;
    }
    if (*_node.orientation.value() == SemanticOrientation::horizontal) {
        return NSAccessibilityOrientationHorizontal;
    }
    return NSAccessibilityOrientationVertical;
}
// The tab-to-panel relation as AppKit's linked elements: the panel's element
// when the window publishes the panel.
- (NSArray*)accessibilityLinkedUIElements {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityLinkedUIElements",
        &run_accessibility_element_accessibility_linked_u_i_elements, self);
}

// A tab's panel, then the nodes this one controls (gui-study item 7).
- (NSArray*)answerAccessibilityLinkedUIElements {
    if (_owner == nil || (_node.controlled_panel.empty() && _node.controlled_nodes.empty())) {
        return nil;
    }
    NSMutableArray* const linked = [NSMutableArray array];
    if (!_node.controlled_panel.empty()) {
        id panel = [_owner semanticAccessibilityElementForStableId:native_string(_node.controlled_panel)];
        if (panel != nil) {
            [linked addObject:panel];
        }
    }
    for (const std::string& identity : _node.controlled_nodes) {
        if (identity == _node.controlled_panel) {
            continue;
        }
        id controlled = [_owner semanticAccessibilityElementForStableId:native_string(identity)];
        if (controlled != nil) {
            [linked addObject:controlled];
        }
    }
    return linked.count == 0U ? nil : [linked copy];
}
// The node that labels this one (SemanticNode::labelled_by): AppKit's
// title element, which VoiceOver reads as the field's label.
- (id)accessibilityTitleUIElement {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityTitleUIElement",
        &run_accessibility_element_accessibility_title_u_i_element, self);
}

- (id)answerAccessibilityTitleUIElement {
    if (_owner == nil || _node.labelled_by.empty()) {
        return nil;
    }
    id label = [_owner semanticAccessibilityElementForStableId:native_string(_node.labelled_by)];
    return label;
}

// A text field's placeholder (SemanticNode::placeholder).
- (NSString*)accessibilityPlaceholderValue {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityPlaceholderValue",
        &run_accessibility_element_accessibility_placeholder_value, self);
}

- (NSString*)answerAccessibilityPlaceholderValue {
    if (_node.placeholder.empty()) {
        return nil;
    }
    return native_string(_node.placeholder);
}

// A table's or grid's column headers: the column_header cells of its rows,
// in order (a header row holds them; a table without one has none).
- (NSArray*)accessibilityColumnHeaderUIElements {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityColumnHeaderUIElements",
        &run_accessibility_element_accessibility_column_header_u_i_elements, self);
}

- (NSArray*)answerAccessibilityColumnHeaderUIElements {
    const SemanticRole acting = gui_forms::semantic_role_fallback(_node.role);
    if (acting != SemanticRole::table && acting != SemanticRole::tree_grid) {
        return nil;
    }
    NSMutableArray* headers = [[NSMutableArray alloc] init];
    for (GUIFormsAccessibilityElement* child in _semanticChildren) {
        if ([child semanticRole] == SemanticRole::column_header) {
            [headers addObject:child];
            continue;
        }
        if ([child semanticRole] != SemanticRole::row) {
            continue;
        }
        for (GUIFormsAccessibilityElement* cell in [child semanticChildren]) {
            if ([cell semanticRole] == SemanticRole::column_header) {
                [headers addObject:cell];
            }
        }
    }
    if (headers.count == 0U) {
        return nil;
    }
    return [headers copy];
}

- (SemanticRole)semanticRole {
    return _node.role;
}

- (NSArray*)semanticChildren {
    return _semanticChildren;
}

// The attributes NSAccessibility's protocol has no method for, asked
// through the informal protocol: AXInvalid (SemanticState::invalid, the
// string "true" or "false" as WebKit publishes it) and AXElementBusy
// (SemanticState::busy). Deprecated since macOS 10.10, as the informal
// protocol below.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
- (NSArray*)accessibilityAttributeNames {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityAttributeNames",
        &run_accessibility_element_accessibility_attribute_names, self);
}

- (NSArray*)answerAccessibilityAttributeNames {
    NSArray* const names = [super accessibilityAttributeNames];
    // AXRequired and AXLanguage as WebKit publishes them (gui-study items 4
    // and 5).
    NSArray* const own = @[ @"AXInvalid", @"AXElementBusy", @"AXRequired", @"AXLanguage" ];
    if (names == nil) {
        return own;
    }
    return [names arrayByAddingObjectsFromArray:own];
}

- (id)accessibilityAttributeValue:(NSAccessibilityAttributeName)attribute {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityAttributeValue:",
        &run_accessibility_element_accessibility_attribute_value, self, attribute);
}

- (id)answerAccessibilityAttributeValue:(NSAccessibilityAttributeName)attribute {
    if ([attribute isEqualToString:@"AXInvalid"]) {
        const bool invalid = gui_forms::has_semantic_state(_node.states, SemanticState::invalid);
        return invalid ? @"true" : @"false";
    }
    if ([attribute isEqualToString:@"AXElementBusy"]) {
        return @(gui_forms::has_semantic_state(_node.states, SemanticState::busy));
    }
    if ([attribute isEqualToString:@"AXRequired"]) {
        return @(gui_forms::has_semantic_state(_node.states, SemanticState::required));
    }
    if ([attribute isEqualToString:@"AXLanguage"]) {
        return _node.language.empty() ? nil : native_string(_node.language);
    }
    return [super accessibilityAttributeValue:attribute];
}

// The page scroll actions of a node that scrolls (gui-study item 13),
// asked through the informal protocol as VoiceOver asks a scroll area.
- (NSArray*)accessibilityActionNames {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityActionNames",
        &run_accessibility_element_accessibility_action_names, self);
}

- (NSArray*)answerAccessibilityActionNames {
    NSArray* const names = allowed_standard_actions(self);
    const gui_forms::SemanticScroll* const scroll = _node.scroll.value();
    if (scroll == nullptr || !semantic_has_action(_node, SemanticAction::scroll)) {
        return names;
    }
    NSMutableArray* const all = [names mutableCopy];
    if ((*scroll).vertical.scrolls) {
        [all addObject:scroll_up_by_page];
        [all addObject:scroll_down_by_page];
    }
    if ((*scroll).horizontal.scrolls) {
        [all addObject:scroll_left_by_page];
        [all addObject:scroll_right_by_page];
    }
    return [all copy];
}

- (void)accessibilityPerformAction:(NSAccessibilityActionName)action {
    gui_forms::detail::call_failing_fast("macos.accessibility_element.accessibilityPerformAction:",
                                         &run_accessibility_element_accessibility_perform_action, self, action);
}

- (void)answerAccessibilityPerformAction:(NSAccessibilityActionName)action {
    gui_forms::SemanticScrollRequest request{};
    if ([action isEqualToString:scroll_up_by_page]) {
        request.vertical = gui_forms::SemanticScrollAmount::large_decrement;
    } else if ([action isEqualToString:scroll_down_by_page]) {
        request.vertical = gui_forms::SemanticScrollAmount::large_increment;
    } else if ([action isEqualToString:scroll_left_by_page]) {
        request.horizontal = gui_forms::SemanticScrollAmount::large_decrement;
    } else if ([action isEqualToString:scroll_right_by_page]) {
        request.horizontal = gui_forms::SemanticScrollAmount::large_increment;
    } else {
        // A standard action runs its perform method, where the element
        // allows it (allowed_standard_actions); any other name is not the
        // element's and does nothing.
        if (![allowed_standard_actions(self) containsObject:action]) {
            return;
        }
        if ([action isEqualToString:NSAccessibilityPressAction]) {
            static_cast<void>([self accessibilityPerformPress]);
        } else if ([action isEqualToString:NSAccessibilityShowMenuAction]) {
            static_cast<void>([self accessibilityPerformShowMenu]);
        } else if ([action isEqualToString:NSAccessibilityIncrementAction]) {
            static_cast<void>([self accessibilityPerformIncrement]);
        } else if ([action isEqualToString:NSAccessibilityDecrementAction]) {
            static_cast<void>([self accessibilityPerformDecrement]);
        }
        return;
    }
    const std::string text = gui_forms::semantic_scroll_request_text(request);
    static_cast<void>([self performNodeAction:SemanticAction::scroll value:native_string(text)]);
}
#pragma clang diagnostic pop

// The close action has no AppKit action name; it is a custom action named
// "Close".
- (BOOL)performSemanticClose {
    if (_owner == nil || !semantic_has_action(_node, SemanticAction::close)) {
        return NO;
    }
    return [self performNodeAction:SemanticAction::close value:nil];
}
- (NSArray<NSAccessibilityCustomAction*>*)accessibilityCustomActions {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityCustomActions",
        &run_accessibility_element_accessibility_custom_actions, self);
}

// Close, then the node's own custom actions (gui-study item 11), each
// named by its label and run by its ID.
- (NSArray<NSAccessibilityCustomAction*>*)answerAccessibilityCustomActions {
    const bool closes = semantic_has_action(_node, SemanticAction::close);
    const bool customs = !_node.custom_actions.empty() && semantic_has_action(_node, SemanticAction::custom);
    if (!closes && !customs) {
        return nil;
    }
    NSMutableArray<NSAccessibilityCustomAction*>* const actions = [NSMutableArray array];
    if (closes) {
        [actions addObject:[[NSAccessibilityCustomAction alloc] initWithName:@"Close"
                                                                      target:self
                                                                    selector:@selector(performSemanticClose)]];
    }
    if (customs) {
        for (const gui_forms::SemanticCustomAction& custom : _node.custom_actions) {
            GUIFormsSemanticCustomActionTarget* const target =
                [[GUIFormsSemanticCustomActionTarget alloc] initWithElement:self
                                                                 identifier:native_string(custom.id)];
            [actions addObject:[[NSAccessibilityCustomAction alloc] initWithName:native_string(custom.label)
                                                                          target:target
                                                                        selector:@selector(performCustomAction)]];
        }
    }
    return [actions copy];
}

- (BOOL)performSemanticCustomAction:(NSString*)identifier {
    if (_owner == nil || identifier == nil || !semantic_has_action(_node, SemanticAction::custom)) {
        return NO;
    }
    return [self performNodeAction:SemanticAction::custom value:identifier];
}
- (id)accessibilityValue {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityValue", &run_accessibility_element_accessibility_value, self);
}

- (id)answerAccessibilityValue {
    const SemanticRole acting = gui_forms::semantic_role_fallback(_node.role);
    if (acting == SemanticRole::check_box ||
        acting == SemanticRole::check_list_item ||
        acting == SemanticRole::radio_button) {
        if (gui_forms::has_semantic_state(_node.states, SemanticState::mixed)) {
            return @2;
        }
        return @(gui_forms::has_semantic_state(_node.states, SemanticState::checked));
    }
    // A tab publishes AppKit's radio-button value: 1 when it is the
    // selected tab.
    if (_node.role == SemanticRole::tab) {
        return @(gui_forms::has_semantic_state(_node.states, SemanticState::selected));
    }
    if (_node.numeric_value.present()) {
        return @(*_node.numeric_value.value());
    }
    // A heading's value is its level, as WebKit publishes it.
    if (_node.role == SemanticRole::heading && _node.level.present()) {
        return @(*_node.level.value());
    }
    return native_string(_node.value);
}
- (id)accessibilityMinValue {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityMinValue", &run_accessibility_element_accessibility_min_value, self);
}

- (id)answerAccessibilityMinValue {
    return _node.minimum_value.present() ? @(*_node.minimum_value.value()) : nil;
}
- (id)accessibilityMaxValue {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityMaxValue", &run_accessibility_element_accessibility_max_value, self);
}

- (id)answerAccessibilityMaxValue {
    return _node.maximum_value.present() ? @(*_node.maximum_value.value()) : nil;
}
- (BOOL)accessibilityPerformPress {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityPerformPress",
        &run_accessibility_element_accessibility_perform_press, self);
}

- (BOOL)answerAccessibilityPerformPress {
    if (_owner == nil) {
        return NO;
    }
    SemanticAction action = SemanticAction::press;
    if (!semantic_has_action(_node, action)) {
        if (semantic_has_action(_node, SemanticAction::select)) {
            action = SemanticAction::select;
        } else if (semantic_has_action(_node, SemanticAction::collapse)) {
            action = SemanticAction::collapse;
        } else if (semantic_has_action(_node, SemanticAction::expand)) {
            action = SemanticAction::expand;
        } else {
            return NO;
        }
    }
    return [self performNodeAction:action value:nil];
}
- (void)setAccessibilitySelected:(BOOL)selected {
    gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.setAccessibilitySelected:",
        &run_accessibility_element_set_accessibility_selected, self, selected);
}

- (void)answerSetAccessibilitySelected:(BOOL)selected {
    if (selected && _owner != nil &&
        semantic_has_action(_node, SemanticAction::select)) {
        static_cast<void>([self performNodeAction:SemanticAction::select value:nil]);
    }
}
- (BOOL)accessibilityPerformShowMenu {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityPerformShowMenu",
        &run_accessibility_element_accessibility_perform_show_menu, self);
}

- (BOOL)answerAccessibilityPerformShowMenu {
    if (_owner == nil) {
        return NO;
    }
    if (semantic_has_action(_node, SemanticAction::show_menu)) {
        return [self performNodeAction:SemanticAction::show_menu value:nil];
    }
    if (semantic_has_action(_node, SemanticAction::expand)) {
        return [self performNodeAction:SemanticAction::expand value:nil];
    }
    // No menu of the element's own: the show-menu action is macOS's
    // keyboard context request for the element's control, which takes
    // focus first so that the request reaches it.
    if (!semantic_has_action(_node, SemanticAction::focus)) {
        return NO;
    }
    if (![self performNodeAction:SemanticAction::focus value:nil]) {
        return NO;
    }
    return [_owner dispatchKeyboardContextRequest];
}
- (BOOL)accessibilityPerformIncrement {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityPerformIncrement",
        &run_accessibility_element_accessibility_perform_increment, self);
}

- (BOOL)answerAccessibilityPerformIncrement {
    if (_owner == nil || !semantic_has_action(_node, SemanticAction::increment)) {
        return NO;
    }
    return [self performNodeAction:SemanticAction::increment value:nil];
}
- (BOOL)accessibilityPerformDecrement {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityPerformDecrement",
        &run_accessibility_element_accessibility_perform_decrement, self);
}

- (BOOL)answerAccessibilityPerformDecrement {
    if (_owner == nil || !semantic_has_action(_node, SemanticAction::decrement)) {
        return NO;
    }
    return [self performNodeAction:SemanticAction::decrement value:nil];
}
- (void)setAccessibilityFocused:(BOOL)focused {
    gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.setAccessibilityFocused:",
        &run_accessibility_element_set_accessibility_focused, self, focused);
}

- (void)answerSetAccessibilityFocused:(BOOL)focused {
    if (focused && _owner != nil &&
        semantic_has_action(_node, SemanticAction::focus)) {
        static_cast<void>([self performNodeAction:SemanticAction::focus value:nil]);
    }
}
- (void)setAccessibilityValue:(id)value {
    gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.setAccessibilityValue:",
        &run_accessibility_element_set_accessibility_value, self, value);
}

- (void)answerSetAccessibilityValue:(id)value {
    if (_owner == nil || !semantic_has_action(_node, SemanticAction::set_value)) {
        return;
    }
    // The value comes from another process's accessibility client: only a
    // string, a number or an attributed string is taken. Anything else,
    // nil included, sets nothing (A-gf-host-01-F12): sending stringValue to
    // a class without it would raise inside the fail-fast gate.
    NSString* text = nil;
    if ([value isKindOfClass:[NSString class]]) {
        text = (NSString*)value;
    } else if ([value isKindOfClass:[NSNumber class]]) {
        text = [(NSNumber*)value stringValue];
    } else if ([value isKindOfClass:[NSAttributedString class]]) {
        text = [(NSAttributedString*)value string];
    }
    if (text == nil) {
        return;
    }
    static_cast<void>([self performNodeAction:SemanticAction::set_value value:text]);
}

// Brings this element's node up to date and makes _textLayout its current
// layout: the one kept, while the tree key reads the same, else read again.
// Returns NO when the node publishes no text ranges, its control has left
// the window or the window has gone.
- (BOOL)readSemanticText {
    if (_owner == nil || !publishes_text_ranges(_node)) {
        return NO;
    }
    try {
        // The view republishes its tree when the semantic generation has
        // moved, which updates this element's node in place.
        static_cast<void>([_owner accessibilityChildren]);
        if (!publishes_text_ranges(_node)) {
            return NO;
        }
        MacAccessibilityTreeKey key;
        if (![_owner readAccessibilityTreeKey:key]) {
            return NO;
        }
        if (_textLayoutCurrent && key == _textLayoutKey) {
            return YES;
        }
        _textLayoutCurrent = NO;
        if (![_owner readSemanticTextLayout:_control layout:_textLayout]) {
            return NO;
        }
        // The key after the read, in case the query itself settled a layout.
        if (![_owner readAccessibilityTreeKey:_textLayoutKey]) {
            return NO;
        }
        _textLayoutCurrent = YES;
        return YES;
    } catch (...) {
        return NO;
    }
}
// The selection's ends in bytes, low first, within the value.
- (void)selectionBytesLow:(std::size_t&)low high:(std::size_t&)high {
    const SemanticTextSelection selection = *_node.text_selection.value();
    const std::size_t size = _node.value.size();
    low = std::min(std::min(selection.anchor.value(), selection.caret.value()), size);
    high = std::min(std::max(selection.anchor.value(), selection.caret.value()), size);
}
- (NSInteger)accessibilityNumberOfCharacters {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityNumberOfCharacters",
        &run_accessibility_element_accessibility_number_of_characters, self);
}

- (NSInteger)answerAccessibilityNumberOfCharacters {
    if (![self readSemanticText]) {
        return 0;
    }
    const std::size_t units = utf16_units_before(_node.value, _node.value.size());
    return static_cast<NSInteger>(units);
}
- (NSRange)accessibilitySelectedTextRange {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilitySelectedTextRange",
        &run_accessibility_element_accessibility_selected_text_range, self);
}

- (NSRange)answerAccessibilitySelectedTextRange {
    if (![self readSemanticText]) {
        return NSMakeRange(0, 0);
    }
    std::size_t low = 0U;
    std::size_t high = 0U;
    [self selectionBytesLow:low high:high];
    return utf16_range(_node.value, low, high);
}
// The selection becomes the range, anchored at its start with the caret at
// its end.
- (void)setAccessibilitySelectedTextRange:(NSRange)range {
    gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.setAccessibilitySelectedTextRange:",
        &run_accessibility_element_set_accessibility_selected_text_range, self, range);
}

- (void)answerSetAccessibilitySelectedTextRange:(NSRange)range {
    if (![self readSemanticText]) {
        return;
    }
    std::size_t start = 0U;
    std::size_t end = 0U;
    if (!utf8_range(_node.value, range, start, end)) {
        return;
    }
    const SemanticTextSelection selection{.anchor = gui_forms::Utf8Offset(start),
                                          .caret = gui_forms::Utf8Offset(end)};
    static_cast<void>([_owner selectSemanticText:_control selection:selection]);
}
- (NSString*)accessibilitySelectedText {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilitySelectedText",
        &run_accessibility_element_accessibility_selected_text, self);
}

- (NSString*)answerAccessibilitySelectedText {
    if (![self readSemanticText]) {
        return nil;
    }
    std::size_t low = 0U;
    std::size_t high = 0U;
    [self selectionBytesLow:low high:high];
    const std::string_view selected = std::string_view(_node.value).substr(low, high - low);
    return native_string(selected);
}
// From the first grapheme whose box meets the node's bounds to the last.
- (NSRange)accessibilityVisibleCharacterRange {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityVisibleCharacterRange",
        &run_accessibility_element_accessibility_visible_character_range, self);
}

- (NSRange)answerAccessibilityVisibleCharacterRange {
    if (![self readSemanticText]) {
        return NSMakeRange(0, 0);
    }
    std::optional<std::size_t> first;
    std::size_t last = 0U;
    for (const SemanticTextGrapheme& grapheme : _textLayout.graphemes) {
        const GFRect shown = GFRect::intersection(grapheme.bounds, _node.bounds);
        if (shown.empty()) {
            continue;
        }
        if (!first) {
            first = grapheme.range.start.value();
        }
        last = grapheme.range.end.value();
    }
    if (!first) {
        return NSMakeRange(0, 0);
    }
    return utf16_range(_node.value, *first, last);
}
- (NSInteger)accessibilityInsertionPointLineNumber {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityInsertionPointLineNumber",
        &run_accessibility_element_accessibility_insertion_point_line_number, self);
}

- (NSInteger)answerAccessibilityInsertionPointLineNumber {
    if (![self readSemanticText]) {
        return 0;
    }
    const std::size_t caret = (*_node.text_selection.value()).caret.value();
    return static_cast<NSInteger>(line_of_offset(_textLayout, caret));
}
- (NSString*)accessibilityStringForRange:(NSRange)range {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityStringForRange:",
        &run_accessibility_element_accessibility_string_for_range, self, range);
}

- (NSString*)answerAccessibilityStringForRange:(NSRange)range {
    if (![self readSemanticText]) {
        return nil;
    }
    std::size_t start = 0U;
    std::size_t end = 0U;
    if (!utf8_range(_node.value, range, start, end)) {
        return nil;
    }
    const std::string_view text = std::string_view(_node.value).substr(start, end - start);
    return native_string(text);
}
// The text has one style run, so the attributed string carries no
// attributes.
- (NSAttributedString*)accessibilityAttributedStringForRange:(NSRange)range {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityAttributedStringForRange:",
        &run_accessibility_element_accessibility_attributed_string_for_range, self, range);
}

- (NSAttributedString*)answerAccessibilityAttributedStringForRange:(NSRange)range {
    NSString* const text = [self accessibilityStringForRange:range];
    if (text == nil) {
        return nil;
    }
    return [[NSAttributedString alloc] initWithString:text];
}
- (NSInteger)accessibilityLineForIndex:(NSInteger)index {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityLineForIndex:",
        &run_accessibility_element_accessibility_line_for_index, self, index);
}

- (NSInteger)answerAccessibilityLineForIndex:(NSInteger)index {
    if (![self readSemanticText] || index < 0) {
        return 0;
    }
    const std::size_t offset =
        utf8_offset_at_units(_node.value, static_cast<std::size_t>(index), SurrogateRounding::down);
    return static_cast<NSInteger>(line_of_offset(_textLayout, offset));
}
// A line runs to the next line's start, so it holds its break.
- (NSRange)accessibilityRangeForLine:(NSInteger)line {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityRangeForLine:",
        &run_accessibility_element_accessibility_range_for_line, self, line);
}

- (NSRange)answerAccessibilityRangeForLine:(NSInteger)line {
    if (![self readSemanticText] || line < 0) {
        return NSMakeRange(NSNotFound, 0);
    }
    const std::size_t index = static_cast<std::size_t>(line);
    const std::vector<SemanticTextLine>& lines = _textLayout.lines;
    if (index >= lines.size()) {
        return NSMakeRange(NSNotFound, 0);
    }
    const std::size_t start = lines[index].range.start.value();
    const std::size_t end = index + 1U < lines.size() ? lines[index + 1U].range.start.value() : _node.value.size();
    return utf16_range(_node.value, start, end);
}
// The union of the range's grapheme boxes (the caret's box for an empty
// range), cut to the node's bounds, in screen coordinates.
- (NSRect)accessibilityFrameForRange:(NSRange)range {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityFrameForRange:",
        &run_accessibility_element_accessibility_frame_for_range, self, range);
}

- (NSRect)answerAccessibilityFrameForRange:(NSRange)range {
    if (![self readSemanticText]) {
        return NSZeroRect;
    }
    std::size_t start = 0U;
    std::size_t end = 0U;
    if (!utf8_range(_node.value, range, start, end)) {
        return NSZeroRect;
    }
    const std::optional<GFRect> box = range_box(_textLayout, start, end);
    if (!box) {
        return NSZeroRect;
    }
    const GFRect shown = GFRect::intersection(*box, _node.bounds);
    if (shown.empty()) {
        return NSZeroRect;
    }
    return [_owner accessibilityFrameForSemanticBounds:shown];
}
// The composed character at a screen point.
- (NSRange)accessibilityRangeForPosition:(NSPoint)point {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityRangeForPosition:",
        &run_accessibility_element_accessibility_range_for_position, self, point);
}

- (NSRange)answerAccessibilityRangeForPosition:(NSPoint)point {
    if (![self readSemanticText]) {
        return NSMakeRange(NSNotFound, 0);
    }
    const NSPoint local = [_owner semanticPointForScreenPoint:point];
    const SemanticTextGrapheme* const hit = grapheme_at_point(_textLayout, local.x, local.y);
    if (hit == nullptr) {
        return NSMakeRange(NSNotFound, 0);
    }
    return utf16_range(_node.value, (*hit).range.start.value(), (*hit).range.end.value());
}
// The composed character holding a UTF-16 index: its grapheme, or the line
// break there, which is one character.
- (NSRange)accessibilityRangeForIndex:(NSInteger)index {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityRangeForIndex:",
        &run_accessibility_element_accessibility_range_for_index, self, index);
}

- (NSRange)answerAccessibilityRangeForIndex:(NSInteger)index {
    if (![self readSemanticText] || index < 0) {
        return NSMakeRange(NSNotFound, 0);
    }
    const std::size_t offset =
        utf8_offset_at_units(_node.value, static_cast<std::size_t>(index), SurrogateRounding::down);
    if (offset >= _node.value.size()) {
        return NSMakeRange(NSNotFound, 0);
    }
    for (const SemanticTextGrapheme& grapheme : _textLayout.graphemes) {
        if (grapheme.range.start.value() <= offset && offset < grapheme.range.end.value()) {
            return utf16_range(_node.value, grapheme.range.start.value(), grapheme.range.end.value());
        }
    }
    const std::size_t next = offset + utf8_sequence_bytes(static_cast<unsigned char>(_node.value[offset]));
    return utf16_range(_node.value, offset, next);
}
- (NSRange)accessibilityStyleRangeForIndex:(NSInteger)index {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityStyleRangeForIndex:",
        &run_accessibility_element_accessibility_style_range_for_index, self, index);
}

- (NSRange)answerAccessibilityStyleRangeForIndex:(NSInteger)index {
    if (![self readSemanticText] || index < 0) {
        return NSMakeRange(NSNotFound, 0);
    }
    return utf16_range(_node.value, 0U, _node.value.size());
}

- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.isAccessibilitySelectorAllowed:",
        &run_accessibility_element_is_accessibility_selector_allowed, self, selector);
}

- (BOOL)answerIsAccessibilitySelectorAllowed:(SEL)selector {
    if (text_range_selector(selector)) {
        return publishes_text_ranges(_node) ? YES : NO;
    }
    if (selector == @selector(setAccessibilityFocused:)) {
        return semantic_has_action(_node, SemanticAction::focus);
    }
    if (selector == @selector(setAccessibilityValue:)) {
        return semantic_has_action(_node, SemanticAction::set_value);
    }
    if (selector == @selector(setAccessibilitySelected:)) {
        return semantic_has_action(_node, SemanticAction::select);
    }
    if (selector == @selector(accessibilityPerformPress)) {
        return semantic_has_action(_node, SemanticAction::press) ||
               semantic_has_action(_node, SemanticAction::select) ||
               semantic_has_action(_node, SemanticAction::expand) ||
               semantic_has_action(_node, SemanticAction::collapse);
    }
    if (selector == @selector(accessibilityPerformShowMenu)) {
        return semantic_has_action(_node, SemanticAction::show_menu) ||
               semantic_has_action(_node, SemanticAction::expand) ||
               semantic_has_action(_node, SemanticAction::focus);
    }
    if (selector == @selector(accessibilityPerformIncrement)) {
        return semantic_has_action(_node, SemanticAction::increment);
    }
    if (selector == @selector(accessibilityPerformDecrement)) {
        return semantic_has_action(_node, SemanticAction::decrement);
    }
    if (selector == @selector(accessibilityRowIndexRange)) {
        return _node.row_index.present() && *_node.row_index.value() != 0 ? YES : NO;
    }
    if (selector == @selector(accessibilityColumnIndexRange)) {
        return _node.column_index.present() && *_node.column_index.value() != 0 ? YES : NO;
    }
    return [super isAccessibilitySelectorAllowed:selector];
}

// The informal NSAccessibility protocol, deprecated since macOS 10.10 but still
// asked by assistive clients that set attributes; the element answers both it
// and the protocol methods.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
- (BOOL)accessibilityIsAttributeSettable:(NSAccessibilityAttributeName)attribute {
    return gui_forms::detail::call_failing_fast(
        "macos.accessibility_element.accessibilityIsAttributeSettable:",
        &run_accessibility_element_accessibility_is_attribute_settable, self, attribute);
}

- (BOOL)answerAccessibilityIsAttributeSettable:(NSAccessibilityAttributeName)attribute {
    if ([attribute isEqualToString:NSAccessibilityFocusedAttribute]) {
        return semantic_has_action(_node, SemanticAction::focus);
    }
    if ([attribute isEqualToString:NSAccessibilityValueAttribute]) {
        return semantic_has_action(_node, SemanticAction::set_value);
    }
    if ([attribute isEqualToString:NSAccessibilitySelectedAttribute]) {
        return semantic_has_action(_node, SemanticAction::select);
    }
    if ([attribute isEqualToString:NSAccessibilitySelectedTextRangeAttribute]) {
        return publishes_text_ranges(_node) ? YES : NO;
    }
    return [super accessibilityIsAttributeSettable:attribute];
}
#pragma clang diagnostic pop

@end

// The key of an element in the view's element table: the publishing
// control's runtime identity, then the virtual child's stable identity
// (empty for a control's own node). Unique within one window's tree; a
// stable identity alone is not, since controls that show one model repeat
// their virtual children's identities.
static NSString* accessibility_element_key(std::uint64_t control, std::string_view virtual_child) {
    std::string key = std::to_string(control);
    key += '/';
    key += virtual_child;
    NSString* result = native_string(key);
    return result;
}

namespace gui_forms::host::macos {

// recursion-bound: maximum_control_tree_depth + maximum_virtual_semantic_depth; stack 240 bytes per level
GUIFormsAccessibilityElement* reconcile_accessibility_element(
    SemanticNode& node,
    GUIFormsView* owner,
    id parent,
    std::uint64_t owner_control,
    NSDictionary<NSString*, GUIFormsAccessibilityElement*>* previous,
    NSMutableDictionary<NSString*, GUIFormsAccessibilityElement*>* next,
    NSMutableDictionary<NSString*, GUIFormsAccessibilityElement*>* by_stable_id,
    MacAccessibilityChanges& changes) {
    std::vector<SemanticNode> child_nodes = std::move(node.children);
    node.children.clear();
    const bool virtual_child = gui_forms::is_virtual_semantic_runtime_id(node.runtime_id);
    const std::uint64_t control = virtual_child ? owner_control : node.runtime_id;
    const std::string child_identity = virtual_child ? node.stable_id : std::string{};
    NSString* key = accessibility_element_key(control, child_identity);
    GUIFormsAccessibilityElement* element = previous[key];
    if (element == nil) {
        element = [[GUIFormsAccessibilityElement alloc] initWithNode:node
                                                               owner:owner
                                                              parent:parent
                                                             control:control
                                                        virtualChild:child_identity];
        // A new live region that announces on appearance (a toast) is
        // spoken as it appears.
        if (gui_forms::semantic_announcement_due(nullptr, node)) {
            announce_live_region(owner, node);
        }
        // A menu that appears posts AXMenuOpened once it is in the tree.
        if (node.role == SemanticRole::menu) {
            [changes.opened_menus addObject:element];
        }
    } else {
        const MacAccessibilityNodeChange change = [element updateWithNode:node owner:owner parent:parent];
        if (change.value) {
            [changes.values addObject:element];
        }
        if (change.expanded) {
            [changes.expansions addObject:element];
        }
        // A selection change is posted on the container, once.
        if (change.selected && [parent isKindOfClass:[GUIFormsAccessibilityElement class]] &&
            ![changes.selection_parents containsObject:parent]) {
            [changes.selection_parents addObject:static_cast<GUIFormsAccessibilityElement*>(parent)];
        }
    }
    // Children are reconciled after their parent, so where a node and its
    // ancestor both report focus, the node (the deeper) is kept.
    if ([element holdsSemanticFocus]) {
        changes.focused = element;
    }
    next[key] = element;
    NSString* stable_identity = native_string(node.stable_id);
    if (by_stable_id[stable_identity] == nil) {
        by_stable_id[stable_identity] = element;
    }
    NSMutableArray* children = [[NSMutableArray alloc]
        initWithCapacity:child_nodes.size()];
    for (SemanticNode& childNode : child_nodes) {
        [children addObject:reconcile_accessibility_element(
            childNode, owner, element, control, previous, next, by_stable_id, changes)];
    }
    [element setSemanticChildren:children];
    return element;
}

} // namespace gui_forms::host::macos
