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

// One physical O1 source; BEEP (FD03W.7) and BUZON are ORed before
// gating O1. The amplifier/speaker response is approximated in audio,
// not quantized to MIDI notes. The PTM itself keeps counting when muted.
class BeeperDevice {
public:
    void reset() {
        std::lock_guard<std::mutex> g(mutex_);
        const bool before=audioPendingLocked();
        gates_={}; voice_={}; deferred_.clear();
        hz_=0; duty_=0.5;
        notifyAudioChange(before);
    }
    void setPtmTone(double hz,double duty=0.5) {
        std::lock_guard<std::mutex> g(mutex_);
        const bool before=audioPendingLocked();
        if(hz_==hz && duty_==duty)return;
        hz_=hz; duty_=duty;
        updateVoice();
        notifyAudioChange(before);
    }
    void writeControl(std::uint8_t value) {gate(0,(value&0x80)!=0);}
    void gate(unsigned channel,bool on) {
        std::lock_guard<std::mutex> g(mutex_);
        const bool before=audioPendingLocked();
        gates_.at(channel)=on;
        updateVoice();
        notifyAudioChange(before);
    }
    // Callback may only enqueue a wake notification.
    void setAudioObserver(std::function<void()> observer) {
        std::lock_guard<std::mutex> g(mutex_);
        audioObserver_=std::move(observer);
        if(!audioObserver_)deferred_.clear();
        else if(audioPendingLocked())audioObserver_();
    }
    bool audioPending() const {
        std::lock_guard<std::mutex> g(mutex_);
        return audioPendingLocked();
    }
    bool active() const {
        std::lock_guard<std::mutex> g(mutex_);
        return voice_.hz!=0;
    }
    bool active(unsigned channel) const {
        std::lock_guard<std::mutex> g(mutex_);
        return gates_.at(channel) && voice_.hz!=0;
    }
    double frequency(unsigned channel) const {
        std::lock_guard<std::mutex> g(mutex_);
        return gates_.at(channel)?voice_.hz:0;
    }
    void renderMono(std::int16_t* samples,std::size_t count,unsigned rate) {
        std::lock_guard<std::mutex> g(mutex_);
        const bool before=audioPendingLocked();
        if(!before || !rate) {std::fill_n(samples,count,std::int16_t{0});return;}
        for(std::size_t i=0;i<count;++i) {
            double sample;
            if(!deferred_.empty()) {
                auto& pulse=deferred_.front();
                sample=renderVoice(pulse.voice,rate);
                pulse.remaining-=1.0/rate;
                if(pulse.remaining<=0)deferred_.pop_front();
            } else sample=renderVoice(voice_,rate);
            samples[i]=static_cast<std::int16_t>(std::clamp(sample,-32767.0,32767.0));
        }
        notifyAudioChange(before);
    }
private:
    using Clock=std::chrono::steady_clock;
    struct Voice {
        double hz=0,duty=0.5,phase=0,age=0;
        Clock::time_point started{};
    };
    struct DeferredVoice {Voice voice;double remaining;};
    bool audioPendingLocked() const {return voice_.hz!=0 || !deferred_.empty();}
    void notifyAudioChange(bool before) {
        if(audioObserver_ && before!=audioPendingLocked())audioObserver_();
    }
    void updateVoice() {
        const double next=(gates_[0]||gates_[1]) && duty_>0 && duty_<1?hz_:0;
        if(voice_.hz==next && voice_.duty==duty_)return;
        if(voice_.hz && !next && audioObserver_ && voice_.age==0) {
            const double duration=std::chrono::duration<double>(Clock::now()-voice_.started).count();
            if(duration>0 && deferred_.size()<32)
                deferred_.push_back({voice_,std::min(duration,0.25)});
        }
        if(!voice_.hz && next) {
            voice_.age=0;
            voice_.started=Clock::now();
        }
        voice_.hz=next;voice_.duty=duty_;
    }
    static double renderVoice(Voice& v,unsigned rate) {
        if(v.hz<=0 || v.hz>=0.45*rate)return 0;
        constexpr double pi=3.14159265358979323846;
        // Band-limited AC component of the rectangular O1 waveform;
        // speaker/amplifier filtering and absolute phase are approximate.
        double wave=0;
        for(unsigned h=1;h<=15 && h*v.hz<0.45*rate;++h)
            wave+=2*std::sin(pi*h*v.duty)*std::cos(2*pi*h*(v.phase-v.duty/2))/(pi*h);
        const double sample=5000*std::min(v.age/0.003,1.0)*wave;
        v.age+=1.0/rate;v.phase+=v.hz/rate;v.phase-=std::floor(v.phase);
        return sample;
    }
    std::deque<DeferredVoice> deferred_;
    std::function<void()> audioObserver_;
    mutable std::mutex mutex_;
    std::array<bool,2> gates_{};
    Voice voice_{};
    double hz_=0,duty_=0.5;
};
