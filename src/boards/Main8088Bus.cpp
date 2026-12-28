#include "Main8088Bus.h"
#include <utility>
#include <stdexcept>
#include <algorithm>
#include <fstream>

Main8088Bus::Main8088Bus():memory_(std::make_shared<std::vector<BYTE>>(kMemorySize,0)) {}

void Main8088Bus::reset()
{
    cardIoRam_.fill(0);
    picMask_=0;picRequest_=0;picInService_=0;
    systemIrqPrevious_=0;
    picVectorBase_=8;picReadIsr_=0;picInitStep_=0;
    picNeedsIcw4_=false;picSingle_=false;picAutoEoi_=false;
    resetDma();
    // Shared FDC transfer state survives an individual CPU-card reset.
    timedTypeIIDispatch_=false;
    pioPending_.fill(false);
    if(!mainBoard_)floppy_->resetRegisters();
}

void Main8088Bus::loadFloppy2d(const std::vector<BYTE>& image)
{
    floppy_->load2d(image);
    setDmaDevice(0,[this](){return floppyReadData(0);},
                   [this](BYTE value){floppyWriteData(0,value);});
}

void Main8088Bus::loadFloppy2hd(const std::vector<BYTE>& image)
{
    floppy_->load2hd(image);
    setDmaDevice(1,[this](){return floppyReadData(1);},
                   [this](BYTE value){floppyWriteData(1,value);});
}

BYTE Main8088Bus::floppyReadData(unsigned channel)
{
    const BYTE value=floppy_->transferRead(channel);
    completePioIfDone(channel);
    return value;
}

void Main8088Bus::floppyWriteData(unsigned channel,BYTE value)
{
    floppy_->transferWrite(channel,value);
    completePioIfDone(channel);
}

// Fast-mode PIO completion: publish the classified status and IRQ
// only after the guest moves the final byte, continuing a
// multi-record command into the next sector ID.
void Main8088Bus::completePioIfDone(unsigned channel)
{
    if(channel>1 || !pioPending_[channel] ||
       floppy_->transferPosition(channel)!=floppy_->transferLength(channel))
        return;
    const unsigned base=channel==0?0x18:0x30;
    const BYTE result=floppy_->transferStatus(channel);
    if(pioMulti_[channel] &&
       (result&~((pioCommand_[channel]&0x20)?0:0x20))==0) {
        const unsigned next=unsigned(floppy_->registerValue(base+2))+1;
        floppy_->writeRegister(base+2,BYTE(next));
        if(floppy_->sectorPresent(channel,pioTrack_[channel],
                pioSide_[channel],next,pioDrive_[channel]) &&
           floppy_->beginSector(channel,pioTrack_[channel],
                pioSide_[channel],next,pioDrive_[channel],
                (pioCommand_[channel]&0x20)!=0,pioCommand_[channel])) {
            floppy_->writeRegister(base,0x03); // BUSY + DRQ
            return;
        }
        pioPending_[channel]=false;
        floppy_->writeRegister(base,
            !floppy_->sectorPresent(channel,pioTrack_[channel],
                pioSide_[channel],next,pioDrive_[channel])?
                floppy_->typeIIFailureStatus(channel,pioDrive_[channel],
                    pioTrack_[channel],pioSide_[channel],next):
                floppy_->transferStatus(channel));
        floppy_->setIrqLevel(channel,true);
        return;
    }
    pioPending_[channel]=false;
    floppy_->writeRegister(base,result);
    floppy_->setIrqLevel(channel,true);
}

void Main8088Bus::floppyCommand(BYTE command,unsigned channel)
{
    if(channel>=pioPending_.size())return;
    if(!timedTypeIIDispatch_ && !floppy_->acceptCommand(channel,command))return;
    const unsigned base=channel==0?0x18:0x30;
    const unsigned selectedDrive=floppy_->registerValue(channel==0?0x1d:0x35)&3;
    if((command&0xf0)==0xd0) {
        floppy_->forceInterrupt(channel,selectedDrive,command);
        pioPending_[channel]=false;
        setDmaRequest(channel,false);
        return;
    }
    if(!timedTypeIIDispatch_) {
        floppy_->cancelTypeII(channel);
        pioPending_[channel]=false;
    }
    if((command&0xf0)!=0xf0)floppy_->cancelTrackWrite(channel);
    const auto complete=[&] {
        floppy_->writeRegister(base,floppy_->transferStatus(channel));
        floppy_->setIrqLevel(channel,true);
    };
    const auto decoded=FloppyDevice::decodeCommand(command);
    floppy_->cancelForceInterrupt(channel);
    floppy_->setIrqLevel(channel,false);
    if((command&0x80)==0) {
        floppy_->finishTransfer(channel);
        floppy_->beginTypeI(channel,selectedDrive,command);
        return;
    }
    if(!floppy_->driveEnabled(channel) || ((command&0x80) && !floppy_->motorAvailable(channel))) {
        floppy_->transferError(channel,0x80);
        complete();
        return;
    }
    if(((command&0xe0)==0xa0 || (command&0xf0)==0xf0) &&
       floppy_->writeProtected(channel,selectedDrive)) {
        floppy_->cancelSeek(channel,selectedDrive);
        floppy_->finishTransfer(channel);
        setDmaRequest(channel,false);
        floppy_->transferError(channel,0x40);
        complete();
        return;
    }
    if(!timedTypeIIDispatch_) {
        if(const BYTE fault=floppy_->takeCommandFault(channel,command)) {
            setDmaRequest(channel,false);
            floppy_->transferError(channel,fault);
            complete();
            return;
        }
    }
    const bool writing=decoded==FloppyDevice::Command::WriteSector;
    const bool address=decoded==FloppyDevice::Command::ReadAddress;
    const bool readTrack=decoded==FloppyDevice::Command::ReadTrack;
    if(decoded==FloppyDevice::Command::Other) {
        floppy_->finishTransfer(channel);
        const unsigned selected=floppy_->registerValue(channel==0?0x1d:0x35)&3;
        if((command&0xf0)==0xf0) {
            const unsigned drive=floppy_->registerValue(channel==0?0x1d:0x35)&3;
            const unsigned track=floppy_->registerValue(base+1);
            const unsigned side=floppy_->registerValue(channel==0?0x1c:0x34)&1;
            const BYTE failure=floppy_->trackWriteError(channel,drive,track,side);
            if(failure) {
                floppy_->cancelSeek(channel,selected);
                floppy_->transferError(channel,failure);
                complete();
                return;
            }
            const bool pio=(dmaMask_&(1u<<channel)) || (dmaCommand_&4);
            if(floppy_->seekTimingEnabled() || pio) {
                if(floppy_->beginTrackWrite(channel,drive,track,side,command,pio)) {
                    // Preserve an in-flight SEEK for beginTrackWrite's
                    // validation, but discard a completed Type-I status
                    // before exposing the new Type-III command status.
                    floppy_->cancelSeek(channel,selected);
                    floppy_->finishTransfer(channel);
                    floppy_->writeRegister(channel==0?0x1f:0x37,0);
                } else {
                    // A timed WRITE TRACK must never fall back to an
                    // instantaneous DMA/format operation on seek or media
                    // errors. Report the failure through the FDC status.
                    floppy_->cancelSeek(channel,selected);
                    floppy_->transferError(channel,floppy_->mediaReady(channel,drive)?0x20:0x80);
                    complete();
                }
                return;
            }
            // Untimed mode alone preserves synchronous WRITE TRACK behavior.
            // FM-11 original: Mini-FDC 6400 bytes, standard FDC 10900.
            // 8237 channel 0/1 supplies the raw WRITE TRACK stream.
            if(!floppy_->formatDensityAllowed(channel,track,side,drive)) {
                floppy_->transferError(channel,0x20);
                complete();
                return;
            }
            const unsigned length=floppy_->trackSlotBudget(channel);
            unsigned slots=0;
            std::vector<BYTE> bytes;
            bytes.reserve(length);
            auto oldReader=dmaReaders_[channel];
            auto oldWriter=dmaWriters_[channel];
            setDmaDevice(channel,oldReader,[&](BYTE data){bytes.push_back(data);slots+=floppy_->trackInputSlots(data);});
            setDmaRequest(channel,true);
            try {
                for(unsigned i=0;i<length && slots<length;++i) {
                    if(((dmaChannels_[channel].mode>>2)&3)!=2 || !serviceDma())break;
                }
            } catch(...) {
                setDmaRequest(channel,false);
                setDmaDevice(channel,std::move(oldReader),std::move(oldWriter));
                throw;
            }
            setDmaRequest(channel,false);
            setDmaDevice(channel,std::move(oldReader),std::move(oldWriter));
            if(slots<length)floppy_->transferError(channel,0x04);
            else if(!floppy_->formatTrack(channel,track,side,drive,bytes))
                floppy_->transferError(channel,0x20);
            complete();
            return;
        }
        floppy_->cancelSeek(channel,selected);
        complete();
        return;
    }
    // A Type-II command supersedes the prior Type-I status/IRQ latch.
    // Otherwise FD30 keeps reporting TRACK0/SEEK after DMA READ/WRITE.
    const unsigned selected=floppy_->registerValue(channel==0?0x1d:0x35)&3;
    // A Type-II command invalidates the previous Type-I status even
    // while the rotating disk is still searching for the sector ID.
    floppy_->cancelSeek(channel,selected);
    if(!timedTypeIIDispatch_ &&
       floppy_->beginTypeII(channel,selected,floppy_->registerValue(base+1),
           floppy_->registerValue(channel==0?0x1c:0x34)&1,
           floppy_->registerValue(base+2),command)) {
        floppy_->finishTransfer(channel);
        floppy_->writeRegister(base,0x01); // BUSY during the search
        floppy_->writeRegister(channel==0?0x1f:0x37,0);
        return;
    }
    // Bit 7 of FD1D controls motor/drive selection; only the bottom
    // two bits identify the physical drive (as in the reference FM-11).
    const unsigned drive=floppy_->registerValue(channel==0?0x1d:0x35)&3;
    const bool multi=(command&0xf0)==0x90 || (command&0xf0)==0xb0;
    const unsigned track=floppy_->registerValue(base+1);
    const unsigned side=floppy_->registerValue(channel==0?0x1c:0x34)&1;
    unsigned sector=floppy_->registerValue(base+2);
    // Fast mode: a masked/disabled 8237 channel means the guest
    // moves bytes itself through the data register (PIO), as on the
    // 6809 card. An unmasked channel with the wrong transfer type
    // cannot service DRQ: Lost Data, without touching memory.
    const unsigned dmaType=(dmaChannels_[channel].mode>>2)&3;
    const bool dmaUsable=(dmaMask_&(1u<<channel))==0 &&
        !(dmaCommand_&0x04) && (dmaChannels_[channel].mode&0xc0)!=0xc0;
    if(!dmaUsable) {
        const bool started=address?
            floppy_->beginReadAddress(channel,track,side,drive):
            readTrack?floppy_->beginReadTrack(channel,track,side,drive):
            floppy_->beginSector(channel,track,side,sector,drive,writing,command);
        if(!started) {complete();return;}
        pioPending_[channel]=true;
        pioMulti_[channel]=multi;
        pioCommand_[channel]=command;
        pioTrack_[channel]=track;pioSide_[channel]=side;pioDrive_[channel]=drive;
        floppy_->writeRegister(base,0x03); // BUSY + DRQ
        return;
    }
    // A multi-sector command keeps the FDC active through successive
    // sector IDs until the FDC itself ends it. 8237 terminal count
    // (which masks the channel) and wrong-direction programming only
    // make DRQs go unserviced: Lost Data, zero bytes on write.
    const bool directionOk=dmaType==(writing?2u:1u);
    BYTE accumulated=0;
    for(;;) {
        const bool started=address?
            floppy_->beginReadAddress(channel,track,side,drive):
            readTrack?floppy_->beginReadTrack(channel,track,side,drive):
            floppy_->beginSector(channel,track,side,sector,drive,writing,command);
        if(!started)break;
        if(directionOk) {
            setDmaRequest(channel,true);
            for(unsigned n=0;n<floppy_->transferLength(channel);++n) {
                if(!serviceDma() ||
                   floppy_->transferPosition(channel)==floppy_->transferLength(channel))break;
            }
            setDmaRequest(channel,false);
        }
        if(floppy_->transferPosition(channel)!=floppy_->transferLength(channel)) {
            if(writing && !floppy_->transferPosition(channel)) {
                floppy_->transferError(channel,0x04);
                break; // initial DRQ unserviced: no write gate
            } else if(writing) {
                while(floppy_->transferPosition(channel)<
                      floppy_->transferLength(channel))
                    floppy_->transferWrite(channel,0);
                if(floppy_->transferStatus(channel)==0)
                    floppy_->transferError(channel,0x04);
            } else {
                floppy_->transferError(channel,BYTE(0x04 |
                    (address?floppy_->transferResultStatus(channel):readTrack?0:floppy_->sectorReadStatus(channel,track,side,sector,drive))));
            }
        }
        accumulated|=BYTE(floppy_->transferStatus(channel)&0x04);
        // A failed host write or a data CRC must terminate a
        // multi-sector command; record type and Lost Data do not.
        if((floppy_->transferStatus(channel)&
            ~(0x04|(writing?0:0x20)))!=0 || !multi)break;
        sector+=1;
        floppy_->writeRegister(base+2,BYTE(sector));
        if(floppy_->continueFastMultiTypeII(channel,drive,track,side,sector,
                                          command,accumulated))return;
        break;
    }
    if(multi)floppy_->transferError(channel,
        BYTE(floppy_->transferStatus(channel)|accumulated));
    // Complete synchronous 8088 FDC commands by
    // setting FD1F bit 6, including failed sector reads.
    complete();
}

void Main8088Bus::loadBootRom(const Rom& rom)
{
    bootRom_=rom;
}

void Main8088Bus::installOptionRom(std::vector<BYTE> image)
{
    if(image.size()<kOptionRomMinSize || image.size()>kOptionRomMaxSize)
        throw std::invalid_argument("8088 option ROM image must be 512 bytes to 64 KiB");
    optionRom_=std::move(image);
}

void Main8088Bus::loadOptionRomFile(const std::string& path)
{
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)throw std::runtime_error("cannot open 8088 option ROM: "+path);
    const auto size=file.tellg();
    if(size<std::streamoff(kOptionRomMinSize) || size>std::streamoff(kOptionRomMaxSize))
        throw std::runtime_error("invalid 8088 option ROM image size: "+path);
    std::vector<BYTE> image(static_cast<std::size_t>(size));
    file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(image.data()),static_cast<std::streamsize>(image.size())))
        throw std::runtime_error("cannot read 8088 option ROM: "+path);
    installOptionRom(std::move(image));
}

void Main8088Bus::setRamKiB(std::size_t kib)
{
    if(kib<128 || kib>1024 || kib%128!=0)
        throw std::invalid_argument("FM-11 installed RAM must be 128..1024 KiB in 128 KiB steps");
    installedRamBytes_=kib*1024;
}

BYTE Main8088Bus::readMemory(std::uint32_t address) const
{
    const BYTE value=readMemoryUnobserved(address);
    if(memoryAccessObserver_)memoryAccessObserver_(address,false,value);
    return value;
}

BYTE Main8088Bus::readMemoryUnobserved(std::uint32_t address) const
{
    address &= 0xfffff;
    if(!conformanceRam_ && address>=kRomBase)return bootRom_[address-kRomBase];
    if(optionRomSelected(address)) {
        const auto offset=address-kOptionRomBase;
        return offset<optionRom_.size()?optionRom_[offset]:BYTE(0xff);
    }
    return (*memory_)[decodedRamAddress(address)];
}

void Main8088Bus::writeMemory(std::uint32_t address, BYTE value)
{
    writeMemoryUnobserved(address,value);
    if(memoryAccessObserver_)memoryAccessObserver_(address,true,value);
}

void Main8088Bus::writeMemoryUnobserved(std::uint32_t address, BYTE value)
{
    // The jumper routes the entire option-ROM aperture away from system RAM.
    // Preserve the existing reset-ROM write behavior outside that aperture.
    if(optionRomSelected(address&0xfffff))return;
    (*memory_)[decodedRamAddress(address)]=value;
}

BYTE Main8088Bus::readRam(std::uint32_t address) const
{
    return (*memory_)[decodedRamAddress(address)];
}

void Main8088Bus::setSystemIo(IoReader reader,IoWriter writer)
{
    systemReader_=std::move(reader);
    systemWriter_=std::move(writer);
}

BYTE Main8088Bus::readIo(WORD port) const
{
    if(mainBoard_ && !conformanceRam_)mainBoard_->catchUpDiskAccess(port);
    const BYTE value=readIoUnobserved(port);
    if(ioAccessObserver_)ioAccessObserver_(port,false,value);
    return value;
}

BYTE Main8088Bus::readIoUnobserved(WORD port) const
{
    // SingleStepTests runs CPU instructions without FM-11 peripherals.
    // The reference test fixture's undriven I/O bus reads as FFh.
    // Do not expose the card's PIC/DMA registers in this isolated mode.
    if(conformanceRam_)return 0xff;
    const_cast<Main8088Bus*>(this)->refreshSystemIrq();
    BYTE romValue=0xff;
    if(mainBoard_ && mainBoard_->romBootCard().readIo(port,romValue))return romValue;
    if(port>=0x10 && port<=0x23)return readDma(port);
    if(port==0x00)return picReadIsr_?picInService_:picRequest_;
    if(port==0x01)return picMask_;
    // FC80-FCFF is the shared display mailbox in the original FM-11.
    // The 8088 ROM sends text commands through FC81-FC84.
    // The 2HD ROM waits for FD37 bit 6 (INTRQ), not FD30 BUSY.
    // The shared latch remains low during rotational search and
    // transfers, and rises only at FDC command completion.
    if(port==0xfd37 || port==0xfd1f || port==0xfd1c) {
        const unsigned channel=port==0xfd37?1:0;
        if(floppy_->pollFastForceInterrupt(channel)) {
            floppy_->takeForceInterrupt(channel);
            floppy_->setIrqLevel(channel,true);
        }
        const_cast<Main8088Bus*>(this)->refreshSystemIrq();
        return floppy_->interfaceStatus(channel);
    }
    if(port==0xfd36)return floppy_->standardSense();
    if(port==0xfd1e)return 0;
    if(port==0xfd1d || port==0xfd34 || port==0xfd35)
        return floppy_->registerValue(port&0xff);
    if(port==0xfd2c && mainBoard_) {
        BYTE value=0;
        mainBoard_->readIo(port,value);return value;
    }
    if(port>=0xfdd0 && port<=0xfdd7 && mainBoard_)
        return mainBoard_->bubbleDevice().read(port-0xfdd0);
    if(port>=0xfdc0 && port<=0xfdc3 && mainBoard_) {
        BYTE value=0;
        mainBoard_->readIo(port,value);
        return value;
    }
    if(port>=0xfc80 && port<=0xfcff && mainBoard_)
        return mainBoard_->readDisplayShared(port-0xfc80);
    if(port>=0xfc00 && port<=0xfcff) return cardIoRam_[port&0xff];
    // FD03 is an IRQ status register, not an undriven FFh bus value.
    // Preserve other sources provided by an optional system adapter.
    if(port==0xfd03 && mainBoard_) {
        BYTE status=mainBoard_->mainIrqStatus();
        if(systemReader_)status=static_cast<BYTE>((systemReader_(port)&0x3f)|(status&0xc2));
        return status;
    }
    if((port==0xfd00 || port==0xfd01) && mainBoard_) {
        BYTE value=0;
        const bool consumed=port==0xfd01 && mainBoard_->keyboardIrqPending();
        mainBoard_->readIo(port,value);
        // The next queued key may replace the acknowledged key within
        // this read. Preserve its PIC edge even without an intervening
        // CPU instruction observing the inactive IRQ line.
        if(consumed && mainBoard_->keyboardIrqPending()) {
            const_cast<Main8088Bus*>(this)->systemIrqPrevious_&=BYTE(~0x02u);
        }
        const_cast<Main8088Bus*>(this)->refreshSystemIrq();
        return value;
    }
    if(port==0xfd02 && mainBoard_) {
        BYTE value=0;
        mainBoard_->readIo(port,value);
        const BYTE other=systemReader_?systemReader_(port):0xff;
        return BYTE((other&0x79)|(value&0x86));
    }
    if(((port==0xfd04 || port==0xfd05 || port==0xfd06 || port==0xfd07 ||
         port==0xfd23 || (port>=0xfd20 && port<=0xfd22)) ||
        (port>=0xfd38 && port<=0xfd3f)) && mainBoard_) {
        BYTE value=0;
        if(mainBoard_->readIo(port,value))return value;
    }
    if(port>=0xfd00 && port<=0xfdff && systemReader_) return systemReader_(port);
    if((port>=0xfd18 && port<=0xfd1f) || (port>=0xfd30 && port<=0xfd35)) {
        if(port==0xfd18 || port==0xfd30){
            const unsigned channel=port==0xfd18?0:1;
            if(floppy_->pollFastForceInterrupt(channel)) {
                floppy_->takeForceInterrupt(channel);
                floppy_->writeRegister(channel==0?0x1f:0x37,0x40);
            }
            floppy_->acknowledgeStatus(channel);
            const_cast<Main8088Bus*>(this)->refreshSystemIrq();
            const unsigned selected=floppy_->registerValue(channel==0?0x1d:0x35)&3;
            if(floppy_->trackActive(channel))return floppy_->trackBusyStatus(channel);
            if(floppy_->typeIIBusy(channel))
                return floppy_->typeIIBusyStatus(channel,floppy_->typeIIDrive(channel));
            if(floppy_->typeIStatusMode(channel))return floppy_->typeIStatus(channel,selected);
            const bool ready=floppy_->driveEnabled(channel) && floppy_->mediaReady(channel,selected);
            const BYTE status=floppy_->transferActive(channel)?
                BYTE(1|(floppy_->transferStatus(channel)&2)):
                floppy_->registerValue(channel?0x30:0x18);
            return BYTE((status&0x7f) | (ready?0:0x80));
        }
        if(port==0xfd1b || port==0xfd33) {
            const unsigned channel=port==0xfd1b?0:1;
            if(floppy_->typeIIBytePaced(channel)) {
                if(!floppy_->typeIIByteReady(channel) || floppy_->transferWriting(channel))
                    return floppy_->registerValue(port&0xff);
                BYTE value=const_cast<Main8088Bus*>(this)->floppyReadData(channel);
                floppy_->acceptTypeIIByte(channel);
                return value;
            }
            return const_cast<Main8088Bus*>(this)->floppyReadData(channel);
        }
        BYTE busValue=0;
        if(mainBoard_ && mainBoard_->readIo(port,busValue))return busValue;
        return floppy_->registerValue(port&0xff);
    }
    return 0xff;
}

void Main8088Bus::writeIo(WORD port,BYTE value)
{
    if(mainBoard_ && !conformanceRam_)mainBoard_->catchUpDiskAccess(port);
    writeIoUnobserved(port,value);
    if(ioAccessObserver_)ioAccessObserver_(port,true,value);
}

void Main8088Bus::writeIoUnobserved(WORD port,BYTE value)
{
    // Do not mutate simulated FM-11 peripheral state in CPU-only tests.
    if(conformanceRam_)return;
    refreshSystemIrq();
    if(mainBoard_ && mainBoard_->romBootCard().writeIo(port,value))return;
    if(port>=0x10 && port<=0x23){writeDma(port,value);return;}
    if(port==0x00) {
        if(value&0x10) {
            picInitStep_=1;
            picNeedsIcw4_=(value&1)!=0;
            picAutoEoi_=false;
            picSingle_=(value&2)!=0;
            picMask_=0;picRequest_=0;picInService_=0;picReadIsr_=0;
        } else if((value&0x18)==0x08) {
            if(value&2)picReadIsr_=BYTE(value&1);
        } else if((value&0xe0)==0x20) { // Non-specific EOI
            for(unsigned i=0;i<8;++i) if(picInService_&(1u<<i)) {
                picInService_=BYTE(picInService_&~(1u<<i));break;
            }
        } else if((value&0xe0)==0x60) { // Specific EOI
            picInService_=BYTE(picInService_&~(1u<<(value&7)));
        }
        return;
    }
    if(port==0x01) {
        if(picInitStep_==1) {
            picVectorBase_=BYTE(value&0xf8);
            picInitStep_=picSingle_?(picNeedsIcw4_?3:0):2;
        } else if(picInitStep_==2) {
            picInitStep_=picNeedsIcw4_?3:0;
        } else if(picInitStep_==3) {
            picAutoEoi_=(value&0x02)!=0; // ICW4 automatic EOI
            picInitStep_=0;
        } else picMask_=value;
        return;
    }
    if(port>=0xfdd0 && port<=0xfdd7 && mainBoard_) {
        mainBoard_->bubbleDevice().write(port-0xfdd0,value,
            [this](bool writing,std::vector<BYTE>& bytes) {
                constexpr unsigned channel=3;
                auto& ch=dmaChannels_[channel];
                if((dmaCommand_&4) || (dmaMask_&8) ||
                   ((ch.mode>>2)&3)!=(writing?2u:1u) ||
                   (ch.mode&0xc0)==0xc0 || unsigned(ch.count)+1<bytes.size())return false;
                // Run the dedicated 8237 channel through its ordinary DMA
                // service path; restore other peripherals' callbacks.
                auto oldReader=dmaReaders_[channel];
                auto oldWriter=dmaWriters_[channel];
                std::size_t index=0;
                setDmaDevice(channel,[&](){return index<bytes.size()?bytes[index++]:BYTE(0xff);},
                    [&](BYTE data){if(index<bytes.size())bytes[index++]=data;});
                setDmaRequest(channel,true);
                const auto restore=[&] {
                    setDmaRequest(channel,false);
                    setDmaDevice(channel,std::move(oldReader),std::move(oldWriter));
                };
                try {
                    for(std::size_t i=0;index<bytes.size() && i<bytes.size()*4+16;++i)
                        if(!serviceDma())break;
                } catch(...) {restore();throw;}
                restore();
                return index==bytes.size();
            });
        refreshSystemIrq();
        return;
    }
    if(port>=0xfdc0 && port<=0xfdc3 && mainBoard_) {
        if(port==0xfdc0 || port==0xfdc1) {
            mainBoard_->hddDevice()->setDmaTransfer(
                [this](unsigned channel,bool /*writing*/,std::vector<BYTE>& bytes) {
                    if(channel>=4)return false;
                    const auto oldReader=dmaReaders_[channel];
                    const auto oldWriter=dmaWriters_[channel];
                    std::size_t index=0;
                    setDmaDevice(channel,
                        [&]() -> BYTE {
                            return index<bytes.size()?bytes[index++]:0xff;
                        },
                        [&](BYTE byte) {
                            if(index<bytes.size())bytes[index++]=byte;
                        });
                    setDmaRequest(channel,true);
                    const std::size_t limit=bytes.size()*4+16;
                    for(std::size_t tries=0;index<bytes.size() && tries<limit;++tries) {
                        if(!serviceDma())break;
                    }
                    setDmaRequest(channel,false);
                    setDmaDevice(channel,oldReader,oldWriter);
                    return index==bytes.size();
                });
        }
        mainBoard_->writeIo(port,value);
        refreshSystemIrq();
        return;
    }
    if(port>=0xfc80 && port<=0xfcff && mainBoard_)
        mainBoard_->writeDisplayShared(port-0xfc80,value);
    else if(port>=0xfc00 && port<=0xfcff) cardIoRam_[port&0xff]=value;
    else if(((port==0xfd00 || port==0xfd01 || port==0xfd23 || port==0xfd02 || port==0xfd03 || port==0xfd04 || port==0xfd05 ||
              port==0xfd06 || port==0xfd07 || port==0xfda0 ||
              (port>=0xfd20 && port<=0xfd22)) ||
             (port>=0xfd38 && port<=0xfd3f) ||
             (port>=0xfd98 && port<=0xfd9f)) && mainBoard_) {
        mainBoard_->writeIo(port,value);
        refreshSystemIrq();
    }
    else if(port==0xfd1c || port==0xfd1d || port==0xfd34 || port==0xfd35) {
        floppy_->writeInterface(port&0xff,value);
        if(port==0xfd1d && !floppy_->motorAvailable(0))pioPending_[0]=false;
        if(port==0xfd34 && floppy_->standardReset())pioPending_[1]=false;
        refreshSystemIrq();
    }
    else if(port==0xfd1e || port==0xfd1f || port==0xfd36 || port==0xfd37) {}
    else if(port==0xfd2c && mainBoard_) {
        mainBoard_->writeIo(port,value);refreshSystemIrq();
    }
    else if(port>=0xfd00 && port<=0xfdff && systemWriter_) systemWriter_(port,value);
    else if((port>=0xfd18 && port<=0xfd1d) || (port>=0xfd30 && port<=0xfd35)) {
        if(port==0xfd18 || port==0xfd30)floppyCommand(value,port==0xfd18?0:1);
        else if(port==0xfd1b || port==0xfd33) {
            // FD1B is the SEEK destination register for type I commands.
            // It is also a PIO data port during an active transfer.
            const unsigned channel=port==0xfd1b?0:1;
            if(channel && floppy_->standardReset())return;
            if(floppy_->trackActive(channel)) {
                floppy_->takeTrackByte(channel,value);
                if(floppy_->trackDone(channel)) {
                    const BYTE status=floppy_->finishTrackWriteStatus(channel);
                    floppy_->transferError(channel,status);
                    floppy_->writeRegister(channel?0x30:0x18,status);
                    floppy_->setIrqLevel(channel,true);
                }
            } else if(floppy_->typeIIBytePaced(channel)) {
                if(floppy_->transferWriting(channel) && floppy_->typeIIByteReady(channel) &&
                   (floppy_->transferStatus(channel)&0x02)) {
                    floppyWriteData(channel,value);
                    floppy_->acceptTypeIIByte(channel);
                }
            } else if(floppy_->transferStatus(channel)&0x02)floppyWriteData(channel,value);
            else floppy_->writeRegister(port&0xff,value);
        }
        else if(!mainBoard_ || !mainBoard_->writeIo(port,value))
            floppy_->writeGuestRegister(port&0xff,value);
    }
}

void Main8088Bus::refreshSystemIrq()
{
    if(!mainBoard_)return;
    const BYTE lines=mainBoard_->picIrqLines();
    const BYTE rising=static_cast<BYTE>(lines & ~systemIrqPrevious_);
    // Main-board IRQ wiring is converted to 8259 edge requests on this card.
    // A continuously asserted source must not retrigger on PIC EOI.
    picRequest_=static_cast<BYTE>(picRequest_|rising);
    systemIrqPrevious_=lines;
}

void Main8088Bus::requestIrq(unsigned line)
{
    if(line<8)picRequest_=BYTE(picRequest_|(1u<<line));
}
bool Main8088Bus::interruptPending() const
{
    // Fixed priority: IRQ0 is highest. An IRQ already in service blocks
    // its own priority and all lower-priority requests until EOI.
    BYTE eligible=BYTE(picRequest_&BYTE(~picMask_));
    for(unsigned line=0;line<8;++line)if(picInService_&(1u<<line)) {
        eligible=BYTE(eligible&((1u<<line)-1u));
        break;
    }
    return eligible!=0;
}
BYTE Main8088Bus::acknowledgeInterrupt()
{
    BYTE eligible=BYTE(picRequest_&BYTE(~picMask_));
    for(unsigned line=0;line<8;++line)if(picInService_&(1u<<line)) {
        eligible=BYTE(eligible&((1u<<line)-1u));
        break;
    }
    for(unsigned line=0;line<8;++line)if(eligible&(1u<<line)) {
        picRequest_=BYTE(picRequest_&~(1u<<line));
        if(!picAutoEoi_)picInService_=BYTE(picInService_|(1u<<line));
        return BYTE(picVectorBase_+line);
    }
    return BYTE(picVectorBase_+7); // Spurious IRQ7 when none is pending
}

void Main8088Bus::resetDma()
{
    dmaChannels_.fill(DmaChannel{});
    dmaCommand_=dmaMask_=dmaStatus_=dmaFlip_=dmaRequest_=0;
    dmaPriorityBase_=dmaTemporary_=0;
    dmaExternalRequest_=dmaExternalDriven_=dmaBlockActive_=0;
}
BYTE Main8088Bus::readDma(WORD port) const
{
    // The 8237 first/last byte latch is shared by all channels.
    // The read path is logically mutable; update only the flip-flop.
    auto* self=const_cast<Main8088Bus*>(this);
    if(port>=0x10 && port<=0x17) {
        const unsigned channel=(port-0x10)/2;
        const WORD word=(port&1)?dmaChannels_[channel].count:dmaChannels_[channel].address;
        const BYTE value=self->dmaFlip_?BYTE(word>>8):BYTE(word);
        self->dmaFlip_^=1;
        return value;
    }
    if(port==0x18) {
        const BYTE status=dmaStatus_;
        self->dmaStatus_&=0xf0;
        return status;
    }
    if(port==0x1d)return dmaTemporary_; // last memory-to-memory byte
    if(port>=0x20 && port<=0x23)return dmaChannels_[port-0x20].bank;
    return 0xff;
}
void Main8088Bus::writeDma(WORD port,BYTE value)
{
    if(port>=0x10 && port<=0x17) {
        DmaChannel& ch=dmaChannels_[(port-0x10)/2];
        WORD& field=(port&1)?ch.count:ch.address;
        if(dmaFlip_==0)field=WORD((field&0xff00)|value);
        else field=WORD((field&0x00ff)|(WORD(value)<<8));
        if(port&1)ch.baseCount=ch.count;
        else ch.baseAddress=ch.address;
        dmaFlip_^=1;
        return;
    }
    if(port>=0x20 && port<=0x23) {
        dmaChannels_[port-0x20].bank=value;
        return;
    }
    switch(port) {
    case 0x18:
        dmaCommand_=value;
        dmaStatus_=BYTE((dmaStatus_&0x0f)|(activeDmaRequests()<<4));
        break;
    case 0x19:
        if(value&4)dmaRequest_|=BYTE(1u<<(value&3));
        else dmaRequest_&=BYTE(~(1u<<(value&3)));
        dmaStatus_=BYTE((dmaStatus_&0x0f)|(activeDmaRequests()<<4));
        break;
    case 0x1a:
        if(value&4)dmaMask_|=BYTE(1u<<(value&3));
        else dmaMask_&=BYTE(~(1u<<(value&3)));
        break;
    case 0x1b:
        dmaChannels_[value&3].mode=value;
        dmaBlockActive_=BYTE(dmaBlockActive_&~(1u<<(value&3)));
        break;
    case 0x1c:dmaFlip_=0;break;
    case 0x1d:
        resetDma();
        // 8237 master clear masks all four channels. This differs from
        // the card's power-on reset defaults.
        dmaMask_=0x0f;
        break;
    case 0x1e:dmaMask_=0;break;
    case 0x1f:dmaMask_=BYTE(value&0x0f);break;
    }
}

void Main8088Bus::setDmaDevice(unsigned channel,DmaRead reader,DmaWrite writer)
{
    if(channel>=dmaChannels_.size())throw std::out_of_range("DMA channel");
    dmaReaders_[channel]=std::move(reader);
    dmaWriters_[channel]=std::move(writer);
}
BYTE Main8088Bus::activeDmaRequests() const
{
    // Undriven inputs never assert a request when the polarity changes.
    const BYTE external=BYTE(dmaExternalRequest_^((dmaCommand_&0x40)?0x0f:0));
    return BYTE(dmaRequest_|(external&dmaExternalDriven_));
}

void Main8088Bus::setDmaRequest(unsigned channel,bool levelHigh)
{
    if(channel>=dmaChannels_.size())throw std::out_of_range("DMA channel");
    const BYTE bit=BYTE(1u<<channel);
    dmaExternalDriven_=BYTE(dmaExternalDriven_|bit);
    if(levelHigh)dmaExternalRequest_=BYTE(dmaExternalRequest_|bit);
    else dmaExternalRequest_=BYTE(dmaExternalRequest_&~bit);
    dmaStatus_=BYTE((dmaStatus_&0x0f)|(activeDmaRequests()<<4));
}

bool Main8088Bus::serviceDma()
{
    // 8237 transfer modes: 01=I/O to memory, 10=memory to I/O.
    // Requests are explicitly serviced by the device scheduler.
    if(dmaCommand_&0x04)return false; // controller disabled
    // Memory-to-memory uses CH0 as the request/source channel and CH1
    // as the destination/count channel. A Block transfer continues after
    // its initiating DREQ is released, until CH1 reaches terminal count.
    const bool memoryPairRequested=(activeDmaRequests()&0x01)!=0;
    const bool memoryPairBlock=(dmaChannels_[1].mode&0xc0u)==0x80u;
    if((dmaCommand_&0x01) &&
       (dmaMask_&0x03)==0 &&
       (memoryPairRequested ||
        (memoryPairBlock && (dmaBlockActive_&0x01)))) { // CH0 -> CH1
        auto& source=dmaChannels_[0];
        auto& dest=dmaChannels_[1];
        const std::uint32_t sourceAddress=
            (std::uint32_t(source.bank&0x0f)<<16)|source.address;
        const std::uint32_t destAddress=
            (std::uint32_t(dest.bank&0x0f)<<16)|dest.address;
        if(memoryPairBlock)dmaBlockActive_=BYTE(dmaBlockActive_|0x01);
        dmaTemporary_=readMemory(sourceAddress);
        writeMemory(destAddress,dmaTemporary_);
        if(!(dmaCommand_&0x02))
            source.address=WORD(source.address+((source.mode&0x20)?-1:1));
        dest.address=WORD(dest.address+((dest.mode&0x20)?-1:1));
        const bool terminal=dest.count==0;
        dest.count=WORD(dest.count-1);
        if(terminal) {
            dmaStatus_=BYTE(dmaStatus_|0x02); // CH1 terminal count
            dmaRequest_=BYTE(dmaRequest_&~0x01);
            dmaBlockActive_=BYTE(dmaBlockActive_&~0x01);
            dmaStatus_=BYTE((dmaStatus_&0x0f)|(activeDmaRequests()<<4));
            if(dest.mode&0x10) {
                dest.address=dest.baseAddress;
                dest.count=dest.baseCount;
            } else dmaMask_=BYTE(dmaMask_|0x03);
        }
        return true;
    }
    for(unsigned rank=0;rank<4;++rank) {
        const unsigned channel=(rank+((dmaCommand_&0x10)?dmaPriorityBase_:0u))&3u;
        const BYTE bit=BYTE(1u<<channel);
        // In memory-to-memory mode channels 0/1 are reserved as a pair.
        // Other channels remain usable when the pair is idle.
        if((dmaCommand_&0x01) && channel<2)continue;
        if(dmaMask_&bit)continue;
        auto& ch=dmaChannels_[channel];
        const unsigned transferMode=(ch.mode>>6)&3u;
        const bool requested=(activeDmaRequests()&bit)!=0;
        // In Block mode a DREQ pulse starts a transfer which runs to TC;
        // Demand and Single modes require an asserted request per service.
        if(!requested && !(transferMode==2 && (dmaBlockActive_&bit)))
            continue;
        // Cascade mode delegates bus ownership to a secondary DMA
        // controller; it must not perform an ordinary byte transfer.
        if((ch.mode&0xc0u)==0xc0u)continue;
        const unsigned type=(ch.mode>>2)&3;
        if((type==1 && !dmaReaders_[channel]) ||
           (type==2 && !dmaWriters_[channel]) ||
           type==3)continue;
        if(transferMode==2)dmaBlockActive_=BYTE(dmaBlockActive_|bit);
        // The DMA bank byte supplies address bits 16-19 on a 20-bit bus.
        const std::uint32_t address=
            ((std::uint32_t(ch.bank&0x0f)<<16)|ch.address)&0xfffff;
        if(type==1)writeMemory(address,dmaReaders_[channel]());
        else if(type==2)dmaWriters_[channel](readRam(address));
        // type==0 is verify: advance without transferring data.
        ch.address=WORD(ch.address+((ch.mode&0x20)?-1:1));
        const bool terminal=(ch.count==0);
        ch.count=WORD(ch.count-1);
        if(dmaCommand_&0x10)dmaPriorityBase_=BYTE((channel+1u)&3u);
        if(terminal) {
            dmaStatus_=BYTE(dmaStatus_|bit);
            dmaRequest_=BYTE(dmaRequest_&~bit);
            dmaBlockActive_=BYTE(dmaBlockActive_&~bit);
            dmaStatus_=BYTE((dmaStatus_&0x0f)|(activeDmaRequests()<<4));
            if(ch.mode&0x10) {
                // Auto-initialize restores the base address as well as count.
                ch.address=ch.baseAddress;
                ch.count=ch.baseCount;
            } else dmaMask_=BYTE(dmaMask_|bit);
        }
        return true;
    }
    return false;
}

void Main8088Bus::serviceTimedFloppy()
{
    for(unsigned channel=0;channel<2;++channel) {
        if(floppy_->takeForceInterrupt(channel))
            floppy_->writeRegister(channel==0?0x1f:0x37,0x40);
        if(floppy_->trackByteReady(channel) && ((dmaChannels_[channel].mode>>2)&3)==2) {
            // Write one byte through the real 8237 arbitration/mask/TC
            // path; no partial stream is committed to the host image.
            auto savedReader=dmaReaders_[channel];
            auto savedWriter=dmaWriters_[channel];
            bool received=false;
            BYTE byte=0;
            setDmaDevice(channel,savedReader,[&](BYTE value) {
                byte=value;received=true;
            });
            setDmaRequest(channel,true);
            bool ran=false;
            try {ran=serviceDma();}
            catch(...) {
                setDmaRequest(channel,false);
                setDmaDevice(channel,std::move(savedReader),std::move(savedWriter));
                throw;
            }
            setDmaRequest(channel,false);
            setDmaDevice(channel,std::move(savedReader),std::move(savedWriter));
            if(ran && received)floppy_->takeTrackByte(channel,byte);
        }
        if(floppy_->trackDone(channel)) {
            const BYTE status=floppy_->finishTrackWriteStatus(channel);
            floppy_->transferError(channel,status);
            floppy_->writeRegister(channel?0x30:0x18,status);
            floppy_->setIrqLevel(channel,true);
        }
        BYTE command=0;
        bool completed=false;
        while(floppy_->takeTypeIIEvent(channel,command,completed)) {
            if(!completed) {
                // Sector arrival: arm the data phase from the
                // parameters captured at command issue, not from
                // guest registers changed during the search.
                unsigned drive=0,track=0,side=0,sector=0;
                BYTE issued=command;
                floppy_->typeIIParams(channel,drive,track,side,sector,issued);
                const bool started=(command&0xf0)==0xc0?
                    floppy_->beginReadAddress(channel,track,side,drive):
                    (command&0xf0)==0xe0?floppy_->beginReadTrack(channel,track,side,drive):
                    floppy_->beginSector(channel,track,side,sector,drive,
                                         (command&0x20)!=0,command);
                if(started) {
                    floppy_->startTypeIIBytePacing(channel);
                    floppy_->writeRegister(channel?0x30:0x18,0x03);
                } else {
                    floppy_->transferError(channel,floppy_->transferStatus(channel));
                }
                // IRQ stays deasserted until FDC transfer completion.
                floppy_->writeRegister(channel==0?0x1f:0x37,0);
                floppy_->setIrqLevel(channel,false);
            } else {
                const BYTE result=BYTE(floppy_->typeIIResult(channel) |
                                       (floppy_->transferStatus(channel)&0x74));
                // 8237 terminal count masks the channel, but it does
                // not end a multi-record FDC command. Unserviced
                // sectors accumulate Lost Data until the FDC itself
                // ends the command past the last sector ID.
                if((result&~(0x04|((command&0x20)?0:0x20)))==0 &&
                    floppy_->continueMultiTypeII(channel)) {
                    floppy_->writeRegister(channel==0?0x1f:0x37,0);
                    continue;
                }
                if(result)floppy_->transferError(channel,result);
                floppy_->writeRegister(channel?0x30:0x18,result);
                floppy_->setIrqLevel(channel,true);
            }
        }

        if(!floppy_->typeIIByteReady(channel))continue;
        // A wrong-direction 8237 channel must not move bytes (it
        // would write the data latch into memory on a WRITE SECTOR).
        // Leave DRQ asserted; the byte clock reports LOST DATA, and a
        // PIO guest can still service the data register directly.
        const unsigned dmaType=(dmaChannels_[channel].mode>>2)&3;
        if(dmaType!=(floppy_->typeIIWriting(channel)?2u:1u))continue;
        setDmaRequest(channel,true);
        const auto before=floppy_->transferPosition(channel);
        const bool transferred=serviceDma();
        setDmaRequest(channel,false);
        if(transferred && floppy_->transferPosition(channel)!=before) {
            floppy_->acceptTypeIIByte(channel);
            if(floppy_->transferPosition(channel)==floppy_->transferLength(channel))
                floppy_->traceTiming("8237 DMA ch="+std::to_string(channel)+
                    " bytes="+std::to_string(floppy_->transferLength(channel)));
        }
    }
}
