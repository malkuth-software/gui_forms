#ifndef GUI_FORMS_C_GF_ABI_BASIC_H
#define GUI_FORMS_C_GF_ABI_BASIC_H
#include "gui_forms/c/gf_c_shield_begin.h"

/*
 * The GUI.Forms C ABI's basic declarations: the calling convention, the ABI
 * version, gf_status and gf_utf8_view. A part of gf_abi.h, which includes it
 * and is the contract (its dialect and rules hold here); a client includes
 * gf_abi.h. It is apart because the library's own code below the C ABI
 * implements a record made of these types (gf_abi_guest.h).
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* gf:platform-begin */
/* Every supported target has one C calling convention, so GF_CALL is empty;
 * it marks each function so that a port to a target with several can name one. */
#define GF_CALL
/* gf:platform-end */

/* The ABI version gf_abi.h describes. 1.1 is the seal (checkpoint
 * cp24); 1.2 (owner decision D9, cp28) adds the window, focus, decoration,
 * anchored overlay, data grid, docking and fonts surfaces and the slots
 * marked since 1.2, additions only; 1.3 adds the class tables
 * (gf_abi_classes.h, GF_TABLE_CLASSES), additions only; 1.4 adds the
 * content boundary (GF_TABLE_CONTENT),
 * additions only; 1.5 adds the window outer band and shaping, the
 * window's pointer location, the list view table (GF_TABLE_LIST_VIEW), the
 * failure detail (gf_failure_detail, diagnostics.failure_detail), the
 * gate frame kind, fixed-size array event fields and the composite controls
 * (gf_composite_spec and the custom controls table's load_composite,
 * create_composite, perform_composite and composite_child), the business card
 * and the diagnostic overlay (owner decision 4a, 2026-11-15:
 * gf_program_identity, application.set_program_identity,
 * windows.show_business_card, diagnostics.set_diagnostic_overlay and
 * toggle_diagnostic_overlay), relative pointer mode (the gf_controls_table
 * slots marked since 1.5 and the host capabilities RELATIVE_POINTER to
 * POINTER_WARP), application font families (gf_app_font_face and the
 * fonts table's load_family and unload_family) and the presentation shim's
 * host capabilities (DIRECT_BUFFERS, HOST_SCROLL and
 * REFERENCE_PRESENTATION), additions only; 1.6 (checkpoint cp35) adds the
 * procedural pattern CARBON_FIBRE and the multiple document interface: the
 * docking table's frames presentation
 * (gf_dock_document_presentation, gf_dock_frame_state,
 * gf_dock_frame_arrangement, gf_dock_frame_memory, the edit kinds SET_DOCUMENT_PRESENTATION to
 * SET_FRAME_ICON_SLOT with gf_dock_edit's 1.6 fields, and the docking slots
 * marked since 1.6), the window's MDI slots (gf_mdi_layout and the windows
 * table's slots marked since 1.6) and the window's mdi_child_activate
 * interaction, additions only; 1.7 adds the touchpad gestures (the
 * control's gesture interaction, GestureEventArgs fields by name, and
 * gf_control_hooks.on_gesture, appended), the host capability
 * DESKTOP_NOTIFICATIONS and the docking table's tool strip and ribbon
 * merging (the docking slots marked since 1.7) and the visible-area
 * guarantee (stage VA: gf_overflow_answer, gf_overflow_cause,
 * gf_content_alignment, gf_viewport_fit, gf_overflow_record, the windows
 * table's overflow_records, unanswered_overflow_count and safe_insets and
 * the controls table's set_viewport_fit and viewport_fit), additions
 * only; and a public state query per stateful handle kind that had
 * none (IC study decision 7): windows.lifecycle (gf_window_lifecycle) and
 * runtime.splashscreen_state (gf_splashscreen_state), additions only;
 * and the automation table's reply_cancelled, appended; 1.8 adds the
 * settings store (GF_TABLE_SETTINGS and its records), additions only; 1.9
 * adds preview availability to the custom controls table
 * (open_publication to close_publication and gf_publication_spec),
 * appended; 1.10 adds device audio (GF_TABLE_AUDIO and its records),
 * additions only; 1.11 adds the subsurfaces table's
 * set_termination_grace and GF_SUBSURFACE_STATE_ABANDONED, appended; 1.12
 * runs C content on a ManagedThread (budgets appended to
 * gf_subsurface_content and gf_content_program, the KILLED and CRASHED
 * states and statuses, gf_managed_diagnostics, and the subsurfaces table's
 * managed_diagnostics and the content table's program_diagnostics),
 * additions only; 1.13 adds client failures (GF_STATUS_CALLBACK_FAILED,
 * gf_callback_failure, gf_failure_route and the dispatch table's
 * callback_failed to failure_route), appended;
 * 1.14 adds gf_guest_automation_callbacks, a guest's automation callbacks and
 * their records, additions only. The
 * behavioral constraints of every table are declared beside this header
 * (gf_abi_<table>.ic.toml) and generate the // ic: lines above its slots. */
#define GF_ABI_MAJOR 1u
#define GF_ABI_MINOR 14u

/* gf_status: the result of every call. Zero is success; failures are
 * positive and the list only grows. */
typedef int32_t gf_status;
#define GF_STATUS_OK 0
#define GF_STATUS_INVALID_ARGUMENT 1
#define GF_STATUS_STALE_HANDLE 2
#define GF_STATUS_WRONG_HANDLE_KIND 3
#define GF_STATUS_WRONG_THREAD 4
#define GF_STATUS_DISPOSED 5
#define GF_STATUS_BUFFER_TOO_SMALL 6
#define GF_STATUS_UNSUPPORTED_VERSION 7
#define GF_STATUS_INTERNAL 8
#define GF_STATUS_OUT_OF_MEMORY 9
#define GF_STATUS_UNSUPPORTED_CAPABILITY 10
#define GF_STATUS_NOT_FOUND 11
#define GF_STATUS_INVALID_STATE 12
#define GF_STATUS_LIMIT_EXCEEDED 13
#define GF_STATUS_CANCELLED 14
#define GF_STATUS_REMOVED 15
/* Since 1.2. An exception inside the library reached the function's
 * boundary while exception reflection is on (gf_diagnostics_table
 * set_exception_reflection): the function did nothing more, and the
 * calling thread's failure snapshot holds the failure and the shadow frames
 * it was thrown under. With reflection off the same failure is
 * GF_STATUS_INTERNAL, also with a snapshot. */
#define GF_STATUS_NATIVE_EXCEPTION 16
/* Since 1.13. A callback the call ran reported a failure
 * (gf_dispatch_table callback_failed). The call's own work is done, its
 * outputs are written and it has taken what a success takes; the caller
 * reads the failure with take_callback_failure. Only a client that calls
 * callback_failed ever receives this status. */
#define GF_STATUS_CALLBACK_FAILED 17

/* Borrowed UTF-8 text: size bytes at data, not terminated. data may be null
 * only when size is zero. The callee copies what it keeps. */
typedef struct gf_utf8_view {
    const char* data; /* the first byte; may be null only when size is zero */
    uint64_t size; /* the length in bytes */
} gf_utf8_view;

#ifdef __cplusplus
}
#endif

#include "gui_forms/c/gf_c_shield_end.h"
#endif
