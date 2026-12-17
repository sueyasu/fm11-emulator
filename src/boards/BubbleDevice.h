#pragma once
#include "portable_types.h"
#include <array>
#include <functional>
#include <string>
#include <vector>

// Logical FM-11 128 KiB bubble cassette controller. No magnetic-loop
// simulation: the cassette exposes 2048 addressable 64-byte pages.
class BubbleDevice {
public:
    static constexpr unsigned pageSize=64,pagesPerCassette=2048,capacity=pageSize*pagesPerCassette;
    static constexpr unsigned slots=4;
    using DmaTransfer=std::function<bool(bool writing,std::vector<BYTE>&)>;
    BubbleDevice()=default;
    ~BubbleDevice();
    BubbleDevice(const BubbleDevice&)=delete;
    BubbleDevice& operator=(const BubbleDevice&)=delete;
    void mount(unsigned slot,const std::string& path);
    bool mounted(unsigned slot) const {return media_.at(slot).fd>=0;}
    bool writable(unsigned slot) const {return media_.at(slot).writable;}
    bool installed() const;
    void reset() noexcept;
    BYTE read(unsigned reg) const;
    void write(unsigned reg,BYTE value,const DmaTransfer& dma={});
private:
    struct Medium {int fd=-1;bool writable=false;};
    std::array<Medium,slots> media_{};
    std::array<BYTE,8> regs_{};
    void finish(BYTE error=0) noexcept;
    void command(BYTE value,const DmaTransfer& dma);
};
