#pragma once
#include "Fm11SerialClock.h"
#include <algorithm>
#include <array>
#include <string>

namespace fm11 {
// Show the reference x16 rates without duplicating the hardware table.
// The stored value is always SW4..8, never the baud rate or menu index.
inline std::string serialDipBaudCaption(unsigned dip,const char* derived,
                                        const char* unsupported) {
    const auto rate=Fm11SerialClock::asyncLineBaud(dip,0x4e);
    std::string caption=std::to_string(dip)+" (";
    if(!rate)return caption+unsupported+")";
    caption+=std::to_string(rate)+"bps";
    if(!Fm11SerialClock::lookup(dip).baud16)
        caption+=std::string(", ")+derived;
    return caption+")";
}

// Put implemented async rates first, sorted by speed. Keep all raw
// switch settings selectable for configuration compatibility; those
// with no supported async clock follow in numerical order.
inline const std::array<unsigned,Fm11SerialClock::settings.size()>& serialDipBaudMenuOrder() {
    static const auto order=[] {
        std::array<unsigned,Fm11SerialClock::settings.size()> entries{};
        for(unsigned i=0;i<entries.size();++i)entries[i]=i;
        std::sort(entries.begin(),entries.end(),[](unsigned a,unsigned b) {
            const auto ra=Fm11SerialClock::asyncLineBaud(a,0x4e);
            const auto rb=Fm11SerialClock::asyncLineBaud(b,0x4e);
            if(ra==rb)return a<b;
            if(!ra)return false;
            if(!rb)return true;
            return ra<rb;
        });
        return entries;
    }();
    return order;
}
}
