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
        WORD latch=0xffff;
        // Remaining input ticks until timeout, including the zero count.
        std::uint32_t counter=65536;
        WORD loaded=0xffff;
        bool running=false;
        bool output=false;
        bool shotDone=false;
    };
    void reset() {
        channels.fill(Channel{});
        channels[0].control=1; // hardware RESET holds the counters preset
        status=0;
        acknowledgedChannels=0;
        msbBuffer=0;
        lsbBuffer=0;
        resetTimebase();
    }
    bool irqRequest() const {
        for(unsigned i=0;i<channels.size();++i)
            if((status&(1u<<i)) && (channels[i].control&0x40))return true;
        return false;
    }
    void refreshIrq() {
        if(irqRequest())status|=0x80;
        else status&=0x7f;
    }
    // PTMCLK = 4.9152 MHz / 256 (schematic); E is provisional, inferred
    // from the F-BASIC pitch table, independent of CPU execution speed.
    static constexpr std::uint64_t externalHz=19200, internalHz=1940000;
    static constexpr std::uint64_t phaseUnit=1000000000ULL;
    std::uint64_t clockHz(unsigned i) const {
        auto hz=(channels[i].control&2)?internalHz:externalHz;
        return i==2 && (channels[i].control&1)?hz/8:hz;
    }
    static bool synthesis(const Channel& ch) {return !(ch.control&8);}
    static std::uint32_t period(const Channel& ch,WORD value) {
        if(ch.control&4)
            return (unsigned(value>>8)+1)*(unsigned(value&255)+1);
        return unsigned(value)+1;
    }
    bool heldReset() const {return channels[0].control&1;}
    void resetTimebase() {phase_.fill(0);}
    void preset(unsigned i) {
        auto& ch=channels[i];
        ch.loaded=ch.latch;
        ch.counter=period(ch,ch.loaded);
        ch.running=!heldReset() && synthesis(ch);
        ch.output=false;
        ch.shotDone=false;
        status&=static_cast<BYTE>(~(1u<<i));
        acknowledgedChannels&=static_cast<BYTE>(~(1u<<i));
    }
    void advanceChannel(unsigned i,std::uint64_t ticks) {
        auto& ch=channels[i];
        if(!ch.running || !ticks)return;
        if(ticks<ch.counter) {
            ch.counter-=static_cast<std::uint32_t>(ticks);
            return;
        }
        const auto remaining=ticks-ch.counter;
        status|=static_cast<BYTE>(1u<<i);
        // A timeout after a status read requires a fresh status read.
        acknowledgedChannels&=static_cast<BYTE>(~(1u<<i));
        ch.loaded=ch.latch;
        const auto p=period(ch,ch.loaded);
        const auto expiries=1+remaining/p;
        // In single-shot mode only the output is single-shot: the
        // counter and interrupt generation continue to recycle.
        if(ch.control&0x20) {ch.shotDone=true;ch.output=false;}
        else if(expiries&1)ch.output=!ch.output;
        ch.counter=static_cast<std::uint32_t>(p-remaining%p);
    }
    // Visible counter state, including the dual 8-bit cascaded countdown.
    static WORD visibleCounter(const Channel& ch) {
        const unsigned left=ch.counter?ch.counter-1:0;
        if(!(ch.control&4))return static_cast<WORD>(left);
        const unsigned lowPeriod=unsigned(ch.loaded&255)+1;
        return static_cast<WORD>((left/lowPeriod)<<8 | left%lowPeriod);
    }
    double toneHz() const {
        const auto& ch=channels[0];
        // FM-11 audio uses the continuous synthesis modes, not pulse
        // measurement modes or a single-shot transient.
        if(!ch.running || !(ch.control&0x80) || (ch.control&0x28))return 0;
        return double(clockHz(0))/(period(ch,ch.loaded)*(ch.control&4?1.0:2.0));
    }
    double toneDuty() const {
        const auto& ch=channels[0];
        if(!(ch.control&4))return 0.5;
        return double(ch.loaded&255)/period(ch,ch.loaded);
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
            acknowledgedChannels|=static_cast<BYTE>(status&7);
            return status; // status read alone does NOT release IRQ
        }
        if(port<0x3a || port>0x3f)return 0xff;
        if(port&1)return lsbBuffer; // one common LSB buffer
        const unsigned index=(port-0x3a)/2;
        const auto bit=static_cast<BYTE>(1u<<index);
        if(acknowledgedChannels&bit) {
            status&=static_cast<BYTE>(~bit);
            acknowledgedChannels&=static_cast<BYTE>(~bit);
        }
        const WORD value=visibleCounter(channels[index]);
        lsbBuffer=static_cast<BYTE>(value);
        refreshIrq();
        return static_cast<BYTE>(value>>8);
    }
    void write(BYTE port,BYTE value) {
        if(port==0x38 || port==0x39) {
            const unsigned index=port==0x39?1:((channels[1].control&1)?0:2);
            const bool wasReset=heldReset();
            auto& ch=channels[index];
            const BYTE old=ch.control;
            ch.control=value;
            if((old^value)&BYTE(index==2?3:2))phase_[index]=0;
            if(index==0 && heldReset()) {
                for(unsigned i=0;i<3;++i)preset(i);
                resetTimebase();
            } else if(wasReset && !heldReset()) {
                for(unsigned i=0;i<3;++i)preset(i);
                resetTimebase();
            } else if((old^value)&0x2c) {
                // Gates are permanently low. A synthesis mode change
                // enables the timer; comparison modes have no gate edge.
                preset(index);
            }
            refreshIrq();
            return;
        }
        if(port<0x3a || port>0x3f)return;
        const unsigned index=(port-0x3a)/2;
        if(!(port&1))msbBuffer=value;
        else {
            auto& ch=channels[index];
            ch.latch=static_cast<WORD>((WORD(msbBuffer)<<8)|value);
            status&=static_cast<BYTE>(~(1u<<index));
            acknowledgedChannels&=static_cast<BYTE>(~(1u<<index));
            // Mode bit 4 selects deferred reload on timeout/reset.
            if(heldReset() || !(ch.control&0x10))preset(index);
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
    // Schedule only expiries that can assert a new IRQ. A status/counter-read
    // acknowledgement re-arms a continuous timer's next deadline.
    std::uint64_t nextIrqEventNanoseconds(std::uint64_t phase=UINT64_MAX,unsigned mask=7) const {
        std::uint64_t soonest=UINT64_MAX;
        for(unsigned i=0;i<channels.size();++i) {
            const auto& ch=channels[i];
            const auto bit=static_cast<BYTE>(1u<<i);
            if(!(mask&bit))continue;
            if(!ch.running || !ch.counter || !(ch.control&0x40))continue;
            if(status&bit)continue;
            const auto ns=channelDeadline(i,phase);
            if(ns<soonest)soonest=ns;
        }
        return soonest;
    }
    Ptm6840() {reset();}
    std::array<Channel,3> channels{};
    BYTE msbBuffer=0, lsbBuffer=0;
    BYTE status=0;
    BYTE acknowledgedChannels=0;
private:
    std::array<std::uint64_t,3> phase_{};
};
