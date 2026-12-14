// GUIFormsView (Accessibility): the view's own element, which publishes the
// window's semantic tree as its children, and the semantic queries the
// published elements make of it.

#include "macos_view.hpp"
#include "../application/macos_values.hpp"

@implementation GUIFormsView (Accessibility)

// The surface's own element covers the content rectangle: a declared window
// outer band lies outside it (owner, 2026-11-08), as it lies outside every
// hit test.
- (NSRect)answerAccessibilityFrame {
    if (!_model) {
        return [super accessibilityFrame];
    }
    return [self accessibilityFrameForSemanticBounds:(*_model).content_rect()];
}

- (NSString*)answerAccessibilityLabel {
    return @"GUI.Forms retained surface";
}

- (NSArray*)answerAccessibilityChildren {
    if (!_model) {
        return @[];
    }
    // Every client query lands here; build a snapshot only when the key has
    // moved since the cached children were built.
    const MacAccessibilityTreeKey before = read_accessibility_tree_key(*_model);
    if (_semanticAccessibilityChildren != nil && _accessibilityCacheKey == before) {
        return _semanticAccessibilityChildren;
    }
    // Not const: reconciling moves each node's children out of it.
    gui_forms::SemanticSnapshot snapshot = (*_model).semantic_snapshot();
    // The snapshot lays the window out first, which can move the key; the
    // children describe the window as it is after that layout.
    const MacAccessibilityTreeKey after = read_accessibility_tree_key(*_model);
    NSMutableArray* result = [[NSMutableArray alloc]
        initWithCapacity:snapshot.roots.size()];
    bool live_region = false;
    bool text_ranges = false;
    NSMutableDictionary<NSString*, GUIFormsAccessibilityElement*>* next =
        [[NSMutableDictionary alloc] initWithCapacity:snapshot.node_count];
    NSMutableDictionary<NSString*, GUIFormsAccessibilityElement*>* byStableId =
        [[NSMutableDictionary alloc] initWithCapacity:snapshot.node_count];
    MacAccessibilityChanges changes{};
    changes.values = [[NSMutableArray alloc] init];
    changes.selection_parents = [[NSMutableArray alloc] init];
    changes.expansions = [[NSMutableArray alloc] init];
    changes.opened_menus = [[NSMutableArray alloc] init];
    for (SemanticNode& node : snapshot.roots) {
        // Read before reconciling, which empties the node's children.
        if (contains_live_region(node)) {
            live_region = true;
        }
        if (contains_text_ranges(node)) {
            text_ranges = true;
        }
        GUIFormsAccessibilityElement* element = reconcile_accessibility_element(
            node, self, self, 0U, _semanticAccessibilityElements, next, byStableId, changes);
        [result addObject:element];
    }
    _publishesLiveRegion = live_region ? YES : NO;
    _publishesTextRanges = text_ranges ? YES : NO;
    // A menu that left the tree posts AXMenuClosed on its last element (no
    // public constant: the HIServices name), before the tree is replaced.
    NSMutableArray<GUIFormsAccessibilityElement*>* closed_menus = [[NSMutableArray alloc] init];
    for (NSString* key in _semanticAccessibilityElements) {
        GUIFormsAccessibilityElement* const gone = _semanticAccessibilityElements[key];
        if (next[key] == nil && [gone semanticRole] == gui_forms::SemanticRole::menu) {
            [closed_menus addObject:gone];
        }
    }
    _semanticAccessibilityElements = next;
    _semanticAccessibilityElementsByStableId = byStableId;
    NSArray* const children = [result copy];
    _semanticAccessibilityChildren = children != nil ? children : @[];
    _accessibilityCacheKey = after;
    [self postAccessibilityChanges:changes];
    for (GUIFormsAccessibilityElement* menu in closed_menus) {
        [self postAccessibilityNotification:@"AXMenuClosed" element:menu];
    }
    return _semanticAccessibilityChildren;
}

// Posts what a rebuild of the published tree owes, after the rebuilt
// children are in place: value changes, selection changes on their
// containers, expansion changes, then focus, last, so VoiceOver speaks the
// newly focused element with its current value and selection. Focus is
// posted when the focused element differs from the one last posted
// (elements are kept across rebuilds by key, so an unchanged focus is the
// same object); a focus that leaves every node is not posted, the view
// itself then answering accessibilityFocusedUIElement.
- (void)postAccessibilityChanges:(const MacAccessibilityChanges&)changes {
    for (GUIFormsAccessibilityElement* element in changes.values) {
        [self postAccessibilityNotification:NSAccessibilityValueChangedNotification element:element];
    }
    for (GUIFormsAccessibilityElement* parent in changes.selection_parents) {
        [self postAccessibilityNotification:[parent childSelectionChangedNotification] element:parent];
    }
    for (GUIFormsAccessibilityElement* element in changes.expansions) {
        [self postAccessibilityNotification:[element expansionChangedNotification] element:element];
    }
    // AXMenuOpened (the HIServices name; AppKit has no constant).
    for (GUIFormsAccessibilityElement* menu in changes.opened_menus) {
        [self postAccessibilityNotification:@"AXMenuOpened" element:menu];
    }
    GUIFormsAccessibilityElement* const focused = changes.focused;
    const BOOL moved = focused != _accessibilityFocusedElement;
    _accessibilityFocusedElement = focused;
    if (moved == YES && focused != nil) {
        [self postAccessibilityNotification:NSAccessibilityFocusedUIElementChangedNotification element:focused];
    }
}

- (void)postAccessibilityNotification:(NSAccessibilityNotificationName)name element:(id)element {
    if (element == nil || name == nil) {
        return;
    }
    if (_accessibilityNotificationLog != nil) {
        [_accessibilityNotificationLog addObject:@[element, name]];
    }
    NSAccessibilityPostNotification(element, name);
}

- (void)recordAccessibilityNotificationsInto:(NSMutableArray<NSArray*>*)log {
    _accessibilityNotificationLog = log;
}

- (id)answerAccessibilityFocusedUIElement {
    if (!_model) {
        return self;
    }
    // Rebuilds the published tree when its key moved, which posts and
    // records the current focus.
    static_cast<void>([self accessibilityChildren]);
    if (_accessibilityFocusedElement == nil) {
        return self;
    }
    return _accessibilityFocusedElement;
}

- (BOOL)semanticTreePublished {
    return _semanticAccessibilityElements.count > 0U ? YES : NO;
}

// accessibilityChildren may answer nil; these answer an array (STXC F6).
- (NSArray*)answerAccessibilityChildrenInNavigationOrder {
    NSArray* const children = [self accessibilityChildren];
    return children != nil ? children : @[];
}

- (NSArray*)answerAccessibilityVisibleChildren {
    NSArray* const children = [self accessibilityChildren];
    return children != nil ? children : @[];
}

- (NSRect)answerAccessibilityFrameForSemanticBounds:(GFRect)bounds {
    if (self.window == nil) {
        return NSZeroRect;
    }
    const NSRect local = NSMakeRect(bounds.x, bounds.y, bounds.width, bounds.height);
    const NSRect inWindow = [self convertRect:local toView:nil];
    return [self.window convertRectToScreen:inWindow];
}

- (BOOL)readSemanticTextLayout:(std::uint64_t)control layout:(SemanticTextLayout&)layout {
    if (!_model) {
        return NO;
    }
    const gui_forms::RuntimeId identity{control};
    const gui_forms::SemanticTextResult result = (*_model).semantic_text_layout(identity, layout);
    return result == gui_forms::SemanticTextResult::done ? YES : NO;
}

- (BOOL)readAccessibilityTreeKey:(MacAccessibilityTreeKey&)key {
    if (!_model) {
        return NO;
    }
    key = read_accessibility_tree_key(*_model);
    return YES;
}

- (BOOL)selectSemanticText:(std::uint64_t)control selection:(SemanticTextSelection)selection {
    if (!_model) {
        return NO;
    }
    const gui_forms::RuntimeId identity{control};
    const gui_forms::SemanticTextResult result = (*_model).set_semantic_text_selection(identity, selection);
    if (result != gui_forms::SemanticTextResult::done) {
        return NO;
    }
    [self collectDamage];
    return YES;
}

- (NSPoint)semanticPointForScreenPoint:(NSPoint)point {
    if (self.window == nil) {
        return NSZeroPoint;
    }
    const NSRect on_screen = NSMakeRect(point.x, point.y, 0.0, 0.0);
    const NSRect in_window = [self.window convertRectFromScreen:on_screen];
    return [self convertPoint:in_window.origin fromView:nil];
}

// The element of the current semantic tree with this stable identity, or
// nil; read by the tab-to-panel relation.
- (id)semanticAccessibilityElementForStableId:(NSString*)stableId {
    if (stableId == nil || _semanticAccessibilityElementsByStableId == nil) {
        return nil;
    }
    return _semanticAccessibilityElementsByStableId[stableId];
}

- (BOOL)performSemanticAction:(SemanticAction)action
                      control:(std::uint64_t)control
                 virtualChild:(const std::string&)virtualChild
                     stableId:(const std::string&)stableId
                        value:(NSString*)value {
    if (!_model) {
        return NO;
    }
    const std::string actionValue = value == nil ? std::string{} : utf8_string(value);
    if (action == SemanticAction::focus) {
        [self.window makeFirstResponder:self];
    }
    bool handled = false;
    if (control == 0U) {
        handled = (*_model).perform_semantic_action(stableId, action, actionValue);
    } else {
        const gui_forms::RuntimeId identity{control};
        handled = (*_model).perform_semantic_action(identity, virtualChild, action, actionValue);
    }
    if (handled) {
        [self collectDamage];
        [self postAccessibilityNotification:NSAccessibilityValueChangedNotification element:self];
    }
    return handled ? YES : NO;
}

@end

// This unit's link anchor (macos_view.hpp): referenced from
// link_view_categories in macos_view.mm so that the archive member holding
// the Accessibility category is linked wherever GUIFormsView is.
namespace gui_forms::host::macos {
void gui_forms_macos_view_accessibility_anchor() noexcept {}
} // namespace gui_forms::host::macos
