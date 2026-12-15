#pragma once
#include "portable_types.h"
#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <stdexcept>
#include <vector>

// FM-11 MDC hard-disk adapter (FDC0-FDC3), four independently mounted drives.
// Uses the reference command protocol and 256-byte records.
// CPU-card DMA remains on the 6809/8088 adapter; the mounted medium
// and the command/status registers belong to the system board.
class MdcHddDevice {
public:
    static constexpr unsigned DriveCount=4;
    struct Geometry {
        BYTE type;
        unsigned cylinders,heads,records;
    };
    // Compatibility geometry facts. Select the smallest sufficient
    // capacity, independent of the order in which types are enumerated.
    // The type IDs and record format remain provisional legacy facts
    // until checked against controller documentation.
    static Geometry selectGeometry(std::size_t records) {
        Geometry best{};
        std::size_t bestCapacity=0;
        auto consider=[&](BYTE type,unsigned cylinders,unsigned heads) {
            const std::size_t capacity=std::size_t(cylinders)*heads*32u;
            if(records<=capacity && (!bestCapacity || capacity<bestCapacity ||
               (capacity==bestCapacity && type<best.type))) {
                best={type,cylinders,heads,32};bestCapacity=capacity;
            }
        };
        for(unsigned heads=4;heads<=6;heads+=2)
            consider(BYTE(0x04+(heads-4)/2),157,heads);
        for(unsigned heads=2;heads<=8;heads+=2)
            consider(BYTE(heads==8?0x0c:0x07+heads/2),315,heads);
        for(unsigned i=0;i<3;++i)
            consider(BYTE(0x14+i),747,i==2?11u:4u+3u*i);
        if(!records || !bestCapacity)
            throw std::invalid_argument("MDC disk image exceeds supported geometry");
        return best;
    }
    using DmaTransfer=std::function<bool(unsigned,bool,std::vector<BYTE>&)>;
    using HostWrite=std::function<bool(std::size_t,const BYTE*,std::size_t)>;

    void setRealtimeCommandObservers(std::function<void()> before,std::function<void()> wake) {
        beforeCommand_=std::move(before);commandWake_=std::move(wake);
    }
    // Media changes cancel outstanding controller work before replacing
    // the image or its host writer. Call under the existing bus lock.
    void load(const std::vector<BYTE>& bytes,unsigned drive=0) {
        auto& medium=drives_.at(drive);
        if(bytes.empty() || bytes.size()%256)
            throw std::invalid_argument("MDC disk image must contain 256-byte records");
        const auto geometry=selectGeometry(bytes.size()/256u);
        auto image=bytes;
        reset();
        medium.image=std::move(image);
        medium.geometry=geometry;
        medium.modeBinary=false;
        medium.writer={};
    }
    void eject(unsigned drive=0) {
        auto& medium=drives_.at(drive);
        reset();
        medium=Drive{};
    }
    // Switching timing modes while a command is pending aborts the old
    // operation. Never leave BUSY set with no scheduler to finish it.
    void enableTiming(bool enable) {
        if(phase_==3) {
            phase_=0;
            status_=0x80;
            control_=0x10;
        }
        pending_=Pending{};
        timed_=enable;
    }
    bool timingEnabled() const {return timed_;}
    bool busy() const {return phase_==3;}
    std::uint64_t nextEventNanoseconds() const {
        return timed_ && busy()?pending_.remainingNs:UINT64_MAX;
    }
    void advanceNanoseconds(std::uint64_t ns) {
        if(!timed_ || phase_!=3 || !ns)return;
        while(phase_==3 && ns>=pending_.remainingNs) {
            ns-=pending_.remainingNs;
            if(pending_.drive>=DriveCount || !present(pending_.drive)) {
                failure(BYTE(0x80|(params_[0]&0x0f)),0x80,0x02,0);
                publishResult();break;
            }
            auto& medium=drives_[pending_.drive];
            if(pending_.seekOnly) {
                medium.currentCylinder=pending_.cylinder;
                publishResult();
                break;
            }
            if(pending_.completed>=pending_.length ||
               pending_.start>medium.image.size() ||
               pending_.length>medium.image.size()-pending_.start) {
                failure(BYTE(0x80|(params_[0]&0x0f)),0x02,0x80,0x60);
                publishResult();break;
            }
            const std::size_t offset=pending_.start+pending_.completed;
            const std::size_t length=std::min<std::size_t>(
                256,pending_.length-pending_.completed);
            std::vector<BYTE> bytes(length);
            if(!pending_.writing)
                std::copy_n(medium.image.begin()+offset,length,bytes.begin());
            if(!dma_ || !dma_(pending_.dmaChannel,pending_.writing,bytes)) {
                failure(BYTE(0x90|(params_[0]&0x0f)),0x40,0x01,0x60);
                publishResult();
                break;
            }
            if(pending_.writing) {
                if(medium.writer && !medium.writer(offset,bytes.data(),length)) {
                    failure(BYTE(0x90|(params_[0]&0x0f)),0x40,0x01,0x60);
                    publishResult();
                    break;
                }
                std::copy(bytes.begin(),bytes.end(),medium.image.begin()+offset);
            }
            pending_.completed+=length;
            if(pending_.completed==pending_.length) {
                const std::uint64_t next=pending_.record+
                    pending_.length/256;
                if(medium.modeBinary) {
                    result_[4]=BYTE(next>>24);result_[5]=BYTE(next>>16);
                    result_[6]=BYTE(next>>8);result_[7]=BYTE(next);
                } else {
                    auto n=next;
                    result_[7]=BYTE(n%medium.geometry.records);n/=medium.geometry.records;
                    result_[6]=BYTE(n%medium.geometry.heads);n/=medium.geometry.heads;
                    result_[5]=BYTE(n);n>>=8;result_[4]=BYTE(n);
                }
                result_[8]=result_[9]=0;
                medium.currentCylinder=pending_.cylinder;
                publishResult();
            } else pending_.remainingNs=recordTimeNs_;
        }
        if(phase_==3)pending_.remainingNs-=ns;
    }
    bool present(unsigned drive=0) const {
        return drive<DriveCount && !drives_[drive].image.empty();
    }
    // Parameter request is not an interrupt; result readiness is.
    bool irqPending() const {return phase_==2;}
    const Geometry& geometry(unsigned drive=0) const {return drives_.at(drive).geometry;}
    void setDmaTransfer(DmaTransfer handler) {dma_=std::move(handler);}
    void setHostWriter(HostWrite handler,unsigned drive=0) {
        drives_.at(drive).writer=std::move(handler);
    }
    void reset() {
        command_=0;
        phase_=0;
        selected_=0;
        params_.fill(0);
        result_.fill(0);
        paramPos_=resultPos_=paramExpected_=0;
        status_=0x80;
        control_=0x10;
        pending_=Pending{};
        for(auto& medium:drives_)medium.currentCylinder=0;
    }
    BYTE read(unsigned port) {
        switch(port&0xff) {
        case 0xc0:return status_;
        case 0xc1: {
            if(phase_!=2)return 0;
            const BYTE value=result_[resultPos_++];
            if(resultPos_>=result_.size()) {
                phase_=0;
                status_=0x80;
                control_=0x10;
            }
            return value;
        }
        case 0xc2:return selected_;
        case 0xc3:return control_;
        default:return 0xff;
        }
    }
    void write(unsigned port,BYTE value) {
        switch(port&0xff) {
        case 0xc0:
            // A new command supersedes an unfinished seek or DMA block.
            // In particular, no late timed WRITE may persist after it.
            pending_=Pending{};
            command_=value;
            params_.fill(0);
            result_.fill(0);
            paramPos_=resultPos_=0;
            paramExpected_=parameterCount(command_);
            if(paramExpected_) {
                phase_=1;
                status_=0x21; // PREQ | DRQ
                control_=0x24;
            } else complete();
            break;
        case 0xc1:
            if(phase_==1 && paramPos_<params_.size()) {
                params_[paramPos_++]=value;
                if(paramPos_==paramExpected_)complete();
            }
            break;
        case 0xc2:
            selected_=value;
            if(value&0x08) {
                phase_=0;
                status_=0x80;
                control_=0x10;
                paramExpected_=paramPos_=resultPos_=0;
                pending_=Pending{};
            }
            break;
        default:break;
        }
    }
    const std::vector<BYTE>& image(unsigned drive=0) const {return drives_.at(drive).image;}
private:
    static unsigned parameterCount(BYTE cmd) {
        switch(cmd) {
        case 0x10:case 0x11:case 0x12:case 0x13:case 0x14:return 2;
        case 0x20:case 0x22:case 0x23:case 0x24:case 0x26:
        case 0x28:case 0x29:case 0x2a:case 0x2b:case 0x70:
        case 0x71:case 0x72:return 8;
        default:return 0;
        }
    }
    void success() {
        result_[0]=0x10;
        result_[1]=result_[2]=0;
        result_[3]=0x60;
    }
    void failure(BYTE first,BYTE second,BYTE third,BYTE fourth) {
        result_[0]=first;
        result_[1]=second;
        result_[2]=third;
        result_[3]=fourth;
    }
    void complete() {
        success();
        for(unsigned i=0;i<6;++i)result_[4+i]=params_[2+i];
        const unsigned drive=((selected_&3u)<<1)|(params_[0]&1u);
        // A dummy geometry keeps invalid-address arithmetic safe; never
        // access an installed drive through an out-of-range unit number.
        Drive absent;
        auto& medium=drive<DriveCount?drives_[drive]:absent;
        if(command_==0x01 || command_==0x12 || command_==0x13) {
            result_[3]=0;
        } else if(command_==0x14) {
            if(!present(drive) || (params_[0]&0x10)) {
                failure(0x90,0x40,0x01,0);
                result_[8]=command_;
            } else {
                result_[3]=0;
                result_[4]=medium.geometry.type;
                result_[5]=0;
                result_[6]=2;
                result_[7]=BYTE(4|(medium.modeBinary?0x80:0));
                result_[8]=1;
                result_[9]=0;
            }
        } else if(command_==0x11) {
            if(!present(drive))failure(0x80,0x80,0x02,0);
            else if((params_[0]&0xf0)==0x60)medium.modeBinary=false;
            else if((params_[0]&0xf0)==0x70)medium.modeBinary=true;
        } else if(command_==0x10) {
            if(!present(drive))failure(0x80,0x80,0x02,0);
            else if(timed_)schedule(drive,0,0,0,false,0,true);
            else medium.currentCylinder=0;
        } else if(command_==0x20 || command_==0x22 ||
                  command_==0x23 || command_==0x24) {
            const std::uint64_t record=medium.modeBinary
                ?((std::uint64_t(params_[2])<<24) |
                  (std::uint64_t(params_[3])<<16) |
                  (std::uint64_t(params_[4])<<8) | params_[5])
                :(((std::uint64_t(params_[2])*256+params_[3]) *
                    medium.geometry.heads+params_[4])*medium.geometry.records+params_[5]);
            std::size_t length=(std::size_t(params_[6])<<8)|params_[7];
            if(length==0)length=medium.geometry.records*256;
            const std::uint64_t begin=record*256;
            const bool badChs=!medium.modeBinary &&
                (params_[4]>=medium.geometry.heads || params_[5]>=medium.geometry.records);
            // Original MDC SEEK validates disk geometry (not image size)
            // and returns 90/40/10 for missing drives or invalid CHR/LBA.
            const std::uint64_t capacity=
                std::uint64_t(medium.geometry.cylinders)*medium.geometry.heads*
                medium.geometry.records;
            if(command_==0x20) {
                if(!present(drive))
                    failure(0x90,0x40,0x10,0);
                else if(badChs || record>=capacity)
                    failure(0x90,0x40,0x10,0x60);
                else if(timed_)
                    schedule(drive,record,0,0,false,unsigned(record/
                        (medium.geometry.heads*medium.geometry.records)),true);
                else medium.currentCylinder=unsigned(record/(medium.geometry.heads*medium.geometry.records));
            } else if(!present(drive))
                failure(0x80,0x80,0x02,0);
            else if(badChs || begin>medium.image.size() ||
                    length>medium.image.size()-static_cast<std::size_t>(begin))
                failure(0x80,0x02,0x80,0x60);
            else {
                const bool writing=command_==0x23;
                if(timed_) {
                    schedule(drive,record,static_cast<std::size_t>(begin),length,
                        writing,unsigned(record/
                            (medium.geometry.heads*medium.geometry.records)),false);
                } else {
                std::vector<BYTE> bytes(length);
                if(!writing) {
                    std::copy_n(medium.image.begin()+static_cast<std::size_t>(begin),
                                length,bytes.begin());
                }
                const unsigned dmaChannel=(selected_>>4)&3u;
                if(!dma_ || !dma_(dmaChannel,writing,bytes)) {
                    failure(0x90,0x40,0x01,0x60);
                } else if(writing) {
                    if(medium.writer &&
                       !medium.writer(static_cast<std::size_t>(begin),bytes.data(),length))
                        failure(0x90,0x40,0x01,0x60);
                    else
                        std::copy(bytes.begin(),bytes.end(),
                                  medium.image.begin()+static_cast<std::size_t>(begin));
                }
                if(result_[0]==0x10) {
                    // Reference returns the advanced CHR/LBA and zero count.
                    const std::uint64_t next=record+length/256;
                    if(medium.modeBinary) {
                        result_[4]=BYTE(next>>24);
                        result_[5]=BYTE(next>>16);
                        result_[6]=BYTE(next>>8);
                        result_[7]=BYTE(next);
                    } else {
                        auto n=next;
                        result_[7]=BYTE(n%medium.geometry.records); n/=medium.geometry.records;
                        result_[6]=BYTE(n%medium.geometry.heads); n/=medium.geometry.heads;
                        result_[5]=BYTE(n); n>>=8;
                        result_[4]=BYTE(n);
                    }
                    result_[8]=result_[9]=0;
                    medium.currentCylinder=unsigned(record/(medium.geometry.heads*medium.geometry.records));
                }
                } // fast synchronous DMA
            }
        } else if(command_==0x71) {
            if(!present(drive))failure(0x80,0x80,0x02,0);
            else if(params_[2]!=medium.geometry.type || params_[5]!=2 ||
                    params_[6]!=1 || params_[7]!=0)
                failure(0x80,0x80,0x10,0);
        } else {
            failure(0x80,0x80,0x01,0);
            result_[8]=command_;
        }
        // The original controller echoes AD in result byte 0.
        if(paramExpected_)result_[0]=BYTE(result_[0]|(params_[0]&0x0f));
        if(phase_!=3)publishResult();
    }
    struct Pending {
        std::uint64_t record=0,remainingNs=0;
        std::size_t start=0,length=0,completed=0;
        unsigned drive=0,dmaChannel=0,cylinder=0;
        bool writing=false,seekOnly=false;
    };
    void publishResult() {
        pending_=Pending{};
        phase_=2;
        resultPos_=0;
        status_=0x43;
        control_=0x4c;
    }
    void schedule(unsigned drive,std::uint64_t record,std::size_t start,
                  std::size_t length,bool writing,unsigned cylinder,
                  bool seekOnly) {
        if(beforeCommand_)beforeCommand_();
        pending_=Pending{};
        pending_.drive=drive;
        pending_.record=record;pending_.start=start;
        pending_.length=length;pending_.writing=writing;
        pending_.cylinder=cylinder;pending_.seekOnly=seekOnly;
        pending_.dmaChannel=(selected_>>4)&3u;
        const auto& medium=drives_[drive];
        const unsigned steps=medium.currentCylinder>cylinder?
            medium.currentCylinder-cylinder:cylinder-medium.currentCylinder;
        pending_.remainingNs=(steps?2000000ULL+steps*200000ULL:0ULL)+
            (seekOnly?2000000ULL:8333333ULL+recordTimeNs_);
        phase_=3;status_=0x01;control_=0x00;
        if(commandWake_)commandWake_();
    }
    static constexpr std::uint64_t recordTimeNs_=1000000ULL;
    struct Drive {
        std::vector<BYTE> image;
        Geometry geometry{0x09,315,4,32};
        HostWrite writer;
        bool modeBinary=false;
        unsigned currentCylinder=0;
    };
    std::array<Drive,DriveCount> drives_;
    std::function<void()> beforeCommand_,commandWake_;
    DmaTransfer dma_;
    BYTE command_=0,phase_=0,selected_=0,status_=0x80,control_=0x10;
    unsigned paramPos_=0,resultPos_=0,paramExpected_=0;
    bool timed_=false;
    Pending pending_{};
    std::array<BYTE,8> params_{};
    std::array<BYTE,10> result_{};
};
