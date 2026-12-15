#pragma once

// The borrow attributes, spelled per compiler: GUI_FORMS_LIFETIMEBOUND
// (clang's [[clang::lifetimebound]]) and GUI_FORMS_VIEW (clang's
// [[gsl::Pointer]]), nothing on a compiler without them. What they mean and
// where they go is in gui_forms/borrow/lifetimebound/lifetimebound.hpp,
// which includes this header; this one depends on nothing, so the threading
// layer uses the annotation without an edge into the borrow headers.
//
// GUI_FORMS_RETURNS_NONNULL (GCC's and clang's returns_nonnull) marks a
// function whose returned character pointer is never null: the `*_name(value)`
// tables, whose every return is a literal. It goes after GUI_FORMS_API. The
// dangerous-conversion pass reads it where the function's body is in another
// unit (tools/stxc_passes/README.md, -null-text); a body it can see it reads
// itself.

#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(clang::lifetimebound)
#define GUI_FORMS_LIFETIMEBOUND [[clang::lifetimebound]]
#endif
#endif
#ifndef GUI_FORMS_LIFETIMEBOUND
#define GUI_FORMS_LIFETIMEBOUND
#endif
#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(gsl::Pointer)
#define GUI_FORMS_VIEW [[gsl::Pointer]]
#endif
#endif
#ifndef GUI_FORMS_VIEW
#define GUI_FORMS_VIEW
#endif
#if defined(__has_attribute)
#if __has_attribute(returns_nonnull)
#define GUI_FORMS_RETURNS_NONNULL __attribute__((returns_nonnull))
#endif
#endif
#ifndef GUI_FORMS_RETURNS_NONNULL
#define GUI_FORMS_RETURNS_NONNULL
#endif
