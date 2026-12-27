// The bridge's table-dependent half: validating a caller's class table,
// reading its entries, running an entry inside a frame, and the base
// functions' common body. See abi_class_bridge.hpp and gf_abi_classes.h.

#include "abi_class_bridge.hpp"

#include "../registry/abi_registry.hpp"
#include "../../../core/failure/fail_fast.hpp"


#include <cstring>
#include <limits>

namespace gui_forms::abi1 {
namespace {

// Base functions report their failures under base_raiser's slot: they are
// the functions base_raiser hands out.
constexpr SlotIdentity base_slot{GF_TABLE_CLASSES, 1U};

// The innermost entry this thread runs (HookFrame); frames are pushed and
// popped by enter_hook alone, in stack order.
thread_local HookFrame* top_frame = nullptr;

// The first ABI minor with class tables.
constexpr std::uint32_t first_class_minor = 3U;

// Makes `frame` the thread's innermost entry for the scope's lifetime and
// restores the previous one on every exit, an exception included, so
// top_frame never points at a frame that has left the stack.
class TopFrameScope final {
public:
    explicit TopFrameScope(HookFrame& frame) noexcept : frame_(frame) {
        frame_.previous = top_frame;
        top_frame = &frame_;
    }
    ~TopFrameScope() { top_frame = frame_.previous; }
    TopFrameScope(const TopFrameScope&) = delete;
    TopFrameScope& operator=(const TopFrameScope&) = delete;

private:
    HookFrame& frame_;
};

bool holds_class(std::span<const gf_class_id> chain, gf_class_id class_id) noexcept {
    std::size_t index = 0U;
    for (index = 0U; index < chain.size(); ++index) {
        if (chain[index] == class_id) {
            return true;
        }
    }
    return false;
}

} // namespace

gf_status ClassTableView::read(const gf_class_header* table, std::span<const gf_class_id> chain, SlotIdentity slot,
                               ClassTableView& view) noexcept {
    view = ClassTableView{};
    if (table == nullptr) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "create needs a class table");
    }
    // struct_size first: the rest of the header is read only once it is
    // known to be there.
    const std::uint32_t header_size = (*table).struct_size;
    if (header_size < class_header_size_1_3 || header_size % 8U != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot,
                    "a class table's header is at least the 1.3 gf_class_header, a multiple of 8 bytes");
    }
    if ((*table).abi_minor < first_class_minor) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a class table is compiled with ABI 1.3 or later");
    }
    if ((*table).abi_minor > GF_ABI_MINOR) {
        return fail(GF_STATUS_UNSUPPORTED_VERSION, slot, "the class table is newer than this library");
    }
    if ((*table).segment_count > chain.size()) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the class table has more segments than its class's chain");
    }
    // The view stores at most max_class_segments segments; a chain longer
    // than that (none is generated yet) is refused rather than written past
    // segments_ (A-gf-abi-01-F7).
    if ((*table).segment_count > max_class_segments) {
        return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "the class table has more segments than a class may have");
    }
    ClassTableView read_view{};
    const unsigned char* pointers = reinterpret_cast<const unsigned char*>(table) + header_size;
    std::uint32_t index = 0U;
    for (index = 0U; index < (*table).segment_count; ++index) {
        const void* pointer = nullptr;
        std::memcpy(&pointer, pointers + static_cast<std::size_t>(index) * sizeof(pointer), sizeof(pointer));
        if (pointer == nullptr) {
            // A null segment pointer is no override.
            continue;
        }
        gf_segment_header segment{};
        std::memcpy(&segment.struct_size, pointer, sizeof(segment.struct_size));
        if (segment.struct_size < segment_header_bytes) {
            return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a segment is at least its 8-byte header");
        }
        std::memcpy(&segment, pointer, sizeof(segment));
        if (!holds_class(chain, segment.class_id)) {
            return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a segment's class_id is not of the class's chain");
        }
        std::size_t known = 0U;
        for (known = 0U; known < read_view.segment_count_; ++known) {
            if (read_view.segments_[known].class_id == segment.class_id) {
                return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a class table holds a class's segment once");
            }
        }
        Segment& stored = read_view.segments_[read_view.segment_count_];
        stored.class_id = segment.class_id;
        stored.struct_size = segment.struct_size;
        stored.bytes = static_cast<const unsigned char*>(pointer);
        ++read_view.segment_count_;
    }
    read_view.release_ = (*table).release;
    view = read_view;
    return GF_STATUS_OK;
}

gf_hook_entry ClassTableView::entry(HookKey hook) const noexcept {
    constexpr std::uint32_t last_entry = (std::numeric_limits<std::uint32_t>::max() - segment_header_bytes) /
                                         hook_entry_bytes - 1U;
    if (hook.entry > last_entry) {
        return nullptr;
    }
    const std::uint32_t offset = segment_header_bytes + hook.entry * hook_entry_bytes;
    std::size_t index = 0U;
    for (index = 0U; index < segment_count_; ++index) {
        const Segment& segment = segments_[index];
        if (segment.class_id != hook.class_id) {
            continue;
        }
        if (segment.struct_size < offset + hook_entry_bytes) {
            // An entry the caller's segment predates: absent.
            return nullptr;
        }
        gf_hook_entry found = nullptr;
        std::memcpy(&found, segment.bytes + offset, sizeof(found));
        return found;
    }
    return nullptr;
}

ClassBridge::~ClassBridge() {
    const ClassRelease release = table_.release();
    if (armed_ && release != nullptr) {
        armed_ = false;
        release_client(std::string_view{}, release, instance_);
    }
}

void ClassBridge::bind_class_table(const ClassTableView& view, void* instance) noexcept {
    table_ = view;
    instance_ = instance;
}

HookFrame* ClassBridge::find_hook_frame(const gf_event* event) noexcept {
    HookFrame* frame = top_frame;
    while (frame != nullptr && (*frame).event != event) {
        frame = (*frame).previous;
    }
    return frame;
}

gf_hook_entry ClassBridge::class_hook_entry(HookKey hook) const noexcept {
    if (!armed_) {
        return nullptr;
    }
    const gf_hook_entry found = table_.entry(hook);
    return found;
}

bool ClassBridge::enter_class_hook(Control& control, gf_hook_entry entry, HookKey hook, std::string_view property,
                                   gf_base_raiser base) {
    const HookArguments none{};
    const HookFieldOperations no_fields{};
    const bool entered = enter_class_frame(control, entry, hook, property, base, none, no_fields);
    return entered;
}

namespace {

// The event's own members, which publishing its fields leaves alone.
void name_event(gf_event& event, gf_object self, std::string_view name) noexcept {
    event.struct_size = static_cast<std::uint32_t>(sizeof(gf_event));
    event.sender = self;
    event.name.data = name.data();
    event.name.size = name.size();
}

// Publishes the frame's argument as its event's fields again, as the raiser
// below left it: the records the entry read before base are released (and,
// in the checked build, poisoned), and the event points at new ones.
void republish_frame(HookFrame& frame) {
    EventFields& fields = *frame.fields;
    fields.release();
    static_cast<void>(fields.claim());
    (*frame.operations.publish)(fields, frame.arguments);
    const gf_object self = (*frame.published_event).sender;
    fields.publish(*frame.published_event, true);
    name_event(*frame.published_event, self, frame.name);
}

} // namespace

bool ClassBridge::enter_class_frame(Control& control, gf_hook_entry entry, HookKey hook, std::string_view name,
                                    gf_base_raiser base, const HookArguments& arguments,
                                    const HookFieldOperations& operations) {
    if (!control.is_alive()) {
        return false;
    }
    // The entry may drop the caller's last reference; the object lives until
    // the entry and the raise below it are done.
    const std::shared_ptr<Control> keep_alive = control.weak_from_this().lock();
    const gf_object self = registry().identity_of(&control);
    // The argument's fields, only for a raiser that has them: a raise
    // without fields allocates nothing.
    std::optional<EventFields> fields;
    gf_event event{};
    const bool with_fields = operations.publish != nullptr;
    if (with_fields) {
        fields.emplace();
        static_cast<void>((*fields).claim());
        try {
            (*operations.publish)(*fields, arguments);
            (*fields).publish(event, true);
        } catch (...) {
            // Out of memory building the fields: the raiser runs as if the
            // table had no entry for it.
            (*fields).release();
            return false;
        }
    }
    name_event(event, self, name);
    HookFrame frame{};
    frame.bridge = this;
    frame.hook = hook;
    frame.event = &event;
    frame.arguments = arguments;
    frame.fields = with_fields ? &(*fields) : nullptr;
    frame.published_event = &event;
    frame.operations = operations;
    frame.name = name;
    bool failed = false;
    {
        const TopFrameScope frame_scope(frame);
        // A C function: it does not throw (the C# entries catch everything
        // and report it with dispatch.callback_failed). A C++ entry that
        // lets an exception out breaks the header's rule: the callback gate
        // records it and fails fast (survey B8, S2 = 1), so no exception
        // unwinds past top_frame. The scope restores top_frame on
        // every exit that leaves this block.
        void* instance = instance_;
        gf_object entry_self = self;
        gf_event* entry_event = &event;
        gf_base_raiser entry_base = base;
        const CallbackFrame entry_frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), name};
        const ClientAnswer<void> answer =
            call_client(entry_frame, entry, instance, entry_self, entry_event, entry_base);
        failed = answer.failed;
    }
    if (with_fields) {
        (*fields).end_publication();
        if (!failed) {
            // What the entry wrote after base reaches the argument.
            (*operations.absorb)(*fields, arguments);
        }
        (*fields).release();
    }
    if (failed) {
        // The entry stood for the raiser and failed, so the raiser below
        // does not run in its place, and the client's own exception stands
        // for one base gave the entry as a status.
        return true;
    }
    // The outer gate files the raiser's own throw: its frames and trace.
    frame.failure.rethrow();
    return true;
}

namespace {

gf_status run_class_base_body(gf_object self, gf_event* event, HookKey hook) {
    if (event == nullptr) {
        return fail(GF_STATUS_INVALID_ARGUMENT, base_slot, "a base function needs an event");
    }
    HookFrame* frame = ClassBridge::find_hook_frame(event);
    if (frame != nullptr && (*frame).hook.class_id == hook.class_id && (*frame).hook.entry == hook.entry) {
        ClassBridge& framed = *(*frame).bridge;
        if (!framed.bridged_control().is_alive()) {
            return fail(GF_STATUS_STALE_HANDLE, base_slot, "the object was disposed");
        }
        try {
            // What the entry wrote before base reaches the argument the
            // raiser below receives; afterwards the event shows the
            // argument as the subscribers left it.
            if ((*frame).fields != nullptr) {
                (*(*frame).operations.absorb)(*(*frame).fields, (*frame).arguments);
            }
            const HookRun framed_run = framed.run_class_layer_base(hook, (*frame).arguments);
            static_cast<void>(framed_run);
            if ((*frame).fields != nullptr) {
                republish_frame(*frame);
            }
        } catch (...) {
            // Rethrown once the entry returns (enter_class_frame); the
            // first failure of the frame wins. One park serves both the
            // snapshot and the rethrow.
            const stxlib::ShadowReference parked = (*frame).failure.park();
            const gf_status failed = fail_with_current_exception(base_slot, parked);
            return failed;
        }
        return GF_STATUS_OK;
    }
    Component::Ptr component;
    const gf_status entered = registry().enter_component(self, base_slot, component);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    ClassBridge* bridge = dynamic_cast<ClassBridge*>(component.get());
    if (bridge == nullptr) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, base_slot, "the object was not made from a class table");
    }
    if (!(*bridge).bridged_control().is_alive()) {
        return fail(GF_STATUS_STALE_HANDLE, base_slot, "the object was disposed");
    }
    const HookArguments outside{};
    const HookRun run = (*bridge).run_class_layer_base(hook, outside);
    if (run == HookRun::no_segment) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, base_slot, "the object's class has no such segment");
    }
    if (run == HookRun::needs_arguments) {
        return fail(GF_STATUS_INVALID_ARGUMENT, base_slot,
                    "this raiser's argument is lent only by a raise in progress; call base from its entry");
    }
    return GF_STATUS_OK;
}

} // namespace

gf_status run_class_base(gf_object self, gf_event* event, HookKey hook) noexcept {
    return call_slot(base_slot, run_class_base_body, self, event, hook);
}

} // namespace gui_forms::abi1
