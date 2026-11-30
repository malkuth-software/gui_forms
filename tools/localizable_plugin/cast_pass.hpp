#pragma once

// The gui_forms plugin's cast pass (STXC B3, gate G3; ledger B2): the type
// check on the pointer casts that remain after the cast zone gate
// (tools/check_casts.py) has sent the rest through STXlib's helpers. It
// fails the compile on a provable violation of the house rule's aliasing
// and constness parts, in first-party files only:
//
// - aliasing: a reinterpret_cast or C-style cast between pointers (or a
//   reference reinterpretation) where one side is char8_t, char16_t,
//   char32_t or wchar_t, the other is a different type, the target is not
//   a byte type (char, unsigned char, std::byte), and the result is read
//   or written in place: dereferenced, subscripted, or handed to the
//   standard library (other than memcpy, memmove, memcmp and memset; a
//   member of a std class counts, a std::basic_string_view constructor
//   among them) or to a first-party function, at once or through a local
//   variable the cast initialises. Handing it to a foreign interface (a
//   system header's function) or keeping it anywhere else (a member, a
//   global, a return value) is not provable and is left to the smell
//   triggers (tools/cast_smells.py);
// - constness: a const_cast or C-style cast that removes const and whose
//   result is written through at once: assigned, compound-assigned,
//   incremented or decremented, through a dereference, a subscript or a
//   member.
//
// Each finding is a compiler error at the cast. The pass reads the AST
// only; it writes nothing to the object. It is its own plugin action,
// gui_forms_casts (localizable_plugin.cpp), with the arguments root=<path>
// (the source tree, relative to the compiler's working directory or
// absolute), dir=<subdirectory> (checked, repeatable) and skip=<subdirectory>
// (exempt, repeatable); cmake/LocalizablePlugin.cmake passes them to every
// toolkit compile when the plugin is usable (GUI_FORMS_CAST_CHECK).

#include "clang/AST/ASTContext.h"
#include "clang/Basic/Diagnostic.h"

#include <string>
#include <vector>

namespace gui_forms_plugin {

// Runs the pass over the translation unit in `context`, reporting through
// `diagnostics`. Only casts written in files under one of `directories`
// and under none of `skipped` (real paths, each ending in '/') are checked;
// `skipped` holds the host-surface zones, which the house rule exempts.
void check_casts(clang::ASTContext& context, clang::DiagnosticsEngine& diagnostics,
                 const std::vector<std::string>& directories, const std::vector<std::string>& skipped);

} // namespace gui_forms_plugin
