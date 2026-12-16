#pragma once
#include "portable_types.h"
#include <array>
#include <cstdint>
#include <stdexcept>

// MC6840 state belongs to the main board, not the optional main CPU card.
// The 6809 adapter retains register decoding and clock stepping for now.
class Ptm6840 {
public:
    struct Channel {
        BYTE control=0;
        WORD latch=0;
        std::uint32_t counter=0;
        bool running=false;
    };
    void reset() {
        channels.fill(Channel{});
        status=0;
        acknowledgedChannels=0;
        latchHigh.fill(0);
        counterLowLatch.fill(0);
        resetTimebase();
    }
    bool irqRequest() const {
        for(unsigned i=0;i<channels.size();++i) {
            const BYTE bit=static_cast<BYTE>(1u<<i);
            if((status&bit)!=0 && (channels[i].control&0x40)!=0 &&
               (acknowledgedChannels&bit)==0)
                return true;
        }
        return false;
    }
    void refreshIrq() {
        bool active=false;
        for(unsigned i=0;i<channels.size();++i)
            active |= (status&(1u<<i))!=0 && (channels[i].control&0x40)!=0;
        if(active)status|=0x80;
        else status&=0x7f;
    }
    // Match the FM-11 reference clock sources. Keep fractional phase
    // independently for each timer, including mixed clock selections.
    static constexpr std::uint64_t externalHz=9700, internalHz=1940000;
    static constexpr std::uint64_t phaseUnit=1000000000ULL;
    std::uint64_t clockHz(unsigned i) const {
        return (channels[i].control&2)?internalHz:externalHz;
    }
    void resetTimebase() {phase_.fill(0);}
    void advanceChannel(unsigned i,std::uint64_t ticks) {
        auto& ch=channels[i];
        if(!ch.running || ticks==0)return;
        if(ticks<ch.counter) {
            ch.counter-=static_cast<std::uint32_t>(ticks);
            return;
        }
        const auto remaining=ticks-ch.counter;
        status|=static_cast<BYTE>(1u<<i);
        acknowledgedChannels&=static_cast<BYTE>(~(1u<<i));
        const bool continuous=(ch.control&0x28)==0;
        if(continuous) {
            const std::uint64_t period=ch.latch==0?0x10000u:ch.latch;
            ch.counter=static_cast<std::uint32_t>(period-(remaining%period));
        } else {
            ch.counter=0;
            ch.running=false;
        }
    }
    // Raw input ticks are retained for direct controller tests.
    void advance(std::uint64_t ticks) {
        for(unsigned i=0;i<channels.size();++i)advanceChannel(i,ticks);
        refreshIrq();
    }
    // Elapsed time expressed as units of 1/denominator seconds.
    // Split before multiplying; retain sub-tick phase across clock domains.
    void advanceElapsed(std::uint64_t units,std::uint64_t denominator,unsigned mask=7) {
        if(!denominator || denominator>phaseUnit)
            throw std::invalid_argument("invalid PTM time denominator");
        const auto whole=units/denominator;
        const auto remainder=units%denominator;
        if(whole>UINT64_MAX/internalHz)
            throw std::overflow_error("PTM time interval too large");
        for(unsigned i=0;i<channels.size();++i) {
            if(!(mask&(1u<<i)))continue;
            const auto hz=clockHz(i);
            const auto scaled=remainder*hz;
            const auto fraction=(scaled%denominator)*phaseUnit/denominator;
            const auto phase=phase_[i]+fraction;
            const auto extra=scaled/denominator+phase/phaseUnit;
            if(whole*hz>UINT64_MAX-extra)
                throw std::overflow_error("PTM time interval too large");
            phase_[i]=phase%phaseUnit;
            advanceChannel(i,whole*hz+extra);
        }
        refreshIrq();
    }
    BYTE read(BYTE port) {
        if(port==0x38)return 0;
        if(port==0x39) {
            const BYTE result=status;
            // Acknowledge only channels currently pending. An expiry
            // on another channel must not reassert a previously serviced
            // interrupt whose status flag is still latched.
            acknowledgedChannels|=static_cast<BYTE>(status&0x07);
            refreshIrq();
            return result;
        }
        // Only the three timer channels ($3A-$3F) have counters.
        // Guard before unsigned subtraction to avoid wraparound.
        if(port<0x3a || port>0x3f)return 0xff;
        const unsigned index=static_cast<unsigned>(port-0x3a)/2;
        auto& ch=channels[index];
        status&=static_cast<BYTE>(~(1u<<index));
        acknowledgedChannels&=static_cast<BYTE>(~(1u<<index));
        refreshIrq();
        const WORD value=static_cast<WORD>(ch.counter);
        if((port&1)==0)counterLowLatch[index]=static_cast<BYTE>(value);
        return (port&1)?counterLowLatch[index]:static_cast<BYTE>(value>>8);
    }
    void write(BYTE port,BYTE value) {
        if(port==0x38 || port==0x39) {
            const unsigned index=port==0x39?1:((channels[1].control&1)?0:2);
            if((channels[index].control^value)&2)phase_[index]=0;
            channels[index].control=value;
            if(index==0 && (value&1)) {
                reset();
                channels[0].control=1;
            } else {
                status&=static_cast<BYTE>(~(1u<<index));
                acknowledgedChannels&=static_cast<BYTE>(~(1u<<index));
                const BYTE mode=value&0x38;
                if(mode==0x10 || mode==0x30) {
                    auto& ch=channels[index];
                    ch.counter=ch.latch==0?0x10000u:ch.latch;
                    ch.running=true;
                }
            }
            refreshIrq();
            return;
        }
        if(port<0x3a || port>0x3f)return;
        const unsigned index=static_cast<unsigned>(port-0x3a)/2;
        if((port&1)==0)latchHigh[index]=value;
        else {
            auto& ch=channels[index];
            ch.latch=static_cast<WORD>((static_cast<WORD>(latchHigh[index])<<8)|value);
            ch.counter=ch.latch==0?0x10000u:ch.latch;
            ch.running=true;
            status&=static_cast<BYTE>(~(1u<<index));
            acknowledgedChannels&=static_cast<BYTE>(~(1u<<index));
            refreshIrq();
        }
    }
    // An explicit phase is accepted for legacy deterministic tests.
    // Normal callers use the channel's own fractional clock phase.
    std::uint64_t channelDeadline(unsigned i,std::uint64_t phase) const {
        const auto hz=clockHz(i);
        const auto elapsed=phase==UINT64_MAX?phase_[i]:phase;
        return (std::uint64_t(channels[i].counter)*phaseUnit-elapsed+hz-1)/hz;
    }
    std::uint64_t nextEventNanoseconds(std::uint64_t phase=UINT64_MAX) const {
        std::uint64_t soonest=UINT64_MAX;
        for(unsigned i=0;i<channels.size();++i) {
            const auto& ch=channels[i];
            if(!ch.running || !ch.counter)continue;
            const auto ns=channelDeadline(i,phase);
            if(ns<soonest)soonest=ns;
        }
        return soonest;
    }
    // Schedule only expiries that can assert a new IRQ. A status-read
    // acknowledgement re-arms a continuous timer's next deadline.
    std::uint64_t nextIrqEventNanoseconds(std::uint64_t phase=UINT64_MAX,unsigned mask=7) const {
        std::uint64_t soonest=UINT64_MAX;
        for(unsigned i=0;i<channels.size();++i) {
            const auto& ch=channels[i];
            const auto bit=static_cast<BYTE>(1u<<i);
            if(!(mask&bit))continue;
            if(!ch.running || !ch.counter || !(ch.control&0x40))continue;
            if((status&bit) && !(acknowledgedChannels&bit))continue;
            const auto ns=channelDeadline(i,phase);
            if(ns<soonest)soonest=ns;
        }
        return soonest;
    }
    std::array<Channel,3> channels{};
    std::array<BYTE,3> latchHigh{};
    std::array<BYTE,3> counterLowLatch{};
    BYTE status=0;
    BYTE acknowledgedChannels=0;
private:
    std::array<std::uint64_t,3> phase_{};
};
