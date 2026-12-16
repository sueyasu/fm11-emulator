#pragma once
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// FM-11ST BASIC/FDD slot. Stock 6809 firmware writes 01 to FD1F,
// then reads 512 consecutive bytes from FD1F. Other accesses and the
// counter's physical width are undocumented. Model a linear stream,
// with FF after EOF. Install before starting machine workers.
class RomBootCard {
public:
    static constexpr std::size_t minImageSize=512;
    static constexpr std::size_t maxImageSize=64*1024; // 56 KiB ST BASIC / 64 KiB option ROM

    void install(std::vector<std::uint8_t> image) {
        if(image.size()<minImageSize || image.size()>maxImageSize)
            throw std::invalid_argument("ROM card image must be 512 bytes to 64 KiB");
        image_=std::move(image);
        reset();
    }
    void loadFile(const std::string& path) {
        std::ifstream file(path,std::ios::binary|std::ios::ate);
        if(!file)throw std::runtime_error("cannot open ROM card image: "+path);
        const auto size=file.tellg();
        if(size<std::streamoff(minImageSize) || size>std::streamoff(maxImageSize))
            throw std::runtime_error("invalid ROM card image size: "+path);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if(!file.read(reinterpret_cast<char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size())))
            throw std::runtime_error("cannot read ROM card image: "+path);
        install(std::move(bytes));
    }
    bool installed() const noexcept {return !image_.empty();}
    void reset() noexcept {position_=0;}

    // ROM card replaces the mini-FDC interface. Claim the entire
    // FD18..FD1F range, not only the data register.
    bool claims(std::uint16_t address) const noexcept {
        return installed() && address>=0xfd18 && address<=0xfd1f;
    }
    bool readIo(std::uint16_t address,std::uint8_t& value) noexcept {
        if(!claims(address))return false;
        value=0xff;
        if(address==0xfd1f && position_<image_.size())value=image_[position_++];
        return true;
    }
    bool writeIo(std::uint16_t address,std::uint8_t value) noexcept {
        if(!claims(address))return false;
        if(address==0xfd1f && value==1)reset();
        return true;
    }
private:
    std::vector<std::uint8_t> image_;
    std::size_t position_=0;
};
