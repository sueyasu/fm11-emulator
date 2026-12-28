#include "Main6809Board.h"

#include <stdexcept>
#include <algorithm>

Main6809Board::Main6809Board(CpuType variant)
    : memory_(std::make_shared<std::vector<BYTE>>(kPhysicalMemorySize, 0)), core_(*this, variant)
{
    if (variant != CpuType::MC6809 && variant != CpuType::HD6309)
        throw std::invalid_argument("Main6809Board requires MC6809 or HD6309 CPU type");
    rebuildRamPageMappings();
}

std::string_view Main6809Board::name() const
{
    return "main6809";
}

CpuCore& Main6809Board::cpu()
{
    return core_;
}

const CpuCore& Main6809Board::cpu() const
{
    return core_;
}

void Main6809Board::reset()
{
    for (auto& page : mmr_)
        page.fill(0);
    mmrControl_.fill(0);
    rebuildRamPageMappings();
    onboardRam_.fill(0);
    ioRegisters_.fill(0);
    // FD23 holds the active-low boot-device DIP switch.
    // Default: HDD off, 2HD/2D enabled, drive 0.
    ioRegisters_[0x23]=bootDip_;
    ioReadCounts_.fill(0);
    ioWriteCounts_.fill(0);
    lastIoWrites_.fill(0);
    timedTypeIIDispatch_=false;
    floppyWritePio_=false;
    fastMultiPio_.fill(false);
    floppyWriteOffset_=0;
    floppySector_.fill(0);
    floppyOffset_=256;
    ptmIrqAcknowledged_=false;
    ioOutputLatch_.fill(0);
    ioStatusLatch_.fill(0);
    mainIrqSources_ = extendedIrqSources_ = 0;
    dmaAcknowledged_=0;
    mainIrqResult_ = extendedIrqResult_ = 0;
    // Shared devices are reset by Machine/MainBoard, never by a CPU-card
    // reset. Standalone CPU cards still own and reset their own devices.
    if(!mainBoard_) {
        usart_->reset();
        ptm_->reset();
        floppy_->resetRegisters();
    }
    acceptedIrqCount_ = 0;
    ptmIrqAssertCount_ = 0;

    // The original board copies the reset vector from the last two bytes of
    // the boot ROM into the fixed on-board RAM at FFFE/FFFF before RESET.
    onboardRam_[0x0ffe] = bootRom_[0x0ffe];
    onboardRam_[0x0fff] = bootRom_[0x0fff];
    core_.reset();
}

void Main6809Board::loadBootRom(const BootRomImage& image)
{
    bootRom_ = image;
}

void Main6809Board::setTxIrqEnabled(bool enabled)
{
    usart_->setTxIrqEnabled(enabled);
    refreshSerialIrq();
}

void Main6809Board::queueSerialInput(BYTE value)
{
    usart_->receive(value);
    refreshSerialIrq();
}

bool Main6809Board::takeSerialOutput(BYTE& value)
{
    return usart_->takeOutput(value);
}

BYTE Main6809Board::serialStatus() const
{
    return usart_->status();
}

void Main6809Board::syncEnabledSerialIrq(bool workerOwnsClock)
{
    const BYTE mask=mainBoard_?mainBoard_->irqMask():ioOutputLatch_[0x02];
    if(!(mask&0x06))return;
    // Standalone callers may have a realtime UART but no timer worker.
    // Retain synchronous catch-up in that case. In Machine the worker
    // publishes the level and wakes the main CPU when it changes.
    const BYTE serial=workerOwnsClock || !usart_->hasClock()
        ? usart_->publishedIrqSources() : usart_->irqSources();
    const bool asserted=(mainIrqSources_&0x80) || (serial&mask&0x06);
    if(asserted!=bool(mainIrqResult_&0x80))
        aggregateMainIrqStatus(mask,serial);
}

void Main6809Board::syncTimedDiskIrqs(bool hddTimed,bool hddIrq,bool miniSeek,bool stdSeek)
{
    const BYTE previousMain=mainIrqSources_,previousExtended=extendedIrqSources_;
    if(hddTimed) {
        if(hddIrq)extendedIrqSources_|=0x04;
        else extendedIrqSources_&=static_cast<BYTE>(~0x04);
    }
    // Seek completion only asserts the existing latch; guest reads ACK it.
    if(miniSeek)mainIrqSources_|=0x08;
    else mainIrqSources_&=BYTE(~0x08);
    if(stdSeek)extendedIrqSources_|=0x40;
    else extendedIrqSources_&=BYTE(~0x40);
    if(previousMain!=mainIrqSources_ || previousExtended!=extendedIrqSources_)
        mainIrqStatus();
}

void Main6809Board::refreshSerialIrq()
{
    // Recompute from the separate USART Tx/Rx requests and FD02 mask.
    mainIrqStatus();
}

void Main6809Board::loadFloppy2d(const std::vector<BYTE>& raw)
{
    floppy_->load2d(raw);
    floppyWritePio_=false;
    floppyOffset_=256;
    floppy_->registerLatch(0x18)=0;
}

void Main6809Board::loadFloppyD88(const std::vector<BYTE>& d88)
{
    floppy_->loadD88(d88);
    floppyWritePio_=false;
    floppyOffset_=256;
    floppy_->registerLatch(0x18)=0;
}

std::array<BYTE,256> Main6809Board::floppyBootSector(unsigned sector) const
{
    if(!floppy_->has2d() || sector<1 || sector>16)
        throw std::invalid_argument("invalid IPL floppy sector");
    std::array<BYTE,256> bytes{};
    for(unsigned i=0;i<256;++i)bytes[i]=floppy_->read(0,(sector-1)*256+i);
    return bytes;
}

std::vector<BYTE> Main6809Board::floppyImage() const
{
    return floppy_->image2d();
}

bool Main6809Board::floppySectorOffset(std::size_t& offset)
{
    const unsigned track=floppy_->registerValue(0x19);
    const unsigned side=floppy_->registerValue(0x1c)&1;
    const unsigned sector=floppy_->registerValue(0x1a);
    const unsigned drive=floppy_->registerValue(0x1d)&3;
    if(!FloppyDevice::sideCompareOk(fastMultiCommand_[0],side) ||
       !floppy_->sectorOffset(0,track,side,sector,drive,offset)) {
        floppy_->registerLatch(0x18)=
            floppy_->typeIIFailureStatus(0,drive,track,side,sector);
        floppyOffset_=256;
        if(ioRegisters_[0x50]&0x04)ioRegisters_[0x50]|=0x40;
        return false;
    }
    return true;
}

void Main6809Board::writeFloppySector()
{
    std::size_t offset=0;
    floppyWritePio_=false;
    floppy_->registerLatch(0x18)=0;
    floppyOffset_=256;
    if(!floppySectorOffset(offset))return;
    const bool dma=(ioRegisters_[0x50]&0x04)!=0;
    if (!dma) {
        floppyWritePio_=true;
        floppyWriteOffset_=offset;
        floppyOffset_=0;
        floppy_->beginSector(0,floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,
                             floppy_->registerValue(0x1a),floppy_->registerValue(0x1d)&3,true,
                             fastMultiCommand_[0]);
        floppy_->registerLatch(0x18)=floppy_->transferStatus(0);
        return;
    }
    const unsigned count=(ioRegisters_[0x42]<<8)|ioRegisters_[0x43];
    const bool directionOk=(ioRegisters_[0x50]&0x01)!=0;
    // DMA supplies at most count bytes; the FDC writes the whole
    // data field regardless, substituting zeros for unserviced DRQs
    // and reporting Lost Data. DMA count does not end the command.
    const unsigned supplied=directionOk?std::min(count,256u):0;
    // No first DRQ service means write gate never opens.
    if(!supplied) {
        floppy_->registerLatch(0x18)=0x04;
        if(directionOk)advanceDmaChannel(0,0);
        else ioRegisters_[0x50]|=0x40;
        return;
    }
    const bool down=(ioRegisters_[0x50]&0x08)!=0;
    const WORD startAddress=WORD((ioRegisters_[0x40]<<8)|ioRegisters_[0x41]);
    const std::uint32_t dmaBank=std::uint32_t(ioRegisters_[0x94]&0x0f)<<16;
    for(unsigned i=0;i<supplied;++i) {
        const WORD address=WORD(startAddress+(down?-int(i):int(i)));
        if((dmaBank|address)>=memory_->size()) {
            floppy_->registerLatch(0x18)=0x10;
            ioRegisters_[0x50]|=0x40;
            return;
        }
    }
    std::array<BYTE,256> sectorBytes{};
    for(unsigned i=0;i<supplied;++i) {
        const WORD address=WORD(startAddress+(down?-int(i):int(i)));
        sectorBytes[i]=readPhysical(dmaBank|address);
    }
    if(!floppy_->writeSector(0,offset,sectorBytes.data(),
                             floppy_->registerValue(0x1d)&3,
                             (fastMultiCommand_[0]&1)!=0)) {
        floppy_->registerLatch(0x18)=floppy_->transferStatus(0);
        ioRegisters_[0x50]|=0x40;
        return;
    }
    if(directionOk)advanceDmaChannel(0,supplied,!(fastMultiCommand_[0]&0x10));
    if(supplied<256) {
        floppy_->registerLatch(0x18)=0x04;
        if(!directionOk)ioRegisters_[0x50]|=0x40;
    }
}


void Main6809Board::readFloppySector()
{
    ++fdcReads_;
    std::size_t offset=0;
    if(!floppySectorOffset(offset)) {++fdcReadFailures_;return;}
    if(floppy_->sectorMark(0,floppy_->registerValue(0x19),
                           floppy_->registerValue(0x1c)&1,
                           floppy_->registerValue(0x1a),
                           floppy_->registerValue(0x1d)&3)==0xf0) {
        ++fdcReadFailures_;
        floppyOffset_=256;floppy_->registerLatch(0x18)=floppy_->typeIIFailureStatus(
            0,floppy_->registerValue(0x1d)&3,floppy_->registerValue(0x19),
            floppy_->registerValue(0x1c)&1,floppy_->registerValue(0x1a));
        if(ioRegisters_[0x50]&0x04)ioRegisters_[0x50]|=0x40;
        return;
    }
    for(unsigned i=0;i<256;++i)floppySector_[i]=floppy_->read(0,offset+i,(floppy_->registerValue(0x1d)&3));
    floppyOffset_=0;
    floppy_->registerLatch(0x18)=0x02; // DRQ for programmed I/O
    const bool dma=(ioRegisters_[0x50]&0x04)!=0;
    if(!dma)floppy_->beginSector(0,floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,
                                 floppy_->registerValue(0x1a),floppy_->registerValue(0x1d)&3,false,
                                 fastMultiCommand_[0]);
    if(dma) {
        if(ioRegisters_[0x50]&1) {
            ++fdcReadFailures_;
            floppyOffset_=256;floppy_->registerLatch(0x18)=0x04;
            ioRegisters_[0x50]|=0x40;
            return;
        }
        const unsigned count=(ioRegisters_[0x42]<<8)|ioRegisters_[0x43];
        // Fm11DMA transfers up to the remaining DMA count. A count
        // shorter than a sector ends DMA successfully; a longer one
        // reports not-ended (B/R), not a WD179x record-not-found.
        const unsigned transfer=std::min(count,256u);
        const bool down=(ioRegisters_[0x50]&0x08)!=0;
        const WORD startAddress=WORD((ioRegisters_[0x40]<<8)|ioRegisters_[0x41]);
        const std::uint32_t dmaBank=std::uint32_t(ioRegisters_[0x94]&0x0f)<<16;
        for(unsigned i=0;i<transfer;++i) {
            const WORD address=WORD(startAddress+(down?-int(i):int(i)));
            if((dmaBank|address)>=memory_->size()) {
                ++fdcReadFailures_;
                floppy_->registerLatch(0x18)=0x10;
                ioRegisters_[0x50]|=0x40;
                return;
            }
        }
        for(unsigned i=0;i<transfer;++i) {
            const WORD address=WORD(startAddress+(down?-int(i):int(i)));
            writePhysical(dmaBank|address,floppySector_[i]);
        }
        // The completed 256-byte transfer advances the channel address and
        // exhausts the byte count, as a DMA engine would do.
        // DMA consumes the entire FDC request; do not leave PIO DRQ
        // or a stale data offset after completing the DMA block.
        floppyOffset_=256;
        floppy_->registerLatch(0x18)=BYTE(floppy_->sectorReadStatus(
            0,floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,
            floppy_->registerValue(0x1a),floppy_->registerValue(0x1d)&3) |
            (transfer<256?0x04:0));
        advanceDmaChannel(0,transfer,!(fastMultiCommand_[0]&0x10));
    }
    ++fdcReadSuccesses_;
}

void Main6809Board::signalAttention()
{
    if(mainBoard_)mainBoard_->signalAttention();
    else ioRegisters_[0x04] |= 0x01;
}

void Main6809Board::signalBreak()
{
    if(mainBoard_)mainBoard_->signalBreak();
    else ioRegisters_[0x04] |= 0x02;
}

void Main6809Board::setMainIrqSource(BYTE sourceBit, bool asserted)
{
    // FD03: RS232C, KEYBOARD, DMA, MINI FDC, PRINTER and PTM.
    if ((sourceBit & static_cast<BYTE>(~0xdb)) != 0)
        throw std::invalid_argument("invalid main IRQ source bit");
    if(sourceBit&0x08)floppy_->setIrqLevel(0,asserted);
    if (asserted)
        mainIrqSources_ |= sourceBit;
    else
        mainIrqSources_ &= static_cast<BYTE>(~sourceBit);
    mainIrqStatus();
}

void Main6809Board::setExtendedIrqSource(BYTE sourceBit, bool asserted)
{
    // FD2C: RS232C, SFD, HDD, LPT2, LPT1.
    if ((sourceBit & static_cast<BYTE>(~0xc7)) != 0)
        throw std::invalid_argument("invalid extended IRQ source bit");
    if(sourceBit&0x40)floppy_->setIrqLevel(1,asserted);
    if (asserted)
        extendedIrqSources_ |= sourceBit;
    else
        extendedIrqSources_ &= static_cast<BYTE>(~sourceBit);
    mainIrqStatus();
}

Cpu6x09::WaitState Main6809Board::cpuWaitState() const
{
    return core_.waitState();
}

void Main6809Board::advanceWaitTime(std::uint64_t nanoseconds)
{
    if(mainBoard_)mainBoard_->advanceTimeNanoseconds(nanoseconds);
    else ptm_->advanceElapsed(nanoseconds,1000000000ULL);
    refreshPtmIrq();
}

std::uint64_t Main6809Board::nextPtmEventNanoseconds() const
{
    return mainBoard_?mainBoard_->nextPtmEventNanoseconds():
                      ptm_->nextEventNanoseconds();
}

bool Main6809Board::irqPending() const
{
    // The keyboard latch is published by the display worker. Do not
    // rely on a cached FD03 value when waking from SYNC/CWAI.
    return (mainIrqResult_&~0x42u)!=0 ||
           ((mainIrqSources_&0x02) && (ioOutputLatch_[0x02]&1)) ||
           (mainBoard_ && mainBoard_->printerIrqPending()) ||
           ((mainIrqSources_&0x40) && (ioOutputLatch_[0x02]&0x80)) ||
           (mainBoard_ && mainBoard_->keyboardIrqPending());
}

bool Main6809Board::firqPending() const
{
    return mainBoard_ ? mainBoard_->eventStatus()!=0 : (ioRegisters_[0x04]&3)!=0;
}

BYTE Main6809Board::extendedIrqStatus()
{
    // Mask extended IRQ sources; HDD uses its separate FDC2 bit 7 gate.
    const BYTE mask = mainBoard_?mainBoard_->extendedIrqMask():ioOutputLatch_[0x2c];
    // FD2C output masks and input status bits are not symmetric.
    // SFD (2HD) uses output bit 3 and input bit 6. Extended serial
    // uses output bits 5-7 and input bit 7; printers are symmetric.
    BYTE value = static_cast<BYTE>(extendedIrqSources_ & mask & 0x03);
    if (floppy_->irqLevel(1) && (mask & 0x08))
        value |= 0x40;
    if ((extendedIrqSources_ & 0x80) && (mask & 0xe0))
        value |= 0x80;
    if ((extendedIrqSources_ & 0x04) != 0 && (ioRegisters_[0xc2] & 0x80) != 0)
        value |= 0x04;
    extendedIrqResult_ = value;
    ioRegisters_[0x2c] = value;
    return value;
}

std::uint32_t Main6809Board::dmaPhysicalAddress(unsigned channel,unsigned offset) const
{
    const unsigned base=0x40+4*channel;
    const WORD start=WORD((unsigned(ioRegisters_[base])<<8)|ioRegisters_[base+1]);
    const bool down=(ioRegisters_[0x50+channel]&8)!=0;
    // HD6844 has a 16-bit address register; the board's bank latch
    // is independent. Do not silently carry into another bank.
    const WORD address=WORD(start+(down?-int(offset):int(offset)));
    return (std::uint32_t(ioRegisters_[0x94+channel]&15)<<16)|address;
}

void Main6809Board::advanceDmaChannel(unsigned channel,unsigned bytes,bool blockBoundary)
{
    const unsigned base=0x40+4*channel,ctl=0x50+channel;
    const unsigned count=(unsigned(ioRegisters_[base+2])<<8)|ioRegisters_[base+3];
    if(bytes>count)throw std::logic_error("DMA advance exceeds programmed count");
    const WORD next=WORD(dmaPhysicalAddress(channel,bytes));
    ioRegisters_[base]=BYTE(next>>8);
    ioRegisters_[base+1]=BYTE(next);
    const unsigned remaining=count-bytes;
    ioRegisters_[base+2]=BYTE(remaining>>8);
    ioRegisters_[base+3]=BYTE(remaining);
    if(!remaining)completeDmaChannel(ctl);
    else if(blockBoundary)ioRegisters_[ctl]|=0x40;
    if(!remaining || blockBoundary)refreshDmaCompletion();
}

void Main6809Board::completeDmaChannel(unsigned ctl)
{
    const unsigned channel=ctl-0x50;
    dmaAcknowledged_&=static_cast<BYTE>(~(1u<<channel));
    ioRegisters_[ctl]=static_cast<BYTE>((ioRegisters_[ctl]|0x80)&~0x40);
}

void Main6809Board::refreshDmaCompletion()
{
    bool irqComplete=false;
    for(unsigned channel=0;channel<4;++channel) {
        if((ioRegisters_[0x50+channel]&0x80)==0)continue;
        if((ioRegisters_[0x55]&(1u<<channel))!=0 &&
           !(dmaAcknowledged_&(1u<<channel)))irqComplete=true;
    }
    // HD6844 ICR bit 7 reflects the enabled DEND sources (IRQ output).
    if(irqComplete)ioRegisters_[0x55]|=0x80;
    else ioRegisters_[0x55]&=static_cast<BYTE>(~0x80);
    if(irqComplete)mainIrqSources_|=0x10;
    else mainIrqSources_&=static_cast<BYTE>(~0x10);
    mainIrqStatus();
}

BYTE Main6809Board::mainIrqStatus()
{
    const BYTE serialMask=mainBoard_?mainBoard_->irqMask():ioOutputLatch_[0x02];
    // Explicit guest I/O and source changes keep synchronous catch-up.
    const BYTE serial=(serialMask&0x06) && !(mainIrqSources_&0x80)
        ? usart_->irqSources() : 0;
    return aggregateMainIrqStatus(serialMask,serial);
}

BYTE Main6809Board::aggregateMainIrqStatus(BYTE serialMask, BYTE serialSources)
{
    const BYTE mask=serialMask;
    BYTE value=0;
    // Mask Tx and Rx independently; retain the synthetic aggregate input.
    if ((serialMask & 0x06) != 0 &&
        ((mainIrqSources_ & 0x80) != 0 || (serialSources & serialMask & 0x06) != 0))
        value |= 0x80;
    if (((mainIrqSources_ & 0x40) != 0 && (mask & 0x80) != 0) ||
        (mainBoard_ && mainBoard_->keyboardIrqPending()))
        value |= 0x40;
    if ((mainIrqSources_ & 0x10) != 0)
        value |= 0x10;
    if (floppy_->irqLevel(0) && (mask & 0x20) != 0)
        value |= 0x08;
    if (((mainIrqSources_ & 0x02) != 0 && (mask & 0x01) != 0) ||
        (mainBoard_ && mainBoard_->printerIrqPending()))
        value |= 0x02;
    if ((mainIrqSources_ & 0x01) != 0 && (mask & 0x10) != 0)
        value |= 0x01;
    if (extendedIrqStatus() != 0)
        value |= 0x20;
    mainIrqResult_ = value;
    ioRegisters_[0x03] = value;
    return value;
}

void Main6809Board::setCpuClockHz(std::uint64_t hz)
{
    if (hz == 0 || hz > 1000000000ULL)
        throw std::invalid_argument("CPU clock must be between 1 and 1e9 Hz");
    if (hz != cpuClockHz_) {
        cpuClockHz_ = hz;
    }
}

void Main6809Board::advanceCpuCycles(std::uint64_t cycles)
{
    if(mainBoard_ && mainBoard_->realtimePtmEnabled())return;
    if(cpuClockHz_==0)
        throw std::logic_error("setCpuClockHz must be called before advanceCpuCycles");
    if(mainBoard_)mainBoard_->advanceCpuCycles(cycles,cpuClockHz_);
    else ptm_->advanceElapsed(cycles,cpuClockHz_);
    refreshPtmIrq();
}

void Main6809Board::refreshPtmIrq()
{
    // With a real-time PTM worker, do not touch mutable timer state
    // from the CPU thread. The main board publishes the IRQ level atomically.
    if(!mainBoard_)ptm_->refreshIrq();
    const bool asserted=mainBoard_?mainBoard_->ptmIrqLevel():
                                   ptm_->irqRequest();
    const bool previous=(mainIrqSources_&0x01)!=0;
    if(previous==asserted)return; // No change to the IRQ aggregator.
    if(asserted)++ptmIrqAssertCount_;
    setMainIrqSource(0x01,asserted);
    // Shared PTM IRQ publication belongs to MainBoard, not the CPU adapter.
}

void Main6809Board::syncPtmIrq()
{
    refreshPtmIrq();
}

void Main6809Board::advancePtm(std::uint64_t ticks)
{
    if(mainBoard_)mainBoard_->advancePtmTicks(ticks);
    else ptm_->advance(ticks);
    refreshPtmIrq();
}

BYTE Main6809Board::readPtm(BYTE port)
{
    const BYTE value=mainBoard_?mainBoard_->readPtmRegister(port):
                                  ptm_->read(port);
    refreshPtmIrq();
    return value;
}

void Main6809Board::writePtm(BYTE port,BYTE value)
{
    if(mainBoard_)mainBoard_->writePtmRegister(port,value);
    else ptm_->write(port,value);
    refreshPtmIrq();
}

BYTE Main6809Board::readCpu(WORD address)
{
    const BYTE value=readCpuUnobserved(address);
    if(memoryAccessObserver_)memoryAccessObserver_(address,false,value);
    return value;
}

BYTE Main6809Board::readCpuUnobserved(WORD address)
{
    // Most pages are always ordinary RAM. Only pages 5, 7 and F
    // contain overlays/windows/I/O. Keep those on the exact old path.
    const unsigned page=address>>12;
    if(((0x80a0u>>page)&1u)==0)
        return ramPagePointers_[page][address & (kMmrPageSize-1)];
    // 5000-5FFF is the 4 KiB boot ROM while FD93 bit 0 is clear.
    if (address >= 0x5000 && address <= 0x5fff && (mmrControl_[3] & 0x01) == 0)
        return bootRom_[address & 0x0fff];

    // 7C00-7FFF can be redirected by the window registers FD91/FD92.
    if (address >= 0x7c00 && address <= 0x7fff && (mmrControl_[3] & 0x40) != 0)
        return readPhysical(windowPhysicalAddress(address));

    // FC00-FFFF is fixed on-board space. FD00-FDFF is I/O; the remaining
    // three 256-byte regions are backed by the board's 4 KiB local RAM.
    if (address >= 0xfc00) {
        if (address>=0xfc80 && address<=0xfcff && mainBoard_)
            return mainBoard_->readDisplayShared(address-0xfc80);
        if ((address & 0xff00) == 0xfd00)
            return readIo(address);
        return onboardRam_[address & 0x0fff];
    }

    // Normal RAM is backed by a cached host page. Exceptional
    // regions above are still decoded on every access.
    return ramPagePointers_[address >> 12][address & (kMmrPageSize-1)];
}

BYTE Main6809Board::peekCpu(WORD address) const
{
    if(address>=0x5000 && address<=0x5fff && (mmrControl_[3]&1u)==0)
        return bootRom_[address&0x0fff];
    if(address>=0x7c00 && address<=0x7fff && (mmrControl_[3]&0x40u)!=0)
        return peekPhysical(windowPhysicalAddress(address));
    if(address>=0xfc00) {
        if(address>=0xfc80 && address<=0xfcff && mainBoard_)
            return mainBoard_->displaySubsystem().peekMemory(WORD(0x9f80+address-0xfc80));
        if((address&0xff00)==0xfd00)return 0xff; // I/O is deliberately not read
        return onboardRam_[address&0x0fff];
    }
    return ramPagePointers_[address>>12][address&(kMmrPageSize-1)];
}

void Main6809Board::writeCpu(WORD address, BYTE value)
{
    writeCpuUnobserved(address,value);
    if(memoryAccessObserver_)memoryAccessObserver_(address,true,value);
}

void Main6809Board::writeCpuUnobserved(WORD address, BYTE value)
{
    // Writes are ignored while the boot ROM is visible.
    if (address >= 0x5000 && address <= 0x5fff && (mmrControl_[3] & 0x01) == 0)
        return;

    if (address >= 0x7c00 && address <= 0x7fff && (mmrControl_[3] & 0x40) != 0) {
        writePhysical(windowPhysicalAddress(address), value);
        return;
    }

    if (address >= 0xfc00) {
        if (address>=0xfc80 && address<=0xfcff && mainBoard_)
            mainBoard_->writeDisplayShared(address-0xfc80,value);
        else if ((address & 0xff00) == 0xfd00)
            writeIo(address, value);
        else
            onboardRam_[address & 0x0fff] = value;
        return;
    }

    ramPagePointers_[address >> 12][address & (kMmrPageSize-1)] = value;
}

void Main6809Board::setRamKiB(std::size_t kib)
{
    if(kib<128 || kib>1024 || kib%128!=0)
        throw std::invalid_argument("FM-11 installed RAM must be 128..1024 KiB in 128 KiB steps");
    installedRamBytes_=kib*1024;
    rebuildRamPageMappings();
}

BYTE Main6809Board::peekPhysical(std::uint32_t address) const
{
    if (address >= kPhysicalMemorySize)
        throw std::out_of_range("Main6809Board physical read outside 20-bit bus");
    return (*memory_)[decodedPhysical(address)];
}

BYTE Main6809Board::readPhysical(std::uint32_t address) const
{
    const BYTE value=peekPhysical(address);
    if(physicalAccessObserver_)physicalAccessObserver_(address,false,value);
    return value;
}

void Main6809Board::writePhysical(std::uint32_t address, BYTE value)
{
    if (address >= kPhysicalMemorySize)
        throw std::out_of_range("Main6809Board physical write outside 20-bit bus");
    (*memory_)[decodedPhysical(address)] = value;
    if(physicalAccessObserver_)physicalAccessObserver_(address,true,value);
}

bool Main6809Board::isMmrRegister(WORD address) const
{
    return address >= 0xfd80 && address <= 0xfd93;
}

BYTE Main6809Board::readMmrRegister(WORD address) const
{
    if (address >= 0xfd80 && address <= 0xfd8f) {
        const auto logicalPage = static_cast<std::size_t>(address & 0x000f);
        const auto context = static_cast<std::size_t>(mmrControl_[0] & 0x0f);
        return mmr_[logicalPage][context];
    }

    return mmrControl_[address - 0xfd90];
}

void Main6809Board::writeMmrRegister(WORD address, BYTE value)
{
    if (address >= 0xfd80 && address <= 0xfd8f) {
        const auto logicalPage = static_cast<std::size_t>(address & 0x000f);
        const auto context = static_cast<std::size_t>(mmrControl_[0] & 0x0f);
        mmr_[logicalPage][context] = value;
        if((mmrControl_[3]&0x80) && context==(mmrControl_[0]&0x0f))
            ramPagePointers_[logicalPage]=memory_->data()+
                ((static_cast<std::size_t>(value) % (installedRamBytes_/kMmrPageSize))<<12);
        return;
    }

    const auto index = static_cast<std::size_t>(address - 0xfd90);
    const BYTE previous=mmrControl_[index];
    mmrControl_[index] = (index <= 1) ? static_cast<BYTE>(value & 0x0f) : value;
    // FD90 selects the active context; FD93 bit 7 enables translation.
    // FD91/FD92 affect only the separately decoded 7C00 window.
    if((index==0 || index==3) && previous!=mmrControl_[index])
        rebuildRamPageMappings();
}

BYTE Main6809Board::readIo(WORD address)
{
    if(mainBoard_)mainBoard_->catchUpDiskAccess(address);
    const BYTE value=readIoUnobserved(address);
    if(ioAccessObserver_)ioAccessObserver_(address,false,value);
    return value;
}

BYTE Main6809Board::readIoUnobserved(WORD address)
{
    if (isMmrRegister(address))
        return readMmrRegister(address);

    const BYTE reg = static_cast<BYTE>(address & 0x00ff);
    ++ioReadCounts_[reg];
    BYTE romValue=0xff;
    if(mainBoard_ && mainBoard_->romBootCard().readIo(address,romValue))return romValue;
    switch (reg) {
    case 0xd0: case 0xd1: case 0xd2: case 0xd3:
    case 0xd4: case 0xd5: case 0xd6: case 0xd7:
        return mainBoard_?mainBoard_->bubbleDevice().read(reg-0xd0):ioRegisters_[reg];
    case 0xc0: case 0xc1: case 0xc2: case 0xc3: {
        BYTE value=ioRegisters_[reg];
        if(mainBoard_) {
            mainBoard_->readIo(address,value);
            setExtendedIrqSource(0x04,mainBoard_->hddDevice()->irqPending());
        }
        return value;
    }
    case 0x38: case 0x39: case 0x3a: case 0x3b:
    case 0x3c: case 0x3d: case 0x3e: case 0x3f: {
        BYTE value=0;
        if(mainBoard_ && mainBoard_->readIo(address,value)) {
            syncPtmIrq();
            return value;
        }
        return readPtm(reg);
    }
    case 0x02: {
        BYTE cmt=0;
        if(mainBoard_ && mainBoard_->readIo(address,cmt))
            return BYTE((ioRegisters_[reg]&0x79)|(cmt&0x86));
        return ioRegisters_[reg];
    }
    case 0x00: case 0x01: {
        BYTE value=ioRegisters_[reg];
        if(mainBoard_ && mainBoard_->readIo(address,value)) {
            if(reg==0x01)mainIrqStatus();
        }
        return value;
    }
    case 0x03:
        return mainIrqStatus();
    case 0x50: case 0x51: case 0x52: case 0x53: {
        // DMA channel-control reads acknowledge completion.
        const BYTE status=ioRegisters_[reg];
        ioRegisters_[reg]=static_cast<BYTE>(status&~0x80);
        dmaAcknowledged_&=static_cast<BYTE>(~(1u<<(reg-0x50)));
        // A read acknowledges only this channel. Keep the common DMA
        // completion/IRQ indication while another channel is still done.
        refreshDmaCompletion();
        return status;
    }
    case 0x31: case 0x32: case 0x34: case 0x35:
        return floppy_->registerValue(reg);
    case 0x33:
        // The 2HD IPL disables DMA and reads each sector through FD33.
        // Return the actual FIFO byte, not the stale data-register latch.
        if(floppy_->transferActive(1) && !floppy_->transferWriting(1) &&
           (floppy_->transferStatus(1)&0x02)!=0 &&
           (floppy_->registerLatch(0x30)&0x02)) {
            const bool paced=floppy_->typeIIBytePaced(1);
            if(paced && !floppy_->typeIIByteReady(1))
                return floppy_->registerLatch(0x33);
            const BYTE data=floppy_->transferRead(1);
            floppy_->registerLatch(0x33)=data;
            if(paced)floppy_->acceptTypeIIByte(1);
            else if(floppy_->transferPosition(1)==floppy_->transferLength(1)) {
                const BYTE result=floppy_->transferStatus(1);
                const unsigned next=unsigned(floppy_->registerLatch(0x32))+1;
                bool continued=false,attempted=false;
                if(fastMultiPio_[1] && (result&~0x20)==0) {
                    attempted=true;
                    floppy_->registerLatch(0x32)=BYTE(next);
                    continued=floppy_->sectorPresent(1,
                           floppy_->registerLatch(0x31),
                           floppy_->registerLatch(0x34)&1,next,
                           floppy_->registerLatch(0x35)&3) &&
                        floppy_->beginSector(1,floppy_->registerLatch(0x31),
                           floppy_->registerLatch(0x34)&1,next,
                           floppy_->registerLatch(0x35)&3,false,
                           fastMultiCommand_[1]);
                    if(continued)floppy_->registerLatch(0x30)=0x03;
                    else if(!floppy_->sectorPresent(1,
                           floppy_->registerLatch(0x31),
                           floppy_->registerLatch(0x34)&1,next,
                           floppy_->registerLatch(0x35)&3))
                        floppy_->transferError(1,floppy_->typeIIFailureStatus(
                            1,floppy_->registerLatch(0x35)&3,
                            floppy_->registerLatch(0x31),
                            floppy_->registerLatch(0x34)&1,next));
                }
                if(!continued) {
                    fastMultiPio_[1]=false;
                    floppy_->registerLatch(0x30)=
                        attempted?floppy_->transferStatus(1):result;
                    floppy_->registerLatch(0x37)=0x40;
                    setExtendedIrqSource(0x40,true);
                }
            }
            return data;
        }
        return floppy_->registerLatch(0x33);
    case 0x30: {
        if(floppy_->pollFastForceInterrupt(1)) {
            floppy_->takeForceInterrupt(1);
            floppy_->registerLatch(0x37)=0x40;
            setExtendedIrqSource(0x40,true);
        }
        floppy_->acknowledgeStatus(1);
        setExtendedIrqSource(0x40,floppy_->irqLevel(1));
        if(floppy_->trackActive(1))return floppy_->trackBusyStatus(1);
        if(floppy_->typeIIBusy(1))
            return floppy_->typeIIBusyStatus(1,floppy_->typeIIDrive(1));
        if(floppy_->typeIStatusMode(1))return floppy_->typeIStatus(1,floppy_->registerValue(0x35)&3);
        // NOT READY is a live drive input over the completion latch.
        return BYTE((floppy_->registerValue(0x30)&0x7f) |
            (floppy_->mediaReady(1,floppy_->registerValue(0x35)&3)?0:0x80));
    }
    case 0x36:
        return floppy_->standardSense();
    case 0x37: case 0x1c: case 0x1f: {
        const unsigned ch=reg==0x37?1:0;
        if(floppy_->pollFastForceInterrupt(ch)) {
            floppy_->takeForceInterrupt(ch);
            floppy_->setIrqLevel(ch,true);
            if(ch)setExtendedIrqSource(0x40,true);
            else setMainIrqSource(0x08,true);
        }
        return floppy_->interfaceStatus(ch);
    }
    case 0x18: {
        if(floppy_->pollFastForceInterrupt(0)) {
            floppy_->takeForceInterrupt(0);
            floppy_->writeRegister(0x1f,0x40);
            setMainIrqSource(0x08,true);
        }
        floppy_->acknowledgeStatus(0);
        setMainIrqSource(0x08,floppy_->irqLevel(0));
        if(floppy_->trackActive(0))return floppy_->trackBusyStatus(0);
        if(floppy_->typeIIBusy(0))
            return floppy_->typeIIBusyStatus(0,floppy_->typeIIDrive(0));
        if(floppy_->typeIStatusMode(0))return floppy_->typeIStatus(0,floppy_->registerValue(0x1d)&3);
        if(floppy_->transferActive(0))return BYTE(0x01 | (floppy_->transferStatus(0)&0x02));
        return BYTE((floppy_->registerLatch(0x18)&0x7f) |
            (floppy_->mediaReady(0,floppy_->registerValue(0x1d)&3)?0:0x80));
    }
    case 0x1e:return 0;
    case 0x19: case 0x1a: case 0x1d: {
        BYTE busValue=0;
        if(mainBoard_ && mainBoard_->readIo(address,busValue))
            return busValue;
        return floppy_->registerValue(reg);
    }
    case 0x1b: {
        // Return the FD1B data latch when
        // DRQ is clear. ROM checks this latch before issuing READ SECTOR.
        if(!floppy_->transferActive(0) || floppy_->transferWriting(0) || !floppy_->motorAvailable(0))return floppy_->registerValue(0x1b);
        const bool paced=floppy_->typeIIBytePaced(0);
        if(paced && !floppy_->typeIIByteReady(0))
            return floppy_->registerValue(0x1b);
        const BYTE value=floppy_->transferRead(0);
        ++floppyOffset_;
        if(paced)floppy_->acceptTypeIIByte(0);
        else if(floppy_->transferPosition(0)==floppy_->transferLength(0)) {
            floppyOffset_=256;
            floppy_->registerLatch(0x18)=floppy_->transferStatus(0);
            if(fastMultiPio_[0] &&
               (floppy_->registerLatch(0x18)&~0x20)==0) {
                const unsigned next=unsigned(floppy_->registerValue(0x1a))+1;
                floppy_->writeRegister(0x1a,BYTE(next));
                if(floppy_->sectorPresent(0,floppy_->registerValue(0x19),
                       floppy_->registerValue(0x1c)&1,next,
                       floppy_->registerValue(0x1d)&3)) {
                    if(floppy_->beginSector(0,floppy_->registerValue(0x19),
                         floppy_->registerValue(0x1c)&1,next,
                         floppy_->registerValue(0x1d)&3,false,
                         fastMultiCommand_[0])) {
                        floppyOffset_=0;floppy_->registerLatch(0x18)=0x02;
                    } else floppy_->registerLatch(0x18)=
                        floppy_->transferStatus(0);
                } else {
                    fastMultiPio_[0]=false;
                    floppy_->registerLatch(0x18)=floppy_->typeIIFailureStatus(
                        0,floppy_->registerValue(0x1d)&3,
                        floppy_->registerValue(0x19),
                        floppy_->registerValue(0x1c)&1,next);
                }
            }
            if(floppyOffset_==256) {
                fastMultiPio_[0]=false;
                floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)|0x40);
                floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
                setMainIrqSource(0x08,true);
            }
        }
        return value;
    }
    case 0x06: {
        const BYTE value=usart_->readData();
        refreshSerialIrq();
        return value;
    }
    case 0x07:
        return serialStatus();
    case 0x2c: {
        const BYTE value = extendedIrqStatus();
        return BYTE(~value); // active-low external IRQ causes
    }
    case 0x20: case 0x21: case 0x22: {
        BYTE value=0;
        if(mainBoard_ && mainBoard_->readIo(address,value))return value;
        return ioRegisters_[reg];
    }
    case 0x04: {
        BYTE value=0;
        if(mainBoard_ && mainBoard_->readIo(address,value))
            return value;
        // Standalone CPU-card fallback.
        value=ioRegisters_[reg];
        ioRegisters_[reg]&=static_cast<BYTE>(~0x03);
        return value;
    }
    case 0x05: {
        BYTE busValue=0;
        if(mainBoard_ && mainBoard_->readIo(address,busValue))
            return busValue;
        return ioRegisters_[reg];
    }
    default:
        // Device-specific side effects are introduced with each device. Until
        // then, retain a side-effect-free register backing for the FDxx aperture.
        return ioRegisters_[reg];
    }
}

void Main6809Board::writeIo(WORD address, BYTE value)
{
    if(mainBoard_)mainBoard_->catchUpDiskAccess(address);
    writeIoUnobserved(address,value);
    if(ioAccessObserver_)ioAccessObserver_(address,true,value);
}

void Main6809Board::writeIoUnobserved(WORD address, BYTE value)
{
    if (isMmrRegister(address)) {
        writeMmrRegister(address, value);
        return;
    }

    const BYTE reg = static_cast<BYTE>(address & 0x00ff);
    ++ioWriteCounts_[reg];
    lastIoWrites_[reg]=value;
    if(mainBoard_ && mainBoard_->romBootCard().writeIo(address,value))return;
    switch (reg) {
    case 0xd0: case 0xd1: case 0xd2: case 0xd3:
    case 0xd4: case 0xd5: case 0xd6: case 0xd7:
        if(mainBoard_)mainBoard_->bubbleDevice().write(reg-0xd0,value,
            [this](bool writing,std::vector<BYTE>& bytes) {
                constexpr unsigned channel=3,base=0x4c;
                const unsigned ctrl=ioRegisters_[0x53];
                const unsigned count=(unsigned(ioRegisters_[base+2])<<8)|ioRegisters_[base+3];
                if(!(ctrl&4) || bool(ctrl&1)!=writing || count<bytes.size())return false;
                for(unsigned i=0;i<bytes.size();++i)
                    if(dmaPhysicalAddress(channel,i)>=memory_->size())return false;
                for(unsigned i=0;i<bytes.size();++i) {
                    const auto addr=dmaPhysicalAddress(channel,i);
                    if(writing)bytes[i]=readPhysical(addr);
                    else writePhysical(addr,bytes[i]);
                }
                advanceDmaChannel(channel,static_cast<unsigned>(bytes.size()));
                return true;
            });
        else ioRegisters_[reg]=value;
        break;
    case 0xc0: case 0xc1: case 0xc2: case 0xc3:
        ioRegisters_[reg]=value;
        if(mainBoard_) {
            if(reg==0xc0 || reg==0xc1) {
                mainBoard_->hddDevice()->setDmaTransfer(
                    [this](unsigned channel,bool writing,std::vector<BYTE>& bytes) {
                        if(channel>=4)return false;
                        const unsigned ctrl=ioRegisters_[0x50+channel];
                        const unsigned base=0x40+4*channel;
                        const unsigned count=(unsigned(ioRegisters_[base+2])<<8)|
                                              ioRegisters_[base+3];
                        if((ctrl&0x04)==0 || count<bytes.size() ||
                           bool(ctrl&1)!=writing)return false;
                        const bool down=(ctrl&0x08)!=0;
                        const WORD start=WORD((ioRegisters_[base]<<8)|ioRegisters_[base+1]);
                        const std::uint32_t bank=std::uint32_t(ioRegisters_[0x94+channel]&15)<<16;
                        for(unsigned i=0;i<bytes.size();++i) {
                            const WORD addr=WORD(start+(down?-int(i):int(i)));
                            if((bank|addr)>=memory_->size())return false;
                        }
                        for(unsigned i=0;i<bytes.size();++i) {
                            const WORD addr=WORD(start+(down?-int(i):int(i)));
                            const auto physical=bank|addr;
                            if(writing)bytes[i]=readPhysical(physical);
                            else writePhysical(physical,bytes[i]);
                        }
                        advanceDmaChannel(channel,static_cast<unsigned>(bytes.size()));
                        return true;
                    });
            }
            mainBoard_->writeIo(address,value);
            setExtendedIrqSource(0x04,mainBoard_->hddDevice()->irqPending());
        } else if(reg==0xc2) {
            // Standalone CPU-board tests retain the FD C2 IRQ gate.
            mainIrqStatus();
        }
        break;
    case 0x38: case 0x39: case 0x3a: case 0x3b:
    case 0x3c: case 0x3d: case 0x3e: case 0x3f:
        if(!mainBoard_ || !mainBoard_->writeIo(address,value))
            writePtm(reg,value);
        else
            syncPtmIrq();
        break;
    case 0x20: case 0x21: case 0x22:
        // SUB EVENT is read-only on the main bus.
        break;
    case 0x00: case 0x01: case 0x23:
        if(mainBoard_) {
            const bool before=mainBoard_->printerIrqPending();
            mainBoard_->writeIo(address,value);
            if(before!=mainBoard_->printerIrqPending())mainIrqStatus();
        } else ioRegisters_[reg]=value;
        break;
    case 0x02:
        ioOutputLatch_[0x02] = value;
        if(mainBoard_)mainBoard_->writeIo(address,value);
        mainIrqStatus();
        break;
    case 0x2c:
        ioOutputLatch_[0x2c] = value;
        if(mainBoard_)mainBoard_->writeIo(address,value);
        mainIrqStatus();
        break;
    case 0x34: case 0x35: case 0x1c: case 0x1d:
        if(mainBoard_)mainBoard_->writeIo(address,value);
        else floppy_->writeInterface(reg,value);
        if(reg==0x1d && !floppy_->motorAvailable(0)) {
            floppyOffset_=256;floppyWritePio_=false;fastMultiPio_[0]=false;
            if(!floppy_->typeIStatusLatch(0))floppy_->registerLatch(0x18)=0x80;
            setMainIrqSource(0x08,floppy_->irqLevel(0));
        }
        if(floppy_->takeForceInterrupt(0))setMainIrqSource(0x08,true);
        if(floppy_->takeForceInterrupt(1))setExtendedIrqSource(0x40,true);
        if(reg==0x34 && floppy_->standardReset()) {
            fastMultiPio_[1]=false;
            setExtendedIrqSource(0x40,false);
        }
        break;
    case 0x19: case 0x1a: case 0x31: case 0x32:
        floppy_->writeGuestRegister(reg,value);
        break;
    case 0x1e: case 0x1f: case 0x36: case 0x37:
        break; // reserved/read-only
    case 0x30: {
        if(!timedTypeIIDispatch_ && !floppy_->acceptCommand(1,value))break;
        if((value&0xf0)==0xd0) {
            const bool immediate=floppy_->forceInterrupt(1,floppy_->registerValue(0x35)&3,value);
            fastMultiPio_[1]=false;
            setExtendedIrqSource(0x40,immediate);
            break;
        }
        if(!timedTypeIIDispatch_) {
            floppy_->cancelTypeII(1);
            fastMultiPio_[1]=false;
        }
        floppy_->cancelForceInterrupt(1);
        if((value&0x80)==0) {
            floppy_->finishTransfer(1);
            floppy_->beginTypeI(1,floppy_->registerValue(0x35)&3,value);
            setExtendedIrqSource(0x40,floppy_->irqLevel(1));
            break;
        }
        if(!floppy_->driveEnabled(1)) {
            floppy_->registerLatch(0x30)=0x80;setExtendedIrqSource(0x40,true);
            break;
        }
        if(((value&0xe0)==0xa0 || (value&0xf0)==0xf0) &&
           floppy_->writeProtected(1,floppy_->registerValue(0x35)&3)) {
            floppy_->cancelSeek(1,floppy_->registerValue(0x35)&3);
            floppy_->finishTransfer(1);
            floppy_->registerLatch(0x30)=0x40;
            setExtendedIrqSource(0x40,true);
            break;
        }
        if(!timedTypeIIDispatch_) {
            if(const BYTE fault=floppy_->takeCommandFault(1,value)) {
                floppy_->registerLatch(0x30)=fault;
                setExtendedIrqSource(0x40,true);
                break;
            }
        }
        if((value&0xf0)==0xf0) {
            const BYTE failure=floppy_->trackWriteError(1,floppy_->registerValue(0x35)&3,
                floppy_->registerValue(0x31),floppy_->registerValue(0x34)&1);
            if(failure) {
                floppy_->cancelSeek(1,floppy_->registerValue(0x35)&3);
                floppy_->finishTransfer(1);
                floppy_->registerLatch(0x30)=failure;
                floppy_->setIrqLevel(1,true);
                setExtendedIrqSource(0x40,true);
                break;
            }
        }
        if((value&0xf0)==0xf0 &&
           floppy_->beginTrackWrite(1,floppy_->registerLatch(0x35)&3,
                 floppy_->registerValue(0x31),floppy_->registerLatch(0x34)&1,value,!(ioRegisters_[0x51]&4))) {
            // Validate the physical position first, then discard Type-I
            // completion so TRACK 0 cannot leak into Type-III status.
            floppy_->cancelSeek(1,floppy_->registerLatch(0x35)&3);
            floppy_->registerLatch(0x30)=0x01;
            floppy_->registerLatch(0x37)=0;
            setExtendedIrqSource(0x40,false);
            break;
        }
        if((value&0xf0)==0xf0 && floppy_->seekTimingEnabled()) {
            floppy_->cancelSeek(1,floppy_->registerLatch(0x35)&3);
            floppy_->registerLatch(0x30)=floppy_->mediaReady(1,floppy_->registerValue(0x35)&3)?0x20:0x80;
            floppy_->registerLatch(0x37)=0x40;
            setExtendedIrqSource(0x40,true);
            break;
        }
        fastMultiCommand_[1]=value;
        if((value&0xf0)!=0xf0)floppy_->cancelTrackWrite(1);
        floppy_->cancelSeek(1,floppy_->registerLatch(0x35)&3);
        if(!timedTypeIIDispatch_ &&
           floppy_->beginTypeII(1,floppy_->registerLatch(0x35)&3,
                 floppy_->registerValue(0x31),floppy_->registerLatch(0x34)&1,
                 floppy_->registerLatch(0x32),value)) {
            floppy_->registerLatch(0x30)=0x01; // BUSY until virtual time expires
            floppy_->registerLatch(0x37)=0;
            setExtendedIrqSource(0x40,false);
            break;
        }
        BYTE status=0;
        const bool hasDisk=floppy_->present(floppy_->registerLatch(0x35)&3);
        if((value&0xf0)==0xc0 || (value&0xf0)==0xe0) {
            const unsigned drive=floppy_->registerLatch(0x35)&3;
            if(!((value&0xf0)==0xc0?
                 floppy_->beginReadAddress(1,floppy_->registerLatch(0x31),floppy_->registerLatch(0x34)&1,drive):
                 floppy_->beginReadTrack(1,floppy_->registerLatch(0x31),floppy_->registerLatch(0x34)&1,drive)))
                status=floppy_->transferStatus(1);
            else if(!(ioRegisters_[0x51]&4)) {
                status=0x03;
            }
            else {
                const unsigned count=(unsigned(ioRegisters_[0x46])<<8)|ioRegisters_[0x47];
                if(ioRegisters_[0x51]&1) {
                    ioRegisters_[0x51]|=0x40;
                    floppy_->finishTransfer(1);
                    status=0x04;
                } else {
                    const unsigned length=unsigned(floppy_->transferLength(1));
                    const unsigned n=std::min(length,count);
                    for(unsigned j=0;j<n;++j)
                        writePhysical(dmaPhysicalAddress(1,j),floppy_->transferRead(1));
                    advanceDmaChannel(1,n);
                    const BYTE result=BYTE((floppy_->transferResultStatus(1)&0x08)|(n<length?4:0));
                    floppy_->finishTransfer(1);
                    status=result;
                }
            }
        } else if((value&0xc0)==0x80) {
            ++hdReadAttempts_;
            if(!hasDisk) {
                ++hdReadFailures_;
                ++hdFailuresByDrive_[floppy_->registerLatch(0x35)&3];
                status=0x80;
            } else {
                // Only 2HD media can be accessed through this controller.
                // Unlike the MiniFDC, this controller uses DMA channel 1.
                const unsigned track=floppy_->seekTimingEnabled()
                    ?floppy_->registerValue(0x31):floppy_->registerLatch(0x31);
                const unsigned sector=floppy_->registerLatch(0x32);
                const unsigned side=floppy_->registerLatch(0x34)&1;
                const unsigned drive=floppy_->registerLatch(0x35)&3;
                ++hdAttemptsByDrive_[drive];
                hdLastTrack_=static_cast<BYTE>(track);
                hdLastSector_=static_cast<BYTE>(sector);
                hdLastSide_=static_cast<BYTE>(side);
                std::size_t offset=0;
                if(!FloppyDevice::sideCompareOk(value,side) ||
                   !floppy_->sectorOffset(1,track,side,sector,drive,offset)) {
                    ++hdReadFailures_;
                    ++hdFailuresByDrive_[drive];
                    ++hdBadChs_;
                    status=floppy_->typeIIFailureStatus(1,drive,track,side,sector);
                } else if(!(value&0x20) &&
                          floppy_->sectorMark(1,track,side,sector,drive)==0xf0 &&
                          (ioRegisters_[0x51]&0x04)) {
                    status=floppy_->typeIIFailureStatus(1,drive,track,side,sector);
                } else {
                    const unsigned length=static_cast<unsigned>(floppy_->sectorLength(1,track,side,sector,drive));
                    const bool dma=(ioRegisters_[0x51]&0x04)!=0;
                    if(!dma) {
                        if(floppy_->beginSector(1,track,side,sector,drive,
                                                (value&0x20)!=0,value)) {
                            ++hdReadSuccesses_;
                            fastMultiPio_[1]=(value&0x10)!=0;
                            status=0x03;
                        } else status=floppy_->transferStatus(1);
                    } else {
                        const unsigned count=(unsigned(ioRegisters_[0x46])<<8)|ioRegisters_[0x47];
                        {
                            // The reference DMA transfers min(count,sector size).
                            // Count exhaustion is a successful DMA end, not RNF.
                            const unsigned transfer=std::min(count,length);
                            if(transfer)++hdReadSuccesses_;
                            else {
                                ++hdReadFailures_;
                                ++hdFailuresByDrive_[drive];
                                ++hdZeroDma_;
                            }
                            const bool down=(ioRegisters_[0x51]&0x08)!=0;
                            const WORD start=WORD((ioRegisters_[0x44]<<8)|ioRegisters_[0x45]);
                            const std::uint32_t bank=std::uint32_t(ioRegisters_[0x95]&15)<<16;
                            const bool write=(ioRegisters_[0x51]&0x01)!=0;
                            const bool directionOk=write==bool(value&0x20);
                            if(!directionOk)ioRegisters_[0x51]|=0x40;
                            const unsigned supplied=directionOk?transfer:0;
                            if((value&0x20) && !supplied) {
                                // No first DRQ, no write gate.
                                status=0x04;
                            } else if(value&0x20) {
                                // The FDC writes the whole data field;
                                // unserviced bytes become zeros.
                                std::array<BYTE,1024> sectorBytes{};
                                for(unsigned i=0;i<supplied;++i) {
                                    const WORD address=WORD(start+(down?-int(i):int(i)));
                                    sectorBytes[i]=readPhysical(bank|address);
                                }
                                if(!floppy_->writeSector(1,offset,sectorBytes.data(),
                                                         drive,(value&1)!=0))
                                    status=floppy_->transferStatus(1);
                                else if(supplied<length)status=0x04;
                            } else {
                                for(unsigned i=0;i<supplied;++i) {
                                    const WORD address=WORD(start+(down?-int(i):int(i)));
                                    writePhysical(bank|address,floppy_->read(1,offset+i,drive));
                                }
                                status=BYTE(floppy_->sectorReadStatus(
                                    1,track,side,sector,drive) |
                                    (supplied<length?0x04:0));
                            }
                            if(directionOk)advanceDmaChannel(1,supplied,!(value&0x10));
                            const bool multi=(value&0x10)!=0;
                            const bool writing=(value&0x20)!=0;
                            if(multi && (!writing || supplied) &&
                               !(status&~(0x04|(writing?0:0x20)))) {
                                const unsigned next=sector+1;
                                floppy_->registerLatch(0x32)=BYTE(next);
                                if(floppy_->continueFastMultiTypeII(1,drive,track,side,next,
                                         value,BYTE(status&4))) {
                                    setExtendedIrqSource(0x40,false);
                                    return;
                                }
                            }
                        }
                    }
                }
            }
        } else if((value&0xf0)==0xf0) {
            if(!hasDisk)status=0x80;
            else {
                const unsigned length=floppy_->trackSlotBudget(1);
                const unsigned count=(unsigned(ioRegisters_[0x46])<<8)|ioRegisters_[0x47];
                const bool dma=(ioRegisters_[0x51]&0x04)!=0;
                const bool memToIo=(ioRegisters_[0x51]&1)!=0;
                const bool down=(ioRegisters_[0x51]&8)!=0;
                const WORD start=WORD((ioRegisters_[0x44]<<8)|ioRegisters_[0x45]);
                const std::uint32_t bank=std::uint32_t(ioRegisters_[0x95]&15)<<16;
                std::vector<BYTE> stream;
                unsigned slots=0;
                if(dma && memToIo) {
                    stream.reserve(length);
                    for(unsigned i=0;i<count && slots<length;++i) {
                        const WORD addr=WORD(start+(down?-int(i):int(i)));
                        if((bank|addr)>=memory_->size())break;
                        stream.push_back(readPhysical(bank|addr));
                        slots+=floppy_->trackInputSlots(stream.back());
                    }
                }
                if(slots<length)status=0x04;
                else if(!floppy_->formatTrack(1,floppy_->seekTimingEnabled()
                          ?floppy_->registerValue(0x31):floppy_->registerLatch(0x31),
                          floppy_->registerLatch(0x34)&1,floppy_->registerLatch(0x35)&3,stream))
                    status=0x20;
                if(!stream.empty())advanceDmaChannel(1,unsigned(stream.size()));
            }
        } else if((value&0xf0)==0xd0) {
            status=0;
        } else if(!hasDisk) {
            status=0x80;
        }
        floppy_->registerLatch(0x30)=status;
        // Synchronous commands complete immediately, but PIO still has
        // bytes to transfer. Do not announce completion before the last DRQ.
        const bool pioPending=(status&0x03)==0x03;
        floppy_->registerLatch(0x37)=pioPending?0:0x40;
        setExtendedIrqSource(0x40,!pioPending);
        break;
    }
    case 0x33:
        if(floppy_->trackActive(1)) {
            floppy_->takeTrackByte(1,value);
            if(floppy_->trackDone(1)) {
                floppy_->registerLatch(0x30)=floppy_->finishTrackWriteStatus(1);
                floppy_->setIrqLevel(1,true);
                setExtendedIrqSource(0x40,true);
            }
            break;
        }
        if(floppy_->standardReset())break;
        if(floppy_->seekTimingEnabled())floppy_->writeRegister(0x33,value);
        if(floppy_->transferActive(1) && floppy_->transferWriting(1) && (floppy_->transferStatus(1)&0x02)!=0 &&
           (!floppy_->typeIIBytePaced(1) || floppy_->typeIIByteReady(1))) {
            const bool paced=floppy_->typeIIBytePaced(1);
            floppy_->transferWrite(1,value);
            if(paced)floppy_->acceptTypeIIByte(1);
            else if(floppy_->transferPosition(1)==floppy_->transferLength(1)) {
                const unsigned next=unsigned(floppy_->registerLatch(0x32))+1;
                bool continued=false;
                if(floppy_->transferStatus(1)==0 && fastMultiPio_[1]) {
                    floppy_->registerLatch(0x32)=BYTE(next);
                    continued=floppy_->sectorPresent(1,
                           floppy_->registerLatch(0x31),
                           floppy_->registerLatch(0x34)&1,next,
                           floppy_->registerLatch(0x35)&3) &&
                        floppy_->beginSector(1,floppy_->registerLatch(0x31),
                           floppy_->registerLatch(0x34)&1,next,
                           floppy_->registerLatch(0x35)&3,true,
                           fastMultiCommand_[1]);
                    if(continued)floppy_->registerLatch(0x30)=0x03;
                    else if(!floppy_->sectorPresent(1,
                           floppy_->registerLatch(0x31),
                           floppy_->registerLatch(0x34)&1,next,
                           floppy_->registerLatch(0x35)&3))
                        floppy_->transferError(1,floppy_->typeIIFailureStatus(
                            1,floppy_->registerLatch(0x35)&3,
                            floppy_->registerLatch(0x31),
                            floppy_->registerLatch(0x34)&1,next));
                }
                if(!continued) {
                    fastMultiPio_[1]=false;
                    floppy_->registerLatch(0x30)=floppy_->transferStatus(1);
                    floppy_->registerLatch(0x37)=0x40;
                    setExtendedIrqSource(0x40,true);
                }
            }
        }
        floppy_->registerLatch(0x33)=value;
        break;
    case 0x18:
        if(!timedTypeIIDispatch_ && !floppy_->acceptCommand(0,value))break;
        if((value&0xf0)==0xd0) {
            const bool immediate=floppy_->forceInterrupt(0,floppy_->registerValue(0x1d)&3,value);
            fastMultiPio_[0]=false;
            floppyOffset_=256;
            floppyWritePio_=false;
            setMainIrqSource(0x08,immediate);
            break;
        }
        if(!timedTypeIIDispatch_) {
            floppy_->cancelTypeII(0);
            fastMultiPio_[0]=false;
        }
        floppy_->cancelForceInterrupt(0);
        if((value&0x80)==0) {
            floppy_->finishTransfer(0);
            floppyOffset_=256;floppyWritePio_=false;
            floppy_->beginTypeI(0,floppy_->registerValue(0x1d)&3,value);
            setMainIrqSource(0x08,floppy_->irqLevel(0));
            break;
        }
        if(!floppy_->driveEnabled(0) || ((value&0x80) && !floppy_->motorAvailable(0))) {
            floppy_->registerLatch(0x18)=0x80;floppy_->typeIStatusLatch(0)=false;floppyOffset_=256;floppyWritePio_=false;setMainIrqSource(0x08,true);
            break;
        }
        if(((value&0xe0)==0xa0 || (value&0xf0)==0xf0) &&
           floppy_->writeProtected(0,floppy_->registerValue(0x1d)&3)) {
            floppy_->cancelSeek(0,floppy_->registerValue(0x1d)&3);
            floppy_->finishTransfer(0);
            floppy_->registerLatch(0x18)=0x40;
            floppy_->typeIStatusLatch(0)=false;
            floppyOffset_=256;
            floppyWritePio_=false;
            setMainIrqSource(0x08,true);
            break;
        }
        if(!timedTypeIIDispatch_) {
            if(const BYTE fault=floppy_->takeCommandFault(0,value)) {
                floppy_->registerLatch(0x18)=fault;
                floppy_->typeIStatusLatch(0)=false;
                floppyOffset_=256;
                floppyWritePio_=false;
                setMainIrqSource(0x08,true);
                break;
            }
        }
        if((value&0xf0)==0xf0) {
            const BYTE failure=floppy_->trackWriteError(0,floppy_->registerValue(0x1d)&3,
                floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1);
            if(failure) {
                floppy_->cancelSeek(0,floppy_->registerValue(0x1d)&3);
                floppy_->finishTransfer(0);
                floppy_->registerLatch(0x18)=failure;
                floppy_->setIrqLevel(0,true);
                setMainIrqSource(0x08,true);
                break;
            }
        }
        if((value&0xf0)==0xf0 &&
           floppy_->beginTrackWrite(0,floppy_->registerValue(0x1d)&3,
                  floppy_->registerValue(0x19),
                  floppy_->registerValue(0x1c)&1,value,!(ioRegisters_[0x50]&4))) {
            floppy_->cancelSeek(0,floppy_->registerValue(0x1d)&3);
            floppy_->registerLatch(0x18)=0x01;
            floppy_->typeIStatusLatch(0)=false;
            floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)&1);
            floppy_->writeRegister(0x1f,0);
            setMainIrqSource(0x08,false);
            break;
        }
        if((value&0xf0)==0xf0 && floppy_->seekTimingEnabled()) {
            floppy_->cancelSeek(0,floppy_->registerValue(0x1d)&3);
            floppy_->registerLatch(0x18)=floppy_->mediaReady(0,floppy_->registerValue(0x1d)&3)?0x20:0x80;
            floppy_->typeIStatusLatch(0)=false;
            floppyOffset_=256;
            floppyWritePio_=false;
            floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)|0x40);
            floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
            setMainIrqSource(0x08,true);
            break;
        }
        if((value&0xf0)!=0xf0)floppy_->cancelTrackWrite(0);
        floppy_->cancelSeek(0,floppy_->registerValue(0x1d)&3);
        if(!timedTypeIIDispatch_ &&
           floppy_->beginTypeII(0,floppy_->registerValue(0x1d)&3,
                floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,
                floppy_->registerValue(0x1a),value)) {
            floppy_->finishTransfer(0);
            floppyOffset_=256;floppyWritePio_=false;
            floppy_->typeIStatusLatch(0)=false;floppy_->registerLatch(0x18)=0x01;
            floppy_->writeRegister(0x1f,0);
            setMainIrqSource(0x08,false);
            break;
        }
        // Clear completion before processing a
        // command; when it finishes, FD1C and FD1F both carry IRQ bit 6.
        floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)&1);
        floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
        setMainIrqSource(0x08,false);
        floppy_->typeIStatusLatch(0)=(value&0x80)==0;
        switch(FloppyDevice::decodeCommand(value)) {
        case FloppyDevice::Command::ReadAddress:
        case FloppyDevice::Command::ReadTrack: {
            const unsigned drive=floppy_->registerValue(0x1d)&3;
            if(!((value&0xf0)==0xc0?
                 floppy_->beginReadAddress(0,floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,drive):
                 floppy_->beginReadTrack(0,floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,drive))) {
                floppy_->registerLatch(0x18)=floppy_->transferStatus(0);floppyOffset_=256;
            } else if(!(ioRegisters_[0x50]&4)) {
                floppyOffset_=0;floppy_->registerLatch(0x18)=0x02;
            } else {
                const unsigned count=(unsigned(ioRegisters_[0x42])<<8)|ioRegisters_[0x43];
                if(ioRegisters_[0x50]&1) {
                    ioRegisters_[0x50]|=0x40;
                    floppy_->finishTransfer(0);
                    floppy_->registerLatch(0x18)=0x04;
                } else {
                    const unsigned length=unsigned(floppy_->transferLength(0));
                    const unsigned n=std::min(length,count);
                    for(unsigned j=0;j<n;++j)
                        writePhysical(dmaPhysicalAddress(0,j),floppy_->transferRead(0));
                    advanceDmaChannel(0,n);
                    const BYTE result=BYTE((floppy_->transferResultStatus(0)&0x08)|(n<length?4:0));
                    floppy_->finishTransfer(0);
                    floppy_->registerLatch(0x18)=result;
                }
                floppyOffset_=256;
            }
            break;
        }
        case FloppyDevice::Command::ReadSector:
        case FloppyDevice::Command::WriteSector: {
            const bool multi=(value&0xf0)==0x90 || (value&0xf0)==0xb0;
            const bool write=(value&0x20)!=0;
            const bool dma=(ioRegisters_[0x50]&4)!=0;
            fastMultiCommand_[0]=value;
            fastMultiPio_[0]=multi && !dma;
            const unsigned count=(unsigned(ioRegisters_[0x42])<<8)|ioRegisters_[0x43];
            const bool firstWritePossible=count && (ioRegisters_[0x50]&1);
            if(write)writeFloppySector();
            else readFloppySector();
            const BYTE result=floppy_->registerLatch(0x18);
            if(multi && dma && (!write || firstWritePossible) &&
               !(result&~(0x04|(write?0:0x20)))) {
                const unsigned next=unsigned(floppy_->registerValue(0x1a))+1;
                floppy_->writeRegister(0x1a,BYTE(next));
                if(floppy_->continueFastMultiTypeII(0,floppy_->registerValue(0x1d)&3,
                        floppy_->registerValue(0x19),floppy_->registerValue(0x1c)&1,
                        next,value,BYTE(result&4))) {
                    setMainIrqSource(0x08,false);
                    return;
                }
            }
            break;
        }
        default:
            floppy_->finishTransfer(0);
            floppyOffset_=256;
            floppyWritePio_=false;
            if((value&0xf0)==0xf0) {
                const unsigned length=floppy_->trackSlotBudget(0);
                const unsigned count=(unsigned(ioRegisters_[0x42])<<8)|ioRegisters_[0x43];
                const bool dma=(ioRegisters_[0x50]&4)!=0;
                const bool memToIo=(ioRegisters_[0x50]&1)!=0;
                const bool down=(ioRegisters_[0x50]&8)!=0;
                const WORD start=WORD((ioRegisters_[0x40]<<8)|ioRegisters_[0x41]);
                const std::uint32_t bank=std::uint32_t(ioRegisters_[0x94]&15)<<16;
                std::vector<BYTE> stream;
                unsigned slots=0;
                if(dma && memToIo) {
                    stream.reserve(length);
                    for(unsigned i=0;i<count && slots<length;++i) {
                        const WORD addr=WORD(start+(down?-int(i):int(i)));
                        if((bank|addr)>=memory_->size())break;
                        stream.push_back(readPhysical(bank|addr));
                        slots+=floppy_->trackInputSlots(stream.back());
                    }
                }
                if(!floppy_->has2d(floppy_->registerValue(0x1d)&3))
                    floppy_->registerLatch(0x18)=0x80;
                else if(slots<length)
                    floppy_->registerLatch(0x18)=0x04;
                else if(!floppy_->formatTrack(0,floppy_->registerValue(0x19),
                               floppy_->registerValue(0x1c)&1,
                               floppy_->registerValue(0x1d)&3,stream))
                    floppy_->registerLatch(0x18)=0x20;
                else floppy_->registerLatch(0x18)=0;
                if(!stream.empty())advanceDmaChannel(0,unsigned(stream.size()));
                floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)|0x40);
                floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
                break;
            }
            break;
        }
        // Type-I status bit 1 is INDEX, not DRQ. Type-II/III PIO
        // commands must defer INTRQ until the final data byte.
        if(!(floppy_->registerLatch(0x18)&0x02)) {
            floppy_->writeRegister(0x1c,static_cast<BYTE>(floppy_->registerValue(0x1c)|0x40));
            floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
            setMainIrqSource(0x08,true);
        }
        break;
    case 0x1b:
        if(floppy_->trackActive(0)) {
            floppy_->takeTrackByte(0,value);
            if(floppy_->trackDone(0)) {
                floppy_->registerLatch(0x18)=floppy_->finishTrackWriteStatus(0);
                floppy_->setIrqLevel(0,true);
                setMainIrqSource(0x08,true);
            }
            break;
        }
        // The WD179x data register is also the SEEK target and must retain
        // writes even when no sector transfer is active.
        floppy_->writeRegister(0x1b,value);
        if(floppy_->motorAvailable(0) && floppy_->transferActive(0) && floppy_->transferWriting(0) && floppyWritePio_ &&
           (!floppy_->typeIIBytePaced(0) || floppy_->typeIIByteReady(0))) {
            const bool paced=floppy_->typeIIBytePaced(0);
            floppy_->transferWrite(0,value);
            ++floppyOffset_;
            if(paced)floppy_->acceptTypeIIByte(0);
            else if(floppy_->transferPosition(0)==floppy_->transferLength(0)) {
                floppyOffset_=256;
                floppyWritePio_=false;
                floppy_->registerLatch(0x18)=floppy_->transferStatus(0);
                if(floppy_->registerLatch(0x18)!=0)fastMultiPio_[0]=false;
                if(fastMultiPio_[0]) {
                    const unsigned next=unsigned(floppy_->registerValue(0x1a))+1;
                    floppy_->writeRegister(0x1a,BYTE(next));
                    if(floppy_->sectorPresent(0,floppy_->registerValue(0x19),
                           floppy_->registerValue(0x1c)&1,next,
                           floppy_->registerValue(0x1d)&3)) {
                        if(floppy_->beginSector(0,floppy_->registerValue(0x19),
                              floppy_->registerValue(0x1c)&1,next,
                              floppy_->registerValue(0x1d)&3,true,
                              fastMultiCommand_[0])) {
                            floppyOffset_=0;floppyWritePio_=true;
                            floppy_->registerLatch(0x18)=0x02;
                        } else floppy_->registerLatch(0x18)=
                            floppy_->transferStatus(0);
                    } else {
                        fastMultiPio_[0]=false;
                        floppy_->registerLatch(0x18)=
                            floppy_->typeIIFailureStatus(
                                0,floppy_->registerValue(0x1d)&3,
                                floppy_->registerValue(0x19),
                                floppy_->registerValue(0x1c)&1,next);
                    }
                }
                if(floppyOffset_==256) {
                    fastMultiPio_[0]=false;
                    floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)|0x40);
                    floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
                    setMainIrqSource(0x08,true);
                }
            }
        }
        break;
    case 0x50: case 0x51: case 0x52: case 0x53:
        // DEND and BUSY are hardware status; reprogramming any channel
        // acknowledges only that channel's completed transfer.
        ioRegisters_[reg]=static_cast<BYTE>(value&~0xc0);
        dmaAcknowledged_&=static_cast<BYTE>(~(1u<<(reg-0x50)));
        refreshDmaCompletion();
        break;
    case 0x57:
        // FM-11 board-level DMA IRQ acknowledge. Unlike a channel
        // status read, this does not consume individual DEND flags.
        // Suppress the completed sources until a new completion occurs.
        for(unsigned ch=0;ch<4;++ch)
            if(ioRegisters_[0x50+ch]&0x80)
                dmaAcknowledged_|=static_cast<BYTE>(1u<<ch);
        ioRegisters_[0x57]&=static_cast<BYTE>(~0x40);
        refreshDmaCompletion();
        break;
    case 0x06:
        usart_->writeData(value);
        refreshSerialIrq();
        break;
    case 0x07:
        // 8251A mode / sync-character / command phases are handled by
        // the shared USART. External baud DIP clock remains separate.
        usart_->writeCommand(value);
        refreshSerialIrq();
        break;
    case 0x03:
        // Read: IRQ status. Write: independent common-board beeper.
        if(mainBoard_)mainBoard_->writeIo(address,value);
        break;
    case 0x04:
        if(!mainBoard_ || !mainBoard_->writeIo(address,value))
            ioRegisters_[reg]&=static_cast<BYTE>(~0x01);
        // Preserve the card-side output latch used by existing callers.
        ioOutputLatch_[reg]=0x80;
        break;
    case 0xa0:
    case 0x98: case 0x99: case 0x9a: case 0x9b:
    case 0x9c: case 0x9d: case 0x9e: case 0x9f:
        ioRegisters_[reg]=reg==0xa0?value:static_cast<BYTE>(value&0x0f);
        if(mainBoard_)mainBoard_->writeIo(address,value);
        break;
    case 0x05:
        // The control latch is a main-board device. Keep the standalone
        // card's previous behavior when no main board is attached.
        ioOutputLatch_[reg]=value;
        if(!mainBoard_ || !mainBoard_->writeIo(address,value)) {
            if(value&0x80) {
                ioRegisters_[reg]|=0x80;
                ioStatusLatch_[reg]&=0x7f;
            }
        }
        break;
    default:
        if (reg == 0x55) {
            // HD6844 common IRQ/completion register: bit 7 is read-only.
            // IRQ enable writes must not acknowledge a pending completion.
            ioRegisters_[reg] = static_cast<BYTE>((ioRegisters_[reg] & 0x80) | (value & 0x7f));
            refreshDmaCompletion();
        } else {
            ioRegisters_[reg] = value;
        }
        if (reg == 0x55 || reg == 0xc2)
            mainIrqStatus();
        break;
    }
}

void Main6809Board::rebuildRamPageMappings()
{
    // A fixed 1 MiB backing store retains stable cached page pointers.
    // Decode absent 4 KiB pages to mirrors of installed RAM, including
    // memory aliases used by NitrOS-9 FM-11 RAM detection.
    BYTE* const base=memory_->data();
    const bool enabled=(mmrControl_[3]&0x80)!=0;
    const auto context=static_cast<std::size_t>(mmrControl_[0]&0x0f);
    for(std::size_t page=0;page<ramPagePointers_.size();++page) {
        const auto physicalPage=enabled
            ? static_cast<std::size_t>(mmr_[page][context]) : page;
        ramPagePointers_[page]=base+
            ((physicalPage % (installedRamBytes_/kMmrPageSize))<<12);
    }
}

std::uint32_t Main6809Board::windowPhysicalAddress(WORD address) const
{
    const std::uint32_t bank = static_cast<std::uint32_t>(mmrControl_[1] & 0x0f) << 16;
    const WORD low = static_cast<WORD>((static_cast<WORD>(mmrControl_[2]) << 8) + address);
    return bank | low;
}

Main6809Board::Core::Core(Main6809Board& board, CpuType variant)
    : Cpu6x09(variant==CpuType::HD6309), board_(board), variant_(variant)
{}

BYTE Main6809Board::Core::read(WORD address)
{
    return board_.readCpu(address);
}

void Main6809Board::Core::write(WORD address, BYTE value)
{
    board_.writeCpu(address, value);
}

void Main6809Board::Core::reset()
{
    lastCycles_=0;
    resetEngine();
}

void Main6809Board::Core::executeOne()
{
    setInterruptLines(board_.irqPending(),board_.firqPending());
    const auto step=stepEngine();
    lastCycles_=step.cycles;
    if(step.interrupt==0xfff8)++board_.acceptedIrqCount_;
    if(board_.cpuClockHz_ && !board_.externalClocking_ && lastCycles_)
        board_.advanceCpuCycles(lastCycles_);
}

std::uint32_t Main6809Board::Core::pc() const {return programCounter();}

void Main6809Board::Core::irq()
{
    const auto step=pulseInterrupt(0xfff8);lastCycles_=step.cycles;
    if(step.interrupt==0xfff8)++board_.acceptedIrqCount_;
    if(board_.cpuClockHz_ && !board_.externalClocking_ && lastCycles_)board_.advanceCpuCycles(lastCycles_);
}
void Main6809Board::Core::nmi()
{
    lastCycles_=pulseInterrupt(0xfffc).cycles;
    if(board_.cpuClockHz_ && !board_.externalClocking_ && lastCycles_)board_.advanceCpuCycles(lastCycles_);
}
void Main6809Board::Core::firq()
{
    lastCycles_=pulseInterrupt(0xfff6).cycles;
    if(board_.cpuClockHz_ && !board_.externalClocking_ && lastCycles_)board_.advanceCpuCycles(lastCycles_);
}

CpuType Main6809Board::Core::type() const
{
    return variant_;
}

void Main6809Board::abortFloppyMediaTransfer(unsigned channel)
{
    if(channel>1)return;
    fastMultiPio_[channel]=false;
    if(channel==0) {
        floppyOffset_=256;
        floppyWritePio_=false;
        floppy_->typeIStatusLatch(0)=false;
        floppy_->registerLatch(0x18)=0x04;
        setMainIrqSource(0x08,true);
    } else {
        floppy_->registerLatch(0x30)=0x04;
        floppy_->registerLatch(0x37)=0x40;
        setExtendedIrqSource(0x40,true);
    }
    // Do not manufacture DMA terminal count for an interrupted block.
    ioRegisters_[0x50+channel]&=static_cast<BYTE>(~0x40u);
    refreshDmaCompletion();
}

void Main6809Board::serviceTimedFloppy()
{
    for(unsigned channel=0;channel<2;++channel) {
        if(floppy_->takeForceInterrupt(channel)) {
            if(channel==0) {
                floppy_->writeRegister(0x1f,0x40);
                setMainIrqSource(0x08,true);
            } else {
                floppy_->registerLatch(0x37)=0x40;
                setExtendedIrqSource(0x40,true);
            }
        }
        // Type-III WRITE TRACK: the HD6844 writes one byte on each
        // rotational DRQ, completing its block before the FDC INTRQ.
        if(floppy_->trackByteReady(channel)) {
            const unsigned ctl=channel?0x51:0x50;
            const unsigned ch=channel?0x46:0x42;
            const unsigned count=(unsigned(ioRegisters_[ch])<<8)|ioRegisters_[ch+1];
            if((ioRegisters_[ctl]&0x05)==0x05 && count) {
                const std::uint32_t physical=dmaPhysicalAddress(channel);
                if(physical<memory_->size() &&
                   floppy_->takeTrackByte(channel,readPhysical(physical))) {
                    advanceDmaChannel(channel,1,false);
                }
            }
        }
        if(floppy_->trackDone(channel)) {
            const BYTE status=floppy_->finishTrackWriteStatus(channel);
            const unsigned ctl=channel?0x51:0x50;
            if(status&4)ioRegisters_[ctl]|=0x40; // incomplete DMA block
            if(channel==0) {
                floppy_->registerLatch(0x18)=status;
                floppy_->writeRegister(0x1c,
                    floppy_->registerValue(0x1c)|0x40);
                floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
                setMainIrqSource(0x08,true);
            } else {
                floppy_->registerLatch(0x30)=status;
                floppy_->registerLatch(0x37)=0x40;
                setExtendedIrqSource(0x40,true);
            }
        }
        const unsigned drive=channel?(floppy_->registerLatch(0x35)&3):
                                      (floppy_->registerValue(0x1d)&3);
        BYTE command=0;
        bool completed=false;
        // Stage 2-B2: sector arrival arms the FDC data register. The
        // shared clock raises one DRQ per byte; the HD6844 consumes
        // exactly one byte per request, without an atomic DMA burst.
        while(floppy_->takeTypeIIEvent(channel,command,completed)) {
            if(!completed) {
                // Use the parameters captured at command issue; guest
                // register writes during the search must not retarget
                // the transfer to another drive/side/sector.
                unsigned pDrive=drive,track=0,side=0,sector=0;
                BYTE pCommand=command;
                floppy_->typeIIParams(channel,pDrive,track,side,sector,pCommand);
                const bool writing=(command&0xe0)==0xa0;
                if(((command&0xf0)==0xc0?
                       floppy_->beginReadAddress(channel,track,side,pDrive):
                       (command&0xf0)==0xe0?floppy_->beginReadTrack(channel,track,side,pDrive):
                       floppy_->beginSector(channel,track,side,sector,pDrive,
                                            writing,command))) {
                    floppy_->startTypeIIBytePacing(channel);
                    floppy_->traceTiming("DRQ start ch="+std::to_string(channel)+
                        " bytes="+std::to_string(floppy_->transferLength(channel)));
                    if(channel==0) {
                        floppyOffset_=0;
                        floppyWritePio_=writing && !(ioRegisters_[0x50]&0x04);
                        floppy_->registerLatch(0x18)=0x02;
                    } else {
                        floppy_->registerLatch(0x30)=0x03;
                    }
                } else {
                    floppy_->transferError(channel,floppy_->transferStatus(channel));
                }
                if(channel==0) {
                    floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)&1);
                    floppy_->writeRegister(0x1f,0);
                    setMainIrqSource(0x08,false);
                } else {
                    floppy_->registerLatch(0x37)=0;
                    setExtendedIrqSource(0x40,false);
                }
            } else {
                const BYTE result=BYTE(floppy_->typeIIResult(channel) |
                                      (floppy_->transferStatus(channel)&0x74));
                // DMA terminal count does not end a multi-record
                // command; only the FDC does (error, FORCE INTERRUPT,
                // or Record Not Found past the last sector ID).
                const unsigned ctl=channel?0x51:0x50;
                const unsigned cnt=channel?0x46:0x42;
                const unsigned left=(unsigned(ioRegisters_[cnt])<<8)|
                                    ioRegisters_[cnt+1];
                if((result&~(0x04|((command&0x20)?0:0x20)))==0 &&
                   floppy_->continueMultiTypeII(channel)) {
                    if(channel==0) {
                        floppy_->registerLatch(0x18)=0x01;
                        floppyOffset_=256;floppyWritePio_=false;
                        floppy_->writeRegister(0x1f,0);
                        setMainIrqSource(0x08,false);
                    } else {
                        // The 2HD CPU adapter reads its own FD32 latch
                        // when beginning each DMA/PIO sector. Keep it in
                        // step with the common FDC's incremented R field.
                        floppy_->registerLatch(0x32)=floppy_->registerValue(0x32);
                        floppy_->registerLatch(0x30)=0x01;floppy_->registerLatch(0x37)=0;
                        setExtendedIrqSource(0x40,false);
                    }
                    continue;
                }
                if((ioRegisters_[ctl]&4) && left)ioRegisters_[ctl]|=0x40;
                if(result) {
                    floppy_->finishTransfer(channel);
                    floppy_->transferError(channel,result);
                }
                if(channel==0) {
                    floppy_->registerLatch(0x18)=result;
                    floppyOffset_=256;
                    floppyWritePio_=false;
                    floppy_->writeRegister(0x1c,floppy_->registerValue(0x1c)|0x40);
                    floppy_->writeRegister(0x1f,floppy_->registerValue(0x1c));
                    setMainIrqSource(0x08,true);
                } else {
                    floppy_->registerLatch(0x30)=result;
                    floppy_->registerLatch(0x37)=0x40;
                    setExtendedIrqSource(0x40,true);
                }
            }
        }
        if(!floppy_->typeIIByteReady(channel))continue;
        const unsigned ctl=channel?0x51:0x50;
        if(!(ioRegisters_[ctl]&0x04))continue; // PIO: CPU accesses data register
        const unsigned countH=channel?0x46:0x42;
        const unsigned count=(unsigned(ioRegisters_[countH])<<8)|
                              ioRegisters_[countH+1];
        if(floppy_->transferPosition(channel)>=floppy_->transferLength(channel))continue;
        const bool writing=(ioRegisters_[ctl]&1)!=0;
        if(writing!=floppy_->typeIIWriting(channel)) {
            // Wrong-direction DMA does not service DRQ. The shared
            // byte clock owns the write-start deadline and missed bytes.
            ioRegisters_[ctl]|=0x40;
            continue;
        }
        if(!count) {
            // No DMA service: the FDC owns the first-byte deadline
            // and the exact positions of any subsequent lost data.
            if(floppy_->transferPosition(channel)==0)advanceDmaChannel(channel,0,false);
            continue;
        }
        const std::uint32_t physical=dmaPhysicalAddress(channel);
        if(physical>=memory_->size())continue;
        if(writing)
            floppy_->transferWrite(channel,readPhysical(physical));
        else
            writePhysical(physical,floppy_->transferRead(channel));
        floppy_->acceptTypeIIByte(channel);
        advanceDmaChannel(channel,1,false);
        if(count==1)floppy_->traceTiming("DMA ch="+std::to_string(channel)+
            " mode="+std::to_string(ioRegisters_[ctl])+" remaining=0");
    }
}
