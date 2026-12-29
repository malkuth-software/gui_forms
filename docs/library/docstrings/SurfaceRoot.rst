The root of one retained control tree and the thread that owns it.

A `SurfaceRoot` holds what every root of a control tree has, whatever
presents it: the thread its tree belongs to, the queue of work posted to that
thread, and the instrumentation counters its work reports into, with the
control tree's layout, focus, input, painting, overlays, accelerators,
tooltips and command routing. A `Window` is a surface root presented through
a native host; a `SubSurface` is one whose frames go to a `LiveSurface`
inside another window, through a `SubSurfaceHost`. The root is bound to the
thread that constructs it and never changes thread. What binds a root to a
native window (resizing and scale, the cursor, the presentation declaration
and the live-surface presentation queue) is on `Window`.

Properties
----------
check_access
    Whether the calling thread is the root's thread: the thread that
    constructed it.
invoke_required
    The opposite of `check_access`: whether the caller must post work with
    `begin_invoke` or `invoke` instead of touching the root directly.
metrics_snapshot
    A copy of the root's instrumentation counters: layout passes, flushes,
    mutations, damage, input, focus, disposals, wrong-thread rejections and
    more. `MetricsSnapshot::to_json` serializes it.
dispatcher_snapshot
    Counters of the posted-work queue: posted, invoked, canceled and
    faulted callbacks, pending work and wake-ups.
focus_regions
    The window's ordered list of focus regions (a ribbon, a work pane, side
    panels, a status bar) that F6 and Shift+F6 cycle through, wrapping
    around, when the focused control leaves the key unhandled. Entering a
    region focuses the control that last had focus inside it, or else its
    first Tab stop. `set_focus_regions` throws `std::invalid_argument` for a
    region that is not attached to this window, a repeated region or regions
    nested in one another, and keeps the previous list; an empty list turns
    F6 cycling off.
root
    The root control given at construction.
client_size
    The logical client size. `resize` changes it.
scale : default ``1.0``
    Device pixels per logical unit. The host sets it from the display; a
    value that is not finite and positive throws `std::invalid_argument`.
presentation_settings
    Text scale, high contrast, reduced motion and sound preferences in
    force: the window's own settings (`presentation_base`) with its
    overrides (`presentation_overrides`) applied. `set_presentation_settings`
    sets the window's own settings, and the overrides still win. A window
    joined to an application takes the application's settings as its own,
    and the host's reports change the application's
    (`Application::set_presentation_settings`). The text scale must lie
    between 0.5 and 4.0, and changing it closes open overlays. Any change
    remeasures the tree and raises `presentation_changed`. Turning reduced
    motion on puts every motion value of the window at its end in the same
    call.
presentation_base
    The window's own presentation settings, before its overrides.
presentation_overrides
    The fields this window overrides (`PresentationOverrides`), or null when
    it has none: each set field wins over the window's own settings.
    `set_presentation_overrides` stores the first override, and an empty
    record releases them, so a window without overrides stores nothing. A
    result outside the valid settings throws `std::invalid_argument` and
    changes nothing. The double-click interval and the pointer settings are
    the host's and have no override.
theme
    The theme every control inherits unless it has its own override.
    Setting it sets the theme of every window sharing this window's
    `resources` and raises `theme_changed` in each; a null theme throws
    `std::invalid_argument`.
resources
    The `ApplicationResources` this window uses, its own unless it was
    constructed with shared ones. Pass it to another window's constructor to
    share the image registry and the theme with that window.
active : default ``true``
    Whether the window is the active top-level window. Controls paint their
    inactive state when it is false. Setting it raises `active_changed`.
focused_control
    The control with keyboard focus, or null.
interaction_snapshot
    A copy of the window's input state (`InteractionSnapshot`): the held
    keys in press order with their press times, the modifiers, the pointer
    and its buttons, the click count the host reported for the last press,
    the focused, captured, pressed and hovered controls, and the hover
    timing. The window updates the state as each pointer or key event
    arrives, before any control sees it, and makes it on the first such
    event. GUI.Forms recognizes no gestures and counts no clicks: the host
    reports the click count, and controls raise the WinForms mouse events
    (`Control::mouse_down` and the rest) from it.
hovered_control
    The control the pointer is over, or null.
focus_cue_visible : default ``false``
    Whether focus rectangles are shown. A key press turns them on; a primary
    pointer press turns them off without moving focus.
captured_control
    The control holding pointer capture, or null. While a control holds
    capture, pointer input goes to it wherever the pointer is.
pressed_control
    The control on which the primary button went down and has not yet been
    released, or null.
accept_button
    The control activated by Enter when the focused control does not handle
    it. It must be a live button (any `ButtonBase`) in this window, or
    `std::invalid_argument` is thrown. A `Button` assigned here becomes the
    default button and is drawn as one.
cancel_button
    The control activated by Escape when the focused control does not handle
    it. Like `accept_button` it must be a live button in this window.
    Assigning a `Button` whose `dialog_result` is none gives it
    `DialogResult::cancel`.
dialog_result : default ``DialogResult::none``
    The result a dialog-style window reports. Clicking a `Button` with a
    `dialog_result` sets it. Setting it raises `dialog_result_changed`.
host_services
    The services of the attached native host, or null when none is attached.
key_map
    The keys of the named keyboard commands (`KeyCommand`), from the
    window's `key_bindings`: the host's defaults with the application's
    rebindings over them. Until a host seeds them, the defaults are the PC
    convention (`pc_key_map`: Ctrl+F4 closes a document, Shift+F10 or the
    context-menu key opens a context menu); the first host session seeds
    them with its host's (`HostCapabilities::key_map`), so under the macOS
    host Cmd+W closes a document. Controls ask it through
    `Control::effective_key_map`.
key_bindings
    The window's `KeyBindings`, which an application shares among all its
    windows: `Application::run` gives every window the
    application's one set, and a floating window takes its main window's.
    A window with neither reads the PC convention, and this is null, until
    a command is rebound on it, which makes a set of its own.
    `set_key_bindings` shares another set; a null set throws `std::invalid_argument`.
needs_frame
    Whether painting is pending.
motion_clock
    The window's `MotionClock`: one frame request, armed only while some
    control's `MotionValue` is moving, however many are. Once every value
    has settled it schedules nothing. Tests install a `MotionTimeSource` on
    it so that motion is sampled from their own time.
occluded : default ``false``
    Whether the host reports the window as hidden from view. While occluded,
    painting and paint wake-ups are suspended, and motion values jump to
    their ends without scheduling frames.
validation_snapshot
    Counters of validation attempts, cancellations and focus moves blocked by
    validation.
semantic_generation
    A number that changes whenever the semantic (accessibility) tree may
    have changed.
tool_tips_shown : default follows the application's ``tool_tips_shown()``
    Whether the window's tooltip presenter shows tooltips when the pointer
    rests or keyboard focus arrives. `set_tool_tips_shown` takes an
    optional: unset, the window follows the switch of the application it
    joined (`Application::set_tool_tips_shown`), and shows tooltips when it
    joined none. Turning it off closes a tooltip that
    shows. `show_tool_tip` shows one regardless.
tool_tip_settings
    The window's `ToolTipSettings`: the initial, reshow and auto-pop delays,
    the maximum width, and whether hover, focus and disabled controls show
    tooltips. Every `ToolTip` of the window reads and writes them. A
    negative delay, or a width that is not finite and between 80 and 2048,
    throws `std::invalid_argument`, changing nothing.
tool_tip_visible
    Whether a tooltip shows; `tool_tip_target`, `tool_tip_item_id` and
    `tool_tip_text` name what it describes (the item ID is empty for a whole
    control).
chrome_insets : default ``{0, 0, 0, 0}``
    Insets inside the root slot that the window's own chrome occupies, in
    client coordinates. The root is measured and arranged in the slot less
    these insets; damage and clipping still cover the whole client area.
    `set_chrome_insets` throws `std::invalid_argument` for a value that is
    negative or not finite, and lays the root out again.
invalidation_overlay_setting
    The window's own setting for the invalidation overlay, which outlines
    each damaged area as the window repaints: on, off, or none to follow the
    process switch (`set_invalidation_overlay_default`, read from
    `GUI_FORMS_DIAGNOSTICS=invalidation-overlay` at first). `invalidation_overlay_enabled`
    tells whether it is on now.
band_presented_requested
    Whether the window asked, with `set_band_presented`, for its outer band
    to be composed by the host at present time instead of painted into the
    raster. The focus ring is composed there with it. `band_presented` tells whether that is in force: it needs a
    framebuffer painter.
blend_study_setting
    The window's own setting for the blend study, which counts how each
    paint wrote its frame's device pixels (`BlendFrameCounters`): a
    `BlendStudyMode`, or none to follow the process switch
    (`GUI_FORMS_DIAGNOSTICS=blend`). `blend_study_mode` gives the mode in force.
text_metrics_provider
    The text engine the host installed for measuring and shaping text, or
    null; without one, text is measured by an estimate.
    `set_text_metrics_provider` replaces it and marks every control for
    measure. The window does not own it.
theme_ptr
    The theme the window shows (`theme`), as a shared pointer that keeps it
    alive.
non_opaque_declared : default ``false``
    Whether the window declared, before a host attached, that it may be
    presented non-opaque (`declare_non_opaque`). A host fixes what a native
    window can show when it creates it, so the declaration is refused once a
    host session is bound.
content_surface_declared : default ``false``
    Whether the window declared that its content draws every surface it
    shows (`declare_content_surface`), as a menu panel, drop-down list or
    tooltip bubble does: over a non-opaque grant its backplane is clear. It
    implies `non_opaque_declared`.
backdrop_grant
    The backdrop in force: the first entry of `backdrop_request` that the
    host's compositor state and the presentation settings allow, else
    `opaque`, with the reason. It is resolved again whenever the state, the
    settings or the declaration change, and `backdrop_changed` is raised.
backdrop_chain
    The window's backdrop chain, set by the theme's `backdrop:` property or
    by the application, or none. A chain with a blur asks the host for the
    system material; GUI.Forms paints only the chain's tint as the window's
    base. `set_backdrop_chain` throws `std::invalid_argument` for a chain
    `backdrop_chain_valid` refuses. Once the application sets one, the
    theme's no longer applies.
backplane_colour
    The single color of the window's backplane as the theme shown draws it
    now (a solid fill's color, a gradient's first stop, and so on;
    transparent with no fill): what a consumer lays under a snapshot taken
    without the backplane. `backplane_material` gives the whole material.
paint_lease_snapshot
    The paint lease's state and counters: content, rendered and presented
    revisions, the surface epoch, leases started, completed and abandoned,
    wakes queued and coalesced, and presentation receipts accepted and
    rejected. For hosts and tests.
scroll_copies_supported : default ``false``
    Whether the host can move the pixels it holds. When on, a scroll that
    only translates a viewport's children by whole device pixels records a
    `ScrollCopy` and damages only the exposed band. A host turns it on with
    `set_scroll_copies_supported` and applies the copies from
    `take_scroll_copies` before painting.
next_wake
    When the window next wants a frame (a paint deadline, a timer, motion),
    or none. A host arms its wake for it after each `poll_frame_schedule`.
image_resources
    The `ImageRegistry` of the window's `ApplicationResources`, shared with
    every window that shares the resources.
image_resource_snapshot
    The image registry's revision, resource count, and encoded and decoded
    bytes.
focus_scope_depth
    How many focus scopes are open (`begin_focus_scope`), at most 32.
active_focus_scope_root
    The root control of the innermost open focus scope, or null when none is
    open.
dialog_key_snapshot
    The window's dialog-key counters: mnemonic attempts, handled, candidates,
    collisions and cycles; accept and cancel key attempts and handled; and
    activations refused by validation.
captured_pointer_id
    The host's identity of the pointer that holds the capture: 1 for the
    mouse, a touch or pen contact's own identity otherwise.
relative_pointer_owner
    The control that holds the window's relative pointer mode, or null. One
    control holds it at a time.
pointer_release_regions
    The shell's release regions, in window logical units: over one, a
    confined or locked relative pointer mode is suspended and the ordinary
    pointer reaches the region. `set_pointer_release_regions` returns false,
    changing nothing, for more than `maximum_pointer_release_regions`, or a
    region that is empty or not finite. The window keeps them across modes.
relative_pointer_snapshot
    The relative pointer state (active, suspended, mode, raw, host relative)
    and counters: grants, samples, suspensions, resumptions and ends, with
    the last end's reason.
tool_tip_item_id
    The authored part whose tooltip shows, such as a strip item's ID, or
    empty when the tooltip describes a whole control or none shows.
tool_tip_text
    The text of the tooltip that shows, or empty when none shows.
gesture_input_requested
    Whether the window asks its host for touchpad gestures: set by the window
    itself (`set_gesture_input`) or by a control in its tree
    (`Control::set_gesture_input`). On Windows the host engages
    DirectManipulation only while it holds; macOS and X11 report gestures
    always.
deferred_input_snapshot
    The input held back while a paint lease is active: pending events and
    capacity (1024), deferred, delivered, coalesced moves and drag-overs,
    rejected for capacity, abandoned, faults and drains. Critical input is
    kept in order or counted as rejected; none enters application code
    during a paint.
drag_engine_if_made
    The window's drag engine, which runs one drag session at a time for its
    controls, or null before its first use.
dropped_layout_diagnostics
    How many layout diagnostics were dropped because
    `maximum_layout_diagnostics` were already kept. `clear_layout_diagnostics`
    resets it.
layout_audit : default ``false``
    Whether the layout audit runs: each measure and arrange the layout pass
    calls is recorded, up to `maximum_layout_runs` between takes, for
    `take_layout_runs`. Turning it on or off empties the record.
dropped_layout_runs
    How many audited layout runs were dropped since the last take because
    the record was full.
dropped_overflow_records
    How many overflow records were dropped because `maximum_overflow_records`
    were already kept. `overflow_records` holds the rest.
containing_block_watch_count
    How many controls the window watches because a container resolved an
    absolutely positioned child's containing block through them.
containing_block_subtree_arranges
    How many times a watched control with more than
    `maximum_containing_block_dependents` dependents marked its whole subtree
    for arrange instead of each dependent.

Events
------
presentation_changed
    Raised after `presentation_settings` changes, with the new settings.
theme_changed
    Raised after `theme` changes, with the new theme.
active_changed
    Raised after `active` changes, with the new value.
dialog_result_changed
    Raised after `dialog_result` changes, with the new result.
control_availability_changed
    Raised when a control in the window is shown, hidden, enabled or
    disabled, or a parent layout collapses or reveals it. It carries the
    control's identity and its effective visibility and enablement.
pointer_capture_changed
    Raised when pointer capture moves to a control or is released. A primary
    button press captures the pointer to its target, and the release frees
    it.
focus_scope_changed
    Raised when a focus scope opens or closes.
tool_tip_visibility_changed
    Raised when a tooltip opens and when it closes, with a `ToolTipEvent`:
    the target's stable ID, the item ID, the text, whether it now shows and
    whether keyboard focus showed it.
focused_control_changed
    Raised after `request_focus` moved focus to another control (or to
    none), once the controls' own focus notifications ran, with the old and
    new controls' runtime identities and the new one's stable identity. It is
    not raised when focus is dropped because the focused control left the
    window. A handler may request focus again; that move raises its own
    event afterwards. A `DockSite` follows it to keep its workspace's active
    panel.
help_requested
    Raised when help is asked of the window as a whole, as Windows Forms
    raises `HelpRequested` on a message box's owner form: the Help button of
    a message box the window owns, or F1 while one is open, or
    `request_help`. The `HelpRequestEvent` names the root control, at the
    window's center. When no handler sets `handled`, the window's
    :cpp:class:`HelpProvider <gui_forms::HelpProvider>` objects are offered it in creation order until one handles it.
    Handlers run while the box is open: they may open other windows but
    cannot close it.
key_up
    Windows Forms' `KeyUp` with `KeyPreview` on: raised on the window for a
    key release before the focused control's `key_up`. A handler that sets
    `handled` keeps the key from the control. When the window loses
    activation it raises one for each held key with
    `released_by_deactivation` set.
key_press
    Windows Forms' `KeyPress` with `KeyPreview` on: raised on the window with
    the text a key produced, before the focused control's `key_press`. A
    handler that sets `handled` keeps the text from the control.
key_state_changed
    The raw press and release of each physical key, once each (never for an
    auto-repeat), before any route can consume the key and whatever control
    has focus, so a game can keep key state without text input or focus in
    the way. It carries `KeyStateChange`: the key codes, the modifiers,
    `down`, and `released_by_deactivation` for the releases the window makes
    when it loses activation.

Methods
-------
set_input_time_source
    Installs the clock the input state reads (`InputTimeSource`), borrowed,
    or null for the steady clock. Tests install one to place key presses
    and hovers in time; its times must be in the domain the window is polled
    with, which wakes a pending hover.
dispatch_context_request
    Offers a context-menu request (`ContextMenuRequest`) from the host's
    `HostContextRequestEvent`: a pointer request to the control under the
    position (the captured control while one is), a keyboard request to
    the focused control, then to each ancestor until one handles it,
    through `Control::on_context_menu_requested` and its
    `context_menu_requested` subscribers. Returns whether one handled it.
    The core makes no request of its own from keys: Windows reports
    Shift+F10 and the Menu key, the Linux host emulates them, and macOS
    reports its accessibility show-menu action.
dispatch_host_hover
    The host's own hover report (`HostHoverEvent`, where the pointer
    settings say `native_hover`): raises MouseHover on the hovered control,
    once per entry.
begin_invoke
    Queues a callback to run on the root's thread in a later dispatch turn
    and returns a `DispatchOperation`; it may be called from any thread. The
    overload that takes a control cancels the work if that control is
    detached or disposed before its turn.
invoke
    Runs a callback on the root's thread and waits for it. On that thread it
    runs inline; from another thread it blocks until the host runs it and
    rethrows its exception. It requires a running host when called from
    another thread.
drain_posted_work
    Runs one turn of posted work on the root's thread: the callbacks that
    were queued when it started, up to the given bound. Hosts call it; tests
    call it to run posted work without a host.
set_dispatch_wake_handler
    Installs the host's thread-safe wake. Installing one after work was
    queued wakes the host once at once. The handler runs under the
    dispatcher's lock on whichever thread posted, so it may only signal and
    must never call back into the root. Removing it while a synchronous
    `invoke` waits throws `std::logic_error`.
verify_access
    Throws `std::logic_error` unless the caller is on the root's thread,
    naming the operation, and counts the rejection.
metrics
    The live instrumentation counters, for hosts and renderers that record
    into them.
reset_activity_metrics
    Zeroes the activity counters, keeping the population and depth values,
    so a test can measure one workload.
begin_update
    Opens an update scope and returns its `UpdateScope` token. Until the
    outermost scope closes, geometry reads do not run layout; closing it
    runs one layout flush.
perform_layout
    Runs pending measure and arrange passes now, even inside an update
    scope. Each flush runs at most four passes; a layout that keeps
    invalidating itself is cut off and counted in
    `MetricsSnapshot::bounded_pass_limit_hits`.
flush
    The same as `perform_layout`.
find
    The attached control with the given stable ID, or null.
hit_test
    The frontmost control eligible for input at a point in window
    coordinates, searching open overlays first, or null.
request_focus
    Moves keyboard focus to a control, or clears it with null. Returns true
    if the control has focus afterwards. Returns false, without moving focus,
    if the control is not focusable or not eligible for input, lies outside
    the active focus scope, or validation of the control losing focus
    refused the move.
request_help
    Raises the window's help request, as a message box's Help button or F1
    does: `help_requested`, then the window's providers in creation order.
    Returns true when a handler or a provider handled it. A handler may
    dispose a provider, which is then skipped, or destroy the window, which
    ends the offers.
move_focus
    Moves focus to the next Tab stop, or with `false` the previous one,
    within the active focus scope or the whole window, wrapping around.
    Returns false when there is nothing to focus.
add_focus_region
    Appends one region to `focus_regions`, as a Ribbon does for itself.
    Returns false, changing nothing, for a control that is not attached to
    this window, is already a region, or nests with one.
move_focus_region
    Moves focus as F6 does, or with `false` as Shift+F6. From outside every
    region, forward enters the first region and backward the last. Regions
    that are detached, hidden, disabled or without a Tab stop are skipped.
    Returns false, leaving focus alone, when no other region can take focus
    or an overlay or dialog focus scope is active.
capture_pointer
    Routes pointer input to a control until `release_pointer`, wherever the
    pointer goes. Throws `std::logic_error` if the control is not eligible
    for input in this window.
release_pointer
    Releases pointer capture.
dispatch_pointer
    Delivers a pointer event, as the host does for mouse, pen and touch
    input, and returns whether a control handled it. See the Notes for the
    routing order.
dispatch_key
    Delivers a key event and returns whether anything handled it: the
    focused control, an accelerator, a dialog key or Tab traversal.
release_control_snapshot
    Removes a snapshot's image; false when it is not there.
dispatch_text
    Delivers text input to the focused control and returns whether it was
    handled.
rebind_key_command
    Binds a `KeyCommand` to a `KeyBinding` (up to two chords) in the
    window's key bindings, so in every window sharing them, over the host's
    default; an empty binding leaves the command without keys. The
    rebinding is kept when a host attaches later. A
    command outside the enumeration, or a chord with unknown modifier bits
    or modifiers without a key, throws `std::invalid_argument` and binds
    nothing.
restore_key_command
    Returns a command to the host's default.
shutdown_dispatcher
    Stops accepting posted work and cancels everything still queued. The
    destructor calls it.
register_accelerator
    Installs a window-wide keyboard shortcut owned by a `Component`. The
    callback returns true when it handled the key. Accelerators are tried
    after the focused control declines a key, unless
    `AcceleratorOptions::before_focused_route` is set. The returned token,
    or disposing the owner, removes it.
offer_accelerators
    Offers a key press to the accelerators that wait for the focused route,
    as a key the window's own route declined; true when one took it. A
    floating docking window passes the keys it did not use to its main
    window this way, so shortcuts work from it.
set_command_target
    Names the `CommandTarget` of one stage of the command routing chain:
    the active panel, the active document or the main window, or clears it
    with null. The window only observes the target; once its owner
    destroys it, it drops out of the chain. The focused route has no
    single target, since controls carry its targets
    (`Control::set_command_target`), and naming it throws
    `std::invalid_argument`. `command_target(stage)` returns the named
    target while it lives.
resolve_command
    Where the chain would run a command with a given identity now, without
    running it: a `CommandRouteResult` whose outcome is handled, with the
    stage and target name, or unhandled.
route_command
    Offers an invocation to the chain in order (the focused control and its
    ancestors, the active panel, the active document, the main window) and
    runs the first handler for its command identity. Exactly one handler
    runs, or none; a routing nested more than eight deep inside handlers is
    refused. `Command::execute_routed` is the usual caller.
open_overlay
    Shows a detached control as an overlay owned by another control, such as
    a menu or a drop-down, and returns a `OverlayToken` that closes it. The
    overlay closes on its own when its owner is hidden, disabled or detached.
show_tool_tip
    `show_tool_tip(control)` shows the control's tooltip at once, below it,
    for the auto-pop delay; `show_tool_tip(control, duration)` for
    `duration`, where zero means until hidden. It shows even with the
    switches off. A control without tooltip text throws
    `std::invalid_argument`.
hide_tool_tip
    Closes the tooltip that shows and cancels one waiting to show.
begin_focus_scope
    Confines keyboard focus to a subtree, as a modal panel or menu does,
    until `end_focus_scope`. Scopes nest up to 32 deep and by default restore
    the previous focus when they close.
validate_control
    Raises `Control::validating` and, if it is not canceled,
    `Control::validated` on a control, and returns whether it was valid.
validate_children
    Validates the descendants of a container that match the given
    constraints, and returns whether all of them were valid.
schedule_ui_timer
    Calls an owned callback on the UI thread at a frame-time interval, until
    the returned token or its owner is disposed. `Timer` is the usual way to
    get this.
semantic_snapshot
    Builds the semantic tree that assistive technology and automation see:
    roles, names, values, states and bounds, keyed by stable ID.
perform_semantic_action
    Performs an automation action, such as focus or press, and returns
    whether it was performed. One overload names the control by stable ID.
    Focus on a control that is not focusable itself, such as a composite
    over an inner editor, is left to the control, and is performed only if
    focus then lies inside it.
    The overload native accessibility hosts use names a published node by
    its control's runtime ID and, for a virtual child, the child's stable
    ID; a disposed or replaced control's runtime ID is refused.
publish_value
    Publishes a named number for the theme engine, such as a meter's
    `level`. A theme's expressions read the values its rule sheet names; a
    theme never writes them. A changed value damages only the parts whose
    expressions read it, within their extents
    (`MetricsSnapshot::engine_input_damaged_parts`). Returns false, changing
    nothing, for a name that is not 1 to 64 lowercase ASCII letters, digits,
    '-' and '_' starting with a letter, or a value that is not finite.
withdraw_value
    Withdraws a published value; its readers then read it as not published
    and give their expressions' fallbacks.
published_value
    The value published under a name, or none.
create_framebuffer
    Makes an offscreen `PaintFramebuffer` of a logical size at a scale,
    through the framebuffer painter the host installed, or returns null
    when none is installed. Root thread.
resolve_text_layout_utf8
    Lays out UTF-8 text in an already effective font through the installed
    text engine, or by an estimate without one or for an invalid font.
    `Control::resolve_text_layout_utf8` is the usual caller.
shares_resources_with
    Whether two roots share one `ApplicationResources`: the same image
    registry and theme.
report_frame_moved
    Host only: reports that the native window moved or began a native move
    or size loop, and raises `frame_moved`, so that popups placed against
    the window close. Root thread.
announce_menu_opening
    Raises `menu_opening` before a menu opens on the window, so every menu
    open on it closes first and the window shows one menu chain at a time.
    The opening menu calls it before it subscribes itself. Root thread.
schedule_paint
    Asks for a frame for an attached control at a deadline and returns the
    request's token; disposing the control or the token cancels it. Throws
    `std::logic_error` for a control not attached here and
    `std::length_error` past `maximum_scheduled_frame_requests` (256)
    pending requests.
poll_frame_schedule
    Host only: fires the deadlines and timer ticks due at `now`, advances the
    motion clock at most once, and returns a `FramePollResult` with the
    counts, whether damage is pending and the next wake. A poll made from
    inside a poll is deferred and reports so.
cancel_frame_requests
    Cancels every pending frame request and timer and ends motion, with each
    moving value jumping to its end. Root thread.
load_png
    Decodes PNG bytes into the shared image registry and returns the new
    `ImageId`, or an error such as a malformed image or a limit exceeded.
    Root thread.
load_bgra32_premultiplied
    Adds premultiplied BGRA pixels of a width, height and row stride to the
    shared image registry and returns the new `ImageId` or an error. Root
    thread.
replace_png
    Replaces an image's pixels with decoded PNG bytes and returns the
    identity that replaces it: the generation advances, so the old identity
    is stale and refused from then on. Every window sharing the registry
    repaints; the overload with a consumer control also damages that
    control. A stale identity returns `stale_image_id` and is counted in
    `MetricsSnapshot::stale_image_refusals`.
replace_bgra32_premultiplied
    Replaces an image's pixels with premultiplied BGRA pixels and damages
    the consumer control, an attached control of this window. Returns the
    replacing identity; the old one is stale afterwards.
update_bgra32_premultiplied
    Updates an image's pixels in place, keeping its identity, and marks the
    consumer control for paint, as a live video frame does. Throws
    `std::invalid_argument` for a consumer not attached here.
remove_image
    Removes an image from the shared registry and retires the retained paint
    of every window sharing it, so nothing replays the dead image. Returns
    false for an image that is not there.
end_focus_scope
    Closes a focus scope opened with `begin_focus_scope`, for an explicit
    close or another `FocusScopeCloseReason`, restoring the previous focus
    when the scope asked for it. Returns false for a scope that is not
    open. `focus_scope_changed` is raised.
command_target
    The `CommandTarget` named for one stage of the command routing chain
    (active panel, active document, main window), or null when none is named
    or it has been destroyed.
dispatch_drag
    Host only: routes a drag event (enter, over, drop, leave) to the
    controls under it, preview, target and bubble, and returns whether one
    handled it and the effect it accepted. During a paint the event is
    deferred; the result then reuses the session's last accepted effect, or
    reports that the queue was full.
cancel_drag
    Ends the drag session in progress without a drop and discards any
    deferred drag input.
clear_layout_diagnostics
    Empties `layout_diagnostics` and resets `dropped_layout_diagnostics`.
set_text_scale
    Sets the text scale of the window's own presentation settings
    (`presentation_base`) and applies them; overrides still win. Throws
    `std::invalid_argument` for a scale `validate_presentation_settings`
    refuses.
checked_client_extent
    For a derived root's constructor: the client size as an extent, or
    `std::invalid_argument` when it is negative or not finite.
note_focused_record
    For a derived root: writes the focused control into the surface's facts
    in its segment, where the focus owner changes.
add_damage_all_planes
    For a derived root: damages a window rectangle in every paint plane
    (backplane, control, overlay).
attach_subtree
    For a derived root: attaches a control and its subtree to this root
    under a parent, registering every control and notifying each
    `on_attached_to_window`; a throw undoes the whole attachment. Root
    thread.
eligible
    Whether a control is in this root's tree and eligible for input.
damage_veil
    For a derived root: damages the control surfaces the model veil stripes
    when it shows or hides.
paint_damage_bounds_of
    The window rectangle a control's paint covers: its arranged bounds
    widened by both its current and its last painted `visual_outsets`, and
    by an ancestor content effect's reach. Empty for a control that paints
    nothing or is not arranged yet.
touch_paint
    For a derived root: advances the content revision and asks the host for
    a paint wake.
absolute_bounds_of
    A control's arranged bounds in window coordinates, through its parent's
    frame.
owned_host_services
    The `HostServices` the root holds, for `Window` and `SubSurface`.
owned_model_sign
    The model sign's state the root holds, for the derived roots.
owned_tool_tips
    The tooltip route the root holds, for the derived roots.
owned_client_extent
    The client extent the root holds, for the derived roots.
owned_resources
    The `ApplicationResources` the root holds, for the derived roots.
owned_lifetime
    The window lifetime record the root holds, which call-outs check to tell
    whether the window survived.
owned_backdrop_request
    The backdrop request the root holds, for the derived roots.
owned_presentation_settings
    The presentation settings in force that the root holds, for the derived
    roots.
owned_root
    The root control the root holds, for the derived roots.
owned_presentation_base
    The window's own presentation settings, before overrides, for the
    derived roots.
owned_inherited_key_bindings
    The key bindings the root reads from its application or opener, for the
    derived roots.
owned_presenting_window
    The `Window` that presents the root, for the derived roots.
owned_application_tool_tips_shown
    The application's shared tooltip switch the root reads, for the derived
    roots.
owned_metrics
    The `Metrics` counters the root holds, for the derived roots.
owned_alerts
    The alert route the root holds, for the derived roots.
owned_theme
    The theme the root shows, for the derived roots.
owned_semantic_generation
    The semantic tree's generation counter, for the derived roots.
owned_layout_pass_sequence
    The layout pass counter, for the derived roots.
owned_mutation_sequence
    The tree mutation counter, for the derived roots.
owned_occluded
    The occlusion flag the root holds, for the derived roots.
owned_content_wash
    The content wash saturation (`Window::content_wash`), for the derived
    roots.
owned_application_window
    The application window state the root belongs to, as a weak link, for
    the derived roots.
owned_popup_input_forward
    The popup input forward the root holds, for the derived roots.
owned_active
    The activation flag the root holds, for the derived roots.
owned_focus_wraps
    Whether Tab past the last tab stop, or Shift+Tab before the first, wraps
    around. A sub-surface does not wrap: the key goes back to its parent's
    traversal.
owned_focused
    The focused control, as a weak link, for the derived roots.
owned_band
    The outer band's record (declaration, appearance, resolved strips) the
    root holds, for the derived roots.
owned_overlays
    The list of open overlays the root holds, for the derived roots.

See Also
--------
Window : The surface root a native host presents.
DispatchOperation : The handle returned by `begin_invoke`.
WindowDispatcher : A handle to the dispatcher that outlives the root.
MetricsSnapshot : The counters a root records.
