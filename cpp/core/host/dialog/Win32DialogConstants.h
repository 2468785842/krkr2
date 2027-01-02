#pragma once

// The TJS registration and the C++ hosts must use identical message numbers.
namespace krkr::dialog::win32 {
#define XI(name, value) inline constexpr long long name = value;
#define XS(name, value) inline constexpr const char *name = value;
#include "Win32DialogConstants.inc"
#undef XS
#undef XI
} // namespace krkr::dialog::win32
