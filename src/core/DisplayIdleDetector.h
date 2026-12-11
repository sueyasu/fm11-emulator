#pragma once

// Optional firmware-specific ACK polling optimization. AFE0 READY
// waiting is independent of this setting.
class DisplayIdleDetector {
public:
    enum class Mode { Off, Auto };
};
