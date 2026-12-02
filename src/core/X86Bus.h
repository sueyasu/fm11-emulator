#pragma once
#include "portable_types.h"
#include <cstdint>

// CPU-facing memory, I/O and external interrupt contract. No FM-11
// addresses, device types, DMA or ROM mapping belong to this interface.
class X86Bus {
public:
    virtual ~X86Bus()=default;
    virtual BYTE readMemory(std::uint32_t address) const=0;
    virtual void writeMemory(std::uint32_t address,BYTE value)=0;
    virtual BYTE readIo(WORD port) const=0;
    virtual void writeIo(WORD port,BYTE value)=0;
    // Preserve the machine's existing external IRQ0 request contract.
    virtual void requestIrq(unsigned line)=0;
    virtual bool interruptPending() const=0;
    virtual BYTE acknowledgeInterrupt()=0;
};
