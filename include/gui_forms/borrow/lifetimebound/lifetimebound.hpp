#pragma once

// GUI_FORMS_LIFETIMEBOUND: the borrow annotation (roadmap item 12; house
// style section 1, "a function that returns a borrow of an argument refuses
// temporaries").
//
// Placed after a parameter's name, it says the function's result may borrow
// that parameter's storage: clang's [[clang::lifetimebound]], so -Wdangling
// (an error in GUI.Forms' build, CMakeLists.txt) reports a result kept past
// the statement whose temporary argument it borrows:
//
//   std::string_view first_word(const std::string& text GUI_FORMS_LIFETIMEBOUND);
//   const std::string_view word = first_word(make_text()); // does not compile
//
// tools/check_lifetimebound.py holds every function that returns a view and
// takes something it could borrow from to this annotation, a deleted rvalue
// overload, or a `// lifetimebound: none, <reason>` line.
//
// GUI_FORMS_VIEW marks a type that borrows and owns nothing (the checked
// BorrowedSpan, BorrowedText and BorrowedPointer, stx::View): clang's
// [[gsl::Pointer]]. The analysis then follows a temporary view to what it
// borrows, so a view passed by value to an annotated parameter dangles only
// when what it was made from does. Both are nothing on a compiler without
// the attribute.

// Both are defined in gui_forms/detail/lifetime_attributes.hpp.
#include "gui_forms/detail/lifetime_attributes.hpp"
