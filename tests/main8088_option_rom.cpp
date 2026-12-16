#include "Main8088Board.h"
#include "MachineConfig.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>

namespace {
Main8088Bus::Rom syntheticBoot() {
    Main8088Bus::Rom boot{};
    // Independent fixture: consult the active-low DIP, compare the two
    // words of ROM8 at F000:0003, then enter the image via a far jump.
    const BYTE loader[]={
        0xba,0x23,0xfd,0xec,0xa8,0x08,0x75,0x1a,
        0xb8,0x00,0xf0,0x8e,0xd8,
        0x81,0x3e,0x03,0x00,0x52,0x4f,0x75,0x0d,
        0x81,0x3e,0x05,0x00,0x4d,0x38,0x75,0x05,
        0xea,0x00,0x00,0x00,0xf0,
        0x31,0xc0,0x8e,0xd8,0xc6,0x06,0x00,0x06,0xee,0xf4
    };
    std::copy(std::begin(loader),std::end(loader),boot.begin());
    const BYTE reset[]={0xea,0x00,0x00,0x00,0xff};
    std::copy(std::begin(reset),std::end(reset),boot.begin()+0xff0);
    return boot;
}
std::vector<BYTE> optionImage(std::size_t size) {
    std::vector<BYTE> image(size,0xa5);
    // Entry skips the signature, writes an unmistakable marker and halts.
    const BYTE program[]={0xeb,0x05,0x90,'R','O','M','8',
        0x89,0xc3,0x31,0xc0,0x8e,0xd8,0x89,0x1e,0x02,0x06,
        0xc6,0x06,0x00,0x06,0x5a,0xf4};
    std::copy(std::begin(program),std::end(program),image.begin());
    return image;
}
bool runBoot(CpuType variant,const Main8088Bus::Rom& rom,bool enabled,
             bool installed,bool valid,bool standard,bool cold=false) {
    auto board=std::make_unique<Main8088Board>(variant);
    auto& bus=board->bus();
    bus.loadBootRom(rom);
    if(installed) {
        auto img=optionImage(65536);
        if(!valid)img[6]='9';
        bus.installOptionRom(std::move(img));
    }
    MachineConfig cfg;
    cfg.boot2dFdd=cfg.boot2hdFdd=cfg.bootHdd=false;
    cfg.dipBootRom=enabled;
    bus.setSystemIo([dip=cfg.bootDip(),cold](WORD port)->BYTE {
        if(port==0xfd23)return dip;
        // Simulate a ready display and warm/cold reset for the optional stock-ROM
        // integration run. No actual sub-CPU or proprietary display ROM needed.
        if(port==0xfd05)return 0;
        if(port==0xfd04)return cold?0:2;
        return 0xff;
    },[](WORD,BYTE){});
    board->reset();
    auto& core=static_cast<X86Core&>(board->cpu());
    const BYTE want=enabled && installed && valid?0x5a:0xee;
    for(unsigned n=0;n<(standard?8000000u:100u);++n) {
        if(core.faultReason()) {
            std::cerr<<"CPU fault: "<<core.faultReason()<<"\n";
            return false;
        }
        if(bus.readRam(0x600)==want) {
            // At 1 MiB the physical 64-KiB bank at F0000h must not be
            // reported as RAM. Stock v3.3 returns the bank bitmap in AX.
            if(standard && (bus.readRam(0x602)!=0xff || bus.readRam(0x603)!=0x7f)) {
                std::cerr<<"Incorrect stock RAM bitmap: "<<std::hex
                         <<unsigned(bus.readRam(0x603))<<":"<<unsigned(bus.readRam(0x602))<<"\n";
                return false;
            }
            return true;
        }
        if(core.halted())break;
        core.executeOne();
    }
    std::cerr<<"ROM8 boot failed: PC="<<std::hex<<core.pc()
             <<" marker="<<unsigned(bus.readRam(0x600))<<"\n";
    return false;
}
}
int main(int argc,char** argv) {
    const auto boot=syntheticBoot();
    for(auto variant:{CpuType::I8088,CpuType::NECV20}) {
        if(!runBoot(variant,boot,true,true,true,false))return 1;
        if(!runBoot(variant,boot,true,true,false,false))return 2;
        if(!runBoot(variant,boot,true,false,false,false))return 3;
        if(!runBoot(variant,boot,false,true,true,false))return 4;
    }
    auto bus=std::make_unique<Main8088Bus>();
    bus->loadBootRom(boot);
    bus->writeMemory(0xeffff,0x11);
    bus->writeMemory(0xf0000,0x22);
    bus->writeMemory(0xfefff,0x33);
    if(bus->readMemory(0xf0000)!=0x22 || bus->readMemory(0xfefff)!=0x33)return 5;
    // A short image selects the entire aperture (not just populated bytes).
    bus->installOptionRom(optionImage(512));
    if(bus->readMemory(0xeffff)!=0x11 || bus->readMemory(0xf0000)!=0xeb ||
       bus->readMemory(0xf01ff)!=0xa5 || bus->peekMemory(0xf0200)!=0xff ||
       bus->readMemory(0xfefff)!=0xff || bus->readMemory(0xff000)!=boot[0])return 6;
    bus->writeMemory(0xf0000,0x55);
    bus->writeMemory(0xfefff,0x66);
    if(bus->readRam(0xf0000)!=0x22 || bus->readRam(0xfefff)!=0x33 ||
       bus->readMemory(0xf0000)!=0xeb || bus->readMemory(0xfefff)!=0xff)return 7;
    // Writes through a 20-bit alias must also be suppressed.
    bus->writeMemory(0x1f0000,0x44);
    if(bus->readRam(0xf0000)!=0x22)return 8;
    auto image=optionImage(65536);
    image[0xefff]=0x7b;
    image[0xf000]=0x6c;
    image[0xffff]=0x4d;
    bus->installOptionRom(image);
    bus->reset();
    if(bus->peekMemory(0xfefff)!=0x7b || bus->peekMemory(0xff000)!=boot[0] ||
       bus->peekMemory(0xfffff)!=boot.back())return 9;
    // A second CPU's plain bus on the same RAM is not affected by J1.
    auto plain=std::make_unique<Main8088Bus>();
    plain->setPhysicalMemory(bus->physicalMemory());
    if(plain->readMemory(0xf0000)!=0x22 || plain->readMemory(0xfefff)!=0x33)return 10;
    bus->setRamKiB(128);
    bus->writeMemory(0x10000,0x77);
    bus->writeMemory(0xf0000,0x99);
    if(bus->readRam(0x10000)!=0x77 || bus->readMemory(0xf0000)!=0xeb)return 11;
    bus->setRamKiB(1024);
    // The 8088 option ROM does not occupy the 2D FDC I/O slot.
    bus->loadFloppy2d(std::vector<BYTE>(40*2*16*256));
    bus->writeIo(0xfd19,0x23);
    if(bus->readIo(0xfd19)!=0x23)return 12;
    // Reject invalid sizes on both file and memory paths without losing the image.
    for(std::size_t size:{std::size_t(511),std::size_t(65537)}) {
        try {bus->installOptionRom(std::vector<BYTE>(size));return 13;}
        catch(const std::invalid_argument&) {}
    }
    const char* path="fm11-option-rom-test.bin";
    struct Cleanup {const char* path;~Cleanup(){std::remove(path);}} cleanup{path};
    auto writeImage=[path](const std::vector<BYTE>& bytes) {
        std::ofstream file(path,std::ios::binary|std::ios::trunc);
        return bool(file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
    };
    if(!writeImage(image))return 14;
    bus->loadOptionRomFile(path);
    if(bus->readMemory(0xfefff)!=0x7b)return 15;
    for(std::size_t size:{std::size_t(511),std::size_t(65537)}) {
        if(!writeImage(std::vector<BYTE>(size)))return 16;
        try {bus->loadOptionRomFile(path);return 17;}
        catch(const std::runtime_error&) {}
    }
    if(bus->readMemory(0xfefff)!=0x7b)return 18;
    bus->removeOptionRom();
    if(bus->readMemory(0xf0000)!=0x22 || bus->readMemory(0xfefff)!=0x33)return 19;
    bus->installOptionRom(image);
    bus->enableConformanceRam();
    bus->writeMemory(0xf0000,0x88);
    bus->writeMemory(0xff000,0x99);
    if(bus->readMemory(0xf0000)!=0x88 || bus->readMemory(0xff000)!=0x99)return 20;
    if(argc==2) {
        const auto stock=RomFiles::load<Main8088Bus::kRomSize>(argv[1]);
        for(auto variant:{CpuType::I8088,CpuType::NECV20})
            if(!runBoot(variant,stock,true,true,true,true) ||
               !runBoot(variant,stock,true,true,true,true,true))return 21;
    }
    return 0;
}
