#pragma once

// Zone hooks for the opt-in Tracy build (KRKR2_ENABLE_TRACY). In every other
// build these expand to nothing, so instrumentation can stay in the tree.
#if defined(TRACY_ENABLE)
#include <tracy/Tracy.hpp>
#define KRKR2_ZONE(name) ZoneScopedN(name)
#define KRKR2_FRAME_END() FrameMark
#else
#define KRKR2_ZONE(name) ((void)0)
#define KRKR2_FRAME_END() ((void)0)
#endif
