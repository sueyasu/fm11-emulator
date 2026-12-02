#pragma once
#include <array>
#include <algorithm>
#include <chrono>
#include <deque>
#include <functional>
#include <utility>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>

// FM-11 v128 MainCpu::BeepSound: two independent gates, pitch
// sampled from PTM channel 1 on each start. A softened, band-limited
// square lead approximates GM program 80 without a host MIDI synth.
class BeeperDevice {
public:
    void reset() {
        std::lock_guard<std::mutex> g(mutex_);
        const bool previous=audioPendingLocked();
        voices_={};
        for(auto& q:deferred_)q.clear();
        count_=0;
        notifyAudioChange(previous);
    }
    void setPtmCount(unsigned count) {
        std::lock_guard<std::mutex> g(mutex_);
        count_=count;
    }
    void writeControl(std::uint8_t value) {gate(0,(value&0x80)!=0);}
    void gate(unsigned channel,bool on) {
        std::lock_guard<std::mutex> g(mutex_);
        const bool previous=audioPendingLocked();
        auto& v=voices_.at(channel);
        // A gate can close before a lazily opened SDL device has rendered
        // its first sample. Retain only that unrendered pulse, separately
        // from the guest-visible live gate. Bound stale audio after a stall.
        if(audioObserver_ && v.hz!=0 && v.age==0) {
            const double seconds=std::chrono::duration<double>(
                Clock::now()-v.started).count();
            auto& q=deferred_[channel];
            if(seconds>0 && q.size()<32)
                q.push_back({v,std::min(seconds,0.25)});
        }
        v={};
        if(on && count_) {
            double d=count_;
            unsigned velocity=90;
            while(d<288.0){d*=2.0;velocity-=5;}
            const int note=static_cast<int>(-17.31*std::log(d)+202.28);
            if(note>=0 && note<128) {
                v.hz=440.0*std::pow(2.0,(note-69)/12.0);
                v.amplitude=static_cast<int>(5000*velocity/90);
                if(audioObserver_)v.started=Clock::now();
            }
        }
        notifyAudioChange(previous);
    }
    // The frontend observer must only enqueue a wake notification. It
    // runs under the device mutex, never opens/closes an audio device.
    void setAudioObserver(std::function<void()> observer) {
        std::lock_guard<std::mutex> g(mutex_);
        audioObserver_=std::move(observer);
        if(!audioObserver_) {
            for(auto& q:deferred_)q.clear();
        } else {
            for(auto& v:voices_)if(v.hz!=0 && v.age==0)v.started=Clock::now();
            if(audioPendingLocked())audioObserver_();
        }
    }
    bool audioPending() const {
        std::lock_guard<std::mutex> g(mutex_);
        return audioPendingLocked();
    }
    bool active() const {
        std::lock_guard<std::mutex> g(mutex_);
        return voices_[0].hz!=0 || voices_[1].hz!=0;
    }
    bool active(unsigned channel) const {
        std::lock_guard<std::mutex> g(mutex_);
        return voices_.at(channel).hz!=0;
    }
    double frequency(unsigned channel) const {
        std::lock_guard<std::mutex> g(mutex_);
        return voices_.at(channel).hz;
    }
    void renderMono(std::int16_t* samples,std::size_t count,unsigned rate) {
        std::lock_guard<std::mutex> g(mutex_);
        const bool previous=audioPendingLocked();
        if(!previous || !rate) {
            std::fill_n(samples,count,std::int16_t{0});
            return;
        }
        for(std::size_t i=0;i<count;++i) {
            double sample=0;
            for(unsigned ch=0;ch<voices_.size();++ch) {
                auto& q=deferred_[ch];
                if(!q.empty()) {
                    auto& pulse=q.front();
                    sample+=renderVoice(pulse.voice,rate);
                    pulse.remaining-=1.0/rate;
                    if(pulse.remaining<=0)q.pop_front();
                } else sample+=renderVoice(voices_[ch],rate);
            }
            samples[i]=static_cast<std::int16_t>(sample);
        }
        notifyAudioChange(previous);
    }
private:
    using Clock=std::chrono::steady_clock;
    struct Voice {
        double hz=0,phase=0,age=0;
        int amplitude=0;
        Clock::time_point started{};
    };
    struct DeferredVoice {Voice voice;double remaining;};
    bool audioPendingLocked() const {
        return voices_[0].hz!=0 || voices_[1].hz!=0 ||
               !deferred_[0].empty() || !deferred_[1].empty();
    }
    void notifyAudioChange(bool previous) {
        if(audioObserver_ && previous!=audioPendingLocked())audioObserver_();
    }
    static double renderVoice(Voice& v,unsigned rate) {
        if(v.hz==0)return 0;
        // Keep the existing softened square-lead waveform and envelope.
        constexpr double tau=6.2831853071795864769;
        const double theta=tau*v.phase;
        double wave=std::sin(theta);
        if(3*v.hz<0.45*rate)wave+=0.23*std::sin(3*theta);
        if(5*v.hz<0.45*rate)wave+=0.075*std::sin(5*theta);
        if(7*v.hz<0.45*rate)wave+=0.025*std::sin(7*theta);
        const double attack=v.age<0.003?v.age/0.003:1.0;
        const double settle=v.age<0.035?1.0-0.18*v.age/0.035:0.82;
        const double sample=v.hz<0.45*rate?v.amplitude*attack*settle*wave:0;
        v.age+=1.0/rate;
        v.phase+=v.hz/rate;
        v.phase-=std::floor(v.phase);
        return sample;
    }
    std::array<std::deque<DeferredVoice>,2> deferred_{};
    std::function<void()> audioObserver_;
    mutable std::mutex mutex_;
    std::array<Voice,2> voices_{};
    unsigned count_=0;
};
