#pragma once

// String streams of GUI.Forms' own code on STXlib's allocator: the text a
// stream builds lives in a LibraryString (library_containers.hpp). The
// stream's locale and ios_base state are libc++'s runtime, not ours, and
// stay where libc++ keeps them. Prefer appending numbers into a
// LibraryString (stxlib/numeric_text.hpp) where a stream only formats them.

#include "gui_forms/allocation/library_memory/library_containers.hpp"

#include <sstream>

namespace gui_forms {

using LibraryOStringStream = std::basic_ostringstream<char, std::char_traits<char>, LibraryAllocator<char>>;
using LibraryIStringStream = std::basic_istringstream<char, std::char_traits<char>, LibraryAllocator<char>>;
using LibraryStringStream = std::basic_stringstream<char, std::char_traits<char>, LibraryAllocator<char>>;

} // namespace gui_forms
