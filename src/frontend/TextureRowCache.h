#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Shadow of the actual GPU contents, independent of guest revisions.
// The callback receives contiguous full-width rows in source order.
template<std::size_t Width,std::size_t Height>
class TextureRowCache {
public:
    using Bytes=std::array<std::uint8_t,Width*Height>;
    template<class Upload>
    void update(const Bytes& bytes,Upload&& upload) {
        if(!valid_) {
            upload(0,Height,Width,bytes.data());
            previous_=bytes;
            valid_=true;
            return;
        }
        struct Range {std::size_t first,count;};
        constexpr std::size_t maxRanges=8;
        std::array<Range,maxRanges> ranges{};
        std::size_t n=0,row=0;
        auto different=[&](std::size_t y) {
            return std::memcmp(bytes.data()+y*Width,
                               previous_.data()+y*Width,Width)!=0;
        };
        while(row<Height) {
            if(!different(row)) {++row;continue;}
            const auto first=row++;
            while(row<Height && different(row))++row;
            if(n==maxRanges) {
                upload(0,Height,Width,bytes.data());
                previous_=bytes;
                return;
            }
            ranges[n++]={first,row-first};
        }
        for(std::size_t i=0;i<n;++i) {
            const auto r=ranges[i];
            const auto offset=r.first*Width;
            upload(r.first,r.count,Width,bytes.data()+offset);
            std::memcpy(previous_.data()+offset,bytes.data()+offset,r.count*Width);
        }
    }
private:
    Bytes previous_{};
    bool valid_=false;
};
