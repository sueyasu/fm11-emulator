
#pragma once
#include "CassetteDevice.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

// RIFF PCM interchange. Internal runs retain the existing 9 us T77 clock.
// No FSK decoding: arbitrary pulse sequences can be exchanged.
namespace cassette_wav {
using Bytes=std::vector<BYTE>;
using Words=std::vector<WORD>;
inline bool isWave(const Bytes& b) {
    return b.size()>=12 && !std::memcmp(b.data(),"RIFF",4) &&
        !std::memcmp(b.data()+8,"WAVE",4);
}
inline unsigned le16(const Bytes& b,std::size_t p) {
    return unsigned(b[p])|(unsigned(b[p+1])<<8);
}
inline std::uint32_t le32(const Bytes& b,std::size_t p) {
    return std::uint32_t(le16(b,p))|(std::uint32_t(le16(b,p+2))<<16);
}
inline void append16(Bytes& b,unsigned v) {
    b.push_back(BYTE(v)); b.push_back(BYTE(v>>8));
}
inline void append32(Bytes& b,std::uint32_t v) {
    append16(b,v);append16(b,v>>16);
}
inline void tag(Bytes& b,const char* s) {b.insert(b.end(),s,s+4);}
inline Words decode(const Bytes& b) {
    if(!isWave(b) || b.size()>CassetteDevice::maxImageBytes ||
       le32(b,4)<4 || std::uint64_t(le32(b,4))+8>b.size())
        throw std::invalid_argument("invalid RIFF WAVE image");
    const std::size_t end=std::size_t(le32(b,4))+8;
    std::size_t fmt=0,data=0,n=0;
    for(std::size_t p=12;p<end;) {
        if(end-p<8)throw std::invalid_argument("truncated WAV chunk");
        const auto len=std::size_t(le32(b,p+4));
        if(len>end-p-8 || (len&1)>end-p-8-len)
            throw std::invalid_argument("truncated WAV chunk payload");
        if(!std::memcmp(b.data()+p,"fmt ",4)) {
            if(fmt || len<16)throw std::invalid_argument("invalid WAV fmt chunk");
            fmt=p+8;
        } else if(!std::memcmp(b.data()+p,"data",4)) {
            if(data)throw std::invalid_argument("multiple WAV data chunks");
            data=p+8;n=len;
        }
        p+=8+len+(len&1);
    }
    if(!fmt || !data || le16(b,fmt)!=1)
        throw std::invalid_argument("WAV requires integer PCM");
    const unsigned channels=le16(b,fmt+2),bits=le16(b,fmt+14);
    const auto rate=le32(b,fmt+4);
    const unsigned align=le16(b,fmt+12);
    if((channels!=1 && channels!=2) || (bits!=8 && bits!=16 && bits!=24 && bits!=32) ||
       rate<8000 || rate>192000 || align!=channels*(bits/8) ||
       le32(b,fmt+8)!=rate*align || n%align)
        throw std::invalid_argument("unsupported WAV PCM layout");
    const auto frames=n/align;
    // Stereo uses the first channel: summing antiphase channels can cancel.
    auto sample=[&](std::size_t i)->std::int64_t {
        const auto p=data+i*align;
        if(bits==8)return (std::int64_t(b[p])-128)*16777216;
        std::uint64_t raw=0;
        for(unsigned j=0;j<bits/8;++j)raw|=std::uint64_t(b[p+j])<<(8*j);
        const auto signedValue=std::int64_t(raw)-((raw>>(bits-1))?std::int64_t(1ULL<<bits):0);
        return signedValue*std::int64_t(1ULL<<(32-bits));
    };
    Words out;
    if(!frames)return out;
    // DC offset and hysteresis estimated from peak range. A constant
    // signal is retained as a low run. No automatic noise removal.
    std::int64_t lo=sample(0),hi=lo;
    for(std::size_t i=1;i<frames;++i) {auto v=sample(i);lo=std::min(lo,v);hi=std::max(hi,v);}
    const auto mid=lo+(hi-lo)/2,band=(hi-lo)/32;
    bool level=sample(0)>mid;
    std::uint64_t previous=0;
    const std::uint64_t denominator=std::uint64_t(rate)*CassetteDevice::tickNs;
    auto emit=[&](std::size_t i) {
        const auto now=(std::uint64_t(i)*1000000000ULL+denominator/2)/denominator;
        auto ticks=now-previous;previous=now;
        while(ticks) {
            if(out.size()>=CassetteDevice::maxWords)throw std::length_error("WAV pulse image too large");
            const auto run=std::min<std::uint64_t>(ticks,0x7fff);
            out.push_back(WORD(run|(level?0x8000:0)));ticks-=run;
        }
    };
    for(std::size_t i=1;i<frames;++i) {
        const auto v=sample(i);
        if((!level && v>mid+band) || (level && v<mid-band)) {emit(i);level=!level;}
    }
    emit(frames);
    return out;
}
// Only the canonical layout is writable. Preserve all existing PCM
// samples exactly; never decode and regenerate the old audio.
inline bool appendable(const Bytes& b) {
    return isWave(b) && b.size()>=44 &&
        !std::memcmp(b.data()+12,"fmt ",4) && le32(b,16)==16 &&
        le16(b,20)==1 && le16(b,22)==1 && le32(b,24)==48000 &&
        le32(b,28)==96000 && le16(b,32)==2 && le16(b,34)==16 &&
        !std::memcmp(b.data()+36,"data",4) &&
        std::uint64_t(le32(b,4))+8==b.size() &&
        std::uint64_t(le32(b,40))+44==b.size() && !(b.size()&1);
}
inline Bytes append(const Bytes& base,const Bytes& tail) {
    if(!appendable(base) || !appendable(tail))
        throw std::invalid_argument("invalid WAV append layout");
    if(tail.size()-44>CassetteDevice::maxImageBytes-base.size())
        throw std::length_error("WAV recording exceeds image size limit");
    Bytes b=base;
    b.insert(b.end(),tail.begin()+44,tail.end());
    auto set32=[&](std::size_t p,std::uint32_t v) {
        for(unsigned j=0;j<4;++j)b[p+j]=BYTE(v>>(8*j));
    };
    set32(4,std::uint32_t(b.size()-8));set32(40,std::uint32_t(b.size()-44));
    return b;
}
// Replace the recorded sample interval, leaving samples outside it exact.
inline Bytes replace(const Bytes& base,const Bytes& recording,std::uint64_t start,std::uint64_t end) {
    if(!appendable(base) || !appendable(recording) || end<start)
        throw std::invalid_argument("invalid WAV replacement");
    auto offset=[&](std::uint64_t ticks) {
        return std::size_t(44+2*std::min<std::uint64_t>((ticks*54+62)/125,(base.size()-44)/2));
    };
    const auto first=offset(start),last=offset(end);
    if(recording.size()-44>CassetteDevice::maxImageBytes-first-(base.size()-last))
        throw std::length_error("WAV recording exceeds image size limit");
    Bytes bytes(base.begin(),base.begin()+first);
    bytes.insert(bytes.end(),recording.begin()+44,recording.end());
    bytes.insert(bytes.end(),base.begin()+last,base.end());
    for(unsigned j=0;j<4;++j) {
        bytes[4+j]=BYTE((bytes.size()-8)>>(8*j));
        bytes[40+j]=BYTE((bytes.size()-44)>>(8*j));
    }
    return bytes;
}
inline Bytes encode(const Words& words) {
    // 48 kHz mono signed 16-bit PCM, bipolar square wave, -6 dBFS.
    constexpr std::uint64_t rate=48000;
    std::uint64_t ticks=0;
    for(auto w:words)ticks+=w&0x7fff;
    const auto count=[&](std::uint64_t t) {
        // 9 us * 48 kHz = 54/125 samples per tick.
        return (t*54+62)/125;
    };
    const auto frames=count(ticks);
    if(frames>(CassetteDevice::maxImageBytes-44)/2)
        throw std::length_error("WAV recording exceeds image size limit");
    Bytes b;b.reserve(44+std::size_t(frames)*2);
    tag(b,"RIFF");append32(b,std::uint32_t(36+frames*2));tag(b,"WAVE");
    tag(b,"fmt ");append32(b,16);append16(b,1);append16(b,1);
    append32(b,rate);append32(b,rate*2);append16(b,2);append16(b,16);
    tag(b,"data");append32(b,std::uint32_t(frames*2));
    ticks=0;std::uint64_t previous=0;
    for(auto w:words) {
        ticks+=w&0x7fff;
        const auto next=count(ticks);
        for(auto i=previous;i<next;++i)append16(b,(w&0x8000)?0x4000:0xc000);
        previous=next;
    }
    return b;
}
}
