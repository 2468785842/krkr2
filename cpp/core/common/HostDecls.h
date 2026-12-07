#pragma once

// Host services that several core modules call but that only one module
// implements. They are declared here because the caller cannot include the
// owning header without inverting the module layering; for example
// core_storage_archive reports archive errors through a dialog but has no
// environ include path.
//
// Add a declaration here only when no owning module header is reachable from
// the caller. Otherwise keep it in the owner (environ/Application.h,
// environ/Platform.h, ...) so declaration and definition stay together.

#include <string>
#include <thread>
#include <vector>

#include "tjsCommHead.h"

// Thread that owns the host event loop. Defined in environ/Application.cpp and
// assigned by the active host once it starts running.
extern std::thread::id TVPMainThreadID;

// Modal dialogs implemented by the platform layer
// (environ/platform/Platform_*.cpp). Callers in storage, script, base and
// visual report errors through them without depending on environ.
extern "C" int TVPShowSimpleMessageBox(const char *text, const char *caption,
                                       unsigned int nButton,
                                       const char **btnText);
int TVPShowSimpleMessageBox(const ttstr &text, const ttstr &caption,
                            const std::vector<ttstr> &vecButtons);
int TVPShowSimpleMessageBox(const ttstr &text, const ttstr &caption);
int TVPShowSimpleMessageBoxYesNo(const ttstr &text, const ttstr &caption);
int TVPShowSimpleInputBox(ttstr &text, const ttstr &caption,
                          const ttstr &prompt,
                          const std::vector<ttstr> &vecButtons);
