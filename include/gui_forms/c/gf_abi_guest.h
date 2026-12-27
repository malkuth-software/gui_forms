#ifndef GUI_FORMS_C_GF_ABI_GUEST_H
#define GUI_FORMS_C_GF_ABI_GUEST_H
#include "gui_forms/c/gf_c_shield_begin.h"

/*
 * The GUI.Forms C ABI's guest automation record. A part of gf_abi.h, which
 * includes it and is the contract; a client includes gf_abi.h. The library's
 * own guest automation (C++ gui_forms/automation/guests/) includes it alone.
 */

#include "gui_forms/c/gf_abi_basic.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * gf_guest_automation_callbacks (since 1.14; the
 * integrator sets the minor, the next free one after the guest surface): an
 * extensible callbacks record, not a table (the guest fills it; no
 * gf_abi_get_table hands it out, so it has no GF_TABLE_ id and no ic
 * declaration, as gf_custom_control_callbacks): the automation of
 * one guest, a GUI.Forms copy inside another program's window (a plug-in's
 * editor in a DAW), offered to whatever embeds it (notes: work/embedded/
 * PLAN.md, section 8). The guest's own GUI.Forms fills the record
 * (C++ gui_forms/automation/guests/guest_automation.hpp) and owns it and
 * every slot's state; the embedder only calls the slots. Host and guest
 * may be different GUI.Forms copies at different versions, each with its
 * own private state, so nothing but this record, JSON text and plain
 * numbers crosses: no object, handle or callback of either side.
 *
 * - Inert until the embedder calls it: the guest opens no endpoint, reads
 *   no stream, no switch and no environment, and installs no hook.
 * - Every slot runs on the guest's UI thread, the thread its embedder
 *   drives it on, and never blocks: a call that waits says when to step
 *   it again (resume_after_ns) and the embedder steps it from its own loop.
 * - request is the embedder's own number for a call, unique among its
 *   calls in flight; the guest keys the call by it.
 * - instance_id is dispensed by the host when it registers the guest
 *   (bind_instance): monotonic, never reused in the host's run. Every
 *   path, tool name and result the guest gives carries it; the guest's own
 *   IDs are unique only within the guest.
 * - A detach of the guest's root (or its replacement) revokes every call
 *   in flight: their steps give GF_STATUS_REMOVED and report nothing of
 *   the new root. The record stays callable until the guest withdraws it;
 *   the embedder removes the guest before the guest's module unloads.
 * - Text outputs follow the ABI's buffer rule: *required receives the
 *   size, and a buffer too small gives GF_STATUS_BUFFER_TOO_SMALL, writing
 *   nothing; a finished call's reply is kept until it is delivered whole,
 *   so the embedder steps it again with a larger buffer. Replies are at
 *   most 8 MiB; images come only when the operations allow them.
 */

/* gf_guest_operations' flags: what the embedder lets this call do. The
 * guest's own policy may narrow them; it never widens them. HOST_WIDE
 * (closing the root, ending the session, giving control back) is off
 * unless set. */
typedef uint32_t gf_guest_operation_flags;
#define GF_GUEST_OPERATION_READ 0x1u
#define GF_GUEST_OPERATION_ACT 0x2u
#define GF_GUEST_OPERATION_DESTRUCTIVE 0x4u
#define GF_GUEST_OPERATION_IMAGES 0x8u
#define GF_GUEST_OPERATION_HOST_WIDE 0x10u

typedef struct gf_guest_operations {
    uint32_t struct_size; /* the caller's sizeof this record; the guest reads no more */
    gf_guest_operation_flags flags; /* READ, ACT, DESTRUCTIVE, IMAGES, HOST_WIDE */
} gf_guest_operations;

/* gf_guest_call_state: where a call stands after begin or step. */
typedef uint32_t gf_guest_call_state;
#define GF_GUEST_CALL_PENDING 0u
#define GF_GUEST_CALL_FINISHED 1u

/* What begin and step report. required is the reply's bytes (0 while
 * pending); resume_after_ns is how long until the call wants its next
 * step (pending only). */
typedef struct gf_guest_call_result {
    uint32_t struct_size; /* the caller's sizeof this record; the guest writes no more */
    gf_guest_call_state state; /* PENDING or FINISHED */
    uint64_t resume_after_ns; /* pending: when to step again, from now */
    uint64_t required; /* finished: the reply's bytes */
} gf_guest_call_result;

typedef struct gf_guest_automation_callbacks {
    uint32_t struct_size; /* the bytes the guest filled; the embedder calls no slot past them */
    uint32_t abi_major; /* the guest's GF_ABI_MAJOR; another major than the embedder's is refused */
    uint32_t abi_minor; /* the guest's GF_ABI_MINOR */
    uint32_t reserved; /* zero */
    void* context; /* the guest's own, passed to every slot */
    /* The host's numeric ID for this guest, given once when the host
     * registers it; GF_STATUS_INVALID_STATE for a second, different ID,
     * GF_STATUS_INVALID_ARGUMENT for 0. */
    gf_status (GF_CALL* bind_instance)(void* context, uint64_t instance_id);
    /* The catalog's revision: changes whenever the catalog does. */
    gf_status (GF_CALL* revision)(void* context, uint64_t* revision);
    /* The catalog, one JSON object: {"instance", "revision", "attached",
     * "tools": [{"name", "title", "description", "input_schema",
     * "access": "read_only"|"acting", "destructive", "settles"}]}. */
    gf_status (GF_CALL* catalog)(void* context, char* buffer, uint64_t capacity, uint64_t* required);
    /* The built-in inspect tool, answered at once (it never waits): the
     * reply as begin's. now_ns as begin's. */
    gf_status (GF_CALL* inspect)(void* context, gf_utf8_view arguments_json, const gf_guest_operations* operations,
                                 uint64_t now_ns, char* buffer, uint64_t capacity, uint64_t* required);
    /* Starts the call request of tool with arguments_json (one object, or
     * empty for none) under operations. A finished call's reply is
     * written into buffer: {"instance", "generation", "request", "ok",
     * then "text", "structured" and "images" ([{"mime_type",
     * "base64"}]) when ok, or "error", "message", "hint", "detail" and
     * "text" when not}. GF_STATUS_INVALID_STATE for a request in flight,
     * GF_STATUS_REMOVED when no root is attached. now_ns is the
     * embedder's clock, in nanoseconds from any fixed origin and never
     * going back: the guest keeps the call's time (its waits, its
     * settling, resume_after_ns) by it alone and reads no clock of its own. */
    gf_status (GF_CALL* begin)(void* context, uint64_t request, gf_utf8_view tool, gf_utf8_view arguments_json,
                               const gf_guest_operations* operations, uint64_t now_ns, gf_guest_call_result* result,
                               char* buffer, uint64_t capacity);
    /* Steps the call request at now_ns (as begin's); a finished one is
     * delivered as begin's. GF_STATUS_NOT_FOUND for a request not in
     * flight, GF_STATUS_REMOVED for one a detach revoked (said once, then
     * not found). */
    gf_status (GF_CALL* step)(void* context, uint64_t request, uint64_t now_ns, gf_guest_call_result* result,
                              char* buffer, uint64_t capacity);
    /* Ends the call request; nothing for one not in flight. */
    gf_status (GF_CALL* cancel)(void* context, uint64_t request);
    /* 1 into drained when no call is in flight or awaiting delivery. */
    gf_status (GF_CALL* drained)(void* context, uint32_t* drained);
} gf_guest_automation_callbacks;

#ifdef __cplusplus
}
#endif

#include "gui_forms/c/gf_c_shield_end.h"
#endif
