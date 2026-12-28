#pragma once
#include "portable_types.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <stdexcept>
#include <vector>

// System-side floppy media and sector storage, independent of the CPU/DMAC.
// The CPU boards retain only their FDC register and DMA-adapter behavior.
class FloppyDevice {
    struct Disk {
        std::vector<BYTE> raw,d88;
        bool compact2hd=false;
        std::vector<std::size_t> offsets;
        std::vector<unsigned> lengths;
        std::vector<bool> mfm;
        // Per-sector data address mark and D88 status byte (+7/+8):
        // deleted mark, and 00 normal / A0 ID CRC / B0 data CRC /
        // E0 ID mark missing / F0 data mark missing.
        std::vector<bool> deleted;
        std::vector<BYTE> sectorStatus;
        // Mixed geometry: sectorsPerTrack/slotSize are the maxima
        // over all tracks; slots are padded.  present/idC/idH/idR/idN
        // describe the recorded ID fields in physical order; a slot
        // is addressed by (physical track, position), and the FDC
        // ID search matches idR within the track under the head.
        std::vector<bool> present;
        std::vector<BYTE> idC,idH,idR,idN;
        unsigned tracks=0;
        unsigned sectorsPerTrack=16,slotSize=256;
        bool dirty=false;
    };
public:
    // Installed/removed under the Machine main-bus lock. Direct runtime
    // callers must hold that same lock (as for all controller state).
    void setRealtimeCommandObservers(std::function<void()> before,std::function<void()> wake) {
        beforeCommand_=std::move(before);commandWake_=std::move(wake);
    }
    void setTimingTrace(std::function<void(const std::string&)> cb) { timingTrace_=std::move(cb); }
    void traceTiming(const std::string& msg) const { if(timingTrace_)timingTrace_(msg); }
    // Diagnostic-only command fault, disabled by default. One rule shared
    // across both CPU adapters; access under the main-bus lock.
    enum class FaultOperation { Read, Write, Format };
    struct CommandFault {
        unsigned channel=0,drive=0;
        FaultOperation operation=FaultOperation::Read;
        BYTE status=0;
        unsigned remaining=0,injected=0;
        unsigned lastTrack=0,lastSide=0,lastSector=0;
    };
    bool armCommandFault(unsigned channel,unsigned drive,FaultOperation op,
                         BYTE status,unsigned count) {
        // Type II: CRC/RNF/lost data; write adds WP/write fault.
        // Type III WRITE TRACK has no CRC/RNF status bits.
        const bool sectorError=op!=FaultOperation::Format &&
            (status==0x08 || status==0x10);
        const bool writeError=op!=FaultOperation::Read &&
            (status==0x40 || status==0x20);
        if(channel>1 || drive>3 || !count || count>1000000 ||
           !(status==0x04 || sectorError || writeError))return false;
        commandFault_={channel,drive,op,status,count,0,0,0,0};
        return true;
    }
    void clearCommandFault() {commandFault_=CommandFault{};}
    const CommandFault& commandFault() const {return commandFault_;}
    BYTE takeCommandFault(unsigned channel,BYTE command) {
        auto& f=commandFault_;
        if(!f.remaining || channel!=f.channel)return 0;
        const unsigned kind=command&0xf0;
        const bool match=f.operation==FaultOperation::Read?(kind==0x80 || kind==0x90):
            f.operation==FaultOperation::Write?(kind==0xa0 || kind==0xb0):kind==0xf0;
        const unsigned drive=registerValue(channel?0x35:0x1d)&3;
        if(!match || drive!=f.drive || !mediaReady(channel,drive))return 0;
        --f.remaining;
        ++f.injected;
        f.lastTrack=registerValue(channel?0x31:0x19);
        f.lastSide=registerValue(channel?0x34:0x1c)&1;
        f.lastSector=registerValue(channel?0x32:0x1a);
        // Abort before data movement: no DRQ, no fictional DMA terminal
        // count, no partial media write. Adapter publishes status/INTRQ.
        cancelTypeII(channel);
        cancelTrackWrite(channel);
        cancelSeek(channel,drive);
        finishTransfer(channel);
        return f.status;
    }
    // Opt-in virtual mechanical time for both FDCs and CPU adapters.
    // Type-II rotation/latency is modeled; per-byte DRQ timing remains future work.
    void enableSeekTiming(bool enable) {seekTimed_=enable;resetSeekTiming();}
    bool seekTimingEnabled() const {return seekTimed_;}
    // CPU adapters and low-level fixtures may select compatibility explicitly.
    // The frontend applies MachineConfig (strict hardware control by default).
    void enableHardwareControl(bool enable) {
        hardwareControl_=enable;
        miniSpinupNs_=enable && seekTimed_ && miniMotorEnabled()?miniSpinupDelayNs:0;
    }
    bool hardwareControlEnabled() const {return hardwareControl_;}
    static constexpr std::uint64_t miniSpinupDelayNs=300000000ULL;
    bool motorAvailable(unsigned ch) const {
        return ch || !hardwareControl_ || miniMotorEnabled();
    }
    bool mediaReady(unsigned ch,unsigned drive) const {
        return ch<2 && drive<4 && motorAvailable(ch) && driveEnabled(ch) &&
               (ch || !hardwareControl_ || !miniSpinupNs_) &&
               (ch?has2hd(drive):has2d(drive));
    }
    void resetSeekTiming() {
        for(auto& bank:seek_)for(auto& s:bank){auto head=s.head;s=SeekState{};s.head=head;}
        directionIn_.fill(true);headLoaded_.fill(false);headIdleIndexes_.fill(0);
        typeIError_.fill(0);fastIndexPolls_.fill(0);
        for(unsigned ch=0;ch<2;++ch)
            for(unsigned d=0;d<4;++d)
                rotationNs_[ch][d]=(revolutionNanoseconds(ch)/4)*d;
        typeII_.fill(TypeIIState{});
        lastCompleted_.fill(TypeIIState{});
        typeIIResult_.fill(0);
        tracks_.fill(TrackWriteState{});
        force_.fill(ForceInterruptState{});
        immediateIrq_.fill(false);
        miniSpinupNs_=hardwareControl_ && seekTimed_ && miniMotorEnabled()?miniSpinupDelayNs:0;
    }
    static constexpr std::uint64_t stepPeriodNs(unsigned ch,BYTE command) {
        constexpr unsigned rates[]={6,12,20,30};
        return std::uint64_t(rates[command&3])*(ch?500000ULL:1000000ULL);
    }
    bool beginTypeI(unsigned ch,unsigned drive,BYTE command) {
        if(ch>1 || drive>3 || (command&0x80))return false;
        if(controllerBusy(ch) || (ch && standardReset()))return false;
        if(beforeCommand_)beforeCommand_();
        // The direction output is on the controller, not in each drive.
        for(auto& old:seek_[ch])old.complete=false;
        auto& s=seek_[ch][drive];
        const unsigned kind=command&0xe0;
        auto& tr=registers_[ch?0x31:0x19];
        s.command=command;s.side=registerValue(ch?0x34:0x1c)&1;
        s.restore=kind==0 && !(command&0x10);
        s.updateTrack=kind==0 || (command&0x10);
        s.error=0;s.verifying=false;s.searching=false;s.spinupWait=false;
        if(s.restore) {
            directionIn_[ch]=false;
            // With no selected drive TR00 cannot acknowledge RESTORE.
            s.steps=driveEnabled(ch)?s.head:255;
        } else if(kind==0) {
            const unsigned target=registerValue(ch?0x33:0x1b);
            if(target!=tr)directionIn_[ch]=target>tr;
            s.steps=target>tr?target-tr:tr-target;
        } else {
            if(kind==0x40)directionIn_[ch]=true;
            if(kind==0x60)directionIn_[ch]=false;
            s.steps=1;
        }
        command_[ch]=command;typeIStatus_[ch]=true;typeIError_[ch]=0;
        headLoaded_[ch]=(command&8)!=0;headIdleIndexes_[ch]=0;
        s.pending=true;s.complete=false;
        s.remainingNs=stepPeriodNs(ch,command); // minimum command latency for zero steps
        registers_[ch?0x30:0x18]=1;
        setIrqLevel(ch,false);
        if(!seekTimed_)advanceTypeI(ch,drive,UINT64_MAX,0);
        if(commandWake_)commandWake_();
        return true;
    }
    // Stage 2-A/B2: virtual rotation and per-byte Type-II DRQ.
    static constexpr std::uint64_t revolutionNanoseconds(unsigned ch) {
        return ch==0?200000000ULL:166666667ULL;
    }
    bool indexPulse(unsigned ch,unsigned drive) const {
        // INDEX monitoring advances the spindle even in Fast mode.
        // Type-I status must expose the same pulse that raises INTRQ.
        return ch<2 && drive<4 && (seekTimed_ || (force_[ch].mask&4)) &&
               mediaReady(ch,drive) &&
               rotationNs_[ch][drive]<2000000ULL;
    }
    // The physical head and Track Register are independent. Legacy
    // untimed mode still uses the requested cylinder as the head.
    unsigned searchHead(unsigned ch,unsigned track,unsigned drive) const {
        return seekTimed_ || hardwareControl_?headTrack(ch,drive):track;
    }
    bool densityMatches(unsigned ch,const Disk& disk,std::size_t idx) const {
        return !hardwareControl_ || disk.mfm[idx]==(ch?standardMfm():true);
    }
    std::size_t trackBase(const Disk& disk,unsigned track,unsigned side) const {
        return (std::size_t(track)*2+side)*disk.sectorsPerTrack;
    }
    // A legacy whole-track operation has no explicit density selection:
    // use the first recorded slot, not a lookup for a possibly absent R=1.
    bool readTrackMfm(unsigned ch,unsigned track,unsigned side,unsigned drive) const {
        if(!ch)return true;
        if(hardwareControl_)return standardMfm();
        const auto& disk=medium(ch,drive);
        if(track<disk.tracks && side<2) {
            const auto base=trackBase(disk,track,side);
            for(unsigned i=0;i<disk.sectorsPerTrack;++i)
                if(base+i<disk.present.size() && disk.present[base+i])
                    return disk.mfm[base+i];
        }
        return true;
    }
    std::uint64_t slotPhase(const Disk& disk,unsigned track,unsigned side,
                            std::size_t idx,std::uint64_t rev) const {
        const auto base=trackBase(disk,track,side);
        unsigned count=0,position=0;
        for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
            const auto slot=base+i;
            if(slot>=disk.present.size() || !disk.present[slot])continue;
            ++count;
            if(slot<idx)++position;
        }
        return count?(std::uint64_t(position)*rev/count+rev/64)%rev:rev/64;
    }
    // Select the actual recorded slot, not just its R number. Timed
    // commands choose the next eligible ID after the current phase;
    // Fast sector commands take the first eligible slot in file order.
    long searchSlot(unsigned ch,unsigned drive,unsigned head,unsigned side,
                    unsigned track,unsigned sector,BYTE command,bool address,
                    bool writing,bool rotational,std::uint64_t phase) const {
        if(ch>1 || drive>3 || side>1 || !driveEnabled(ch) ||
           !motorAvailable(ch) || (!address && (seekTimed_ || hardwareControl_) &&
                                   seek_[ch][drive].pending))return -1;
        const auto& disk=medium(ch,drive);
        if(head>=disk.tracks || disk.raw.empty())return -1;
        const auto base=trackBase(disk,head,side);
        const auto rev=revolutionNanoseconds(ch);
        long found=-1;
        auto best=rev+1;
        for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
            const auto idx=base+i;
            if(idx>=disk.present.size() || !disk.present[idx] ||
               !densityMatches(ch,disk,idx))continue;
            const BYTE mark=idStatus(ch,drive,idx);
            if(mark==0xe0)continue;
            if(address) {
                if(sector && disk.idR[idx]!=sector)continue;
            } else {
                if(disk.idC[idx]!=track || disk.idR[idx]!=sector ||
                   !sideCompareOk(command,disk.idH[idx]) || mark==0xa0 ||
                   (!writing && mark==0xf0))continue;
            }
            if(!rotational)return long(idx);
            const auto distance=(slotPhase(disk,head,side,idx,rev)+rev-phase)%rev;
            if(distance<best){best=distance;found=long(idx);}
        }
        return found;
    }
    bool addressIdPresent(unsigned ch,unsigned track,unsigned side,unsigned sector,unsigned drive) const {
        return searchSlot(ch,drive,track,side,track,sector,0,true,false,false,0)>=0;
    }
    // READ TRACK streams one revolution of decoded bytes. A sector image
    // has no gap/clock-bit data; synthesize a consistent IBM-style track.
    std::uint64_t trackBytePeriod(unsigned ch) const {
        return ch && standardMfm()?16000ULL:32000ULL;
    }
    unsigned physicalTrackLength(unsigned ch) const {
        return unsigned(revolutionNanoseconds(ch)/trackBytePeriod(ch));
    }
    static std::uint16_t trackCrc(const BYTE* data,std::size_t len,bool mfm) {
        std::uint16_t crc=0xffff;
        auto add=[&](BYTE b) {
            crc^=std::uint16_t(b)<<8;
            for(unsigned i=0;i<8;++i)
                crc=std::uint16_t((crc<<1)^((crc&0x8000)?0x1021:0));
        };
        if(mfm)for(unsigned i=0;i<3;++i)add(0xa1);
        for(std::size_t i=0;i<len;++i)add(data[i]);
        return crc;
    }
    bool beginReadTrack(unsigned ch,unsigned track,unsigned side,unsigned drive) {
        if(ch>1 || drive>3 || side>1)return false;
        auto& t=transfer_[ch];t=TransferState{};t.drive=drive;
        if(!driveEnabled(ch) || !mediaReady(ch,drive)) {t.status=0x80;return false;}
        if(seekTimed_ || hardwareControl_)track=headTrack(ch,drive);
        const auto& disk=medium(ch,drive);
        const bool mfm=readTrackMfm(ch,track,side,drive);
        const unsigned length=unsigned(revolutionNanoseconds(ch)/(ch&&mfm?16000ULL:32000ULL));
        const BYTE gap=mfm?0x4e:0xff;
        std::vector<BYTE> bytes;
        bytes.reserve(length);
        auto fill=[&](unsigned n,BYTE b){bytes.insert(bytes.end(),n,b);};
        auto sync=[&](){fill(mfm?12:6,0);if(mfm)fill(3,0xa1);};
        auto crc=[&](std::size_t from,bool bad){
            const auto c=trackCrc(bytes.data()+from,bytes.size()-from,mfm)^(bad?1:0);
            bytes.push_back(BYTE(c>>8));bytes.push_back(BYTE(c));
        };
        // ID and data fields must never be truncated to fit the index
        // interval. Only the synthesized optional gap/index bytes shrink.
        unsigned required=0,count=0;
        if(track<disk.tracks && side<2) {
            const auto base=trackBase(disk,track,side);
            for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
                const auto idx=base+i;
                if(idx<disk.present.size() && disk.present[idx] && disk.mfm[idx]==mfm) {
                    required+=disk.lengths[idx]+(mfm?62:33);
                    ++count;
                }
            }
        }
        if(required>length){t.status=0x10;return false;}
        unsigned spare=length-required;
        const unsigned prefix=mfm?82:73;
        if(spare>=prefix) {
            fill(40,gap);fill(mfm?12:6,0);if(mfm)fill(3,0xc2);
            bytes.push_back(0xfc);fill(26,gap);
            spare-=prefix;
        }
        const unsigned trailing=count?std::min(24u,spare/count):0;
        if(track<(ch?77u:40u)) {
            const auto base=(std::size_t(track)*2+(side&1))*disk.sectorsPerTrack;
            for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
                const std::size_t idx=base+i;
                if(idx>=disk.present.size() || !disk.present[idx])continue;
                if(disk.mfm[idx]!=mfm)continue;
                const auto mark=idStatus(ch,drive,idx);
                const auto size=disk.lengths[idx];
                if(mark!=0xe0) {
                    sync();const auto start=bytes.size();
                    bytes.insert(bytes.end(),{0xfe,disk.idC[idx],disk.idH[idx],
                                              disk.idR[idx],disk.idN[idx]});
                    crc(start,mark==0xa0);
                } else fill(mfm?22:13,gap);
                fill(mfm?22:11,gap);
                if(mark!=0xf0) {
                    sync();const auto start=bytes.size();
                    bytes.push_back(disk.deleted[idx]?0xf8:0xfb);
                    const auto off=idx*disk.slotSize;
                    bytes.insert(bytes.end(),disk.raw.begin()+off,disk.raw.begin()+off+size);
                    crc(start,mark==0xb0);
                } else fill(unsigned(size)+(mfm?18:9),gap);
                fill(trailing,gap);
            }
        }
        if(bytes.size()>length){t.status=0x10;return false;}
        bytes.resize(length,gap);
        std::copy(bytes.begin(),bytes.end(),t.buffer.begin());
        t.length=length;t.status=2;return true;
    }
    bool beginTypeII(unsigned ch,unsigned drive,unsigned track,unsigned side,
                     unsigned sector,BYTE command,BYTE accumulated=0,
                     bool fastContinuation=false) {
        if((!seekTimed_ && !fastContinuation) || ch>1 || drive>3 ||
           ((command&0xe0)!=0x80 && (command&0xe0)!=0xa0 &&
            (command&0xf0)!=0xc0 && (command&0xf0)!=0xe0))return false;
        if(beforeCommand_)beforeCommand_();
        typeIStatus_[ch]=false;
        finishTransfer(ch); // no stale result from the previous command
        auto& t=typeII_[ch];
        t=TypeIIState{};
        typeIIResult_[ch]=0;
        t.pending=true;t.drive=drive;t.command=command;
        t.accumulated=accumulated;
        lastCompleted_[ch]=TypeIIState{};
        t.track=track;t.side=side;t.sector=sector;
        t.multi=((command&0xf0)==0x90 || (command&0xf0)==0xb0);
        const bool address=(command&0xf0)==0xc0;
        const bool readTrack=(command&0xf0)==0xe0;
        if(address || readTrack)t.track=track=headTrack(ch,drive);
        const auto rev=revolutionNanoseconds(ch);
        const auto& disk=medium(ch,drive);
        const bool writing=(command&0xe0)==0xa0;
        const std::uint64_t settle=(command&4)?(ch?15000000ULL:30000000ULL):0;
        const auto spinup=!ch && hardwareControl_?miniSpinupNs_:0;
        const auto wait0=std::max(spinup,settle);
        const auto rotated=ch||!hardwareControl_?wait0:(wait0>spinup?wait0-spinup:0);
        const auto phase=(rotationNs_[ch][drive]+rotated)%rev;
        if(readTrack) {
            t.found=!disk.raw.empty() && driveEnabled(ch) && motorAvailable(ch);
            t.result=t.found?0:0x80;
            const bool mfm=readTrackMfm(ch,track,side,drive);
            t.bytePeriodNs=ch && mfm?16000:32000;
            t.byteCount=rev/t.bytePeriodNs;
            t.transferNs=rev;
            t.remainingNs=t.found?wait0+(rev-phase)%rev:0;
            if(commandWake_)commandWake_();
            return true;
        }
        const unsigned head=searchHead(ch,track,drive);
        const long chosen=searchSlot(ch,drive,head,side,track,address?0:sector,
                                     command,address,writing,true,phase);
        t.slot=chosen;
        if(chosen<0) {
            t.found=false;
            const BYTE failure=typeIIFailureStatus(ch,drive,track,side,sector);
            t.result=address?(failure==0x80?BYTE(0x80):BYTE(0x10)):failure;
            t.remainingNs=t.result==0x80?0:wait0+5*rev;
            traceTiming("begin ch="+std::to_string(ch)+" d="+std::to_string(drive)+
                " C="+std::to_string(track)+" H="+std::to_string(side)+
                " R="+std::to_string(sector)+" no ID match; result="+
                std::to_string(t.result));
        } else {
            const auto idx=std::size_t(chosen);
            const BYTE status=idStatus(ch,drive,idx);
            t.found=true;
            t.result=address?(status==0xa0?0x08:0):
                writing?0:slotReadStatus(ch,drive,idx);
            const auto idPhase=slotPhase(disk,head,side,idx,rev);
            const auto search=wait0+(idPhase+rev-phase)%rev;
            const auto bytes=address?6:disk.lengths[idx];
            const auto bitrate=ch && disk.mfm[idx]?500000ULL:250000ULL;
            const auto transfer=(std::uint64_t(bytes)*8*1000000000ULL+bitrate-1)/bitrate;
            t.remainingNs=search;
            t.bytePeriodNs=1000000000ULL*8/bitrate;
            // The first WRITE DRQ precedes write-gate activation. FD1793
            // specifies 11 FM / 22 MFM byte times before checking DR.
            // The remaining data-field timing is a sector-level model.
            t.firstWriteNs=writing?t.bytePeriodNs*(disk.mfm[idx]?22:11):0;
            t.transferNs=transfer+t.firstWriteNs;
            t.byteCount=bytes;
            traceTiming("begin ch="+std::to_string(ch)+" d="+std::to_string(drive)+
                " C="+std::to_string(track)+" H="+std::to_string(side)+
                " R="+std::to_string(sector)+" wait_ns="+std::to_string(search)+
                " bytes="+std::to_string(bytes)+
                " period_ns="+std::to_string(t.bytePeriodNs));
        }
        if(commandWake_)commandWake_();
        return true;
    }

    // Type IV: terminate the current command, retaining its status
    // class if BUSY, otherwise return to Type I status. Conditional
    // IRQs monitor the live inputs until a new command replaces them.
    bool forceInterrupt(unsigned ch,unsigned drive,BYTE command) {
        if(ch>1 || drive>3 || (command&0xf0)!=0xd0 ||
           (ch && standardReset()))return false;
        if(beforeCommand_)beforeCommand_();
        const bool busy=controllerBusy(ch);
        BYTE status=0;
        if(busy && !typeIStatus_[ch]) {
            if(trackActive(ch))status=trackBusyStatus(ch);
            else if(typeIIBusy(ch))status=typeIIBusyStatus(ch,typeIIDrive(ch));
            else status=transferStatus(ch);
        }
        cancelTypeII(ch);
        cancelTrackWrite(ch);
        for(unsigned d=0;d<4;++d)cancelSeek(ch,d);
        finishTransfer(ch);
        if(!busy) {
            typeIStatus_[ch]=true;
            typeIError_[ch]=0;
        }
        // DRQ is a live output and falls on abort; preserve the other
        // Type II/III status flags rather than inventing a new error.
        registers_[ch?0x30:0x18]=BYTE(status&~0x03);
        command_[ch]=command;
        auto& q=force_[ch];
        q=ForceInterruptState{};
        q.mask=BYTE(command&0x07);
        q.lastReady=forceReady(ch);
        if(command==0xd0)immediateIrq_[ch]=false;
        else if(command&8)immediateIrq_[ch]=true;
        setIrqLevel(ch,immediateIrq_[ch]);
        if(commandWake_)commandWake_();
        return immediateIrq_[ch];
    }
    // Ordinary commands cancel conditional monitoring, but do not
    // release the D8 latch. D0 or hardware reset releases that latch.
    void cancelForceInterrupt(unsigned ch) {
        if(ch<2)force_[ch]=ForceInterruptState{};
    }
    bool forceInterruptPending(unsigned ch) const {
        return ch<2 && force_[ch].irq;
    }
    bool takeForceInterrupt(unsigned ch) {
        if(!forceInterruptPending(ch))return false;
        force_[ch].irq=false;
        return true;
    }
    bool forceReady(unsigned ch) const {
        return ch<force_.size() && driveEnabled(ch) && mediaReady(ch,registers_[ch?0x35:0x1d]&3);
    }
    void sampleForceReady(unsigned ch) {
        if(ch>=force_.size())return;
        auto& q=force_[ch];
        if(!q.mask)return;
        const bool ready=forceReady(ch);
        if(ready!=q.lastReady && (q.mask&(ready?1:2))) {
            q.irq=true;
            setIrqLevel(ch,true);
        }
        q.lastReady=ready;
    }
    // I/O paths can consume a deferred READY edge before acknowledging
    // status. INDEX never depends on how often software reads registers.
    bool pollFastForceInterrupt(unsigned ch) {
        if(ch>1)return false;
        sampleForceReady(ch);
        return forceInterruptPending(ch);
    }
    // Stage 2-B2 timed WRITE TRACK: all DMA bytes span one revolution.
    // The medium is updated only after the complete stream arrives.
    BYTE trackWriteError(unsigned ch,unsigned drive,unsigned track,unsigned side) const {
        if(ch>1 || drive>3 || !mediaReady(ch,drive))return 0x80;
        if(writeProtected(ch,drive))return 0x40;
        if(side>1 || track>=(ch?77u:40u) ||
           ((seekTimed_ || hardwareControl_) &&
            (seek_[ch][drive].pending || seek_[ch][drive].head!=track)) ||
           !formatDensityAllowed(ch,track,side,drive))return 0x20;
        return 0;
    }
    bool beginTrackWrite(unsigned ch,unsigned drive,unsigned track,unsigned side,
                         BYTE command=0xf0,bool fastPio=false) {
        if((!seekTimed_ && !fastPio) || trackWriteError(ch,drive,track,side))return false;
        if(beforeCommand_)beforeCommand_();
        auto& t=tracks_[ch];
        t=TrackWriteState{};
        t.active=true;t.drive=drive;t.track=track;t.side=side;
        t.fastPio=!seekTimed_;
        t.length=trackSlotBudget(ch);
        if(hardwareControl_ && seekTimed_) {
            const auto rev=revolutionNanoseconds(ch);
            const std::uint64_t settle=(command&4)?(ch?15000000ULL:30000000ULL):0;
            t.wait=settle+(rev-(rotationNs_[ch][drive]+settle)%rev)%rev;
            t.length=physicalTrackLength(ch);
        }
        t.bytes.reserve(t.length);
        t.ready=t.wait==0; // first DRQ begins with the write data interval
        traceTiming("WRITE TRACK begin ch="+std::to_string(ch)+
            " C="+std::to_string(track)+" H="+std::to_string(side)+
            " bytes="+std::to_string(t.length));
        if(commandWake_)commandWake_();
        return true;
    }
    bool formatDensityAllowed(unsigned ch,unsigned track,unsigned side,unsigned drive) const {
        if(!hardwareControl_)return true;
        if(!mediaReady(ch,drive))return false;
        if(!ch)return true;
        // WRITE TRACK does not search old IDs. D88 can store the new
        // density; RAW cannot change its implicit track layout.
        const auto& disk=medium(ch,drive);
        if(!disk.d88.empty())return true;
        const std::size_t base=(std::size_t(track)*2+(side&1))*
            disk.sectorsPerTrack;
        for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
            const std::size_t idx=base+i;
            if(idx<disk.present.size() && disk.present[idx])
                return standardMfm()==disk.mfm[idx];
        }
        return true;
    }
    unsigned trackSlotBudget(unsigned ch) const {
        return hardwareControl_?physicalTrackLength(ch):trackWriteLength(ch);
    }
    unsigned trackInputSlots(BYTE byte) const {
        return hardwareControl_ && byte==0xf7?2u:1u;
    }
    unsigned trackWriteLength(unsigned ch) const {
        // Retain legacy formatter byte budget; FM has half the MFM rate.
        return ch?(hardwareControl_ && !standardMfm()?5450u:10900u):6400u;
    }
    bool trackActive(unsigned ch) const {return ch<2 && tracks_[ch].active;}
    bool trackBusy(unsigned ch,unsigned drive) const {
        return ch<2 && tracks_[ch].active && tracks_[ch].drive==drive;
    }
    BYTE trackBusyStatus(unsigned ch) const {
        if(ch>=tracks_.size())return 0x80;
        const auto& t=tracks_[ch];
        return BYTE(1|(trackByteReady(ch)?2:0)|(t.lost?4:0)|
            (mediaReady(ch,t.drive)?0:0x80)|(writeProtected(ch,t.drive)?0x40:0));
    }
    bool trackByteReady(unsigned ch) const {
        return ch<2 && tracks_[ch].active && !tracks_[ch].wait && tracks_[ch].ready &&
               tracks_[ch].elapsed<revolutionNanoseconds(ch);
    }
    bool trackDone(unsigned ch) const {
        return ch<2 && tracks_[ch].active && !tracks_[ch].wait &&
               (tracks_[ch].fastPio?tracks_[ch].slots>=tracks_[ch].length:
               tracks_[ch].elapsed>=revolutionNanoseconds(ch));
    }
    bool takeTrackByte(unsigned ch,BYTE byte) {
        if(!trackByteReady(ch))return false;
        auto& t=tracks_[ch];
        t.bytes.push_back(byte);
        t.nextSlot=t.slots+trackInputSlots(byte);
        t.ready=false;
        if(t.fastPio) {t.slots=t.nextSlot;t.ready=t.slots<t.length;}
        return true;
    }
    BYTE finishTrackWriteStatus(unsigned ch) {
        if(!trackDone(ch))return 0x04;
        auto& t=tracks_[ch];
        const bool complete=!t.lost && !t.ready && t.nextSlot>=t.length;
        traceTiming("WRITE TRACK complete ch="+std::to_string(ch)+
            " served="+std::to_string(t.bytes.size())+
            " lost="+std::to_string(t.lost));
        const BYTE result=!complete?0x04:
            formatTrack(ch,t.track,t.side,t.drive,t.bytes)?0:0x20;
        t=TrackWriteState{};
        return result;
    }
    void cancelTrackWrite(unsigned ch) {
        if(ch<2)tracks_[ch]=TrackWriteState{};
    }
    // Multi-record continuation is a property of the FDC command,
    // not of the DMA channel: terminal count, a masked channel or
    // unserviced DRQs during a data field (Lost Data) do not end it. It ends on a
    // terminating error, on FORCE INTERRUPT, or after the sector
    // register passes the last ID on the side-track and the search
    // for the nonexistent next ID times out with Record Not Found.
    // The dmaOrPioReady argument is retained for call-site clarity
    // and deliberately does not gate continuation.
    // Fast DMA services its first sector synchronously. Subsequent IDs
    // use the common event engine, giving the CPU a chance to issue D0
    // at a DMA boundary (or to reprogram DMA), without linking TC to FDC.
    bool continueFastMultiTypeII(unsigned ch,unsigned drive,unsigned track,
                                 unsigned side,unsigned next,BYTE command,BYTE accumulated) {
        if(!beginTypeII(ch,drive,track,side,next,BYTE(command&~4),accumulated,true))
            return false;
        registers_[ch?0x30:0x18]=1;
        setIrqLevel(ch,false);
        return true;
    }
    bool typeIIClockActive() const {
        return seekTimed_ || typeII_[0].pending || typeII_[1].pending ||
               force_[0].mask || force_[1].mask ||
               force_[0].irq || force_[1].irq;
    }
    bool continueMultiTypeII(unsigned ch,bool dmaOrPioReady=true) {
        (void)dmaOrPioReady;
        if(ch>1 || lastCompleted_[ch].firstWriteAborted)return false;
        // Bit 5 is record type on reads (not an error) but Write
        // Fault on writes (an error); initial WRITE DRQ timeout also terminates.
        const BYTE benign=BYTE(0x06 |
            ((lastCompleted_[ch].command&0x20)?0:0x20));
        if(ch>1 || !lastCompleted_[ch].multi ||
           (typeIIResult_[ch]&~benign)!=0 ||
           (transferStatus(ch)&~benign)!=0)return false;
        const auto prior=lastCompleted_[ch];
        lastCompleted_[ch]=TypeIIState{};
        const unsigned next=prior.sector+1;
        registers_[ch?0x32:0x1a]=BYTE(next);
        // No per-sector head-load delay inside a multi-record command.
        return beginTypeII(ch,prior.drive,prior.track,prior.side,next,
                           BYTE(prior.command&~0x04),
                           BYTE(typeIIResult_[ch]&0x04),!seekTimed_);
    }
    bool typeIIBusy(unsigned ch,unsigned drive) const {
        return ch<2 && drive<4 && typeII_[ch].pending &&
               typeII_[ch].drive==drive;
    }
    bool typeIIBusy(unsigned ch) const {
        return ch<2 && typeII_[ch].pending;
    }
    unsigned typeIIDrive(unsigned ch) const {
        return ch<2?typeII_[ch].drive:0;
    }
    // Parameters captured at command issue. Adapters must use these
    // at sector arrival, not re-read guest registers that may have
    // been changed during the rotational search.
    bool typeIIParams(unsigned ch,unsigned& drive,unsigned& track,
                      unsigned& side,unsigned& sector,BYTE& command) const {
        if(ch>1 || !typeII_[ch].pending)return false;
        const auto& t=typeII_[ch];
        drive=t.drive;track=t.track;side=t.side;
        sector=t.sector;command=t.command;
        return true;
    }
    // Stage 2-B2: byte-level DRQ clock. The adapter opts in after
    // locating a sector and arming its DMA/PIO transfer. The existing
    // two-edge command model remains available for legacy adapters.
    void startTypeIIBytePacing(unsigned ch) {
        if(ch>1)return;
        auto& t=typeII_[ch];
        if(!t.pending || !t.transferring || !t.byteCount)return;
        t.bytePaced=true;
        // Transfer rate is selected from the actual physical track,
        // not merely the controller channel.
        if(!t.bytePeriodNs)return;
        t.byteReady=true; // first byte when the data field arrives
        const auto elapsed=t.transferNs-t.remainingNs;
        progressTypeIIBytes(ch,elapsed);
    }
    bool typeIIBytePaced(unsigned ch) const {
        return ch<2 && typeII_[ch].pending && typeII_[ch].bytePaced;
    }
    bool typeIIWriting(unsigned ch) const {
        return ch<2 && typeII_[ch].pending && (typeII_[ch].command&0xe0)==0xa0;
    }
    bool typeIIByteReady(unsigned ch) const {
        return ch<2 && typeII_[ch].pending &&
               typeII_[ch].bytePaced && typeII_[ch].byteReady;
    }
    bool acceptTypeIIByte(unsigned ch) {
        if(!typeIIByteReady(ch))return false;
        auto& t=typeII_[ch];
        t.byteReady=false;
        ++t.byteServed;
        return true;
    }
    bool typeIILostData(unsigned ch) const {
        return ch<2 && (typeII_[ch].lostData || (typeII_[ch].accumulated&4));
    }
    void progressTypeIIBytes(unsigned ch,std::uint64_t elapsed) {
        auto& t=typeII_[ch];
        if(!t.bytePaced || !t.bytePeriodNs || !t.byteCount || t.firstWriteAborted)return;
        const bool writing=(t.command&0xe0)==0xa0;
        if(writing && !t.firstWriteChecked && elapsed>=t.firstWriteNs) {
            t.firstWriteChecked=true;
            if(!t.byteServed) {
                // No write gate: preserve the entire original sector,
                // including its data mark and CRC status.
                t.firstWriteAborted=true;t.lostData=true;t.byteReady=false;
                t.remainingNs=0;
                transferError(ch,0x04);
                return;
            }
        }
        const auto dataElapsed=elapsed>t.firstWriteNs?elapsed-t.firstWriteNs:0;
        const auto slots=std::min(t.byteCount-1,dataElapsed/t.bytePeriodNs);
        if(slots<=t.byteSlots)return;
        // Offsets follow disk time, not the number of CPU/DMA accesses.
        // Discard unread bytes or fill only the missed WRITE positions.
        auto& b=transfer_[ch];
        if(b.position<slots) {
            t.lostData=true;
            if(writing) {
                while(b.position<slots && b.position<b.length && b.writing)
                    transferWrite(ch,0);
            } else {
                b.position=std::min<std::size_t>(slots,b.length);
            }
        }
        t.byteSlots=slots;t.byteReady=true;
        if(!writing && b.position<b.length)
            registers_[ch?0x33:0x1b]=b.buffer[b.position];
    }
    BYTE typeIIResult(unsigned ch) const {
        return ch<2?typeIIResult_[ch]:0x10;
    }
    bool typeIIReady() const {
        for(const auto& t:typeII_)if(t.pending && t.remainingNs==0)return true;
        return false;
    }
    // Time to the next ID, byte DRQ, or Type-II completion. Used by
    // the machine scheduler to service hardware DMA even when one CPU
    // instruction spans multiple disk byte times.
    std::uint64_t nextTypeIIEventNanoseconds() const {
        if(!typeIIClockActive())return UINT64_MAX;
        std::uint64_t next=miniSpinupNs_?miniSpinupNs_:UINT64_MAX;
        for(const auto& bank:seek_)for(const auto& s:bank)
            if(s.pending)next=std::min(next,s.remainingNs);
        for(const auto& t:typeII_) {
            if(!t.pending)continue;
            next=std::min(next,t.remainingNs);
            if(t.transferring && t.bytePaced && t.bytePeriodNs) {
                const auto elapsed=t.transferNs-t.remainingNs;
                if(t.firstWriteNs && !t.firstWriteChecked && t.firstWriteNs>elapsed)
                    next=std::min(next,t.firstWriteNs-elapsed);
                if(t.byteSlots+1<t.byteCount) {
                    const auto boundary=t.firstWriteNs+(t.byteSlots+1)*t.bytePeriodNs;
                    if(boundary>elapsed)next=std::min(next,boundary-elapsed);
                }
            }
        }
        for(unsigned ch=0;ch<2;++ch) {
            const auto& q=force_[ch];
            if((q.mask&0x04) && forceReady(ch)) {
                const auto rev=revolutionNanoseconds(ch);
                const unsigned drive=registers_[ch?0x35:0x1d]&3;
                next=std::min(next,rev-rotationNs_[ch][drive]);
            }
            const auto& t=tracks_[ch];
            if(!t.active || t.fastPio)continue;
            if(t.wait) {next=std::min(next,t.wait);continue;}
            const auto rev=revolutionNanoseconds(ch);
            next=std::min<std::uint64_t>(next,rev>t.elapsed?rev-t.elapsed:0);
            if(t.slots+1<t.length) {
                const auto boundary=((t.slots+1)*rev+t.length-1)/t.length;
                if(boundary>t.elapsed)
                    next=std::min(next,boundary-t.elapsed);
            }
        }
        return next;
    }
    std::uint64_t nextDiskEventNanoseconds() const {
        if(!typeIIClockActive())return UINT64_MAX;
        auto next=nextTypeIIEventNanoseconds();
        if(miniSpinupNs_)next=std::min(next,miniSpinupNs_);
        for(unsigned ch=0;ch<2;++ch) {
            const auto& q=force_[ch];
            if(q.irq || (q.mask && forceReady(ch)!=q.lastReady))next=0;
        }
        for(const auto& bank:seek_)for(const auto& s:bank)
            if(s.pending)next=std::min(next,s.remainingNs);
        return next;
    }
    bool typeIITransferring(unsigned ch,unsigned drive) const {
        return ch<2 && drive<4 && typeII_[ch].pending &&
               typeII_[ch].drive==drive && typeII_[ch].transferring;
    }
    // Returns one event: at sector arrival, start DMA/PIO; at the
    // end of the data interval, release BUSY and publish completion.
    // An unmatched ID finishes with its classified status after 5 turns.
    bool takeTypeIIEvent(unsigned ch,BYTE& command,bool& completed) {
        if(ch>1 || !typeII_[ch].pending || typeII_[ch].remainingNs)return false;
        auto& t=typeII_[ch];
        command=t.command;
        // A missing ID has no data phase: it completes with the
        // classified failure status after the search timeout.
        completed=t.transferring || !t.found;
        traceTiming("event ch="+std::to_string(ch)+
            (completed?" complete":" sector-arrival")+
            " overrun_ns="+std::to_string(t.overrunNs)+
            " served="+std::to_string(t.byteServed)+
            " expected="+std::to_string(t.byteCount)+
            " lost="+std::to_string(t.lostData));
        if(completed) {
            // Only a WRITE that received its first byte may fill gaps.
            if(t.found && (t.command&0xe0)==0xa0 && transfer_[ch].writing) {
                if(!transfer_[ch].position) {
                    t.firstWriteAborted=true;t.lostData=true;
                    transferError(ch,0x04);
                } else {
                    if(transfer_[ch].position<transfer_[ch].length)t.lostData=true;
                    while(transfer_[ch].position<transfer_[ch].length)
                        transferWrite(ch,0);
                }
            }
            typeIIResult_[ch]=BYTE(t.accumulated | t.result |
                ((t.found && (t.lostData ||
                   (t.bytePaced && t.byteServed!=t.byteCount)))?0x04:0));
            lastCompleted_[ch]=t;
            t=TypeIIState{};
        } else {
            t.transferring=true;
            t.remainingNs=t.transferNs>t.overrunNs?t.transferNs-t.overrunNs:0;
            t.overrunNs=0;
        }
        return true;
    }
    void cancelTypeII(unsigned ch) {
        if(ch<2) {
            typeII_[ch]=TypeIIState{};
            lastCompleted_[ch]=TypeIIState{};
        }
    }
    void advanceSeekNanoseconds(std::uint64_t ns) {
        if(!typeIIClockActive() || !ns)return;
        const auto spinup=miniSpinupNs_;
        miniSpinupNs_-=std::min(ns,miniSpinupNs_);
        for(unsigned ch=0;ch<2;++ch) {
            const auto rotationElapsed=ch || !hardwareControl_?ns:
                (miniMotorEnabled()?ns-std::min(ns,spinup):0);
            const auto rev=revolutionNanoseconds(ch);
            auto& q=force_[ch];
            const unsigned selected=registers_[ch?0x35:0x1d]&3;
            sampleForceReady(ch);
            if((q.mask&0x04) && forceReady(ch) &&
               rotationElapsed>=rev-rotationNs_[ch][selected]) {
                q.irq=true;
                setIrqLevel(ch,true);
            }
            if(headLoaded_[ch] && !controllerBusy(ch) && mediaReady(ch,selected)) {
                const auto count=rotationElapsed/rev+((rotationElapsed%rev+rotationNs_[ch][selected])>=rev?1:0);
                headIdleIndexes_[ch]+=unsigned(std::min<std::uint64_t>(15,count));
                if(headIdleIndexes_[ch]>=15)headLoaded_[ch]=false;
            }
            for(unsigned d=0;d<4;++d)
                rotationNs_[ch][d]=(rotationNs_[ch][d]+rotationElapsed%rev)%rev;
            auto& t=typeII_[ch];
            if(t.pending) {
                if(t.transferring && t.bytePaced && t.bytePeriodNs) {
                    const auto elapsed=t.transferNs-t.remainingNs+
                        std::min(ns,t.remainingNs);
                    progressTypeIIBytes(ch,elapsed);
                    if(t.firstWriteAborted)continue;
                }
                if(ns>=t.remainingNs) {
                    // Preserve elapsed time after ID arrival so a large
                    // Machine::advanceTimeNanoseconds() call can produce
                    // both events without requiring a second advance.
                    t.overrunNs+=ns-t.remainingNs;
                    t.remainingNs=0;
                } else t.remainingNs-=ns;
            }
        }
        for(unsigned ch=0;ch<2;++ch) {
            auto& t=tracks_[ch];
            if(!t.active || t.fastPio)continue;
            const auto rev=revolutionNanoseconds(ch);
            auto elapsed=ns;
            if(t.wait) {
                const auto step=std::min(t.wait,elapsed);
                t.wait-=step;elapsed-=step;
                if(t.wait)continue;
                t.ready=true;
            }
            t.elapsed=std::min(rev,t.elapsed+elapsed);
            const auto slots=std::min<std::uint64_t>(
                t.length-1,(t.elapsed*t.length)/rev);
            if(slots>t.slots) {
                if(t.ready || slots>t.nextSlot)t.lost=true;
                t.slots=slots;
                if(slots>=t.nextSlot)t.ready=true;
            }
        }
        for(unsigned ch=0;ch<2;++ch)for(unsigned d=0;d<4;++d)
            advanceTypeI(ch,d,ns,spinup);
    }
    void cancelSeek(unsigned ch,unsigned drive) {
        if(ch>1 || drive>3)return;
        auto& s=seek_[ch][drive];s.pending=false;s.complete=false;
    }
    bool seekBusy(unsigned ch,unsigned drive) const {return seek_.at(ch).at(drive).pending;}
    bool seekComplete(unsigned ch,unsigned drive) const {return seek_.at(ch).at(drive).complete;}
    void ackSeek(unsigned ch,unsigned drive) {seek_.at(ch).at(drive).complete=false;}
    unsigned headTrack(unsigned ch,unsigned drive) const {return seek_.at(ch).at(drive).head;}
    bool typeIStatusMode(unsigned ch) const {return typeIStatus_.at(ch);}
    // READY and TRACK00 are live drive inputs, not copies of the TR.
    BYTE typeIStatus(unsigned ch,unsigned drive) const {
        bool busy=false;
        for(const auto& s:seek_[ch])busy|=s.pending;
        const bool ready=driveEnabled(ch) && mediaReady(ch,drive);
        const bool clocked=seekTimed_ || (force_[ch].mask&4);
        const bool index=ready && (clocked?indexPulse(ch,drive):
            (++fastIndexPolls_[ch]%256u)<16u);
        // Fast mode has no rotational clock. Count the synthetic index
        // edges supplied to polling firmware for the idle head unload.
        if(!clocked && ready && !busy && headLoaded_[ch] &&
           (fastIndexPolls_[ch]%256u)==0 && ++headIdleIndexes_[ch]>=15)
            headLoaded_[ch]=false;
        return BYTE((busy?1:0) | typeIError_[ch] |
              (driveEnabled(ch) && seek_[ch][drive].head==0?0x04:0) |
              (index?0x02:0) |
              (ready?0:0x80) |
              (writeProtected(ch,drive) && driveEnabled(ch)?0x40:0) |
              (headLoaded_[ch] && driveEnabled(ch)?0x20:0));
    }
    // The controller drive-select bits address independent inserted media.
    void setMountedDrive(unsigned drive) {
        if(drive>3)throw std::invalid_argument("FDC drive must be 0..3");
        mountedDrive_=drive;
    }
    unsigned mountedDrive() const {return mountedDrive_;}
    bool present(unsigned drive) const {return drive<4 && !media2hd_[drive].raw.empty();}
    unsigned sectorsPerTrack(unsigned channel,unsigned drive=0) const {
        return channel<2 && drive<4?medium(channel,drive).sectorsPerTrack:0;
    }
    // Slot index of the first recorded ID with R==sector on the
    // physical track, or -1.  Duplicate R: first physical match,
    // like the real ID search.
    long findSector(unsigned channel,unsigned track,unsigned side,
                    unsigned sector,unsigned drive=0) const {
        if(channel>1 || drive>3 || !sector)return -1;
        const auto& disk=medium(channel,drive);
        if(track>=(channel?77u:40u))return -1;
        const std::size_t base=(std::size_t(track)*2+(side&1))*disk.sectorsPerTrack;
        for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
            const std::size_t idx=base+i;
            if(idx<disk.present.size() && disk.present[idx] &&
               disk.idR[idx]==sector)return long(idx);
        }
        return -1;
    }
    bool sectorPresent(unsigned channel,unsigned track,unsigned side,
                       unsigned sector,unsigned drive=0) const {
        return findSector(channel,track,side,sector,drive)>=0;
    }
    unsigned trackSectorCount(unsigned channel,unsigned track,unsigned side,
                              unsigned drive=0) const {
        if(channel>1 || drive>3 || track>=(channel?77u:40u))return 0;
        const auto& disk=medium(channel,drive);
        const std::size_t base=(std::size_t(track)*2+(side&1))*disk.sectorsPerTrack;
        unsigned count=0;
        for(unsigned i=0;i<disk.sectorsPerTrack;++i)
            if(base+i<disk.present.size() && disk.present[base+i])++count;
        return count;
    }
    // Rotational phase of a recorded ID: physical position within
    // the track divided by the track's sector count.
    std::uint64_t sectorPhase(unsigned channel,unsigned track,unsigned side,
                              unsigned sector,unsigned drive,
                              std::uint64_t rev) const {
        const long idx=findSector(channel,track,side,sector,drive);
        if(idx<0)return rev/64;
        return slotPhase(medium(channel,drive),track,side,std::size_t(idx),rev);
    }
    // D88 header byte 1Ah, bit 4 is the physical write-protect flag.
    bool writeProtected(unsigned ch,unsigned drive) const {
        if(ch>1 || drive>3)return false;
        const auto& disk=medium(ch,drive);
        return disk.d88.size()>0x1a && (disk.d88[0x1a]&0x10);
    }
    bool has2d(unsigned drive=0) const {return drive<4 && !media2d_[drive].raw.empty();}
    bool has2hd(unsigned drive=0) const {return drive<4 && !media2hd_[drive].raw.empty();}
    bool hasAny2d() const {
        for(const auto& disk:media2d_)if(!disk.raw.empty())return true;
        return false;
    }
    bool hasAny2hd() const {
        for(const auto& disk:media2hd_)if(!disk.raw.empty())return true;
        return false;
    }
    // Stage 4-B: Only exchange media at a quiescent FDC boundary.
    // Reject a selected drive with an active seek, track write, timed
    // sector command or outstanding PIO/DMA bytes. The host UI must
    // also suspend guest CPU, sub-CPU and PTM before calling these.
    bool canExchangeMedia(unsigned channel,unsigned drive) const {
        if(channel>1 || drive>3)return false;
        if(seek_[channel][drive].pending || trackBusy(channel,drive) ||
           typeIIBusy(channel,drive))return false;
        if(transfer_[channel].drive==drive && transferActive(channel))return false;
        return true;
    }
    // Fully prepare a replacement in a temporary FloppyDevice, then swap
    // the media records without allocating or invalidating a failed mount.
    // The old media remains intact if validation or file opening fails.
    // A physical eject interrupts unfinished I/O. Completed sectors have
    // already passed through the host writer; never commit a partial FIFO
    // or WRITE TRACK stream to either the old or the replacement medium.
    // Return whether a command was aborted, for CPU-local FDC latches.
    bool exchangeMedia(unsigned channel,unsigned drive,FloppyDevice& replacement) {
        if(channel>1 || drive>3)
            throw std::invalid_argument("FDD channel/drive out of range");
        const bool aborted=!canExchangeMedia(channel,drive);
        if(typeIIBusy(channel,drive))cancelTypeII(channel);
        if(lastCompleted_[channel].drive==drive)
            lastCompleted_[channel]=TypeIIState{};
        if(trackBusy(channel,drive))cancelTrackWrite(channel);
        if(transfer_[channel].drive==drive && transferActive(channel)) {
            transferError(channel,0x04); // lost data, no DRQ
        }
        if(aborted) {
            const unsigned statusReg=channel?0x30:0x18;
            registers_[statusReg]=0x04;
            if(channel==0)registers_[0x1c]&=0x01;
            registers_[channel?0x37:0x1f]=0x40;
        }
        using std::swap;
        swap(medium(channel,drive),replacement.medium(channel,drive));
        if(commandFault_.channel==channel && commandFault_.drive==drive)
            clearCommandFault();
        // Inserting a disk does not move the physical head.
        cancelSeek(channel,drive);
        rotationNs_[channel][drive]=0;
        sampleForceReady(channel);
        if(commandWake_)commandWake_();
        return aborted;
    }
    // Fill present/ID records for a uniform geometry.  The native
    // 2HD boot track (track 0 side 0) records FM 128-byte sectors.
    static void initUniformIds(Disk& disk,unsigned tracks) {
        disk.tracks=tracks;
        const std::size_t total=std::size_t(tracks)*2*disk.sectorsPerTrack;
        disk.present.assign(total,true);
        disk.idC.assign(total,0);disk.idH.assign(total,0);
        disk.idR.assign(total,0);disk.idN.assign(total,0);
        for(unsigned t=0;t<tracks*2;++t)
            for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
                const std::size_t idx=std::size_t(t)*disk.sectorsPerTrack+i;
                disk.idC[idx]=BYTE(t/2);disk.idH[idx]=BYTE(t&1);
                disk.idR[idx]=BYTE(i+1);
                const unsigned len=disk.lengths[idx];
                disk.idN[idx]=BYTE(len==128?0:len==256?1:len==512?2:3);
            }
    }
    void load2d(const std::vector<BYTE>& raw,unsigned drive=0) {
        if(drive>3)throw std::invalid_argument("2D drive must be 0..3");
        if(raw.size()!=40u*2*16*256)
            throw std::invalid_argument("FM-11 2D raw image must be 327680 bytes");
        cancelMediaWork(0,drive);
        auto& disk=media2d_[drive];
        disk.raw=raw;
        disk.d88.clear();
        disk.compact2hd=false;
        disk.sectorsPerTrack=16;
        disk.slotSize=256;
        disk.offsets.assign(40u*2*16,0);
        disk.lengths.assign(disk.offsets.size(),256);
        disk.mfm.assign(disk.offsets.size(),true);
        disk.deleted.assign(disk.offsets.size(),false);
        disk.sectorStatus.assign(disk.offsets.size(),0);
        initUniformIds(disk,40);
        disk.dirty=false;
        sampleForceReady(0);
        if(commandWake_)commandWake_();
    }
    static constexpr std::size_t padded2hdSize=77u*2*26*256;
    static constexpr std::size_t compact2hdSize=padded2hdSize-26u*128;
    static bool isRaw2hdSize(std::size_t size) {
        return size==padded2hdSize || size==compact2hdSize || size==77u*2*8*1024;
    }
    void load2hd(const std::vector<BYTE>& raw,unsigned drive=0) {
        if(drive>3)throw std::invalid_argument("2HD drive must be 0..3");
        const bool compact=raw.size()==compact2hdSize;
        const bool native=compact || raw.size()==padded2hdSize;
        if(!isRaw2hdSize(raw.size()))
            throw std::invalid_argument("unsupported FM-11 2HD raw image size");
        cancelMediaWork(1,drive);
        auto& disk=media2hd_[drive];
        disk.compact2hd=compact;
        if(compact) {
            // Normalize to 256-byte slots internally, preserving the
            // packed 128-byte boot-side sectors in the host image.
            disk.raw.assign(padded2hdSize,0);
            for(unsigned i=0;i<26;++i)
                std::copy_n(raw.begin()+i*128,128,disk.raw.begin()+i*256);
            std::copy(raw.begin()+26*128,raw.end(),disk.raw.begin()+26*256);
        } else disk.raw=raw;
        disk.d88.clear();
        disk.sectorsPerTrack=native?26:8;
        disk.slotSize=native?256:1024;
        disk.offsets.assign(77u*2*disk.sectorsPerTrack,0);
        disk.lengths.assign(disk.offsets.size(),disk.slotSize);
        if(compact)std::fill_n(disk.lengths.begin(),26,128);
        disk.mfm.assign(disk.offsets.size(),true);
        if(compact)std::fill_n(disk.mfm.begin(),26,false);
        disk.deleted.assign(disk.offsets.size(),false);
        disk.sectorStatus.assign(disk.offsets.size(),0);
        initUniformIds(disk,77);
        disk.dirty=false;
        sampleForceReady(1);
        if(commandWake_)commandWake_();
    }
    void loadD88(const std::vector<BYTE>& d88,unsigned drive=0) {
        loadD88Medium(d88,drive,false);
    }
    void loadD882hd(const std::vector<BYTE>& d88,unsigned drive=0) {
        loadD88Medium(d88,drive,true);
    }
    // One recorded sector, used by the D88 loader and WRITE TRACK.
    struct SectorRecord {
        BYTE c=0,h=0,r=0,n=0;
        unsigned length=0;
        bool mfm=true,deleted=false;
        BYTE status=0;
        std::size_t d88Offset=0;
        std::vector<BYTE> data;
    };
    // Physical track capacity in bytes at the recorded density,
    // including per-sector ID/data overhead.  Images that cannot
    // fit on real media are rejected; everything else is accepted.
    static bool trackFits(bool is2hd,const std::vector<SectorRecord>& records) {
        // Measure in MFM byte times. FM consumes twice the time
        // per decoded byte; a mixed-density image cannot use the
        // full MFM capacity for its FM records.
        unsigned used=0;
        for(const auto& rec:records)
            used+=(rec.length+(rec.mfm?62u:47u))*(rec.mfm?1u:2u);
        return used<=(is2hd?10416u:6250u);
    }
    // Publish per-track records as the medium, padding slots to the
    // maximum sector count/size.  Caller handles persistence.
    static void publishRecords(Disk& disk,unsigned tracks,
                               const std::vector<std::vector<SectorRecord>>& perTrack) {
        unsigned maxSectors=1,maxSlot=128;
        for(const auto& track:perTrack) {
            maxSectors=std::max(maxSectors,unsigned(track.size()));
            for(const auto& rec:track)maxSlot=std::max(maxSlot,rec.length);
        }
        disk.tracks=tracks;
        disk.sectorsPerTrack=maxSectors;
        disk.slotSize=maxSlot;
        const std::size_t total=std::size_t(tracks)*2*maxSectors;
        disk.raw.assign(total*maxSlot,0);
        disk.offsets.assign(total,0);
        disk.lengths.assign(total,maxSlot);
        disk.mfm.assign(total,true);
        disk.deleted.assign(total,false);
        disk.sectorStatus.assign(total,0);
        disk.present.assign(total,false);
        disk.idC.assign(total,0);disk.idH.assign(total,0);
        disk.idR.assign(total,0);disk.idN.assign(total,0);
        for(unsigned t=0;t<tracks*2 && t<perTrack.size();++t)
            for(unsigned i=0;i<perTrack[t].size();++i) {
                const auto& rec=perTrack[t][i];
                const std::size_t idx=std::size_t(t)*maxSectors+i;
                disk.present[idx]=true;
                disk.idC[idx]=rec.c;disk.idH[idx]=rec.h;
                disk.idR[idx]=rec.r;disk.idN[idx]=rec.n;
                disk.lengths[idx]=rec.length;
                disk.mfm[idx]=rec.mfm;
                disk.deleted[idx]=rec.deleted;
                disk.sectorStatus[idx]=rec.status;
                disk.offsets[idx]=rec.d88Offset;
                std::copy(rec.data.begin(),rec.data.end(),
                          disk.raw.begin()+idx*maxSlot);
            }
    }
    // Extract the current medium as per-track records (for format).
    static std::vector<std::vector<SectorRecord>> extractRecords(const Disk& disk) {
        std::vector<std::vector<SectorRecord>> perTrack(
            std::size_t(disk.tracks)*2);
        for(unsigned t=0;t<disk.tracks*2;++t)
            for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
                const std::size_t idx=std::size_t(t)*disk.sectorsPerTrack+i;
                if(idx>=disk.present.size() || !disk.present[idx])continue;
                SectorRecord rec;
                rec.c=disk.idC[idx];rec.h=disk.idH[idx];
                rec.r=disk.idR[idx];rec.n=disk.idN[idx];
                rec.length=disk.lengths[idx];
                rec.mfm=disk.mfm[idx];
                rec.deleted=disk.deleted[idx];
                rec.status=disk.sectorStatus[idx];
                rec.d88Offset=disk.offsets[idx];
                const std::size_t pos=idx*disk.slotSize;
                rec.data.resize(rec.length);
                std::copy_n(disk.raw.begin()+pos,rec.length,rec.data.begin());
                perTrack[t].push_back(std::move(rec));
            }
        return perTrack;
    }
    static constexpr std::size_t d88HeaderSize=0x2b0;
    static constexpr unsigned d88TrackEntries=164;
    static std::uint32_t d88Le32(const std::vector<BYTE>& bytes,std::size_t off) {
        return std::uint32_t(bytes[off])|(std::uint32_t(bytes[off+1])<<8)|
               (std::uint32_t(bytes[off+2])<<16)|(std::uint32_t(bytes[off+3])<<24);
    }
    static void d88Put32(std::vector<BYTE>& bytes,std::size_t off,std::uint32_t val) {
        for(unsigned k=0;k<4;++k)bytes[off+k]=BYTE(val>>(8*k));
    }
    void loadD88Medium(const std::vector<BYTE>& d88,unsigned drive,bool is2hd) {
        if(drive>3)throw std::invalid_argument("D88 drive must be 0..3");
        // D88 header: 0x2B0 bytes, 164 little-endian track offsets.
        const unsigned tracks=is2hd?77:40;
        // D88 defines 00h=2D, 10h=2DD, 20h=2HD.  FM-11's
        // 40x2x16x256 Mini-FDC geometry is also commonly tagged 10h.
        if(d88.size()<d88HeaderSize)
            throw std::invalid_argument("D88 header is truncated");
        auto le16=[&](std::size_t offset)->unsigned {
            return unsigned(d88[offset])|(unsigned(d88[offset+1])<<8);
        };
        if(d88Le32(d88,0x1c)!=d88.size())
            throw std::invalid_argument("D88 disk size field does not match file");
        if(is2hd ? d88[0x1b]!=0x20 :
                    (d88[0x1b]!=0x00 && d88[0x1b]!=0x10))
            throw std::invalid_argument(is2hd?"D88 is not a 2HD disk image":
                                             "D88 is not a 2D/2DD disk image");
        // Accept any per-track geometry real hardware could read:
        // mixed sector sizes/counts, sparse tracks, ID C/H that
        // differ from the physical position, mixed density.
        // Sector sizes above 1024 (N>=4) are rejected for now.
        // Container offsets must describe disjoint track areas. Physical
        // track numbers need not appear in file order, and padding between
        // tracks is permitted. Extra capture tracks outside the mounted
        // geometry are checked structurally and retained as opaque bytes.
        std::vector<std::size_t> starts;
        for(unsigned t=0;t<d88TrackEntries;++t) {
            const auto start=d88Le32(d88,0x20+4*t);
            if(!start)continue;
            if(start<d88HeaderSize || start>d88.size()-16)
                throw std::invalid_argument("D88 track offset out of range");
            starts.push_back(start);
        }
        std::sort(starts.begin(),starts.end());
        if(std::adjacent_find(starts.begin(),starts.end())!=starts.end())
            throw std::invalid_argument("D88 duplicate track offset");
        starts.push_back(d88.size());
        std::vector<std::vector<SectorRecord>> perTrack(tracks*2);
        for(unsigned trackIndex=0;trackIndex<d88TrackEntries;++trackIndex) {
            const auto trackStart=d88Le32(d88,0x20+trackIndex*4);
            if(!trackStart)continue; // unformatted track
            const auto trackEnd=*std::upper_bound(starts.begin(),starts.end(),trackStart);
            std::size_t cursor=trackStart;
            if(trackEnd-cursor<16)
                throw std::invalid_argument("D88 sector header crosses track boundary");
            const auto sectors=le16(cursor+4);
            if(trackIndex>=tracks*2) {
                // Extra capture cylinders are not visible to the FDC.
                // Validate their record boundaries without imposing the
                // mounted medium's supported CHRN/length/capacity rules.
                if(!sectors)throw std::invalid_argument("D88 sector count is invalid");
                for(unsigned i=0;i<sectors;++i) {
                    if(trackEnd-cursor<16)
                        throw std::invalid_argument("D88 sector header crosses track boundary");
                    if(le16(cursor+4)!=sectors)
                        throw std::invalid_argument("D88 sector layout is not supported");
                    const auto length=le16(cursor+14);
                    cursor+=16;
                    if(length>trackEnd-cursor)
                        throw std::invalid_argument("D88 sector data crosses track boundary");
                    cursor+=length;
                }
                continue;
            }
            if(sectors==0 || sectors>64)
                throw std::invalid_argument("D88 sector count is invalid");
            for(unsigned i=0;i<sectors;++i) {
                if(trackEnd-cursor<16)
                    throw std::invalid_argument("D88 sector header crosses track boundary");
                SectorRecord rec;
                rec.c=d88[cursor];rec.h=d88[cursor+1];
                rec.r=d88[cursor+2];rec.n=d88[cursor+3];
                const unsigned count=le16(cursor+4);
                rec.length=le16(cursor+14);
                if(count!=sectors || !rec.r || rec.n>3 ||
                   rec.length!=(128u<<rec.n) ||
                   !(d88[cursor+8]==0 || d88[cursor+8]==0x10 ||
                     d88[cursor+8]==0xa0 || d88[cursor+8]==0xb0 ||
                     d88[cursor+8]==0xe0 || d88[cursor+8]==0xf0))
                    throw std::invalid_argument(
                        "D88 sector layout is not supported");
                rec.mfm=(d88[cursor+6]&0x40)==0;
                // +7 bit4 is the deleted-mark flag; some writers use
                // status +8=10h for the same thing instead.
                rec.deleted=(d88[cursor+7]&0x10)!=0 || d88[cursor+8]==0x10;
                rec.status=d88[cursor+8]==0x10?0:d88[cursor+8];
                cursor+=16;
                if(rec.length>trackEnd-cursor)
                    throw std::invalid_argument("D88 sector data crosses track boundary");
                rec.d88Offset=cursor;
                rec.data.resize(rec.length);
                std::copy_n(d88.begin()+cursor,rec.length,rec.data.begin());
                cursor+=rec.length;
                perTrack[trackIndex].push_back(std::move(rec));
            }
            if(!trackFits(is2hd,perTrack[trackIndex]))
                throw std::invalid_argument(
                    "D88 track exceeds physical media capacity");
        }
        cancelMediaWork(is2hd?1:0,drive);
        auto& disk=is2hd?media2hd_[drive]:media2d_[drive];
        disk.compact2hd=false;
        publishRecords(disk,tracks,perTrack);
        disk.d88=d88;
        disk.dirty=false;
        sampleForceReady(is2hd?1:0);
        if(commandWake_)commandWake_();
    }

    // Decode WD17xx WRITE TRACK fields: zero sync, FE C/H/R/N F7
    // address field and FB/F8 data field ending in F7. Require a
    // correctly sized sector records before writing. D88 can retain
    // nonstandard IDs; RAW must use its implicit canonical layout.
    using ImageWriter=std::function<bool(unsigned,unsigned,const std::vector<BYTE>&)>;
    void setImageWriter(ImageWriter writer) {imageWriter_=std::move(writer);}

    bool formatTrack(unsigned channel,unsigned track,unsigned side,unsigned drive,
                     const std::vector<BYTE>& stream) {
        if(channel>1 || drive>3 || side>1)return false;
        auto& disk=medium(channel,drive);
        if(writeProtected(channel,drive) || disk.raw.empty() ||
           track>=(channel==0?40u:77u))return false;
        // Strict WRITE TRACK uses DDEN, independent of the old IDs.
        // Legacy mode retains the stored track density.
        const bool formatMfm=readTrackMfm(channel,track,side,drive);
        if(hardwareControl_ && (!mediaReady(channel,drive) ||
            !formatDensityAllowed(channel,track,side,drive)))return false;
        // Parse every FE address field and its data field, whatever
        // the sector size (128..1024) and count, like the real
        // controller writing what the CPU streams.
        std::vector<SectorRecord> records;
        for(std::size_t i=0;i+5<stream.size();) {
            if(stream[i]!=0xfe) {++i;continue;}
            const BYTE c=stream[i+1],h=stream[i+2],r=stream[i+3],n=stream[i+4];
            if(stream[i+5]==0xf7 && (!r || n>3))return false;
            if(!r || n>3 || stream[i+5]!=0xf7) {++i;continue;}
            const unsigned size=128u<<n;
            std::size_t mark=i+6;
            while(mark<stream.size() && stream[mark]!=0xfb &&
                  stream[mark]!=0xf8 && stream[mark]!=0xf9 &&
                  stream[mark]!=0xfa && stream[mark]!=0xfe)++mark;
            if(mark>=stream.size() || stream[mark]==0xfe ||
               mark+1+size>=stream.size() || stream[mark+1+size]!=0xf7)
                {++i;continue;}
            SectorRecord rec;
            rec.c=c;rec.h=h;rec.r=r;rec.n=n;rec.length=size;
            rec.mfm=formatMfm;
            rec.deleted=stream[mark]!=0xfb;
            rec.data.resize(size);
            std::copy_n(stream.begin()+mark+1,size,rec.data.begin());
            if(hardwareControl_) {
                bool bad=false;
                for(auto& byte:rec.data) {
                    // F7 expands into two CRC bytes, so a literal F7
                    // in a fixed-length data field cannot be
                    // represented here.
                    if(byte==0xf7)bad=true;
                    if(formatMfm && byte==0xf5)byte=0xa1;
                    else if(formatMfm && byte==0xf6)byte=0xc2;
                }
                if(bad)return false;
            }
            records.push_back(std::move(rec));
            i=mark+2+size;
        }
        if(records.empty() || records.size()>64)return false;
        if(!trackFits(channel==1,records))return false;
        const unsigned target=track*2+side;
        Disk newDisk=disk;
        if(disk.d88.empty()) {
            // RAW stores payloads in ascending R order and cannot carry
            // arbitrary IDs, sector lengths, density or deleted marks.
            // Validate the target track, not the maxima over the disk.
            // Interleave is not representable in RAW: retain the
            // historical canonical R order both in memory and on disk.
            const unsigned count=disk.sectorsPerTrack;
            if(records.size()!=count)return false;
            std::sort(records.begin(),records.end(),
                      [](const SectorRecord& a,const SectorRecord& b){return a.r<b.r;});
            const std::size_t base=std::size_t(target)*count;
            for(unsigned i=0;i<count;++i) {
                const auto& rec=records[i];
                const auto idx=base+i;
                if(rec.c!=track || rec.h!=side || rec.r!=i+1 ||
                   rec.n!=disk.idN[idx] || rec.length!=disk.lengths[idx] ||
                   rec.mfm!=disk.mfm[idx] || rec.deleted)return false;
            }
            for(unsigned i=0;i<count;++i) {
                const auto idx=base+i;
                auto dst=newDisk.raw.begin()+idx*disk.slotSize;
                std::fill_n(dst,disk.slotSize,BYTE(0));
                std::copy_n(records[i].data.begin(),records[i].length,dst);
                newDisk.deleted[idx]=false;
                newDisk.sectorStatus[idx]=0;
            }
        } else {
            // Replace only the formatted track's records. All bytes in
            // other tracks (including reserved header fields and padding)
            // remain exactly as loaded. Offset-table entries and cached
            // sector offsets must move together if the track changes size.
            auto perTrack=extractRecords(disk);
            const auto& old=perTrack[target];
            const std::size_t first=old.empty()?disk.d88.size():
                d88Le32(disk.d88,0x20+4*target);
            const std::size_t last=old.empty()?first:old.back().d88Offset+old.back().length;
            std::vector<BYTE> encoded;
            for(auto& rec:records) {
                const auto header=encoded.size();
                encoded.resize(header+16,0);
                encoded[header]=rec.c;
                encoded[header+1]=rec.h;
                encoded[header+2]=rec.r;
                encoded[header+3]=rec.n;
                encoded[header+4]=BYTE(records.size());
                encoded[header+5]=BYTE(records.size()>>8);
                encoded[header+6]=rec.mfm?0:0x40;
                encoded[header+7]=rec.deleted?0x10:0;
                encoded[header+8]=rec.status;
                encoded[header+14]=BYTE(rec.length);
                encoded[header+15]=BYTE(rec.length>>8);
                rec.d88Offset=first+encoded.size();
                encoded.insert(encoded.end(),rec.data.begin(),rec.data.end());
            }
            if(disk.d88.size()-(last-first)>
               std::numeric_limits<std::uint32_t>::max()-encoded.size())return false;
            const std::size_t newEnd=first+encoded.size();
            auto relocated=[&](std::size_t off) {
                return off>=last?newEnd+(off-last):off;
            };
            std::vector<BYTE> newD88;
            newD88.reserve(newEnd+disk.d88.size()-last);
            newD88.insert(newD88.end(),disk.d88.begin(),disk.d88.begin()+first);
            newD88.insert(newD88.end(),encoded.begin(),encoded.end());
            newD88.insert(newD88.end(),disk.d88.begin()+last,disk.d88.end());
            for(unsigned t=0;t<d88TrackEntries;++t) {
                const auto off=d88Le32(disk.d88,0x20+4*t);
                if(t==target)d88Put32(newD88,0x20+4*t,std::uint32_t(first));
                else if(off) {
                    d88Put32(newD88,0x20+4*t,std::uint32_t(relocated(off)));
                    if(t<perTrack.size())
                        for(auto& rec:perTrack[t])rec.d88Offset=relocated(rec.d88Offset);
                }
            }
            d88Put32(newD88,0x1c,std::uint32_t(newD88.size()));
            perTrack[target]=std::move(records);
            publishRecords(newDisk,disk.tracks,perTrack);
            newDisk.d88=std::move(newD88);
        }
        std::vector<BYTE> packed;
        if(disk.compact2hd)packed=packCompact2hd(newDisk.raw);
        const auto& output=disk.compact2hd?packed:
            (newDisk.d88.empty()?newDisk.raw:newDisk.d88);
        if(imageWriter_ && !imageWriter_(channel,drive,output))return false;
        newDisk.dirty=true;
        disk=std::move(newDisk);
        return true;
    }

    bool sectorOffset(unsigned channel,unsigned track,unsigned side,unsigned sector,
                      unsigned drive,std::size_t& offset,BYTE command=0,
                      bool writing=false) const {
        if(channel>1 || drive>3)return false;
        const auto found=searchSlot(channel,drive,searchHead(channel,track,drive),
                                    side,track,sector,command,false,writing,false,0);
        if(found<0)return false;
        offset=std::size_t(found)*medium(channel,drive).slotSize;
        return true;
    }
    unsigned sectorLengthAt(unsigned ch,unsigned drive,std::size_t offset) const {
        const auto& disk=medium(ch,drive);
        return disk.lengths.at(offset/disk.slotSize);
    }
    BYTE slotReadStatus(unsigned ch,unsigned drive,std::size_t idx) const {
        const auto& disk=medium(ch,drive);
        return BYTE((disk.deleted[idx]?0x20:0)|(idStatus(ch,drive,idx)==0xb0?8:0));
    }
    BYTE sectorReadStatusAt(unsigned ch,unsigned drive,std::size_t offset) const {
        return slotReadStatus(ch,drive,offset/medium(ch,drive).slotSize);
    }
    // FDC-3 Type II status classification, shared by both adapters
    // and both timing modes. The physical side comes from the
    // FD1C/FD34 latch; command bits S/C only compare the ID H field
    // against it (the FM-11 side wiring is the latch, not SSO).
    static bool sideCompareOk(BYTE command,unsigned idH) {
        return !(command&0x02) || ((command>>3)&1)==idH;
    }
    bool sectorDeleted(unsigned channel,unsigned track,unsigned side,
                       unsigned sector,unsigned drive=0) const {
        const auto& disk=medium(channel,drive);
        if(!sector)return false;
        const long found=findSector(channel,track,side,sector,drive);
        if(found<0)return false;
        const auto idx=std::size_t(found);
        return idx<disk.deleted.size() && disk.deleted[idx];
    }
    BYTE sectorMark(unsigned channel,unsigned track,unsigned side,
                    unsigned sector,unsigned drive=0) const {
        if(!sector)return 0;
        const long found=findSector(channel,track,side,sector,drive);
        if(found<0)return 0;
        const auto idx=std::size_t(found);
        return idStatus(channel,drive,idx);
    }
    // Completion status of a successful READ SECTOR data phase:
    // record type (deleted mark) and data-field CRC.
    BYTE sectorReadStatus(unsigned channel,unsigned track,unsigned side,
                          unsigned sector,unsigned drive=0) const {
        return BYTE((sectorDeleted(channel,track,side,sector,drive)?0x20:0) |
                    (sectorMark(channel,track,side,sector,drive)==0xb0?0x08:0));
    }
    // Completion status when the ID search cannot match: NOT READY
    // when there is no usable drive/media, otherwise Record Not
    // Found, with CRC when a bad ID field was encountered on the
    // physical track under the head (data sheet: S3 with S4 set
    // means an error in one or more ID fields).
    BYTE typeIIFailureStatus(unsigned channel,unsigned drive,unsigned track,
                             unsigned side,unsigned sector) const {
        const auto& disk=medium(channel,drive);
        if(disk.raw.empty() || !driveEnabled(channel) ||
           !motorAvailable(channel))return 0x80;
        BYTE status=0x10;
        const unsigned head=searchHead(channel,track,drive);
        if(head<disk.tracks && side<2) {
            const auto base=trackBase(disk,head,side);
            for(unsigned i=0;i<disk.sectorsPerTrack;++i)
                if(base+i<disk.present.size() && disk.present[base+i] &&
                   densityMatches(channel,disk,base+i) &&
                   idStatus(channel,drive,base+i)==0xa0)status|=0x08;
        }
        (void)sector;
        return status;
    }
    // Live Type II status bits while BUSY: NOT READY and (for
    // writes) write protect are drive inputs, not latches.
    BYTE typeIIBusyStatus(unsigned channel,unsigned drive) const {
        if(channel>=typeII_.size() || drive>=4)return 0x80;
        BYTE status=0x01;
        if(!mediaReady(channel,drive))status|=0x80;
        if(typeIIWriting(channel) && writeProtected(channel,drive))
            status|=0x40;
        if(typeIIBytePaced(channel)) {
            if(typeIIByteReady(channel))status|=0x02;
            if(typeIILostData(channel))status|=0x04;
        } else if(typeIITransferring(channel,drive) &&
                  (transferStatus(channel)&0x02))status|=0x03;
        return status;
    }
    bool sectorMfm(unsigned channel,unsigned track,unsigned side,unsigned sector,unsigned drive=0) const {
        const auto& disk=medium(channel,drive);
        if(!sector)return true;
        const long found=findSector(channel,track,side,sector,drive);
        if(found<0)return true;
        const auto idx=std::size_t(found);
        return idx>=disk.mfm.size() || disk.mfm[idx];
    }
    std::size_t sectorLength(unsigned channel,unsigned track=0,unsigned side=0,
                             unsigned sector=1,unsigned drive=0) const {
        const auto& disk=medium(channel,drive);
        const long found=findSector(channel,track,side,sector,drive);
        if(found<0)return disk.slotSize;
        const auto idx=std::size_t(found);
        return idx<disk.lengths.size()?disk.lengths[idx]:disk.slotSize;
    }
    BYTE read(unsigned channel,std::size_t offset,unsigned drive=0) const {
        return medium(channel,drive).raw.at(offset);
    }
    void write(unsigned channel,std::size_t offset,BYTE value,unsigned drive=0) {
        auto& disk=medium(channel,drive);
        disk.raw.at(offset)=value;
        disk.dirty=true;
        if(!disk.d88.empty()) {
            const auto idx=offset/disk.slotSize;
            const auto inSector=offset%disk.slotSize;
            if(inSector<disk.lengths.at(idx))
                disk.d88.at(disk.offsets.at(idx)+inSector)=value;
        }
    }
    // Callback persists one complete sector to the selected host image.
    // Both CPU boards, including their PIO and DMA paths, use it.
    using SectorWriter=std::function<bool(unsigned,unsigned,std::size_t,const BYTE*,std::size_t)>;
    void setSectorWriter(SectorWriter writer) {sectorWriter_=std::move(writer);}
    // A completed WRITE SECTOR records the command's data address
    // mark (a0) and clears any recorded CRC/mark-missing status:
    // the data field, its mark and its CRC are rewritten whole.
    // Host persistence failure is a Write Fault, not RNF.
    bool writeSector(unsigned channel,std::size_t offset,const BYTE* bytes,
                     unsigned drive=0,bool deletedMark=false) {
        if(channel>1)return false;
        auto& status=transfer_[channel].status;
        if(drive>3 || !bytes) {status=0x20;return false;}
        if(writeProtected(channel,drive)) {status=0x40;return false;}
        auto& disk=medium(channel,drive);
        if(!disk.slotSize || offset%disk.slotSize || offset>=disk.raw.size()) {
            status=0x20;return false;
        }
        const auto index=offset/disk.slotSize;
        if(index>=disk.lengths.size() || index>=disk.present.size() ||
           !disk.present[index]) {status=0x20;return false;}
        const auto length=disk.lengths[index];
        if(!length || length>disk.slotSize || length>disk.raw.size()-offset ||
           (!disk.d88.empty() && (index>=disk.offsets.size() ||
             disk.offsets[index]>disk.d88.size() ||
             length>disk.d88.size()-disk.offsets[index]))) {
            status=0x20;return false;
        }
        // RAW cannot persist a deleted data mark, even if its payload
        // fits. Reject the write instead of inventing session-only state.
        if(disk.d88.empty() && deletedMark) {status=0x20;return false;}
        const bool headerChange=index<disk.deleted.size() &&
            (disk.deleted[index]!=deletedMark ||
             (index<disk.sectorStatus.size() && disk.sectorStatus[index]!=0));
        if(headerChange && !disk.d88.empty() && imageWriter_) {
            // The D88 sector header bytes change with the data, so
            // persist the whole container like WRITE TRACK does.
            auto newD88=disk.d88;
            newD88[disk.offsets[index]-9]=deletedMark?0x10:0;
            newD88[disk.offsets[index]-8]=0;
            std::copy_n(bytes,length,newD88.begin()+disk.offsets[index]);
            if(!imageWriter_(channel,drive,newD88)) {status=0x20;return false;}
            disk.d88=std::move(newD88);
            std::copy_n(bytes,length,disk.raw.begin()+offset);
        } else {
            if(sectorWriter_ && !sectorWriter_(channel,drive,offset,bytes,length)) {
                status=0x20;
                return false;
            }
            for(std::size_t i=0;i<length;++i)write(channel,offset+i,bytes[i],drive);
            if(headerChange && !disk.d88.empty()) {
                disk.d88[disk.offsets[index]-9]=deletedMark?0x10:0;
                disk.d88[disk.offsets[index]-8]=0;
            }
        }
        if(index<disk.deleted.size())disk.deleted[index]=deletedMark;
        if(index<disk.sectorStatus.size())disk.sectorStatus[index]=0;
        disk.dirty=true;
        return true;
    }
    std::size_t hostImageOffset(unsigned channel,std::size_t rawOffset,unsigned drive=0) const {
        const auto& disk=medium(channel,drive);
        if(!disk.d88.empty())
            return disk.offsets.at(rawOffset/disk.slotSize)+(rawOffset%disk.slotSize);
        if(disk.compact2hd) {
            if(rawOffset<26u*256)
                return (rawOffset/256)*128+rawOffset%256;
            return rawOffset-26u*128;
        }
        return rawOffset;
    }
    // FDC control/data registers are system-side, not CPU-card local.
    // Command and data ports are dispatched separately by DMA adapters.
    BYTE registerValue(unsigned reg) const {return registers_.at(reg);}
    void writeRegister(unsigned reg,BYTE value) {registers_.at(reg)=value;}
    BYTE& registerLatch(unsigned reg) {return registers_.at(reg);}
    bool controllerBusy(unsigned ch) const {
        if(ch>=typeII_.size())return false;
        if(transferActive(ch) || typeII_[ch].pending || tracks_[ch].active)return true;
        for(const auto& seek:seek_[ch])if(seek.pending)return true;
        return false;
    }
    // The write-only command latch is distinct from the read-only
    // status latch at the same I/O address. Ignore unsupported guest
    // writes during BUSY; FORCE INTERRUPT is the documented exception.
    bool acceptCommand(unsigned ch,BYTE command) {
        if(ch>=command_.size())return false;
        if((ch && standardReset()) || (controllerBusy(ch) && (command&0xf0)!=0xd0))return false;
        if((command&0xf0)==0xd0)return true;
        command_[ch]=command;
        cancelForceInterrupt(ch);
        typeIStatus_[ch]=(command&0x80)==0;
        if((command&0x80) && (command&0xf0)!=0xd0) {headLoaded_[ch]=true;headIdleIndexes_[ch]=0;}
        setIrqLevel(ch,false);
        return true;
    }
    BYTE commandLatch(unsigned ch) const {return command_.at(ch);}
    bool& typeIStatusLatch(unsigned ch) {return typeIStatus_.at(ch);}
    void writeGuestRegister(unsigned reg,BYTE value) {
        const unsigned ch=reg>=0x30?1:0;
        if(!(ch && standardReset()) && !controllerBusy(ch))writeRegister(reg,value);
    }
    bool driveEnabled(unsigned ch) const {return !(registers_[ch?0x35:0x1d]&0x40);}
    bool miniMotorEnabled() const {return registers_[0x1d]&0x80;}
    bool standardMfm() const {return registers_[0x34]&0x40;}
    bool standardReset() const {return registers_[0x34]&0x80;}
    bool irqLevel(unsigned ch) const {
        return ch<immediateIrq_.size() &&
               (immediateIrq_[ch] || (registers_[ch?0x37:0x1f]&0x40));
    }
    void setIrqLevel(unsigned ch,bool level) {
        if(ch>=immediateIrq_.size())return;
        level=level || immediateIrq_[ch];
        auto& latch=registers_[ch?0x37:0x1f];
        latch=BYTE((latch&~0x40)|(level?0x40:0));
        if(!ch)registers_[0x1c]=BYTE((registers_[0x1c]&1)|(level?0x40:0));
    }
    void acknowledgeStatus(unsigned ch) {
        if(ch>=force_.size())return;
        force_[ch].irq=false;
        if(!immediateIrq_[ch])setIrqLevel(ch,false);
    }
    BYTE interfaceStatus(unsigned ch) const {
        if(ch>=force_.size())return 0;
        const bool drq=typeIIBytePaced(ch)?typeIIByteReady(ch):
            (trackByteReady(ch) || (transferStatus(ch)&2));
        return BYTE((ch?0:registers_[0x1c]&1)|(irqLevel(ch)?0x40:0)|(drq?0x80:0));
    }
    BYTE standardSense() const {
        // RDY0..3 retain the established positive convention; DSNS
        // is not yet known. Fujitsu's 8088 disk BIOS interprets bit 7
        // high as the 256-byte-sector standard disk type; low selects
        // 128 bytes and truncates DMA for our supported 2HD media.
        // The actual electrical meaning for other drive types and the
        // deselected/empty state remains unknown; preserve idle high.
        BYTE value=0xc0;
        for(unsigned d=0;d<4;++d)if(has2hd(d))value|=BYTE(1u<<d);
        return value;
    }
    void writeInterface(unsigned reg,BYTE value) {
        if(reg==0x1c) {
            registers_[reg]=BYTE((registers_[reg]&0x40)|(value&1));
            return;
        }
        if(reg==0x1d) {
            const bool changed=bool(value&0x80)!=miniMotorEnabled();
            registers_[reg]=value;
            if(hardwareControl_ && changed) {
                miniSpinupNs_=seekTimed_ && miniMotorEnabled()?miniSpinupDelayNs:0;
                if(miniMotorEnabled())rotationNs_[0].fill(0);
                else {
                    for(auto& s:seek_[0])
                        if(s.pending && s.spinupWait)s.remainingNs=0;
                    if(typeII_[0].pending || tracks_[0].active ||
                       transferActive(0)) {
                        cancelTypeII(0);cancelTrackWrite(0);
                        transferError(0,0x80);
                        registers_[0x18]=0x80; // BUSY/DRQ clear on abort
                        setIrqLevel(0,true);
                    }
                }
                if(commandWake_)commandWake_();
            }
            sampleForceReady(0);
            if(force_[0].mask && commandWake_)commandWake_();
            return;
        }
        if(reg==0x35) {
            registers_[reg]=value;
            sampleForceReady(1);
            if(force_[1].mask && commandWake_)commandWake_();
            return;
        }
        if(reg!=0x34)return;
        const bool resetEdge=!(registers_[reg]&0x80) && (value&0x80);
        registers_[reg]=value;
        if(resetEdge) {
            cancelTypeII(1);cancelTrackWrite(1);cancelForceInterrupt(1);
            immediateIrq_[1]=false;
            for(unsigned d=0;d<4;++d)cancelSeek(1,d);
            transfer_[1]=TransferState{};
            command_[1]=0;
            typeIStatus_[1]=false;typeIError_[1]=0;
            headLoaded_[1]=false;directionIn_[1]=true;headIdleIndexes_[1]=0;
            lastCompleted_[1]=TypeIIState{};
            typeIIResult_[1]=0;
            for(unsigned r=0x30;r<=0x33;++r)registers_[r]=0;
            setIrqLevel(1,false);
        }
    }
    // Whole-controller RESET: preserve mounted media, dirty flags, host
    // writers and selected timing mode, but discard every command and
    // partial sector. Never commit a partially transferred write.
    void resetRegisters() {
        clearCommandFault();
        registers_.fill(0);
        for(auto& bank:seek_)for(auto& s:bank)s=SeekState{};
        resetSeekTiming();
        transfer_.fill(TransferState{});
        command_.fill(0);
        typeIStatus_.fill(false);
    }
    enum class Command : BYTE { Other, ReadSector, WriteSector, ReadAddress, ReadTrack };
    static Command decodeCommand(BYTE value) {
        switch(value&0xf0) {
        case 0x80: case 0x90: return Command::ReadSector;
        case 0xa0: case 0xb0: return Command::WriteSector;
        case 0xc0: return Command::ReadAddress;
        case 0xe0: return Command::ReadTrack;
        default: return Command::Other;
        }
    }
    // Command decoding is independent of the processor and its DMA chip.
    // Reset/seek commands still need their own controller implementation.
    // Shared FDC transfer FIFO. CPU-specific DMA controllers only move bytes
    // through this interface; the sector buffer belongs to the system device.
    // READ ADDRESS returns the ID of the next passing sector.
    // RAW and normalized D88 have no saved ID CRC, so compute CRC16.
    bool beginReadAddress(unsigned channel,unsigned track,unsigned side,
                          unsigned drive,unsigned sector=0) {
        if(channel>1 || drive>3)return false;
        if(seekTimed_ || hardwareControl_)track=headTrack(channel,drive);
        auto& t=transfer_.at(channel);
        t=TransferState{};t.drive=drive;
        const auto& disk=medium(channel,drive);
        const auto rev=revolutionNanoseconds(channel);
        const auto phase=rotationNs_[channel][drive];
        const long found=typeII_[channel].pending?typeII_[channel].slot:
            searchSlot(channel,drive,track,side,track,sector,0,true,false,!sector,phase);
        if(found<0) {
            const BYTE failure=typeIIFailureStatus(channel,drive,track,side,sector);
            t.status=failure==0x80?BYTE(0x80):BYTE(0x10);
            return false;
        }
        const auto idx=std::size_t(found);
        if(!typeII_[channel].pending && !sector && hardwareControl_)
            rotationNs_[channel][drive]=(slotPhase(disk,track,side,idx,rev)+1)%rev;
        const BYTE idC=disk.idC[idx],idH=disk.idH[idx],idR=disk.idR[idx],idN=disk.idN[idx];
        t.buffer[0]=idC;t.buffer[1]=idH;t.buffer[2]=idR;t.buffer[3]=idN;
        const BYTE field[]={0xfe,idC,idH,idR,idN};
        const bool bad=idStatus(channel,drive,idx)==0xa0;
        const auto crc=trackCrc(field,5,disk.mfm[idx])^(bad?1:0);
        t.buffer[4]=BYTE(crc>>8);t.buffer[5]=BYTE(crc);
        t.length=6;t.status=2;t.resultStatus=bad?0x08:0;
        writeRegister(channel?0x32:0x1a,idC);
        return true;
    }
    // command carries the Type II flag bits (S/C compare, a0 mark);
    // 0 means an internal caller with no compare and a normal mark.
    bool beginSector(unsigned channel,unsigned track,unsigned side,unsigned sector,
                     unsigned drive,bool writing,BYTE command=0) {
        if(channel>1 || drive>3)return false;
        auto& t=transfer_[channel];
        t=TransferState{};t.drive=drive;
        t.length=0;
        t.position=t.length;
        t.writing=false;
        t.status=0;
        if(writing && writeProtected(channel,drive)) {t.status=0x40;return false;}
        const auto& disk=medium(channel,drive);
        const long found=typeII_[channel].pending?typeII_[channel].slot:
            searchSlot(channel,drive,searchHead(channel,track,drive),
                       side,track,sector,command,false,writing,false,0);
        if(found<0) {
            t.status=typeIIFailureStatus(channel,drive,track,side,sector);
            return false;
        }
        const auto idx=std::size_t(found);
        t.offset=idx*disk.slotSize;
        const auto length=disk.lengths[idx];
        if(!length || length>t.buffer.size() ||
           t.offset>=disk.raw.size() ||
           length>disk.raw.size()-t.offset) {
            t.status=0x10;return false;
        }
        t.length=length;
        t.position=0;
        t.writing=writing;
        t.deletedMark=writing && (command&0x01);
        t.resultStatus=writing?0:slotReadStatus(channel,drive,idx);
        if(!writing)
            for(std::size_t i=0;i<t.length;++i)
                t.buffer[i]=read(channel,t.offset+i,drive);
        t.status=0x02;
        return true;
    }
    BYTE transferRead(unsigned channel) {
        auto& t=transfer_.at(channel);
        if(t.writing || t.position>=t.length)return registerValue(channel?0x33:0x1b);
        const BYTE result=t.buffer[t.position++];
        registers_[channel?0x33:0x1b]=result;
        if(t.position==t.length)t.status=t.resultStatus;
        return result;
    }
    void transferWrite(unsigned channel,BYTE value) {
        auto& t=transfer_.at(channel);
        registers_[channel?0x33:0x1b]=value;
        if(!t.writing || t.position>=t.length)return;
        t.buffer[t.position++]=value;
        if(t.position==t.length) {
            const auto& disk=medium(channel,t.drive);
            // A stale transfer must not commit a differently sized sector.
            const bool sameLength=disk.slotSize && t.offset%disk.slotSize==0 &&
                t.offset/disk.slotSize<disk.lengths.size() &&
                disk.lengths[t.offset/disk.slotSize]==t.length;
            const bool written=sameLength &&
                writeSector(channel,t.offset,t.buffer.data(),t.drive,t.deletedMark);
            t.writing=false;
            if(written)t.status=0;
            else if(!sameLength)t.status=0x20;
        }
    }
    void finishTransfer(unsigned channel) {
        auto& t=transfer_.at(channel);
        t.position=t.length;
        t.writing=false;
        t.status=0;
    }
    void transferError(unsigned channel,BYTE status=0x10) {
        finishTransfer(channel);
        transfer_.at(channel).status=status;
    }
    BYTE transferStatus(unsigned channel) const {return transfer_.at(channel).status;}
    BYTE transferResultStatus(unsigned channel) const {return transfer_.at(channel).resultStatus;}
    std::size_t transferPosition(unsigned channel) const {return transfer_.at(channel).position;}
    std::size_t transferLength(unsigned channel) const {return transfer_.at(channel).length;}
    bool transferActive(unsigned channel) const {
        const auto& t=transfer_.at(channel);
        return t.position<t.length;
    }
    bool transferWriting(unsigned channel) const {return transfer_.at(channel).writing;}
    const std::vector<BYTE>& raw2d(unsigned drive=0) const {return media2d_.at(drive).raw;}
    const std::vector<BYTE>& raw2hd(unsigned drive=0) const {return media2hd_.at(drive).raw;}
    std::vector<BYTE> image2d(unsigned drive=0) const {
        const auto& disk=media2d_.at(drive);
        return disk.d88.empty()?disk.raw:disk.d88;
    }
    std::vector<BYTE> image2hd(unsigned drive=0) const {
        const auto& disk=media2hd_.at(drive);
        if(disk.compact2hd)return packCompact2hd(disk.raw);
        return disk.d88.empty()?disk.raw:disk.d88;
    }
    bool dirty2d(unsigned drive=0) const {return media2d_.at(drive).dirty;}
    bool dirty2hd(unsigned drive=0) const {return media2hd_.at(drive).dirty;}
    void clearDirty2d(unsigned drive=0) {media2d_.at(drive).dirty=false;}
    void clearDirty2hd(unsigned drive=0) {media2hd_.at(drive).dirty=false;}
private:
    // Direct load APIs also invalidate outstanding work on that medium.
    // UI exchangeMedia already does so under the machine bus lock.
    void cancelMediaWork(unsigned channel,unsigned drive) {
        if(commandFault_.channel==channel && commandFault_.drive==drive)
            clearCommandFault();
        if(typeIIBusy(channel,drive))cancelTypeII(channel);
        if(lastCompleted_[channel].drive==drive)lastCompleted_[channel]=TypeIIState{};
        if(trackBusy(channel,drive))cancelTrackWrite(channel);
        if(transfer_[channel].drive==drive && transferActive(channel)) {
            transferError(channel,0x04);
        }
        cancelSeek(channel,drive);
    }
    struct SeekState {
        unsigned head=0,steps=0,side=0;
        std::uint64_t remainingNs=0;
        BYTE command=0,error=0;
        bool restore=false,updateTrack=false,pending=false,complete=false;
        bool verifying=false,searching=false,spinupWait=false;
    };
    // D88 stores the ID's CRC outcome rather than the physical CRC bytes.
    // All currently supported geometries have canonical C/H/R IDs.
    BYTE idStatus(unsigned ch,unsigned drive,std::size_t idx) const {
        const auto& disk=medium(ch,drive);
        return idx<disk.sectorStatus.size()?disk.sectorStatus[idx]:0;
    }
    void finishTypeI(unsigned ch,unsigned drive) {
        auto& s=seek_[ch][drive];
        s.pending=false;s.remainingNs=0;s.complete=true;
        typeIError_[ch]=s.error;
        registers_[ch?0x30:0x18]=typeIStatus(ch,drive)&~2;
        setIrqLevel(ch,true);
    }
    void advanceTypeI(unsigned ch,unsigned drive,std::uint64_t ns,
                      std::uint64_t spinupAtStart) {
        auto& s=seek_[ch][drive];
        auto& tr=registers_[ch?0x31:0x19];
        const std::uint64_t total=ns;
        // Mini stepping overlaps spindle startup, but completion and a
        // VERIFY ID search wait for the modeled READY point. Otherwise a
        // RESTORE issued just after motor-on completes while NOT READY is
        // still asserted, and firmware correctly treats it as a failure
        // even though a disk is inserted. spinupAtStart is the value
        // before this advance interval; ns is what remains of it, so the
        // wait below is exact for both scheduler-sized and large steps.
        auto spinupWaitNs=[&](std::uint64_t nsLeft)->std::uint64_t {
            if(ch || !hardwareControl_ || !seekTimed_ ||
               !miniMotorEnabled() || !spinupAtStart)return 0;
            const std::uint64_t elapsed=total-nsLeft;
            return spinupAtStart>elapsed?spinupAtStart-elapsed:0;
        };
        while(s.pending && ns>=s.remainingNs) {
            ns-=s.remainingNs;
            if(s.searching || (s.spinupWait && !s.verifying)) {
                if(const std::uint64_t wait=spinupWaitNs(ns)) {
                    s.spinupWait=true;s.remainingNs=wait;continue;
                }
                finishTypeI(ch,drive);break;
            }
            if(s.verifying) {
                if(const std::uint64_t wait=spinupWaitNs(ns)) {
                    s.spinupWait=true;s.remainingNs=wait;continue;
                }
                s.spinupWait=false;
                // Evaluate ID fields after settling, not at command issue.
                const auto& disk=medium(ch,drive);
                const auto rev=revolutionNanoseconds(ch);
                bool crc=false,valid=false;
                std::uint64_t wait=5*rev;
                if(driveEnabled(ch) && mediaReady(ch,drive) && !disk.raw.empty() &&
                   s.head<(ch?77u:40u)) {
                    const unsigned vcount=trackSectorCount(ch,s.head,s.side,drive);
                    unsigned vpos=0;
                    for(unsigned i=0;i<disk.sectorsPerTrack;++i) {
                        const auto idx=(std::size_t(s.head)*2+s.side)*disk.sectorsPerTrack+i;
                        if(idx>=disk.present.size() || !disk.present[idx])continue;
                        ++vpos;
                        if(hardwareControl_ && disk.mfm[idx]!=(ch?standardMfm():true))continue;
                        const BYTE mark=idStatus(ch,drive,idx);
                        if(mark==0xa0) {crc=true;continue;}
                        if(mark==0xe0 || disk.idC[idx]!=tr)continue;
                        valid=true;
                        const auto phase=(std::uint64_t(vpos-1)*rev/
                            (vcount?vcount:1)+rev/64)%rev;
                        wait=std::min(wait,(phase+rev-rotationNs_[ch][drive])%rev);
                    }
                }
                s.error=valid?0:BYTE(0x10|(crc?8:0));
                s.verifying=false;s.searching=true;
                s.remainingNs=std::max<std::uint64_t>(1,wait);
                continue;
            }
            if(s.steps) {
                --s.steps;
                if(driveEnabled(ch)) {
                    if(directionIn_[ch])s.head=std::min(ch?76u:39u,s.head+1);
                    else if(s.head)s.head--;
                }
                if(s.updateTrack && !s.restore) {
                    // Logical register updates follow pulses, including
                    // steps at the mechanical end stop. TR00 inhibits
                    // outward stepping at home and resets the counter.
                    if(!directionIn_[ch] && driveEnabled(ch) && !s.head) {tr=0;s.steps=0;}
                    else tr=BYTE(tr+(directionIn_[ch]?1:-1));
                }
                if(s.steps) {s.remainingNs=stepPeriodNs(ch,s.command);continue;}
            }
            if(s.restore) {
                if(driveEnabled(ch) && s.head==0)tr=0;
                else s.error=0x10;
            }
            if((s.command&4) && !s.error) {
                headLoaded_[ch]=true;s.verifying=true;
                s.remainingNs=ch?15000000ULL:30000000ULL;
            } else if(const std::uint64_t wait=spinupWaitNs(ns)) {
                s.spinupWait=true;s.remainingNs=wait;
            } else {finishTypeI(ch,drive);break;}
        }
        if(s.pending)s.remainingNs-=ns;
    }
    struct TypeIIState {
        bool pending=false;
        unsigned drive=0,track=0,side=0,sector=0;
        long slot=-1;
        bool multi=false;
        BYTE command=0;
        // FDC-3: completion status classification decided at ID search
        // time (record type / data CRC on success, RNF+ID CRC or
        // NOT READY on failure), plus whether a data phase exists.
        BYTE result=0;
        // Sticky status carried across multi-record sectors (Lost
        // Data). DMA terminal count does not end the command, so a
        // multi-record transfer can accumulate it sector by sector.
        BYTE accumulated=0;
        bool found=false;
        std::uint64_t remainingNs=0,transferNs=0,overrunNs=0;
        bool transferring=false;
        bool bytePaced=false,byteReady=false,lostData=false;
        bool firstWriteChecked=false,firstWriteAborted=false;
        std::uint64_t firstWriteNs=0;
        std::uint64_t bytePeriodNs=0,byteCount=0,byteSlots=0,byteServed=0;
    };
    struct ForceInterruptState {
        BYTE mask=0;
        bool irq=false,lastReady=false;
    };
    std::array<ForceInterruptState,2> force_{};
    struct TrackWriteState {
        bool active=false,ready=false,lost=false,fastPio=false;
        unsigned drive=0,track=0,side=0;
        std::uint64_t elapsed=0,slots=0,length=0,wait=0,nextSlot=0;
        std::vector<BYTE> bytes;
    };
    std::array<TrackWriteState,2> tracks_{};
    std::function<void(const std::string&)> timingTrace_;
    std::function<void()> beforeCommand_,commandWake_;
    bool seekTimed_=false,hardwareControl_=false;
    std::uint64_t miniSpinupNs_=0;
    std::array<std::array<SeekState,4>,2> seek_{};
    std::array<bool,2> directionIn_{{true,true}};
    mutable std::array<bool,2> headLoaded_{};
    mutable std::array<unsigned,2> headIdleIndexes_{};
    mutable std::array<unsigned,2> fastIndexPolls_{};
    std::array<BYTE,2> typeIError_{};
    std::array<std::array<std::uint64_t,4>,2> rotationNs_{};
    std::array<TypeIIState,2> typeII_{};
    std::array<TypeIIState,2> lastCompleted_{};
    std::array<BYTE,2> typeIIResult_{};
    static std::vector<BYTE> packCompact2hd(const std::vector<BYTE>& raw) {
        std::vector<BYTE> packed;
        packed.reserve(compact2hdSize);
        for(unsigned i=0;i<26;++i)
            packed.insert(packed.end(),raw.begin()+i*256,raw.begin()+i*256+128);
        packed.insert(packed.end(),raw.begin()+26*256,raw.end());
        return packed;
    }
    Disk& medium(unsigned channel,unsigned drive) {
        return channel==0?media2d_.at(drive):media2hd_.at(drive);
    }
    const Disk& medium(unsigned channel,unsigned drive) const {
        return channel==0?media2d_.at(drive):media2hd_.at(drive);
    }
    SectorWriter sectorWriter_;
    ImageWriter imageWriter_;
    unsigned mountedDrive_=0;
    std::array<Disk,4> media2d_{},media2hd_{};
    std::array<BYTE,256> registers_{};
    std::array<bool,2> immediateIrq_{};
    struct TransferState {
        std::array<BYTE,10900> buffer{};
        std::size_t offset=0,position=0,length=0;
        unsigned drive=0;
        bool writing=false;
        BYTE status=0;
        // Status to publish when the data phase ends (record type /
        // data CRC for reads), and the mark a write must record.
        BYTE resultStatus=0;
        bool deletedMark=false;
    };
    std::array<TransferState,2> transfer_{};
    std::array<BYTE,2> command_{};
    std::array<bool,2> typeIStatus_{};
    CommandFault commandFault_{};
};
