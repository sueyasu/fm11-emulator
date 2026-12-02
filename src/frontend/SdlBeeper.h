#pragma once
#include "BeeperDevice.h"
#include <SDL.h>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>

// SDL device lifetime belongs to the frontend thread. Guest and audio
// callback threads merely push a wake event on pending-audio transitions.
// No SDL audio subsystem is initialized until the guest actually beeps.
class SdlBeeper {
public:
    explicit SdlBeeper(std::shared_ptr<BeeperDevice> device)
        :device_(std::move(device)) {
        // Allocate one event type for the whole process, including resets.
        const Uint32 type=wakeEventType();
        device_->setAudioObserver([type] {
            if(type==static_cast<Uint32>(-1))return;
            SDL_Event event{};
            event.type=type;
            (void)SDL_PushEvent(&event);
        });
    }
    ~SdlBeeper() {
        device_->setAudioObserver({});
        close();
    }
    bool available() const {return id_!=0;}
    static bool isWakeEvent(const SDL_Event& event) {
        const auto type=wakeEventType();
        return type!=static_cast<Uint32>(-1) && event.type==type;
    }
    // Also called at the ordinary frontend deadline: a full SDL event
    // queue or unavailable user-event slot cannot lose a wake forever.
    void service() {
        if(failed_)return;
        if(device_->audioPending()) {
            idleSince_=Clock::time_point{};
            if(!id_)open();
        } else if(id_) {
            const auto now=Clock::now();
            if(idleSince_==Clock::time_point{})idleSince_=now;
            else if(now-idleSince_>=std::chrono::milliseconds(250))
                close();
        }
    }
    SdlBeeper(const SdlBeeper&)=delete;
    SdlBeeper& operator=(const SdlBeeper&)=delete;
private:
    using Clock=std::chrono::steady_clock;
    static Uint32 wakeEventType() {
        static const Uint32 type=SDL_RegisterEvents(1);
        return type;
    }
    void fail(const char* message) {
        std::cerr<<message<<SDL_GetError()<<"\n";
        failed_=true;
        device_->setAudioObserver({});
        close();
    }
    void open() {
        if(SDL_InitSubSystem(SDL_INIT_AUDIO)!=0) {
            fail("FM-11 audio disabled: ");
            return;
        }
        audioInitialized_=true;
        SDL_AudioSpec desired{};
        desired.freq=48000;
        desired.format=AUDIO_S16SYS;
        desired.channels=1;
        desired.samples=512;
        desired.callback=&SdlBeeper::callback;
        desired.userdata=this;
        SDL_AudioSpec obtained{};
        id_=SDL_OpenAudioDevice(nullptr,0,&desired,&obtained,0);
        if(!id_) {
            fail("FM-11 audio device unavailable: ");
            return;
        }
        sampleRate_=static_cast<unsigned>(obtained.freq);
        SDL_PauseAudioDevice(id_,0);
    }
    void close() {
        // Close joins SDL's callback before releasing its userdata or
        // shutting down the backend. No BeeperDevice lock is held here.
        if(id_) {
            SDL_CloseAudioDevice(id_);
            id_=0;
        }
        if(audioInitialized_) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            audioInitialized_=false;
        }
        idleSince_=Clock::time_point{};
    }
    static void callback(void* userdata,Uint8* stream,int length) {
        auto& self=*static_cast<SdlBeeper*>(userdata);
        self.device_->renderMono(reinterpret_cast<std::int16_t*>(stream),
                                 static_cast<std::size_t>(length)/2,
                                 self.sampleRate_);
    }
    std::shared_ptr<BeeperDevice> device_;
    SDL_AudioDeviceID id_=0;
    unsigned sampleRate_=0;
    bool audioInitialized_=false,failed_=false;
    Clock::time_point idleSince_{};
};
