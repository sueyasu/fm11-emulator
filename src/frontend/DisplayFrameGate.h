#pragma once
#include "Machine.h"
#include <array>
#include <cstdint>

// Cheap render key; no VRAM copies or pixel composition.
struct DisplayFrameState {
    std::uint64_t revision=0;
    std::array<BYTE,8> palette{};
    BYTE control=0;
    bool hasMain=false,high=false,hasAnk=false,testKanji=false;
    bool scanlines=false,paused=false,cursorVisible=false;

    static DisplayFrameState capture(const Machine& machine,bool high,
                                     bool hasAnk,bool testKanji,bool scanlines,
                                     bool paused,unsigned tick) {
        auto guard=machine.lockDisplay();
        DisplayFrameState state;
        const auto& display=machine.displaySubsystem();
        state.revision=display.videoRevision();
        state.hasMain=machine.boardCount()!=0;
        state.control=machine.mainDisplayControl();
        for(unsigned i=0;i<8;++i)state.palette[i]=machine.mainDisplayPalette(i);
        state.high=high;state.hasAnk=hasAnk;state.testKanji=testKanji;
        state.scanlines=scanlines;state.paused=paused;
        const auto columns=unsigned(display.crtcRegister(1))*2u;
        const auto rows=unsigned(display.crtcRegister(6));
        const auto cursor=display.textCursor();
        const unsigned delta=(cursor.offset-display.textStartAddress())&4095u;
        state.cursorVisible=hasAnk && !testKanji &&
            (!state.hasMain || (state.control&3u)!=0) &&
            columns>0 && columns<=160 && rows>0 && rows<=100 &&
            (delta&1u)==0 && delta/2u/columns<rows && cursor.visible(tick);
        return state;
    }

    bool operator==(const DisplayFrameState& other) const {
        return revision==other.revision && palette==other.palette &&
            control==other.control && hasMain==other.hasMain &&
            high==other.high && hasAnk==other.hasAnk &&
            testKanji==other.testKanji && scanlines==other.scanlines &&
            paused==other.paused && cursorVisible==other.cursorVisible;
    }
};

class DisplayFrameGate {
public:
    bool needsFrame(const DisplayFrameState& state,bool force=false) const {
        return force || !valid_ || !(state==last_);
    }
    void presented(const DisplayFrameState& state) {last_=state;valid_=true;}
private:
    DisplayFrameState last_{};
    bool valid_=false;
};
