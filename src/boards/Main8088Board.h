#pragma once
#include "CpuBoard.h"
#include "Main8088Bus.h"
#include "X86Core.h"

// FM-11 card composition: hardware bus and independent CPU core.
class Main8088Board final : public CpuBoard {
public:
    explicit Main8088Board(CpuType variant=CpuType::I8088);
    std::string_view name() const override;
    CpuCore& cpu() override;
    const CpuCore& cpu() const override;
    void reset() override;
    Main8088Bus& bus() { return bus_; }
    const Main8088Bus& bus() const { return bus_; }

    // Compatibility alias for existing debugger and conformance clients.
    using Core = X86Core;

private:
    Main8088Bus bus_;
    Core core_;
};
