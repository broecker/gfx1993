#ifndef GFX1993_PROFILER_INCLUDED
#define GFX1993_PROFILER_INCLUDED

#include "config.h"

#if GFX1993_ENABLE_PROFILING
  #include <tracy/Tracy.hpp>
  #define GFX1993_ZONE() ZoneScoped
  #define GFX1993_ZONE_N(name) ZoneScopedN(name)
  #define GFX1993_FRAME_MARK() FrameMark
  #define GFX1993_SET_THREAD_NAME(name) tracy::SetThreadName(name)
#else
  #define GFX1993_ZONE()
  #define GFX1993_ZONE_N(name)
  #define GFX1993_FRAME_MARK()
  #define GFX1993_SET_THREAD_NAME(name)
#endif // GFX1993_ENABLE_PROFILING

#include <cstring>

#if defined(__linux__)
  #include <pthread.h>
#endif

namespace gfx1993 {

// Names the calling thread for the operating system, so that it can be told
// apart in top, in a debugger and in /proc. This is separate from the
// profiler's name on purpose: GFX1993_SET_THREAD_NAME reaches Tracy alone and
// does nothing at all unless gfx1993 was built with profiling on, which left
// every thread here carrying the host program's name.
//
// Linux allows 15 characters and refuses a longer name outright rather than
// cutting it, so cut it here.
inline void setOsThreadName([[maybe_unused]] const char *name) {
#if defined(__linux__)
  char fitted[16];
  std::strncpy(fitted, name, sizeof fitted - 1);
  fitted[sizeof fitted - 1] = '\0';
  pthread_setname_np(pthread_self(), fitted);
#endif
}

} // namespace gfx1993

#endif // GFX1993_PROFILER_INCLUDED
