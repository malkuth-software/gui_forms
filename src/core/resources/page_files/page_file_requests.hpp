#pragma once
// Page files asked for on behalf of one requester (SurfaceRoot::
// request_page_file's owned form): the arrival goes to that requester alone
// and lays out no window, unlike a plain request's
// (ApplicationResources::relayout_for_arrived_content), which every window
// answers. For a picture whose box is already sized: its arrival repaints
// only its owner.
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/platform/page_files.hpp"

#include <memory>
#include <string_view>

namespace gui_forms::detail {

// Where one requested file's answer goes: arrived with its bytes, or
// unavailable. deliver runs once, on the page's main thread at the file's
// arrival or on the requesting thread when the answer is known at the
// request, and must only hand the answer on (post it), never touch a window
// or call back into the page file table.
class PageFileDelivery : public LibraryAllocated {
public:
    PageFileDelivery() = default;
    PageFileDelivery(const PageFileDelivery&) = default;
    PageFileDelivery& operator=(const PageFileDelivery&) = default;
    PageFileDelivery(PageFileDelivery&&) = default;
    PageFileDelivery& operator=(PageFileDelivery&&) = default;
    virtual ~PageFileDelivery() = default;
    virtual void deliver(PageFileAnswer answer) noexcept = 0;
};

// request_page_file for `delivery`: a file already there is copied to it at
// once (and kept for a plain request that is waiting for it, else handed
// over); a pending one adds it to the file's requesters; an idle one starts
// the fetch. Unavailable at once for an unusable path and off the web.
// Several requesters of one file each get a copy. The arrival wakes the
// windows only when a plain request (request_page_file, await_page_file,
// report_unusable_page_file) is also waiting. Any thread.
void request_page_file_for(std::string_view path, std::unique_ptr<PageFileDelivery> delivery);

} // namespace gui_forms::detail
