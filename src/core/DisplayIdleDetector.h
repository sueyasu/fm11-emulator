#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <chrono>

// Repeated-state detector. No guest state is modified by observation.
// Register snapshots and read fingerprints confirm 16 iterations.
// Candidates are heuristic, not proof of safe suspension.
class DisplayIdleDetector {
public:
    static constexpr unsigned maxPeriod=128, confirmations=16;
    struct State {
        std::array<std::uint16_t,13> registers{};
        std::uint64_t reads=0;
        bool operator==(const State& o) const {
            return registers==o.registers && reads==o.reads;
        }
    };
    enum class Mode { Off, Auto, Heuristic };
    struct Sample {
        std::uint64_t instructions=0,candidateInstructions=0;
        std::uint64_t matches=0,unsafe=0,busy=0,events=0;
        std::uint64_t sleeps=0,sleepNs=0,eventWakes=0,otherWakes=0;
        std::uint16_t pc=0;
        unsigned period=0,repeats=0;
    };
    void invalidate() {
        size_=0; period_=0; run_=0; next_=0; confirmed_=false;
        delayUs_=100; rescan_=0;
    }
    void observe(const State& state,bool eligible,bool unsafe,bool event) {
        ++sample_.instructions;
        if(unsafe)++sample_.unsafe;
        if(!eligible)++sample_.busy;
        if(event)++sample_.events;
        if(!eligible || unsafe || event) {invalidate();return;}
        if(period_) {
            if(state==history_[next_]) {
                next_=(next_+1)%period_;
                if(rescan_)--rescan_;
                if(run_<confirmations*period_)++run_;
                if(run_>=confirmations*period_) {
                    ++sample_.candidateInstructions;
                    if(run_==confirmations*period_ && !confirmed_)++sample_.matches;
                    confirmed_=true;
                    sample_.pc=history_[0].registers[0];
                    sample_.period=period_;
                    sample_.repeats=confirmations;
                }
                return;
            }
            invalidate();
        }
        // Compare against recent boundaries, newest first; retain the
        // entire proposed period and verify subsequent states exactly.
        for(unsigned n=1;n<=size_;++n) {
            if(state==history_[size_-n]) {
                for(unsigned i=0;i<n;++i)history_[i]=history_[size_-n+i];
                period_=n;next_=1%n;run_=1;confirmed_=false;
                return;
            }
        }
        if(size_==maxPeriod) {
            for(unsigned i=1;i<size_;++i)history_[i-1]=history_[i];
            --size_;
        }
        history_[size_++]=state;
    }
    bool canPark() const {return confirmed_ && !rescan_;}
    std::chrono::microseconds parkDelay() const {return std::chrono::microseconds(delayUs_);}
    // An external event requires full reconfirmation; after a timeout,
    // execute at least one complete observed period before another sleep.
    void finishPark(std::chrono::nanoseconds elapsed,bool event,bool timedOut) {
        ++sample_.sleeps;
        sample_.sleepNs+=static_cast<std::uint64_t>(elapsed.count());
        if(event)++sample_.eventWakes;
        else if(!timedOut)++sample_.otherWakes;
        if(event || !timedOut)invalidate();
        else {rescan_=period_;delayUs_=std::min(1000u,delayUs_*2);}
    }
    Sample take() {auto s=sample_;sample_={};return s;}
private:
    std::array<State,maxPeriod> history_{};
    unsigned size_=0,period_=0,run_=0,next_=0;
    bool confirmed_=false;
    unsigned delayUs_=100,rescan_=0;
    Sample sample_{};
};
