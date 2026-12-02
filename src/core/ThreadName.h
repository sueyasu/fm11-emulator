#pragma once

#ifdef __linux__
#include <sys/prctl.h>
#endif

// Best effort, at thread startup only. Linux comm is limited to 15 bytes
// plus NUL. No scheduling policy or affinity is changed.
inline bool setCurrentThreadName(const char* name) noexcept {
#ifdef __linux__
    return name && ::prctl(PR_SET_NAME,name,0UL,0UL,0UL)==0;
#else
    (void)name;
    return false;
#endif
}
