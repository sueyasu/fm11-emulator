#pragma once
#include <cstdint>
#include <string>

// Main-board parallel printer, with an immediate RAW-file sink.
class PrinterDevice {
public:
    PrinterDevice()=default;
    ~PrinterDevice();
    PrinterDevice(const PrinterDevice&)=delete;
    PrinterDevice& operator=(const PrinterDevice&)=delete;
    void attach(const std::string& path);
    void reset() noexcept;
    void writeData(std::uint8_t value) noexcept {data_=value;}
    void writeControl(std::uint8_t value) noexcept;
    void acknowledge() noexcept {irq_=false;}
    bool irqPending() const noexcept {return irq_;}
    std::uint8_t status() const noexcept {return fd_>=0 && !failed_ ? 0x06 : 0;}
private:
    int fd_=-1;
    std::uint8_t data_=0;
    bool strobe_=false,irq_=false,failed_=false;
};
