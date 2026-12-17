#pragma once
#include "portable_types.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <functional>
#include <algorithm>
#include <utility>
#include <mutex>
#include <atomic>
#include <memory>

// Main-board display/sub-CPU memory. I/O and display scanout are deliberately
// not decoded yet: the reference map still labels those regions tentative.
class DisplaySubsystem {
public:
    static constexpr std::size_t kVramSize=0x8000;
    static constexpr std::size_t kPhysicalVramSize=0x30000; // 192 KiB
    static constexpr std::size_t kVramWindows=kPhysicalVramSize/kVramSize;
    static constexpr std::size_t kRamSize=0x2000;
    static constexpr std::size_t kRomSize=0x5000;
    using RomImage=std::array<BYTE,kRomSize>;
    static constexpr std::size_t kAnkRomSize=0x1000;
    static constexpr std::size_t kKanjiRomSize=0x20000;
    using AnkRomImage=std::array<BYTE,kAnkRomSize>;
    using KanjiRomImage=std::array<BYTE,kKanjiRomSize>;
    struct IoWriteTrace {std::uint16_t address; BYTE value; std::uint16_t pc=0; bool fromCpu=false;};
    using IoWriteObserver=std::function<void(IoWriteTrace)>;
    using Afe0ReadObserver=std::function<void(BYTE,std::uint16_t)>;
    using KeyboardReadObserver=std::function<void(std::uint16_t,BYTE,std::uint16_t)>;
    struct VideoSnapshot {
        std::array<BYTE,kVramSize> vram;
        BYTE flags;
        std::uint64_t revision;
    };

    void reset() {
        if(beeperSink_)beeperSink_(false);
        haltRequested_=false;
        busy_=true;
        fd05BusyLatch_=true;
        // Reset also changes CRTC, page and cursor state.
        markVideoChanged();
        videoFlags_=0;
        vsyncCount_=0;
        vsyncMode_=0;
        vsyncStatus_=0x40;
        subIoRam_.fill(0);
        kanjiSelectHigh_=kanjiSelectLow_=0;
        kanjiStart_=0;
        kanjiSelectedBank_=0;
        kanjiLeft_=kanjiRight_=32;
        kanjiSelectCount_.store(0,std::memory_order_relaxed);
        kanjiLeftReadCount_.store(0,std::memory_order_relaxed);
        kanjiRightReadCount_.store(0,std::memory_order_relaxed);
        rtcRegisters_.fill(0);
        subFirqLatch_=keyboardStatusLatch_=keyboardDataLatch_=0;
        {
            std::lock_guard<std::mutex> lock(keyQueueMutex_);
            keyHead_=keyTail_=0;
            keyboardRecognitionPending_=false;
        }
        nmiMask_=true;
        subIrq_=false;
        ioRam_.fill(0);
        for(auto& value:subEvents_)value.store(0);
        gvuEnabled_=false;
        gvuPage_=gvuPlane_=gvuOffset_=gvdPage_=0;
        graphicsDisplayOptions_=0x47;
        graphicsDisplayConfigured_=false;
        gvuControl_=gvuAddressHigh_=0;
        displayAddress_=0;displayAddressHigh_=0;crtcIndex_=0;
        textStartAddress_=crtcStartAddress_=0;
        lightPenContact_=lightPenOddCell_=false;
        crtcRegisters_.fill(0);
        // ROM contents and display memory survive a CPU reset. Hardware
        // power-on clearing is a separate future operation.
    }
    void requestHalt() {haltRequested_=true;fd05BusyLatch_=true;}
    void releaseHalt() {haltRequested_=false;}
    bool haltRequested() const {return haltRequested_;}

    // Compatible firmware reserves EFF0..FFEF for a copy of the
    // configured ANK ROM. Stock ROMs have no marker and are untouched.
    // Copy at image-load time, never intercept guest drawing commands.
    void loadRom(const RomImage& image) {rom_=image;syncCompatibleAnk();}
    void loadAnkRom(const AnkRomImage& image) {
        ankRom_=image;
        syncCompatibleAnk();
        markVideoChanged();
    }
    void syncCompatibleAnk() {
        constexpr std::array<BYTE,8> marker{{'F','M','1','1','A','N','K','1'}};
        constexpr std::size_t pos=0xefe8-0xb000;
        if(std::equal(marker.begin(),marker.end(),rom_.begin()+pos))
            std::copy(ankRom_.begin(),ankRom_.end(),rom_.begin()+pos+marker.size());
    }
    // Optional compatible-ROM metadata at EFE0. Zero means that the
    // firmware has not opted in. Never identify idle loops in stock ROMs.
    std::uint16_t compatibleIdlePc() const {
        constexpr std::array<BYTE,6> marker{{'F','M','1','1','I','1'}};
        constexpr std::array<BYTE,8> ankMarker{{'F','M','1','1','A','N','K','1'}};
        constexpr std::size_t pos=0xefe0-0xb000;
        if(!std::equal(marker.begin(),marker.end(),rom_.begin()+pos) ||
           !std::equal(ankMarker.begin(),ankMarker.end(),rom_.begin()+pos+8))
            return 0;
        const auto pc=static_cast<std::uint16_t>((unsigned(rom_[pos+6])<<8)|rom_[pos+7]);
        // The designated instruction is an ordinary backward BRA in ROM.
        if(pc<0xb000 || pc>=0xefe0-1 || rom_[pc-0xb000]!=0x20)return 0;
        const auto disp=rom_[pc-0xb000+1];
        if(disp<0x80 || int(pc)+2+int(disp)-256<0xb000)return 0;
        return pc;
    }
    void loadKanjiRom(const KanjiRomImage& image) {kanjiRom_=image;markVideoChanged();}
    void loadKanji2Rom(const KanjiRomImage& image) {
        if(!kanji2Rom_)kanji2Rom_=std::make_unique<KanjiRomImage>();
        *kanji2Rom_=image;
        markVideoChanged();
    }
    bool kanji2Installed() const {return static_cast<bool>(kanji2Rom_);}
    BYTE ankGlyphRow(BYTE character,unsigned row) const {
        return ankRom_.at(std::size_t(character)*16+row);
    }
    BYTE kanjiRomByte(std::size_t offset) const {return kanjiRom_.at(offset);}
    // Guest-originated Kanji port activity, safe for asynchronous SDL
    // diagnostic sampling without holding the display CPU's bus lock.
    struct KanjiStatistics {
        std::uint64_t selections=0,leftReads=0,rightReads=0;
    };
    KanjiStatistics kanjiStatistics() const {
        return {
            kanjiSelectCount_.load(std::memory_order_relaxed),
            kanjiLeftReadCount_.load(std::memory_order_relaxed),
            kanjiRightReadCount_.load(std::memory_order_relaxed)
        };
    }
    BYTE textByte(std::size_t offset) const {return ram_.at(offset&0x0fffu);}
    // Diagnostic observer for sub-CPU writes to the undecoded A000-BFFF
    // aperture and known sub-I/O latches. Observation is non-invasive:
    // attaching an observer never changes readback or register side effects.
    void setIoWriteObserver(IoWriteObserver observer) {ioWriteObserver_=std::move(observer);}
    void clearIoWriteObserver() {ioWriteObserver_={};}
    void setAfe0ReadObserver(Afe0ReadObserver fn) {afe0ReadObserver_=std::move(fn);}
    void setKeyboardReadObserver(KeyboardReadObserver fn) {keyboardReadObserver_=std::move(fn);}
    void beginCpuInstruction(std::uint16_t pc) {tracePc_=pc;traceCpu_=true; if(vsyncCount_>0)--vsyncCount_;}
    void endCpuInstruction() {traceCpu_=false;}
    // Hardware-produced latches; CPU writes to these addresses do not set them.
    void signalSubFirq(BYTE status) {subFirqLatch_=status;}
    void setKeyboardLatches(BYTE status,BYTE data) {
        keyboardStatusLatch_=status;keyboardDataLatch_=data;
    }
    // Queue keyboard input for interrupt-driven delivery.
    void enqueueKeyCode(std::uint16_t code) {
        // SDL input and the future display-CPU worker may run concurrently.
        // Only the producer/consumer queue is protected here; sub-CPU IRQ
        // latches remain owned by the emulation thread until stage 3.
        std::lock_guard<std::mutex> lock(keyQueueMutex_);
        const auto next=(keyTail_+1)%keyQueue_.size();
        if(next!=keyHead_) {keyQueue_[keyTail_]=code;keyTail_=next;}
    }
    // Host light-pen input at a visible character cell (zero-based).
    // Caller holds the display bus lock. Two adjacent cells share one
    // CRTC MA; AFE6 bit 1 supplies the remaining address bit.
    // A press or a change in the latched cell requests a sub-CPU FIRQ.
    // Release (including outside the active grid) retains the last address.
    bool setLightPen(bool pressed,unsigned column=0,unsigned row=0) {
        const unsigned columns=unsigned(crtcRegisters_[1])*2u;
        const unsigned rows=crtcRegisters_[6];
        if(!pressed || column>=columns || row>=rows) {
            const bool changed=lightPenContact_;
            lightPenContact_=false;
            return changed;
        }
        const unsigned ma=(crtcStartAddress_+row*unsigned(crtcRegisters_[1])+
                           column/2u)&0x3fffu;
        const bool odd=(column&1u)!=0;
        const bool changed=!lightPenContact_ || lightPenOddCell_!=odd ||
            crtcRegisters_[16]!=BYTE(ma>>8) || crtcRegisters_[17]!=BYTE(ma);
        lightPenContact_=true;
        lightPenOddCell_=odd;
        crtcRegisters_[16]=BYTE(ma>>8);
        crtcRegisters_[17]=BYTE(ma);
        if(changed)subFirqLatch_|=0x80;
        return changed;
    }
    // A host pointer marks the optical target, not the delayed CRTC
    // capture. F-BASIC V5 initializes its 40/80-column correction to
    // 8/9 character cells respectively. Model this observed ABI at the
    // pointer-to-device boundary, not in either guest ROM or raw latch API.
    // Wrap at the visible raster's end; actual beam/blanking timing has
    // not been measured on physical hardware.
    bool setPointerLightPen(bool pressed,unsigned column=0,unsigned row=0) {
        const unsigned columns=unsigned(crtcRegisters_[1])*2u;
        const unsigned rows=crtcRegisters_[6];
        if(!pressed || column>=columns || row>=rows)
            return setLightPen(false);
        const unsigned delay=columns==40?8u:columns==80?9u:0u;
        const unsigned cell=(row*columns+column+delay)%(columns*rows);
        return setLightPen(true,cell%columns,cell/columns);
    }
    // The system board selects one interrupt destination for the keyboard.
    // These callbacks run under the display bus lock, like the sub I/O.
    void setKeyboardRouting(std::function<bool()> mainSelected,
                            std::function<bool()> mainBusy,
                            std::function<void(std::uint16_t)> mainInput,
                            std::function<void()> breakInput) {
        mainKeySelected_=std::move(mainSelected);
        mainKeyBusy_=std::move(mainBusy);
        mainKeyInput_=std::move(mainInput);
        breakInput_=std::move(breakInput);
    }
    void processKeyCode() const {
        std::lock_guard<std::mutex> lock(keyQueueMutex_);
        const bool main=mainKeySelected_ && mainKeySelected_();
        if(!keyboardRecognitionPending_ && keyHead_==keyTail_)return;
        // A connected keyboard's power-on recognition precedes host
        // keystrokes, even if a key was queued during ROM initialization.
        const auto code=keyboardRecognitionPending_?std::uint16_t{0x0050}:keyQueue_[keyHead_];
        // BREAK is a separate main-board event, even if the destination
        // data latch is still occupied. Leave the code queued until accepted.
        if(code==0x0201 && breakInput_)breakInput_();
        if(main ? mainKeyBusy_() : bool(subFirqLatch_&1))return;
        if(keyboardRecognitionPending_)keyboardRecognitionPending_=false;
        else keyHead_=(keyHead_+1)%keyQueue_.size();
        keyboardStatusLatch_=static_cast<BYTE>(code>>8);
        keyboardDataLatch_=static_cast<BYTE>(code);
        if(main)mainKeyInput_(code);
        else if(!(code&0x0200))subFirqLatch_|=1;
    }
    bool nmiMask() const {return nmiMask_.load(std::memory_order_acquire);}
    void setSubIrq(bool pending) {subIrq_=pending;}
    bool subIrqPending() const {return subIrq_;}
    void requestSubIrq() {subIrq_=true;}
    bool subFirqPending() const {return subFirqLatch_!=0;}
    BYTE busyStatus() const {return busy_?0x80:0;}
    // Original FD05 ($D05) is a latched status, not HALT || AFE0 BUSY.
    // HALT release does not clear it; sub-CPU AFE0 writes do.
    BYTE fd05Status() const {return fd05BusyLatch_?0x80:0;}
    BYTE readSubControl() const {return static_cast<BYTE>((subIoRam_[0]&0xfeu)|(fd05BusyLatch_?0u:1u));}
    std::size_t graphicsAccessPage() const {return gvuPage_;}
    std::size_t graphicsDisplayPage() const {return gvdPage_;}
    BYTE graphicsDisplayOptions() const {return graphicsDisplayOptions_;}
    bool graphicsDisplayConfigured() const {return graphicsDisplayConfigured_;}
    std::uint16_t graphicsOffset() const {return gvuOffset_;}
    std::size_t graphicsReadPlane() const {return gvuPlane_;}
    std::uint16_t graphicsDisplayAddress() const {return displayAddress_;}
    BYTE crtcRegister(unsigned index) const {return crtcRegisters_.at(index);}
    // Active text byte address is latched when CRTC R13 is written.
    unsigned textStartAddress() const {return textStartAddress_;}
    // 6845 cursor registers, with the FM-11 SubCRTC AFE0 bit-5
    // extension to the cursor character address. Keep display timing
    // outside this device: both frontends use the same host frame tick.
    struct TextCursor {
        unsigned offset=0;       // byte address in interleaved 4 KiB text RAM
        unsigned first=0;
        unsigned last=0;
        unsigned mode=1;         // 0=steady, 1=off, 2/3=blink
        bool visible(unsigned frameTick) const {
            if(mode==1 || first>last)return false;
            if(mode==0)return true;
            const unsigned period=(mode==2)?16u:32u;
            return ((frameTick/period)&1u)==0;
        }
    };
    TextCursor textCursor() const {
        TextCursor cursor;
        const unsigned address=
            ((unsigned(crtcRegisters_[14]&0x3fu)<<8) |
             unsigned(crtcRegisters_[15]));
        const unsigned cell=(address<<1) |
                            ((subIoRam_[0]&0x20u)?1u:0u);
        cursor.offset=(cell*2u)&0x0fffu;
        cursor.first=crtcRegisters_[10]&0x1fu;
        cursor.last=crtcRegisters_[11]&0x1fu;
        cursor.mode=(crtcRegisters_[10]>>5)&3u;
        return cursor;
    }

    // AFE6 video-control flags. Individual bits are not yet mapped to
    // display modes until their FM-11 semantics have been verified.
    BYTE videoFlags() const {return videoFlags_;}
    // Reading AFE6
    // updates bits 7 and 2, forces bit 5 high and exposes the two
    // light-pen inputs. This is NOT an
    // independently sampled real-time vertical blank waveform.
    BYTE readVsyncStatus() {
        if(vsyncCount_>0) {
            vsyncCount_=0;
            vsyncStatus_&=static_cast<BYTE>(~0x84u);
        } else if(vsyncMode_!=0) {
            vsyncStatus_|=0x84;
        } else {
            vsyncStatus_^=0x84;
        }
        vsyncStatus_|=0x20;
        return static_cast<BYTE>((vsyncStatus_&0xfcu)|
            (lightPenContact_?1u:0u)|(lightPenOddCell_?2u:0u));
    }
    // Renderer-facing change tracking, independent of the eventual display
    // resolution and the meanings assigned to AFE6 bits.
    std::uint64_t videoRevision() const {return videoRevision_;}
    // Copy the video state at one emulation boundary. The frontend can
    // retain this value after the emulator updates VRAM again.
    VideoSnapshot captureVideo() const {
        VideoSnapshot snapshot{};
        std::copy_n(vram_.begin()+vramWindow_*kVramSize,kVramSize,snapshot.vram.begin());
        snapshot.flags=videoFlags_;
        snapshot.revision=videoRevision_;
        return snapshot;
    }
    // Diagnostic physical VRAM window selection, not an FM-11 I/O port.
    // Mapping of hardware bank control bits is not yet verified.
    std::size_t vramWindow() const {return vramWindow_;}
    void selectVramWindow(std::size_t window) {
        if(window>=kVramWindows)throw std::out_of_range("display VRAM window");
        if(vramWindow_!=window) {vramWindow_=window;markVideoChanged();}
    }
    BYTE readPhysicalVram(std::size_t offset) const {return vram_.at(offset);}
    const std::array<BYTE,kPhysicalVramSize>& physicalVram() const {return vram_;}
    // Handshake output to the main board. The physical sub-I/O trigger
    // remains unassigned until its register decode is confirmed.
    void setBeeperSink(std::function<void(bool)> sink) {beeperSink_=std::move(sink);}
    void setAttentionSink(std::function<void()> sink) {attentionSink_=std::move(sink);}
    void notifyMainAttention() {if(attentionSink_)attentionSink_();}
    BYTE subEvent(unsigned index) const {return subEvents_.at(index).load(std::memory_order_acquire);}
    void setAttentionHandshake(std::function<BYTE()> cb) {attentionHandshake_=std::move(cb);}
    // The top 128 bytes of sub RAM also appear at main $FC80-$FCFF.
    struct SharedTrace {bool mainCpu; bool write; BYTE offset; BYTE value;};
    using SharedTraceObserver=std::function<void(SharedTrace)>;
    void setSharedTraceObserver(SharedTraceObserver cb) {sharedTraceObserver_=std::move(cb);}
    BYTE readShared(std::size_t offset) const {
        std::lock_guard<std::mutex> lock(sharedRamMutex_);
        const BYTE value=ram_.at(0x1f80+offset);
        if(sharedTraceObserver_ && offset>=2 && offset<=4)
            sharedTraceObserver_({true,false,static_cast<BYTE>(offset),value});
        return value;
    }
    void writeShared(std::size_t offset,BYTE value) {
        std::lock_guard<std::mutex> lock(sharedRamMutex_);
        if(sharedTraceObserver_ && offset>=2 && offset<=4)
            sharedTraceObserver_({true,true,static_cast<BYTE>(offset),value});
        if(ram_.at(0x1f80+offset)!=value) {
            ram_[0x1f80+offset]=value;
            ++sharedWriteRevision_;
        }
    }
    std::uint64_t sharedWriteRevision() const {
        return sharedWriteRevision_.load(std::memory_order_relaxed);
    }
    // Side-effect-free display address-space inspection. I/O is not sampled.
    BYTE peekMemory(std::uint16_t address) const {
        if(address<0x8000) {
            if(!gvuEnabled_)return vram_[vramWindow_*kVramSize+address];
            return vram_[gvuPlane_*0x10000+graphicsAddress(address)];
        }
        if(address<0xa000) {
            if(address>=0x9f80) {
                std::lock_guard<std::mutex> lock(sharedRamMutex_);
                return ram_[address-0x8000];
            }
            return ram_[address-0x8000];
        }
        if(address>=0xb000)return rom_[address-0xb000];
        return 0xff;
    }
    BYTE readMemory(std::uint16_t address) const {
        // ROM fetches are side-effect free and dominate firmware execution.
        if(address>=0xb000)return rom_[address-0xb000];
        if(address<0x8000) {
            if(!gvuEnabled_)return vram_[vramWindow_*kVramSize+address];
            return vram_[gvuPlane_*0x10000+graphicsAddress(address)];
        }
        if(address<0xa000) {
            // The top 128 bytes are dual-ported to the main CPU. Lock only
            // that window; all other sub-CPU RAM stays private to its thread.
            if(address>=0x9f80) {
                std::lock_guard<std::mutex> lock(sharedRamMutex_);
                const BYTE value=ram_[address-0x8000];
                if(sharedTraceObserver_ && address<=0x9f84 && address>=0x9f82)
                    sharedTraceObserver_({false,false,static_cast<BYTE>(address-0x9f80),value});
                return value;
            }
            return ram_[address-0x8000];
        }
        // These I/O latches clear on read.
        if(address==0xafe4)return std::exchange(subFirqLatch_,BYTE{0});
        if(address==0xafec) {
            const BYTE value=std::exchange(keyboardStatusLatch_,BYTE{0});
            if(keyboardReadObserver_)keyboardReadObserver_(address,value,tracePc_);
            return value;
        }
        if(address==0xafed) {
            const BYTE result=std::exchange(keyboardDataLatch_,BYTE{0});
            processKeyCode();
            if(keyboardReadObserver_)keyboardReadObserver_(address,result,tracePc_);
            return result;
        }
        if(address==0xafe5) {
            subIrq_=false; // Acknowledge sub-IRQ on read.
            return 0;
        }
        if(address==0xafe0) {
            const BYTE value=readSubControl();
            if(afe0ReadObserver_)afe0ReadObserver_(value,tracePc_);
            return value;
        }
        if(address>=0xafe1 && address<=0xafe3)return subIoRam_[address-0xafe0];
        if(address==0xafe8)return gvuAddressHigh_;
        if(address==0xafe9)return static_cast<BYTE>(gvuOffset_);
        if(address==0xafea)return displayAddressHigh_;
        if(address==0xafeb)return static_cast<BYTE>(displayAddress_);
        if(address==0xafee)return crtcIndex_;
        if(address==0xafef)return crtcIndex_<crtcRegisters_.size()?crtcRegisters_[crtcIndex_]:0xff;
        // Reading AFE7
        // asserts the main CPU's ATTENTION event (FD04 bit 0).
        // Keep the side effect on read, not write.
        if(address==0xafe7) {
            if(attentionSink_)attentionSink_();
            return 0;
        }
        if(address==0xafe6)return const_cast<DisplaySubsystem*>(this)->readVsyncStatus();
        // AFF4/5 select a 32-byte 16x16 Kanji glyph.
        // AFF6 and AFF7 have independently advancing left/right row cursors.
        if(address==0xaff6) {
            if((kanjiSelectHigh_&0x80) || kanjiLeft_>=32)return 0;
            const auto result=(kanjiSelectedBank_?*kanji2Rom_:kanjiRom_)[kanjiStart_+kanjiLeft_];
            kanjiLeft_+=2;
            kanjiLeftReadCount_.fetch_add(1,std::memory_order_relaxed);
            return result;
        }
        if(address==0xaff7) {
            if(kanjiSelectHigh_&0x80)return rtcRegisters_[kanjiSelectHigh_&0x0f];
            if(kanjiRight_>=32)return 1;
            const auto result=(kanjiSelectedBank_?*kanji2Rom_:kanjiRom_)[kanjiStart_+kanjiRight_];
            kanjiRight_+=2;
            kanjiRightReadCount_.fetch_add(1,std::memory_order_relaxed);
            return result;
        }
        // v128 AFF0..AFF2 are write-only SUB EVENT ports; reads fall
        // through to local backing RAM, not the main-side event latches.
        if(address==0xaff8 || address==0xaff9) {
            if(beeperSink_)beeperSink_(true);
            return 0;
        }
        if(address==0xaff3)return attentionHandshake_?attentionHandshake_():0;
        if(address>=0xa000)return ioRam_[address-0xa000];
        return 0xff; // unmapped space, including unimplemented sub I/O
    }
    void writeMemory(std::uint16_t address,BYTE value) {
        if(address<0x8000) {
            if(gvuEnabled_) {
                const auto offset=graphicsAddress(address);
                for(unsigned plane=0;plane<3;++plane) {
                    const unsigned writeMask=1u<<plane;
                    const unsigned preserveMask=1u<<(plane+3);
                    BYTE next=vram_[plane*0x10000+offset];
                    if(gvuControl_&writeMask)next=value;
                    else if(!(gvuControl_&preserveMask))next=0;
                    if(next!=vram_[plane*0x10000+offset]) {
                        vram_[plane*0x10000+offset]=next;
                        markVideoChanged();
                    }
                }
            } else {
                const auto offset=vramWindow_*kVramSize+address;
                if(vram_[offset]!=value) {
                    vram_[offset]=value;
                    markVideoChanged();
                }
            }
        }
        else if(address<0xa000) {
            if(address>=0x9f80) {
                std::lock_guard<std::mutex> lock(sharedRamMutex_);
                ram_[address-0x8000]=value;
                if(sharedTraceObserver_ && address<=0x9f84 && address>=0x9f82)
                    sharedTraceObserver_({false,true,static_cast<BYTE>(address-0x9f80),value});
            } else {
                auto& cell=ram_[address-0x8000];
                if(cell!=value) {
                    cell=value;
                    if(address<0x9000)markVideoChanged(); // character/attribute RAM
                }
            }
        }
        else if(address>=0xafe0 && address<=0xafe3) {
            // AFE0 bit 5 extends the hardware cursor address.
            if(address==0xafe0 && ((subIoRam_[0]^value)&0x20u))markVideoChanged();
            subIoRam_[address-0xafe0]=value;
            if(address==0xafe0) {
                // The original keyboard recognition response is D=0050
                // at AFEC/AFED. Deliver it once through the ordinary
                // keyboard latch/FIRQ path, regardless of ROM type.
                if(nmiMask_) {
                    std::lock_guard<std::mutex> lock(keyQueueMutex_);
                    keyboardRecognitionPending_=true;
                    nmiMask_=false;
                }
                busy_=(value&1u)==0;
                fd05BusyLatch_=busy_.load(std::memory_order_relaxed);
            }
            if(address==0xafe1) {
                gvuControl_=value;
                gvuPlane_=std::min<unsigned>(value>>6,2);
                gvuEnabled_=true;
            } else if(address==0xafe2) {
                const unsigned page=(value>>3)&3u;
                if(!graphicsDisplayConfigured_ || graphicsDisplayOptions_!=value || gvdPage_!=page) {
                    graphicsDisplayConfigured_=true;
                    graphicsDisplayOptions_=value;
                    gvdPage_=page;
                    markVideoChanged();
                }
            } else if(address==0xafe3) {
                gvuPage_=(value>>3)&3;
            }
        }
        else if(address==0xafe8)gvuAddressHigh_=value;
        else if(address==0xafe9)gvuOffset_=static_cast<std::uint16_t>(
            ((unsigned(gvuAddressHigh_)<<8)|value)&0x7ffe);
        else if(address==0xafea)displayAddressHigh_=value;
        else if(address==0xafeb) {
            const auto next=static_cast<std::uint16_t>(
                ((unsigned(displayAddressHigh_)<<8)|value)&0x7fff);
            if(displayAddress_!=next) {displayAddress_=next;markVideoChanged();}
        }
        else if(address==0xafee)crtcIndex_=value&0x1f;
        else if(address==0xafef) {
            if(crtcIndex_<16) { // R16/R17 are read-only light-pen latches
                if(crtcRegisters_[crtcIndex_]!=value) {
                    crtcRegisters_[crtcIndex_]=value;
                    markVideoChanged();
                }
                if(crtcIndex_==13) {
                    // Update the active text start on every R13 write, not R12.
                    crtcStartAddress_=((unsigned(crtcRegisters_[12])<<8)|
                                       unsigned(crtcRegisters_[13]))&0x3fffu;
                    const unsigned latchedTextWordAddress=
                        ((unsigned(crtcRegisters_[12])<<9) |
                         (unsigned(crtcRegisters_[13])<<1))&0x07ffu;
                    const unsigned next=latchedTextWordAddress*2u;
                    if(textStartAddress_!=next) {
                        textStartAddress_=next;
                        markVideoChanged();
                    }
                    vsyncCount_=100;
                }
            }
        }
        else if(address==0xafe6) {
            vsyncStatus_=value;
            if(videoFlags_!=value) {
                videoFlags_=value;
                markVideoChanged();
            }
        }
        else if(address>=0xaff0 && address<=0xaff2)
            subEvents_[address-0xaff0].store(value,std::memory_order_release);
        else if(address==0xaff4) {
            kanjiSelectHigh_=value;
            ioRam_[address-0xa000]=value;
        }
        else if(address==0xaff5) {
            kanjiSelectLow_=value;
            ioRam_[address-0xa000]=value;
            // AFF4 bit4 is A16 on the FM-11AD2/AD2+ ROM card.
            const unsigned high=kanjiSelectHigh_;
            const unsigned bank=(high>>4)&1u;
            const auto start=std::size_t(
                ((high&0x0fu)<<8)|kanjiSelectLow_)*32u;
            if((high&0xe0u)==0 && (!bank || kanji2Installed())) {
                kanjiSelectCount_.fetch_add(1,std::memory_order_relaxed);
                kanjiSelectedBank_=bank;
                kanjiStart_=start;
                kanjiLeft_=0;
                kanjiRight_=1;
            }
        }
        else if(address==0xaff8 || address==0xaff9) {
            if(beeperSink_)beeperSink_(false);
        }
        else if(address==0xaff7) {
            if(kanjiSelectHigh_&0x80)
                rtcRegisters_[kanjiSelectHigh_&0x0f]=value;
        }
        else if(address>=0xa000 && address<0xb000)ioRam_[address-0xa000]=value; // DMA channel 0 mapping
        // ROM and unmapped space are read-only. Trace even writes to
        // unimplemented I/O locations; their hardware decode is unknown.
        if(address>=0xa000 && address<0xc000 && ioWriteObserver_)
            ioWriteObserver_({address,value,tracePc_,traceCpu_});
    }
    // Physical VRAM; captureVideo() returns the currently mapped 32 KiB.
    const std::array<BYTE,kPhysicalVramSize>& vram() const {return vram_;}

private:
    std::size_t graphicsAddress(std::uint16_t address) const {
        return (gvuPage_*0x4000+((gvuOffset_+address)&0x7fff))&0xffff;
    }
    void markVideoChanged() {++videoRevision_;}
    std::uint64_t videoRevision_=0;
    std::atomic<std::uint64_t> sharedWriteRevision_{0};
    mutable std::mutex sharedRamMutex_;
    IoWriteObserver ioWriteObserver_;
    Afe0ReadObserver afe0ReadObserver_;
    KeyboardReadObserver keyboardReadObserver_;
    SharedTraceObserver sharedTraceObserver_;
    std::uint16_t tracePc_=0;
    bool traceCpu_=false;
    std::function<void()> attentionSink_;
    std::function<void(bool)> beeperSink_;
    bool haltRequested_=false;
    std::atomic<bool> busy_{true};
    std::atomic<bool> fd05BusyLatch_{true};
    std::array<BYTE,0x1000> ioRam_{};
    std::array<std::atomic<BYTE>,3> subEvents_{};
    std::function<BYTE()> attentionHandshake_;
    std::atomic<bool> nmiMask_{true};
    mutable bool subIrq_=false;
    mutable std::mutex keyQueueMutex_;
    std::array<std::uint16_t,256> keyQueue_{};
    mutable std::size_t keyHead_=0,keyTail_=0;
    std::function<bool()> mainKeySelected_,mainKeyBusy_;
    std::function<void(std::uint16_t)> mainKeyInput_;
    std::function<void()> breakInput_;
    mutable bool keyboardRecognitionPending_=false;
    mutable BYTE subFirqLatch_=0,keyboardStatusLatch_=0,keyboardDataLatch_=0;
    BYTE videoFlags_=0;
    unsigned vsyncCount_=0;
    BYTE vsyncMode_=0,vsyncStatus_=0x40;
    std::array<BYTE,4> subIoRam_{};
    std::size_t vramWindow_=0;
    bool gvuEnabled_=false;
    BYTE gvuControl_=0,gvuAddressHigh_=0;
    unsigned gvuPage_=0,gvuPlane_=0,gvdPage_=0;
    BYTE graphicsDisplayOptions_=0x47;
    bool graphicsDisplayConfigured_=false;
    std::uint16_t gvuOffset_=0;
    BYTE displayAddressHigh_=0,crtcIndex_=0;
    std::uint16_t displayAddress_=0;
    unsigned textStartAddress_=0,crtcStartAddress_=0;
    bool lightPenContact_=false,lightPenOddCell_=false;
    std::array<BYTE,18> crtcRegisters_{};
    std::array<BYTE,kPhysicalVramSize> vram_{};
    std::array<BYTE,kRamSize> ram_{};
    RomImage rom_{};
    AnkRomImage ankRom_{};
    KanjiRomImage kanjiRom_{};
    // Optional card is heap-allocated only when a second ROM is loaded.
    // A large number of local DisplaySubsystem instances in regression
    // tests must not consume another 128 KiB of thread stack apiece.
    std::unique_ptr<KanjiRomImage> kanji2Rom_;
    unsigned kanjiSelectedBank_=0;
    mutable std::atomic<std::uint64_t> kanjiSelectCount_{0};
    mutable std::atomic<std::uint64_t> kanjiLeftReadCount_{0};
    mutable std::atomic<std::uint64_t> kanjiRightReadCount_{0};
    BYTE kanjiSelectHigh_=0,kanjiSelectLow_=0;
    std::size_t kanjiStart_=0;
    mutable unsigned kanjiLeft_=32,kanjiRight_=32;
    // AFF7 also exposes a 16-register RTC window when AFF4 bit7 is set.
    // This is a storage latch only; real-time clock behavior is separate.
    std::array<BYTE,16> rtcRegisters_{};
};
