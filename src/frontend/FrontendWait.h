#pragma once
#include <algorithm>
#include <chrono>

// SDL takes integer milliseconds. Round up so a sub-millisecond
// remainder does not turn into a busy poll before the deadline.
inline int frontendWaitMilliseconds(std::chrono::steady_clock::duration untilFrame,
                                    bool interactive) {
    using namespace std::chrono;
    if(untilFrame<=steady_clock::duration::zero())return 0;
    const auto ms=ceil<milliseconds>(untilFrame).count();
    return static_cast<int>(std::min<decltype(ms)>(ms,interactive?8:32));
}
