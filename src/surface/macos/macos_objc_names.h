#pragma once

// Objective-C class names of a guest build (gui_forms/guest/guest_surface.hpp),
// force-included into every Objective-C++ unit of GUIForms::Guest
// (CMakeLists.txt, GUI_FORMS_GUEST). The Objective-C runtime has one flat
// class namespace per process: two modules that each link GUI.Forms would
// register GUIFormsView twice, and the runtime then picks one of them for
// both (the second's methods run on the first's ivars). Each class is
// prefixed with GUI_FORMS_OBJC_PREFIX, which the build makes unique per
// module (gui_forms_guest_module: the module's target name), so every
// module registers its own.
//
// Every class GUI.Forms defines is listed here; a new @interface outside
// the list collides again (tests: the guest embedder's two-module test
// fails on it). No category is defined on a system class, and no class is
// looked up by its name in a string (NSClassFromString), so renaming the
// tokens renames every use.

#if !defined(GUI_FORMS_OBJC_PREFIX)
#error "GUI_FORMS_OBJC_PREFIX names this module's Objective-C class prefix (gui_forms_guest_module)"
#endif

#define GUI_FORMS_OBJC_JOIN_TOKENS(prefix, name) prefix##name
#define GUI_FORMS_OBJC_JOIN(prefix, name) GUI_FORMS_OBJC_JOIN_TOKENS(prefix, name)

#define GFNotificationCenterDelegate GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GFNotificationCenterDelegate)
#define GFStatusItemTarget GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GFStatusItemTarget)
#define GFStatusMenuTarget GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GFStatusMenuTarget)
#define GUIFormsAccessibilityElement GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsAccessibilityElement)
#define GUIFormsActivationObserver GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsActivationObserver)
#define GUIFormsBackdropContainer GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsBackdropContainer)
#define GUIFormsDisplayTarget GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsDisplayTarget)
#define GUIFormsMainWork GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsMainWork)
#define GUIFormsOverlayTimerTarget GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsOverlayTimerTarget)
#define GUIFormsPopupPanel GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsPopupPanel)
#define GUIFormsPrintSheetsView GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsPrintSheetsView)
#define GUIFormsSemanticCustomActionTarget GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsSemanticCustomActionTarget)
#define GUIFormsSplashView GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsSplashView)
#define GUIFormsTerminationDelegate GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsTerminationDelegate)
#define GUIFormsView GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsView)
#define GUIFormsWindowDelegate GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GUIFormsWindowDelegate)
#define GuiFormsAlertHelp GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GuiFormsAlertHelp)
#define GuiFormsDragSource GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GuiFormsDragSource)
#define GuiFormsFileFilterSwitch GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GuiFormsFileFilterSwitch)
#define GuiFormsHeldAlertAnswer GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GuiFormsHeldAlertAnswer)
#define GuiFormsLocaleObserver GUI_FORMS_OBJC_JOIN(GUI_FORMS_OBJC_PREFIX, GuiFormsLocaleObserver)
